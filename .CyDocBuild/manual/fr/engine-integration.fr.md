---
id: engine-integration
title: Intégrer des moteurs IA et de calcul
description: Adapter une fois les moteurs existants, puis les exécuter en local, sur un hôte ou via un service.
section: Développement
order: 7
sourceRevision: 2
parent: integration
kind: guide
previous: routing
next: network
---

## 1. Partir de votre moteur existant {#scope}

**Parcours court :** suivez la [préparation locale](doc:engine-integration#dependencies), les [gestionnaires](doc:engine-integration#handlers), la [livraison à l'interface](doc:engine-integration#ui) et l'[exécution de référence](doc:engine-integration#reference). Choisissez ensuite un [pair distant](doc:engine-integration#remote) ou une [API de modèles existante](doc:engine-integration#services). Les sections modèles/GPU et fichiers s'appliquent avant le déploiement du moteur.

Ce guide vise les applications intégrant l'actuelle bibliothèque C++20 CyEIP. Conservez votre moteur d'inférence, de rendu, de simulation, d'audio ou de calcul numérique. Encapsulez ses opérations dans des capacités typées, puis laissez l'application choisir leur fournisseur d'exécution.

La migration est progressive : faites d'abord fonctionner une opération locale via CyEIP, reliez-la à l'interface, puis activez le mode hôte et les services optionnels. CyEIP ne charge pas les poids des modèles, n'installe pas les pilotes GPU, ne distribue pas votre SDK et ne prépare pas automatiquement la machine distante.

Les applications Python, C#, JavaScript ou autres nécessitent une liaison native ou un processus auxiliaire C++ appartenant à votre application ; ce dépôt ne fournit pas ces bindings. CyTransport n'est pas nécessaire à l'implémentation actuelle ; ce guide utilise le transport WebSocket existant.

## 2. Séparer contrats, moteurs et interface {#architecture}

```diagram
{"type":"flow","title":"Placer le moteur derrière une capacité","nodes":[{"id":"ui","label":"Interface / état applicatif","x":0,"y":140,"width":230},{"id":"runtime","label":"Runtime + jobs typés","x":270,"y":140,"width":230},{"id":"local","label":"Moteur local existant","x":550,"y":0,"width":230},{"id":"host","label":"Même application : hôte","x":550,"y":140,"width":230},{"id":"api","label":"Service compatible","x":550,"y":280,"width":230}],"edges":[{"from":"ui","to":"runtime"},{"from":"runtime","to":"local"},{"from":"runtime","to":"host"},{"from":"runtime","to":"api"}],"description":"L'état d'interface reste sur le thread applicatif ; les moteurs travaillent derrière des jobs typés."}
```

| Partie de l'application | Responsabilité |
| --- | --- |
| `app/capabilities/` | Structures stables de requête/résultat et noms des capacités |
| `app/engines/` | SDK du modèle, contextes GPU, cache des modèles et calculs |
| `app/integration/` | Enregistrement des gestionnaires et traduction des événements SDK vers CyEIP |
| `app/ui/` | Démarrage/annulation des jobs et affichage des états livrés |
| `main.cpp` | Analyse des options, création du runtime, choix entre interface et mode hôte |

Ne placez pas les capacités de votre application dans Core. Gardez autant que possible les API moteur indépendantes des types réseau : le moteur peut recevoir des valeurs applicatives et des callbacks ordinaires de progression, de fragments et d'annulation. L'intégration les traduit vers un `Emitter`.

## 3. Lier les modules nécessaires {#dependencies}

Pour des moteurs locaux, des pairs, le mode hôte et un service compatible OpenAI optionnel :

```cmake
cmake_minimum_required(VERSION 3.25)
project(MyApplication LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CYEIP_MODULES "Core;Std;Cli;OpenAI" CACHE STRING "" FORCE)
add_subdirectory(external/CyEIP)
add_executable(myapp app/main.cpp)
target_link_libraries(myapp PRIVATE CyEIP::CyEIP)
```

Le projet parent doit configurer vcpkg ou fournir les dépendances de CyEIP avant d'ajouter le sous-répertoire. Liez également les cibles existantes de votre moteur ; CyEIP ne fournit pas ce SDK. Le [guide d'intégration](doc:integration#package) couvre les paquets installés.

| Besoin | Modules |
| --- | --- |
| Calcul personnalisé local | Core |
| Contrat partagé de discussion textuelle | Std, qui entraîne Core |
| Pair/hôte avec options CLI communes | Cli, qui entraîne Peer, Host, Net et Core |
| Discussion HTTP compatible OpenAI | OpenAI, qui entraîne Std, Net et Core |

L'application complète `examples/engine-reference/main.cpp` est compilée en `cyeip-engine-reference` lorsque Cli et OpenAI sont activés. Elle contient une véritable transformation numérique et un moteur d'écho clairement nommé `demo-text`. Ce dernier est un point de remplacement par votre SDK, pas un modèle IA.

## 4. Définir une capacité par opération {#contracts}

Utilisez `cyeip::llm::Chat` si votre modèle textuel correspond au contrat existant messages/paramètres/fragments de texte. Votre implémentation locale et l'adaptateur de service peuvent alors traiter la même requête appelante. L'adaptateur réel doit traduire fidèlement les rôles de conversation, le choix du modèle et les paramètres de génération pris en charge ; l'écho ne réalise volontairement pas le comportement conversationnel ou d'échantillonnage d'un modèle.

Pour la génération d'images, la transcription, la simulation ou d'autres opérations, déclarez les contrats de l'application. L'opération numérique de référence utilise :

```cpp
struct TransformRequest {
    cyeip::Resource samples;
    double gain = 1.0;
};
struct TransformResult {
    std::uint64_t samples = 0;
    double rms = 0;
    cyeip::Resource output;
};
struct Transform {
    static constexpr std::string_view name = "engine-reference.transform";
    static constexpr cyeip::Version version = {1, 0};
    static constexpr cyeip::Shape shape = cyeip::Shape::unary;
    using Request = TransformRequest;
    using Result = TransformResult;
};
```

Choisissez `serverStream` et un type `Chunk` pour les tokens générés, les images intermédiaires ou les états d'un solveur. Un job unitaire peut tout de même signaler sa progression. Utilisez `clientStream` ou `bidiStream` seulement si les entrées continuent d'arriver après le démarrage ; fermez explicitement les entrées. Consultez les [formes de capacités](doc:capabilities#shapes).

Transmettez identifiants de modèles, paramètres, graines et références de ressources. Ne transmettez pas d'objets moteur, pointeurs, handles GPU ni chemins du cache de modèles du client. Sur chaque hôte, associez les identifiants de modèles autorisés à ses poids installés. Les versions majeures des contrats doivent correspondre ; des contrats compatibles ne garantissent pas à eux seuls les mêmes poids, versions de moteur ou résultats numériques.

## 5. Enregistrer le moteur sans changer l'appelant {#handlers}

Créez un runtime pour la durée de vie de l'application. Enregistrez les gestionnaires au démarrage avant d'accepter des jobs. `provide<C>()` appelle votre gestionnaire sur un worker local, que la requête soit locale ou reçue par un hôte.

Dans l'exemple, `installEngines()` capture le propriétaire partagé des moteurs dans chaque gestionnaire et fixe `ProvideOptions::concurrency` à 1. Les deux gestionnaires partagent un mutex de périphérique. Ils traduisent les callbacks du SDK vers `out.chunk()`, `out.progress()` et `out.cancelled()`, et retournent `Result<T>` pour les erreurs attendues.

| Comportement du moteur existant | Action d'intégration |
| --- | --- |
| Produit un token ou un fragment de résultat | `out.chunk(typedChunk)` pour un contrat en flux |
| Signale une progression | `out.progress(fraction, stage, message)` ; fraction négative si inconnue |
| Sait s'annuler | Consulter `out.cancelled()` et appeler le mécanisme d'arrêt du SDK |
| Produit un fichier | Utiliser `out.outputPath()`, fermer/vider l'écriture, retourner une `Resource` |
| Refuse une requête | Retourner une `cyeip::Error` normalisée |

Gardez les callbacks SDK synchrones à l'intérieur du gestionnaire, ou attendez sur le worker que le travail SDK asynchrone se soit complètement arrêté. Ne conservez jamais de référence vers son `Emitter` après le retour du gestionnaire. Si les callbacks s'exécutent sur des threads SDK, synchronisez votre état moteur et attendez leur fin avant de retourner.

## 6. Gérer explicitement la vie des modèles et du GPU {#models}

**Charger une fois, réutiliser, libérer à l'arrêt.** Gardez le cache des modèles et l'ordonnanceur du périphérique dans le propriétaire des moteurs, pas dans un objet temporaire par requête. Préférez un chargement à la première utilisation locale pour qu'un client configuré à distance n'alloue pas inutilement la mémoire du modèle. Validez et chargez le modèle demandé sur la machine qui exécute le job.

`ProvideOptions::concurrency = 1` limite une capacité, pas tout le GPU. Deux capacités peuvent encore s'exécuter ensemble. Partagez un limiteur ou un ordonnanceur entre toutes celles utilisant ce périphérique. Le mutex illustre une sérialisation pour des moteurs indépendants du thread ; ce n'est pas un ordonnanceur GPU complet.

Si votre SDK impose un thread/contexte particulier, initialisez-le et exécutez-le sur ce thread moteur dédié. Un mutex ne crée pas d'affinité de thread. Utilisez une file sensible à l'annulation et vérifiez celle-ci pendant l'attente d'admission. Limitez les requêtes en attente de l'interface ; le nombre de workers et la concurrence par capacité ne sont ni des budgets VRAM ni une admission automatique selon la mémoire.

Ne quittez un gestionnaire d'inférence qu'une fois le résultat utilisable pour la sérialisation CPU : synchronisez le GPU selon les exigences du SDK et copiez les sorties vers des valeurs/ressources possédées. CyEIP ne synchronise pas automatiquement votre flux GPU.

Limitez la fréquence des notifications de progression et regroupez les très petits fragments dans l'adaptateur. Une interface ou une connexion lente ne doit pas accumuler indéfiniment les événements d'aperçu.

## 7. Garder une interface réactive {#ui}

Remplacez l'appel bloquant du moteur depuis un bouton par un job conservé. Dépilez le runtime à chaque frame sur le thread d'interface. Ce contrôleur d'état indépendant d'un framework convient à ImGui, CyUI ou une autre boucle C++ :

```cpp
struct ChatView {
    std::optional<cyeip::Job<cyeip::llm::Chat>> job;
    std::string text;
    std::string error;
};

void startChat(cyeip::Runtime& runtime, const std::shared_ptr<ChatView>& view,
               std::string prompt) {
    if (view->job && !view->job->finished())
        return;
    view->text.clear();
    view->error.clear();
    cyeip::llm::ChatRequest request;
    request.messages = {{"user", std::move(prompt)}};
    cyeip::StartOptions options;
    options.cancelOnDrop = true;
    auto job = runtime.start<cyeip::llm::Chat>(request, options);
    std::weak_ptr<ChatView> weak = view;
    job.onChunk([weak](const cyeip::llm::ChatChunk& chunk) {
        if (auto state = weak.lock())
            state->text += chunk.text;
    });
    job.onDone([weak](const cyeip::Result<cyeip::llm::ChatResult>& result) {
        if (auto state = weak.lock()) {
            if (result)
                state->text = result->text;
            else
                state->error = result.error().describe();
        }
    });
    view->job = std::move(job);
}
```

Incluez les en-têtes CyEIP appropriés ainsi que `<memory>`, `<optional>` et `<string>`. Votre frame appelle `runtime.poll()` puis affiche `view->text`, `view->error` et le `progress()` du job. Un bouton Annuler appelle `view->job->cancel()` lorsqu'un job existe. Gardez l'état d'interface sur le thread applicatif et capturez-le faiblement dans les callbacks.

N'appelez pas `wait()` dans une frame. `wait(timeout)` convient aux parcours CLI ; l'expiration n'annule pas le job. Un dispatcher doit poster la closure fournie sur le thread applicatif plutôt que l'exécuter directement sur un thread réseau ou SDK. L'annulation reste coopérative : CyEIP ne peut pas interrompre de force une opération SDK bloquante sans mécanisme d'arrêt.

## 8. Gérer les entrées lourdes et les fichiers produits {#resources}

Encapsulez les fichiers d'entrée avec `Resource::fromFile()` et vérifiez son résultat. Gardez leur contenu disponible jusqu'à consommation. Une ressource dans une requête typée est envoyée au pair exécutant si nécessaire. Son chemin sur l'hôte peut différer du chemin client d'origine.

Si le moteur exige un nom de fichier, utilisez `localPath()` lorsqu'il existe ; sinon matérialisez une ressource mémoire avec `saveTo()` dans le répertoire du job. Ne supposez pas que toute ressource est un fichier sur disque. Le gestionnaire de référence traite les deux cas.

Écrivez les sorties sous `out.outputPath("transformed.txt")` avec des noms contrôlés par l'application. Le client reçoit la ressource après téléchargement, puis choisit sa destination avec `saveTo()`. N'utilisez jamais un chemin de sortie demandé par le client comme chemin dans le système de fichiers de l'hôte. Préservez les sorties souhaitées avant le nettoyage du stockage temporaire.

Si vous renseignez `RuntimeOptions::workDirectory`, donnez à chaque runtime un répertoire de travail dédié et jetable. Le runtime actuel supprime récursivement ce répertoire à sa destruction. Ne le faites jamais pointer vers un cache de modèles, un dossier de projet/documents ou des résultats permanents ; sauvegardez les résultats conservés à l'extérieur.

Traitez les gros fichiers par tampons bornés. N'encodez pas un grand jeu de données ou des poids de modèle dans un vecteur de requête ordinaire simplement parce que les types sont sérialisables. La limite de trame par défaut est de 16 Mio ; l'hôte admet par défaut 4 Gio par ressource envoyée et 16 Gio de cache. Choisissez des limites adaptées à votre charge et à votre stockage.

## 9. Exécuter la référence localement {#reference}

Depuis le dépôt CyEIP, compilez avec le script local habituel. Sous Windows :

```powershell
.\tools\check.ps1
$engine = (Resolve-Path '.\build\windows-clang\examples\Debug\cyeip-engine-reference.exe').Path
& $engine chat 'Hello from my application'
'1 2 3 4' | Set-Content .\build\samples.txt
& $engine compute .\build\samples.txt .\build\transformed.txt 2
```

Sous Linux, utilisez `tools/check.sh` ; l'exécutable Debug est `build/linux-clang/examples/Debug/cyeip-engine-reference`. Le fichier transformé contient `2`, `4`, `6`, `8` ; le résumé indique quatre échantillons, une RMS d'environ `5.47722557505` et le fournisseur `local`. La discussion affiche une réponse `Demo engine:`, identifiant explicitement le point de remplacement par le SDK.

Pour adapter cette application, remplacez `TextEngine`/`NumericEngine` et leurs traductions dans les gestionnaires par vos moteurs, choisissez votre app ID et votre espace de noms de capacités, puis conservez l'interface appelante `start()`. Ne présentez pas l'écho comme une inférence.

## 10. Exécuter la même application sur un hôte puissant {#remote}

Choisissez le mode hôte avant d'initialiser l'interface graphique. Enregistrez les mêmes contrats et gestionnaires moteur, installez les fabriques de fournisseurs, appliquez la configuration, puis appelez `cli::serve()` si `--serve` est demandé. Le `main()` de référence fournit l'ordre complet, les vérifications d'erreur et les messages de connexion.

Déployez des compilations compatibles, les SDK, pilotes et poids sur l'hôte. Client et hôte doivent partager le même `appId` ; les identifiants de modèles demandés doivent désigner des installations approuvées sur l'hôte.

Avec l'exécutable de référence disponible sous le nom `cyeip-engine-reference`, lancez sur l'hôte :

```sh
cyeip-engine-reference --serve --listen 0.0.0.0:7777 --expose llm.chat,engine-reference.transform
```

L'hôte affiche son jeton et l'empreinte du certificat. Sur un client Windows, avec son propre chemin `$engine` :

```powershell
$peerUrl = Read-Host 'Adresse hôte, avec wss:// et le port'
$env:CYEIP_TOKEN = Read-Host "Jeton d'accès de l'hôte"
$env:CYEIP_HOST_FINGERPRINT = Read-Host "Empreinte du certificat de l'hôte"
& $engine --remote $peerUrl --fingerprint $env:CYEIP_HOST_FINGERPRINT compute .\build\samples.txt .\build\remote-result.txt 2
```

Examinez le fournisseur retourné : `peer:remote` confirme l'exécution distante. La route CLI revient au moteur local lorsque les règles le permettent ; une réussite ne prouve pas à elle seule que l'hôte a travaillé. Le [guide réseau](doc:network) couvre boucle locale, connexions inversées, tunnels et pont. Pour un notebook, compilez et déployez votre application sur place ; un tunnel fournit seulement la connectivité.

## 11. Utiliser un serveur de modèles existant {#services}

Si le modèle est déjà servi par une API HTTP compatible, utilisez l'adaptateur OpenAI plutôt que d'envelopper ce service dans un pair CyEIP. Il réalise `llm.chat`, pas automatiquement votre capacité numérique ou image personnalisée.

La référence installe toutes les fabriques activées avant la configuration. Modifiez `examples/engine-reference/service.example.json` pour choisir un point d'accès et un modèle déjà installé sur celui-ci, puis :

```powershell
& $engine --cyeip-config .\examples\engine-reference\service.example.json chat 'Hello through the model server'
```

Le fichier fourni vise une API locale lancée séparément à `http://localhost:11434/v1`, avec le modèle `llama3.2` ; CyEIP n'installe ni ce serveur ni ce modèle. Pour un service authentifié, ajoutez `"apiKey": "env:MYAPP_API_KEY"` et utilisez HTTPS hors d'un environnement local de confiance. Le [guide des services](doc:services) décrit les options et les champs de requête/résultat.

## 12. Faire du routage un choix visible de l'application {#routing}

Les paramètres peuvent proposer Local, Pair et Service, avec une politique de repli distincte. Conservez les identifiants des fournisseurs et les réglages non secrets dans la configuration applicative ; placez jetons et clés dans le résolveur de secrets ou l'environnement. Affichez le fournisseur réellement utilisé, y compris après repli.

```cpp
runtime.setRoute("llm.chat", {"peer:workstation", {"service:chat", "local"}});
runtime.setRoute("engine-reference.transform", {"peer:workstation", {"local"}});
```

Ce fragment suppose les fournisseurs déjà enregistrés. Pour un travail strictement local, imposez `{.provider = "local"}` dans `start()`. Pour une requête exclusivement distante, imposez le fournisseur pair ou une route sans repli local. Laissez l'utilisateur décider si les données peuvent quitter sa machine et si un service payant est un repli acceptable.

Le repli est limité : il ne peut intervenir que pour des erreurs admissibles avant l'émission de progression/fragments. Il ne migre pas silencieusement une réponse partielle ou un calcul commencé. Vérifiez la disponibilité du moteur avant d'émettre une progression si un repli est souhaité. `providerError` ne déclenche pas de repli. Consultez les [règles exactes](doc:routing#fallback).

## 13. Préparer les limites de production de l'application {#production}

- Validez valeurs, dimensions, identifiants de modèles, tailles de ressources et noms de sortie avant d'invoquer le SDK. Utilisez des identifiants autorisés plutôt que des chemins ou commandes distants.
- Exposez seulement les capacités prévues. Gardez les réglages, opérations d'identifiants et autres tâches locales avec `Placement::localOnly` ou des gestionnaires privés enregistrés avec `expose = false`.
- Distinguez l'identité TLS et le jeton de l'hôte de l'autorisation applicative. Conservez contrôles de jeton, exposition des capacités et quotas.
- Gérez vos propres identifiants de requête et la déduplication des opérations avec effets externes. La métadonnée `idempotent` ne réalise pas une exécution unique garantie.
- À la fermeture, refusez les nouveaux jobs d'interface, annulez ceux conservés, continuez de traiter les événements jusqu'à l'arrêt des gestionnaires, puis détruisez le runtime et libérez les moteurs. La destruction peut attendre les workers actifs ; elle ne peut pas interrompre un appel SDK non coopératif.
- La reconnexion ne peut reprendre les jobs que durant le délai de conservation configuré d'un hôte encore actif. Un redémarrage de l'hôte ne restaure pas durablement les jobs.
- Conservez les licences du moteur et des modèles distribués. La licence MIT de CyEIP ne change pas leurs conditions.

## 14. Valider l'intégration par étapes {#validation}

Pour votre application, essayez l'inférence/le calcul local, un moteur lent, l'annulation, un modèle/une entrée invalide, un pair indisponible, un mauvais jeton et les replis prévus. Vérifiez que les callbacks ne modifient l'interface que lorsque le thread applicatif dépile ou distribue les événements. Essayez deux capacités partageant un périphérique et la fermeture pendant un travail actif.

Pour les jobs fichier, comparez les sorties locales et distantes sauvegardées, contrôlez les gros fichiers par rapport aux limites et conservez les résultats à la destination choisie par l'appelant. Vérifiez qu'une route strictement distante ne peut pas revenir silencieusement au local. Testez l'annulation réelle du SDK et ses contraintes de thread/contexte GPU sur le matériel cible ; la référence générique ne prouve pas sa compatibilité avec votre SDK.

Votre premier jalon est une opération du moteur existant exécutée par `Runtime::start<C>()` avec le même résultat qu'avant. Ajoutez l'exécution distante après avoir validé ce parcours local et le cycle de vie de son interface.
