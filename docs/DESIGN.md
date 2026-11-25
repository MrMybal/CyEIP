# CyEIP — Document de conception

> **Cy External Interface Protocol** · bibliothèque C++20 · licence MIT
> Statut : **v0.1, implémentée jusqu'à M6** · 2026-11-24

---

## 1. Objet

CyEIP permet à une application de **choisir qui exécute chacune de ses fonctions
lourdes** sans changer son code d'appel :

- son propre moteur, dans le processus (**local**, le défaut) ;
- **la même application** lancée sur une autre machine (PC du réseau, VPS, Google
  Colab…), via le protocole CyEIP (**pair**) ;
- **un service externe** (API compatible OpenAI, Ollama, etc.), via un adaptateur
  (**service**).

L'interface (CyUI ou autre) et la CLI appellent toujours la même API. La
configuration de l'application décide, capacité par capacité, du fournisseur.

### 1.1 Principes

1. **Optionnel.** Sans configuration, tout s'exécute en local, sans réseau et sans
   surcoût mesurable. La partie réseau est un module séparé que l'on peut ne pas
   compiler.
2. **Le contrat avant l'implémentation.** Une *capacité* décrit ce qui est appelé.
   Les *fournisseurs* en sont des implémentations interchangeables.
3. **Appels gros grain.** Un appel = une tâche complète (« génère une réponse »,
   « transcris ce flux »). Jamais d'objets distants accédés champ par champ.
4. **Le streaming est le cas normal.** Tokens, progression, résultats partiels :
   la latence perçue compte plus que le temps total.
5. **Les données de l'utilisateur restent chez lui.** Les fichiers locaux sont
   envoyés uniquement quand un appel distant en a besoin, et les résultats
   reviennent en local.
6. **Aucune interface dans la bibliothèque.** CyEIP ne dépend ni d'ImGui ni de
   CyUI. Il fournit un modèle de threads compatible avec une boucle de rendu en
   mode immédiat (voir §7).
7. **Rien n'est figé côté app.** Le cœur de CyEIP ne connaît aucune capacité :
   il ne fournit que le mécanisme (déclaration, routage, transport). Chaque app
   définit ses propres capacités, ses types, sa logique et, si besoin, ses
   propres fournisseurs. Les capacités standard (§4.6) sont un module optionnel,
   jamais une obligation.
8. **Multiplateforme.** Windows, Linux et macOS, avec Clang comme compilateur de
   référence ; MSVC et GCC restent pris en charge.

### 1.2 Hors périmètre (v1)

- Exécution de code arbitraire à distance, chargement dynamique de code envoyé
  par le réseau.
- Répartition automatique de charge sur plusieurs hôtes (prévue plus tard, §16).
- Plugins chargés dynamiquement (`.dll` / `.so` / `.dylib`) : tout est lié
  statiquement en v1.
- Composants d'interface : chaque application dessine son propre état de
  connexion.

---

## 2. Vocabulaire

| Terme | Définition |
|---|---|
| **Capacité** | Contrat nommé et versionné (`llm.chat` v1) : types d'entrée, de sortie, forme d'échange (§4). |
| **Fournisseur** (*provider*) | Implémentation d'une ou plusieurs capacités : `local`, `peer`, `service`. |
| **Runtime** | Objet central côté application : registre, configuration, routage, jobs, threads. |
| **Job** | Une exécution d'une capacité. Possède un état, des événements, une annulation. |
| **Hôte** (*host*) | Instance d'une app qui expose ses capacités locales au réseau (mode serveur). |
| **Pair** (*peer*) | Fournisseur qui envoie les jobs à un hôte distant. |
| **Pont** (*relay*) | Service qui relie un client et un hôte qui ne peuvent pas se joindre directement (Colab, NAT). |
| **Ressource** | Fichier ou bloc binaire passé en entrée ou produit en sortie d'un job (§8). |

---

## 3. Vue d'ensemble

```
┌──────────────────────── Application (CLI ou CyUI) ─────────────────────────┐
│                                                                             │
│   UI / CLI ──► cyeip::Runtime ──► Routeur ──┬──► Fournisseur local          │
│        ▲          │  poll()                 │     (moteur de l'app)         │
│        └──────────┘  événements             ├──► Fournisseur peer ──┐       │
│                                             └──► Fournisseur service│       │
└─────────────────────────────────────────────────────────┬───────────┼───────┘
                                                          │ HTTPS     │ WebSocket
                                                          ▼           │ (direct ou via pont)
                                              API externe (OpenAI,    │
                                              Ollama, vLLM…)          ▼
                                                     ┌──── Même app en mode --serve ────┐
                                                     │ cyeip::Host ──► Runtime ──► local │
                                                     └───────────────────────────────────┘
```

Un hôte n'est pas un programme à part : c'est **l'application elle-même**, lancée
avec `--serve` sous Windows, Linux ou macOS, qui expose les capacités de son
fournisseur local.

---

## 4. Capacités

### 4.1 Déclaration

Une capacité est un type de traits. Les types de données sont des `struct`
agrégées : la sérialisation est obtenue par réflexion à la compilation (§15), sans
macro.

```cpp
namespace llm {

struct Message    { std::string role, content; };
struct ChatParams { std::string model; float temperature = 0.7f; int maxTokens = 0; };
struct ChatRequest{ std::vector<Message> messages; ChatParams params; };
struct ChatChunk  { std::string text; };
struct Usage      { int promptTokens = 0, completionTokens = 0; };
struct ChatResult { std::string finishReason; Usage usage; };

struct Chat {
    static constexpr std::string_view name    = "llm.chat";
    static constexpr cyeip::Version   version = {1, 0};
    static constexpr cyeip::Shape     shape   = cyeip::Shape::serverStream;
    static constexpr cyeip::Placement placement = cyeip::Placement::any;
    using Request = ChatRequest;
    using Chunk   = ChatChunk;   // éléments émis pendant le job
    using Result  = ChatResult;  // valeur finale
};

} // namespace llm
```

Le concept `cyeip::CapabilityTraits` vérifie ces membres à la compilation.

### 4.2 Formes d'échange (`Shape`)

| Forme | Client → fournisseur | Fournisseur → client | Exemple |
|---|---|---|---|
| `unary` | 1 requête | 1 résultat | redimensionner une image |
| `serverStream` | 1 requête | N `Chunk` + 1 résultat | LLM, génération progressive |
| `clientStream` | requête + N `Input` | 1 résultat | envoi d'un enregistrement |
| `bidiStream` | requête + N `Input` | N `Chunk` + 1 résultat | STT temps réel, chat vocal |

Les formes `clientStream` et `bidiStream` ajoutent un type `Input` aux traits.
Toutes les formes peuvent émettre des **événements de progression** (§7.3).

### 4.3 Placement

La capacité déclare **où elle a le droit** de s'exécuter ; la configuration
choisit ensuite parmi les fournisseurs autorisés.

| `Placement` | Sens |
|---|---|
| `localOnly` | Jamais exposée par un hôte ni envoyée à distance (accès aux fichiers locaux, réglages, dialogues, prévisualisations). |
| `any` | Locale, pair ou service, selon la configuration. Défaut. |
| `remoteOnly` | Exige un fournisseur pair ou service : le moteur local ne l'implémente pas (modèle trop lourd). |

### 4.4 Versionnement et compatibilité

- `version = {majeure, mineure}`. Deux versions de même majeure sont
  compatibles ; un changement de majeure est une nouvelle capacité pour le
  routage.
- **Règle d'évolution des types** : on peut ajouter des champs avec une valeur
  par défaut (mineure). Retirer ou changer le sens d'un champ impose une majeure.
- Sur le réseau, les champs sont encodés **par nom** : un champ inconnu est
  ignoré, un champ absent prend sa valeur par défaut.

### 4.5 Capacités propres à l'app (cas principal)

Le cas normal est qu'une app déclare **ses propres capacités**, avec ses propres
noms, types et formes d'échange. Le cœur les traite exactement comme n'importe
quelle autre : routage, réseau, ressources, jobs.

```cpp
namespace monapp {
struct SeparateRequest { cyeip::Resource audio; int stems = 4; std::string preset; };
struct SeparateResult  { std::vector<cyeip::Resource> stems; };

struct Separate {
    static constexpr std::string_view name    = "monapp.separate";
    static constexpr cyeip::Version   version = {1, 0};
    static constexpr cyeip::Shape     shape   = cyeip::Shape::unary;
    static constexpr cyeip::Placement placement = cyeip::Placement::any;
    using Request = SeparateRequest;
    using Result  = SeparateResult;
};
}
```

Ce que l'app contrôle entièrement :

- **le contrat** : noms, champs, forme d'échange, placement, version ;
- **la logique** : le code exécuté par le fournisseur local est celui de l'app,
  et c'est aussi lui qui tourne sur l'hôte distant (même app) ;
- **les fournisseurs** : une app peut écrire son propre fournisseur ou son propre
  adaptateur de service (une API maison, un service que CyEIP ne connaît pas) en
  implémentant l'interface `Provider` (§5.1), et l'enregistrer sous un nom de son
  choix (`service:monapi`) ;
- **le routage** : la configuration est propre à chaque app.

Convention de nommage : `<app>.<action>` pour les capacités d'une app
(`monapp.separate`). Le préfixe `cyeip.` est réservé à la bibliothèque.

### 4.6 Capacités standard (module optionnel)

Pour les besoins courants, CyEIP propose **en option** un module `CyEIP::Std`
avec des capacités communes. Leur seul intérêt est de pouvoir réutiliser les
adaptateurs de services fournis (OpenAI, Ollama…) sans les réécrire. Une app
n'est jamais obligée de les utiliser : si le contrat standard ne lui convient
pas, elle déclare sa propre capacité (`monapp.chat` avec ses champs) et écrit ou
adapte son fournisseur.

| Capacité | Forme | Notes |
|---|---|---|
| `llm.chat` | `serverStream` | Messages, paramètres, tokens en flux. Couverte par l'adaptateur OpenAI. |
| `llm.embed` | `unary` | Vecteurs d'embedding. |
| `stt.transcribe` | `bidiStream` | Morceaux audio PCM → transcriptions partielles et finales. |
| `tts.speak` | `serverStream` | Texte → morceaux audio. |
| `image.generate` | `serverStream` | Prompt → progression + image (ressource). |

Chaque requête standard comporte un champ `extra` (objet libre) transmis tel
quel au fournisseur, pour passer des options propres à un modèle ou à une app
sans changer le contrat.

---

## 5. Fournisseurs

### 5.1 Interface

Chaque fournisseur implémente une interface commune et non typée. Le Runtime
fait la traduction typée ↔ non typée.

```cpp
class Provider {
public:
    virtual ~Provider() = default;
    virtual std::string_view kind() const = 0;              // "local", "peer", "service"
    virtual ProviderStatus status() const = 0;              // disponible, connexion, erreur, latence
    virtual Support supports(const CapabilityId&) const = 0; // oui / non / version incompatible
    virtual void start(JobContext&) = 0;                    // non bloquant
};
```

### 5.2 Fournisseur local

L'application enregistre une fonction par capacité. Le code moteur reste
**synchrone et simple** : il s'exécute sur un thread de travail de CyEIP, jamais
sur le thread de l'interface.

```cpp
cyeip::Runtime rt{config};

rt.provide<llm::Chat>([&engine](const llm::ChatRequest& req, cyeip::Emitter<llm::Chat>& out)
        -> cyeip::Result<llm::ChatResult> {
    auto usage = engine.generate(req, [&](std::string_view token) {
        out.chunk({std::string(token)});
        return !out.cancelled();          // le moteur s'arrête proprement si annulé
    });
    return llm::ChatResult{"stop", usage};
});
```

Options d'enregistrement :

- `concurrency` : nombre de jobs simultanés pour cette capacité (`1` pour un
  moteur GPU non réentrant). Les jobs en trop attendent dans une file.
- `executor` : pool de threads dédié (par exemple un thread GPU unique).

### 5.3 Fournisseur pair (`peer`)

Il envoie le job à un hôte CyEIP (§10), directement, par un tunnel, en connexion inversée ou via le pont (§11).
À la connexion, la poignée de main récupère la liste des capacités de l'hôte
et leurs versions : une capacité absente ou incompatible est signalée
`Support::no`, et le routeur passe au fournisseur suivant.

### 5.4 Fournisseurs service (adaptateurs)

Un adaptateur traduit une capacité standard vers une API externe et normalise
la réponse (mêmes `Chunk`, même modèle d'erreurs). Premier adaptateur :
**OpenAI-compatible** (`/v1/chat/completions` en SSE), qui couvre aussi Ollama,
LM Studio, vLLM et `llama.cpp server`.

Un adaptateur déclare précisément ce qu'il supporte (paramètres ignorés,
ressources acceptées). Les clés d'API ne sont **jamais** dans le fichier de
configuration : elles sont lues depuis une variable d'environnement ou fournies
par l'application (§9).

---

## 6. Runtime et routage

### 6.1 Résolution

Pour chaque appel, le routeur :

1. lit l'entrée de configuration de la capacité (fournisseur + chaîne de repli) ;
2. écarte les fournisseurs interdits par le `Placement` ;
3. prend le premier fournisseur `disponible` qui `supporte` la capacité ;
4. à défaut, le job échoue avec `Error::unavailable` et la liste des raisons.

### 6.2 Règles de repli

- Le repli n'a lieu **qu'avant le premier événement livré** : hôte injoignable,
  capacité absente, hôte saturé, authentification refusée.
- Après le premier `Chunk`, une coupure produit une erreur `connectionLost`.
  L'application décide de relancer ; une capacité peut se déclarer
  `idempotent` pour autoriser une relance automatique.
- Changer de fournisseur dans la configuration à chaud n'affecte que les
  nouveaux jobs.

### 6.3 Affinité et état

Vu du client, les capacités sont **sans état** : un modèle est désigné par son
nom dans la requête et le fournisseur le charge à la demande puis le garde en
mémoire. Quand plusieurs capacités partagent un état (charger un modèle, puis
inférer), la configuration les regroupe dans un **groupe** qui est toujours
résolu vers le même fournisseur :

```json
"groups": { "llm": ["llm.load", "llm.chat", "llm.embed"] }
```

---

## 7. Jobs et modèle de threads

### 7.1 Threads

| Thread | Rôle |
|---|---|
| Thread de l'application (UI ou CLI) | Démarre les jobs, appelle `rt.poll()`, lit les états. |
| Thread réseau (`io_context` Asio) | Connexions, encodage, transferts. Ne touche jamais l'application. |
| Pool de travail | Exécute les fonctions du fournisseur local. |

Règle : **aucun callback de l'application n'est appelé depuis le thread réseau
ou le pool**. Les événements sont mis en file et livrés là où l'application le
décide.

### 7.2 Livraison des événements

Deux modes, au choix de l'application :

- **`rt.poll()`** — vide la file et exécute les callbacks sur le thread appelant.
  Adapté à ImGui/CyUI (un appel par frame) et aux boucles CLI.
- **Dispatcher** — l'application fournit une fonction `post(std::function<void()>)`
  pour les toolkits à boucle d'événements.

En plus des callbacks, chaque job expose un **état consultable** (thread-safe),
qui correspond au style « mode immédiat » : l'interface lit l'état à chaque frame
sans gérer d'événements.

### 7.3 API d'un job

```cpp
cyeip::Job<llm::Chat> job = rt.start<llm::Chat>(request);

job.onChunk([&](const llm::ChatChunk& c) { reply.content += c.text; });
job.onProgress([&](const cyeip::Progress& p) { /* fraction, étape, message */ });
job.onDone([&](const cyeip::Result<llm::ChatResult>& r) { /* succès ou erreur */ });

job.state();      // pending, preparing, running, completed, failed, cancelled
job.running();    // raccourci : pending, preparing ou running
job.progress();   // dernière progression connue
job.provider();   // qui l'exécute : "local", "peer:colab-1", "service:openai"
job.cancel();     // asynchrone, idempotent
// formes clientStream / bidiStream :
job.send(input);  job.closeInput();
```

Un `Job` est une poignée légère (comptage de références). Le détruire ne
l'annule pas, sauf avec l'option `cancelOnDrop`.

### 7.4 Intégration CyUI (exemple, hors bibliothèque)

CyUI suit déjà la même règle : l'hôte possède les moteurs et l'interface ne
bloque jamais. L'intégration tient en quelques lignes dans l'app :

```cpp
// une fois par frame, avant de dessiner
rt.poll();

// chat : le transcript lit les messages de l'app, que les callbacks remplissent
cyui::transcript("chat", transcriptState, messages);
if (cyui::messageComposer("composer", composer).submitted) {
    messages.push_back({nextId++, "user", composer.text});
    auto& reply = messages.emplace_back(cyui::TranscriptMessage{nextId++, "assistant", ""});
    currentJob = rt.start<llm::Chat>(makeRequest(messages));
    currentJob.onChunk([&, id = reply.id](auto& c) { find(id).content += c.text; });
}

// barre d'état : fournisseur, latence, progression
if (cyui::beginStatusBar("status")) {
    auto s = rt.status("llm.chat");
    ImGui::TextUnformatted(s.label.c_str());            // "Colab · T4 · 42 ms"
    if (currentJob.running()) cyui::progressBar(currentJob.progress().fraction);
    cyui::endStatusBar();
}
```

`cyui::notify()` acceptant un contexte depuis n'importe quel thread, les erreurs
de connexion peuvent aussi être signalées par un toast.

---

## 8. Ressources (fichiers et blocs binaires)

### 8.1 Type

`cyeip::Resource` représente un fichier ou un bloc binaire, quel que soit
l'endroit où il se trouve :

```cpp
auto img = cyeip::Resource::fromFile("C:/photos/in.png");          // chemin local
auto pcm = cyeip::Resource::fromBytes(buffer, "audio/pcm;rate=16000");
img.localPath();   // disponible côté fournisseur, toujours
img.digest();      // empreinte de contenu, calculée à la demande
```

Un champ `Resource` peut figurer dans n'importe quelle requête ou résultat.

### 8.2 Comportement par fournisseur

- **Local** : aucune copie. Le chemin ou la mémoire est passé tel quel.
- **Pair** :
  1. le client calcule l'empreinte (SHA-256 en v1, champ `alg` pour évoluer) ;
  2. il envoie `BLOB_HAVE` : l'hôte répond avec les empreintes qu'il possède
     déjà ;
  3. les blocs manquants sont transférés par morceaux (`BLOB_PUT`), avec
     progression ;
  4. l'hôte matérialise chaque ressource dans **son cache**, sous un nom dérivé
     de l'empreinte (jamais le chemin du client) ;
  5. les ressources produites par le job reviennent par `BLOB_GET` et sont
     écrites à l'emplacement que l'application a choisi (ou gardées en mémoire).
- **Service** : l'adaptateur encode selon l'API cible (base64, multipart) ;
  une ressource non acceptée produit `invalidArgument`.

### 8.3 Cache de l'hôte

- Durée de vie : la session par défaut, avec une durée maximale (TTL) et une
  taille maximale configurables. Rien n'est conservé durablement sans demande
  explicite.
- `rt.purgeRemote()` vide immédiatement le cache de la session sur l'hôte.
- Les sorties du job sont écrites par le fournisseur via
  `out.createResource(mime)`, qui donne un chemin temporaire dans le cache.

---

## 9. Configuration

Format JSON, chargé depuis un fichier ou construit par code. L'application
décide où il est stocké et peut le modifier depuis son interface.

```json
{
  "cyeip": 1,
  "peers": {
    "atelier":  { "url": "wss://192.168.1.20:7777", "token": "env:CYEIP_ATELIER_TOKEN",
                  "fingerprint": "sha256:9F:2C:…" },
    "colab-1":  { "relay": "wss://pont.exemple.com", "room": "env:CYEIP_ROOM",
                  "token": "env:CYEIP_COLAB_TOKEN" }
  },
  "services": {
    "openai": { "adapter": "openai", "baseUrl": "https://api.openai.com/v1",
                "apiKey": "env:OPENAI_API_KEY" },
    "ollama": { "adapter": "openai", "baseUrl": "http://localhost:11434/v1" }
  },
  "capabilities": {
    "stt.transcribe": { "provider": "local" },
    "llm.chat":       { "provider": "peer:colab-1", "fallback": ["service:ollama", "local"] },
    "image.generate": { "provider": "peer:atelier", "fallback": ["service:openai"] }
  },
  "groups": { "llm": ["llm.load", "llm.chat"] },
  "default": { "provider": "local" }
}
```

- Les valeurs `env:NOM` sont lues dans l'environnement. L'application peut aussi
  fournir un résolveur de secrets (trousseau du système, par exemple).
- Sans fichier, la configuration implicite est `default.provider = local`.

### 9.1 Convention CLI

Le module `CyEIP::Cli` (`cyeip::cli::parse`) donne la même syntaxe à toutes les
apps ; les arguments qu'il ne reconnaît pas restent à l'application.

| Option | Rôle |
|---|---|
| `--serve` | Lance l'app en hôte, sans interface, jusqu'à Ctrl+C. |
| `--listen <adresse:port>` / `--no-listen` | Écoute directe (défaut `127.0.0.1:7777`). |
| `--connect-to <url>` | Hôte : connexion inversée vers un client lancé avec `--wait-host`. |
| `--relay <url>` (+ `--room`, `--relay-key`) | Hôte : s'enregistrer sur un pont. Client : joindre une salle. |
| `--remote <url>` | Client : hôte direct ou adresse publique d'un tunnel. |
| `--wait-host <adresse:port>` | Client : attendre que l'hôte se connecte (connexion inversée). |
| `--token <valeur>` | Jeton d'accès (sinon `CYEIP_TOKEN`, sinon généré et affiché par l'hôte). |
| `--fingerprint <sha256>` / `--ca-file <pem>` | Épingler un certificat auto-signé / autorités supplémentaires. |
| `--no-tls`, `--insecure`, `--tls-cert`, `--tls-key`, `--cert-dir` | TLS de l'hôte. |
| `--expose <a,b>` / `--machine <clé=valeur>` | Capacités exposées / infos machine montrées aux clients. |
| `--cyeip-config <fichier>` / `--verbose` | Configuration JSON / tous les événements de connexion. |

---

## 10. Protocole réseau CyEIP v1

### 10.1 Transport

- **WebSocket**, messages **binaires** uniquement, sur TCP avec `TCP_NODELAY`.
- `wss://` (TLS) obligatoire hors `127.0.0.1` ; `ws://` accepté en boucle locale.
- Une seule connexion persistante par couple client/hôte. Les jobs sont
  **multiplexés** sur cette connexion.
- Pas de compression par défaut (les petits messages y perdent) ; les gros
  blocs peuvent être compressés au niveau du morceau (`zstd`, en option).

### 10.2 Trame

Chaque message WebSocket binaire est **une trame** :

```
 0        1        2        4                    12                16
 ┌────────┬────────┬────────┬────────────────────┬─────────────────┬──────────────┬───────────────┐
 │ type   │ flags  │ réservé│ id du job (u64 BE) │ taille méta     │ métadonnées  │ charge utile  │
 │ (u8)   │ (u8)   │ (u16)  │ 0 = la connexion   │ (u32 BE)        │ msgpack      │ brute         │
 └────────┴────────┴────────┴────────────────────┴─────────────────┴──────────────┴───────────────┘
```

- L'**en-tête fixe** de 16 octets se lit sans décodeur : le routage d'une trame
  (type, job) ne dépend jamais du contenu.
- Les **métadonnées** sont une structure propre à chaque type de message, encodée
  en msgpack par nom de champ (champs inconnus ignorés, champs absents à leur
  valeur par défaut).
- La **charge utile** transporte les données de l'application telles quelles :
  la requête, un `Chunk`, un `Input` ou le résultat (encodés en msgpack par le
  codec de la capacité), ou un morceau brut de ressource.
- `id` est attribué par le client ; `flags` est réservé (bit 0 : compression,
  non utilisé en v1). Taille maximale d'une trame : 16 MiB par défaut, annoncée
  dans `WELCOME`.

### 10.3 Messages

| Code | Nom | Sens | Métadonnées / charge utile |
|---|---|---|---|
| 1 | `HELLO` | C → H | versions du protocole, `appId`, version de l'app, jeton, fonctionnalités |
| 2 | `WELCOME` | H → C | version retenue, capacités exposées (nom, version, forme), machine (OS, architecture, cœurs, mémoire, infos fournies par l'app), limites |
| 3 | `REJECT` | H → C | code d'erreur, raison ; puis fermeture |
| 10 | `CALL` | C → H | capacité, version, empreintes des ressources ; charge utile : requête |
| 11 | `INPUT` | C → H | charge utile : un `Input` (formes `clientStream`, `bidiStream`) |
| 12 | `INPUT_END` | C → H | fin des entrées |
| 13 | `CANCEL` | C → H | — |
| 20 | `ACCEPTED` | H → C | position dans la file |
| 21 | `CHUNK` | H → C | charge utile : un `Chunk` |
| 22 | `PROGRESS` | H → C | fraction, étape, message |
| 23 | `RESULT` | H → C | ressources produites ; charge utile : résultat |
| 24 | `ERROR` | H → C | code, message |
| 30 | `BLOB_HAVE` | C → H | empreintes à vérifier |
| 31 | `BLOB_HAVE_REPLY` | H → C | empreintes déjà présentes dans le cache |
| 32 | `BLOB_PUT` | C → H | empreinte, position, taille totale ; charge utile : morceau |
| 33 | `BLOB_STORED` | H → C | empreinte reçue et vérifiée (ou erreur) |
| 34 | `BLOB_GET` | C → H | empreinte d'une ressource produite |
| 35 | `BLOB_DATA` | H → C | empreinte, position, taille totale ; charge utile : morceau |
| 40 | `PING` / 41 `PONG` | ↔ | horodatage : mesure de latence et maintien de la connexion |
| 42 | `ACK` | ↔ | nombre de trames rejouables reçues (reprise, §10.6) |
| 50 | `BYE` | ↔ | raison ; fermeture propre |
| 60-66 | `RELAY_*` | ↔ pont | appairage par le pont (§11.3) |
| 70 / 71 | `SECURE_INIT` / `SECURE_ACCEPT` | ↔ | chiffrement de bout en bout à travers le pont (§11.3) |

### 10.4 Poignée de main

```
Client                                   Hôte
  │ ── HELLO {proto:[1], app:"cy.monapp", appVersion:"2.3.0",
  │           token:"…", features:["blobs","resume"]} ─────────────►│
  │                                                                   │ vérifie jeton, appId,
  │ ◄──── WELCOME {proto:1, capabilities:[{name:"llm.chat",          │ versions
  │                v:[1,2], shape:"serverStream"}, …],
  │                machine:{gpu:"T4", vramMB:15360}, limits:{…}} ────│
```

- Un hôte sert **une seule app** : un `appId` différent du sien produit
  `REJECT {code: permissionDenied}`.
- L'hôte n'annonce **que** les capacités qu'il expose (`--expose`), jamais les
  `localOnly`.

### 10.5 Cycle de vie d'un job

```
           CALL                 ACCEPTED              CHUNK / PROGRESS
 pending ───────► preparing ──────────────► running ◄──────────────┐
             (BLOB_HAVE/PUT)                   │  └─────────────────┘
                                               ├── RESULT ──► completed
                                               ├── ERROR  ──► failed
                     CANCEL (tout état) ──────►└──────────────► cancelled
```

`cancelled` est confirmé par l'hôte (`ERROR {code: cancelled}`) une fois le
fournisseur local arrêté.

### 10.6 Latence, priorités et contrôle de flux

- **Priorités d'envoi** sur la connexion : contrôle (`PING`, `CANCEL`, `ERROR`,
  `REJECT`) > messages de job (`CALL`, `CHUNK`, `INPUT`, `PROGRESS`, `RESULT`)
  > morceaux de ressources. Les morceaux font au plus 256 KiB, pour qu'un
  transfert d'image ne retarde jamais un token de plus de quelques millisecondes.
- **Contrôle de flux des ressources** : l'émetteur ne lit et n'envoie le morceau
  suivant qu'une fois le précédent écrit sur la connexion. La file d'envoi ne
  contient donc jamais plus d'un morceau par transfert, et la contre-pression de
  TCP suffit.
- **Reprise après une coupure** : `WELCOME` donne au client un identifiant de
  session, une clé de reprise et un délai de grâce (60 s par défaut). Chaque côté
  numérote les trames de job qu'il envoie (`CALL`, `INPUT`, `CANCEL`,
  `BLOB_HAVE` d'un côté ; `ACCEPTED`, `CHUNK`, `PROGRESS`, `RESULT`, `ERROR`,
  `BLOB_STORED`, `BLOB_HAVE_REPLY` de l'autre) et les garde jusqu'à leur
  accusé de réception (`ACK`, toutes les secondes ou toutes les 32 trames).
  Après une coupure, l'hôte garde la session et ses jobs continuent ; le client
  se reconnecte (directement, par le tunnel ou par le pont) avec
  `HELLO.resume = {session, clé, reçues}`. L'hôte répond `WELCOME {resumed}`
  avec son propre compteur, puis chacun rejoue ce que l'autre n'a pas reçu, dans
  l'ordre. Les transferts de ressources interrompus repartent du début. Si
  l'hôte n'a plus la session (redémarré, délai dépassé), les jobs échouent avec
  `connectionLost`. Le tampon de rejeu est limité à 64 MiB par session.

### 10.7 Erreurs

Codes normalisés, communs aux trois types de fournisseurs :

`unavailable`, `notFound` (capacité), `versionMismatch`, `unauthenticated`,
`permissionDenied`, `invalidArgument`, `resourceExhausted` (file pleine, taille,
quota), `timeout`, `cancelled`, `connectionLost`, `providerError` (erreur du
moteur ou du service, message d'origine conservé), `internal`.

---

## 11. Joindre un hôte distant

L'hôte (`--serve`) tourne sous **Windows, Linux et macOS**. Colab n'est qu'un cas
particulier : une machine Linux qui n'accepte aucune connexion entrante. CyEIP
propose quatre façons de relier l'app locale à un hôte ; dans tous les cas,
l'app appelle la même fonction de connexion et reçoit les mêmes états (§13.1).

| Mode | L'app locale | L'hôte | Quand l'utiliser |
|---|---|---|---|
| **Direct** | se connecte à `wss://hôte:port` | écoute (`--listen`) | réseau local, VPS, port ouvert |
| **Tunnel** | se connecte à l'adresse publique du tunnel | écoute en local, un tunnel l'expose | Colab sans serveur à soi (Cloudflare Tunnel) |
| **Inversé** | écoute (`"listen"` dans la config) | se connecte à l'app (`--connect-to`) | l'app locale est joignable, l'hôte non |
| **Pont** | se connecte au pont | se connecte au pont | ni l'un ni l'autre n'est joignable, un pont tourne sur un VPS |

Le sens de la connexion TCP ne change pas les rôles : l'app locale reste le
client CyEIP (elle envoie `HELLO`) et l'hôte reste l'hôte (il vérifie le jeton).

### 11.1 Tunnel (Colab sans serveur)

```bash
# dans Colab
!./monapp --serve --listen 127.0.0.1:7777 --token $TOKEN &
!cloudflared tunnel --url http://127.0.0.1:7777      # affiche https://xxxx.trycloudflare.com
```

L'app locale se connecte à `wss://xxxx.trycloudflare.com` avec le même jeton.
Le TLS est assuré par le tunnel ; l'hôte écoute en clair sur la boucle locale
uniquement (CyEIP refuse d'écouter en clair sur une autre adresse sans
`--insecure`).

### 11.2 Connexion inversée

```json
"peers": { "colab-1": { "listen": "0.0.0.0:7777", "token": "env:CYEIP_TOKEN" } }
```

```bash
!./monapp --serve --connect-to wss://mon-pc.exemple.com:7777 --token $TOKEN
```

L'app locale attend l'hôte ; l'hôte s'y connecte et se reconnecte tout seul en
cas de coupure (nouvel essai au plus toutes les 5 s, pour rester sous les 10 s
qu'un job attend une connexion en cours). L'app locale présente un certificat
(auto-signé par défaut) dont l'hôte peut épingler l'empreinte (`--fingerprint`) ;
il est rangé dans le dossier de certificats de l'utilisateur
(`defaultCertificateDirectory`, puis `peer-<nom>`), donc son empreinte ne change
pas d'un lancement à l'autre. Un job démarré avant l'arrivée de l'hôte l'attend.

### 11.3 Pont (relay)

Le pont est l'exécutable `cyeip-relay`, sans dépendance au moteur, qui tourne
sur une machine accessible publiquement. L'hôte et l'app locale s'y connectent
**en sortie**, puis le pont relaie les trames sans les décoder.

```
 App locale ──wss (sortant)──► Pont ◄──wss (sortant)── App --serve (Colab)
```

Appairage :

1. L'hôte ouvre une **connexion de contrôle** : `RELAY_HOST {room, key}`. `room`
   est un identifiant aléatoire (au moins 128 bits) ; `key` est la clé d'accès du
   pont, si le pont en exige une (`--key`). Le pont répond `RELAY_READY`.
2. Le client se connecte : `RELAY_JOIN {room}`.
3. Le pont prévient l'hôte sur la connexion de contrôle :
   `RELAY_INCOMING {session}`.
4. L'hôte ouvre une **connexion de données** : `RELAY_ACCEPT {room, session, key}`.
5. Le pont relie les deux connexions (`RELAY_PAIRED`) et relaie ensuite les
   messages binaires dans les deux sens, sans les lire. Un hôte peut ainsi servir
   plusieurs clients.

L'authentification CyEIP (`HELLO.token`) reste vérifiée **par l'hôte**, de bout
en bout : le pont ne connaît pas le jeton. La salle et les clés ne passent
jamais dans l'URL, seulement dans le premier message, après le TLS.

Déploiement : un petit VPS suffit (le pont ne fait que transférer). Limites
configurables : nombre de salles, de sessions par salle, taille des trames,
délai d'appairage.

**Chiffrement de bout en bout** (activé par défaut via un pont) : dès
l'appairage, le client envoie `SECURE_INIT {clé publique X25519, nonce}` et
l'hôte répond `SECURE_ACCEPT {clé publique, nonce, confirmation}`. Les clés
viennent de HKDF-SHA256 avec le secret X25519 et un sel dérivé du jeton
d'accès ; la confirmation (HMAC de la transcription) prouve au client que l'hôte
connaît le jeton, et l'hôte le vérifie en ouvrant le premier message. Chaque
message est ensuite scellé en AES-256-GCM (compteur de 64 bits en nonce, fenêtre
anti-rejeu de 4096). Le pont, qui ne connaît pas le jeton, ne voit que des
données chiffrées et ne peut pas s'interposer ; l'échange éphémère protège le
trafic enregistré même si le jeton fuit plus tard.

## 12. Sécurité

Un hôte exécute des calculs pour des clients distants : c'est une surface
d'attaque, et les règles suivantes ne sont pas optionnelles.

1. **Authentification** : jeton aléatoire d'au moins 128 bits, généré au premier
   `--serve` et affiché une fois. Comparaison en temps constant. Sans jeton
   valide, la connexion est fermée après `REJECT`.
2. **Chiffrement** : TLS obligatoire hors boucle locale. Pour un hôte sur le
   réseau local sans certificat public, certificat auto-signé et **épinglage de
   l'empreinte** côté client (`fingerprint` dans la configuration, première
   connexion confirmée par l'utilisateur, comme SSH).
3. **Liste blanche** : seules les capacités déclarées et exposées sont
   appelables. Aucun mécanisme d'exécution de code, aucun `eval`, aucune
   désérialisation polymorphe.
4. **Ressources** : stockées sous leur empreinte dans le cache de l'hôte ; aucun
   chemin fourni par le client n'est utilisé côté hôte. Tailles maximales par
   ressource et par session.
5. **Limites** : jobs simultanés par client, taille de file, taille des
   requêtes, durée maximale d'un job, débit.
6. **Validation** : avant tout décodage, la structure msgpack est vérifiée
   (chaque longueur annoncée doit tenir dans les octets reçus, profondeur 32,
   4 millions d'éléments au plus), puis la requête est décodée vers ses types ;
   un échec produit `invalidArgument`. Sans cette vérification, une trame de
   60 octets pouvait faire allouer des dizaines de Go à msgpack-c. Les décodeurs
   sont testés par fuzzing (`fuzz/`, libFuzzer) et par des tests de robustesse
   déterministes lancés à chaque vérification.
7. **Journalisation** : connexions, refus et jobs, via un callback de log fourni
   par l'application, sans écrire de jeton ni de contenu utilisateur.

---

## 13. Mode hôte dans l'application

```cpp
int main(int argc, char** argv) {
    auto opts = cyeip::cli::parse(argc, argv);     // optionnel
    cyeip::Runtime rt{opts.config};
    registerCapabilities(rt, engine);              // mêmes rt.provide<…>() que l'app normale

    if (opts.serve) {
        cyeip::Host host{rt, opts.host};           // écoute directe et/ou pont
        return host.run();                         // bloquant, sans interface
    }
    return runApp(rt);                             // CLI ou interface CyUI
}
```

### 13.1 API de connexion et retours

Le module `CyEIP::Peer` donne à l'app un contrôle explicite des connexions :

```cpp
cyeip::peer::PeerOptions options;
options.url   = "wss://xxxx.trycloudflare.com";        // ou relay + room, ou listen
options.token = "…";
cyeip::peer::Peer& colab = cyeip::peer::addPeer(rt, "colab-1", options);

colab.connect();                                       // asynchrone, reconnexion automatique
colab.disconnect();
cyeip::ConnectionStatus s = colab.status();            // lecture thread-safe, à chaque frame
rt.onConnection([](const cyeip::ConnectionEvent& e) {  // livré par rt.poll()
    std::puts(cyeip::describe(e).c_str());
});
```

États d'une connexion :

| État | Sens |
|---|---|
| `disconnected` | aucune connexion demandée |
| `connecting` | résolution, TCP, TLS, appairage par le pont |
| `authenticating` | `HELLO` envoyé, en attente de `WELCOME` |
| `connected` | prêt ; `remote` décrit l'hôte (app, version, OS, machine, capacités) et `latencyMs` est mis à jour par les `PING` |
| `reconnecting` | coupure ; nouvel essai après un délai croissant |
| `failed` | abandon sans nouvel essai : jeton refusé, version incompatible, app différente, empreinte de certificat différente |

Chaque erreur porte un `ErrorCode` stable et un message clair en anglais
(« host rejected the access token », « certificate fingerprint mismatch:
expected …, got … »). L'app peut traduire à partir du code.

Pour la ligne de commande, `cyeip::cli` analyse les options communes (§9.1) et
`cyeip::cli::Reporter` affiche les événements de connexion et de jobs sur la
sortie d'erreur :

```
[cyeip] colab-1: connecting to wss://xxxx.trycloudflare.com
[cyeip] colab-1: connected to monapp 1.2.0 on linux-x64 (2 cores, 12976 MB, gpu: Tesla T4), 48 ms
[cyeip] host: listening on 127.0.0.1:7777 (no TLS, loopback only), token required
```

### Recette Google Colab

```bash
!apt-get install -y cmake ninja-build clang
!git clone https://github.com/<moi>/MonApp
!cd MonApp && cmake --preset linux-clang && cmake --build --preset linux-clang-release
!./MonApp/build/linux-clang/Release/monapp --serve --relay wss://pont.exemple.com --room $ROOM --token $TOKEN
```

Le binaire peut aussi être compilé à l'avance et téléversé. Les modèles sont
téléchargés une fois dans l'espace de Colab (ou montés depuis Google Drive).

---

## 14. Organisation du dépôt et CMake

```
CyEIP/
├─ include/cyeip/        en-têtes publics
├─ src/
│  ├─ core/              capacités, registre, routeur, jobs, file d'événements, config, erreurs
│  ├─ codec/             sérialisation msgpack (réflexion des struct)
│  ├─ net/               trames, protocole, connexion, transferts de ressources
│  ├─ host/              cyeip::Host (exposition des capacités)
│  ├─ peer/              fournisseur peer (client)
│  ├─ std/               capacités standard (llm, stt, tts, image)
│  └─ adapters/openai/   adaptateur HTTP + SSE
├─ relay/                exécutable cyeip-relay
├─ tools/                cyeip-cli : test d'un hôte, appels manuels, mesures de latence
├─ examples/             mini-app CLI : écho, chat local / pair / service
├─ tests/                unitaires, protocole, fuzzing du décodeur, isolation des modules
└─ docs/
```

### 14.1 Cibles

Même convention que CyUI (`CyUI::Core`, options `CYUI_BUILD_*`) :

| Cible | Contenu | Dépend de |
|---|---|---|
| `CyEIP::Core` | Runtime, capacités, routage, jobs, ressources, fournisseur local, configuration | reflect-cpp (msgpack, JSON) |
| `CyEIP::Std` | Capacités standard (`llm.chat`) | Core |
| `CyEIP::Net` | Trames, transport WebSocket, TLS, client et serveur du pont | Core, Boost.Beast, OpenSSL |
| `CyEIP::Peer` | Fournisseur pair (client) | Net |
| `CyEIP::Host` | Mode hôte | Net |
| `CyEIP::OpenAI` | Adaptateur service compatible OpenAI | Std, Net |
| `CyEIP::Cli` | Options communes, rapports de connexion, boucle de l'hôte | Peer, Host |
| `CyEIP::CyEIP` | Cible de compatibilité regroupant les modules activés | — |
| `cyeip-relay` | Exécutable du pont | Net |

Options : `CYEIP_MODULES` (`All` par défaut, ou une liste parmi `Core;Std;Net;Peer;Host;OpenAI;Cli`,
les dépendances étant ajoutées automatiquement), `CYEIP_BUILD_RELAY`,
`CYEIP_BUILD_TESTS`, `CYEIP_BUILD_EXAMPLES`, `CYEIP_WARNINGS_AS_ERRORS`,
`CYEIP_INSTALL`. Avec `CYEIP_MODULES=Core`, seule `CyEIP::Core` est compilée et
l'app n'a aucune dépendance réseau.

Intégration : `add_subdirectory`, `FetchContent` ou `find_package(CyEIP)` après
installation ; port vcpkg plus tard.

### 14.2 Compilation et vérification (sans CI distante)

Le dépôt **ne contient aucun workflow GitHub Actions** (ni autre CI hébergée) :
toute la vérification se fait en local, par des scripts.

- C++20, `CMakePresets.json` pour Windows (clang-cl et MSVC), Linux (clang et
  gcc) et macOS (Apple Clang).
- Dépendances via manifeste `vcpkg.json` (mode optionnel : `FetchContent` en
  repli), introduit en M2 avec les premières dépendances réseau : M0 et M1 n'ont
  aucune dépendance externe.
- Presets : `windows-clang`, `windows-msvc`, `linux-clang`, `linux-gcc`,
  `linux-asan`, `macos-clang` (générateur Ninja Multi-Config), avec les presets
  de build et de test `<preset>-debug` et `<preset>-release`.
- Scripts de vérification locaux, identiques sur les trois OS :
  `tools/check.ps1` (Windows) et `tools/check.sh` (Linux, macOS). Ils
  configurent, compilent et lancent `ctest` pour un preset donné, puis la
  matrice d'isolation des modules (chaque cible compilée seule, comme dans CyUI),
  et enfin un projet consommateur (`tests/package`) compilé contre le paquet
  installé avec `find_package(CyEIP)`.
- Linux se vérifie depuis Windows avec WSL ou une machine virtuelle ; macOS
  demande une machine Mac. Une session Colab peut servir de machine Linux de
  test pour l'hôte.
- Toutes les cibles qui incluent Boost reçoivent les mêmes définitions
  (`CYEIP_BOOST_DEFINITIONS`) : des définitions Asio/Beast différentes d'une
  unité de compilation à l'autre changent la disposition des types et font
  planter le programme sous Linux (violation de l'ODR).
- AddressSanitizer / UndefinedBehaviorSanitizer via un preset `linux-asan`,
  ThreadSanitizer via `linux-tsan` (`-O1 -gline-tables-only` en Debug, pour tenir
  dans 4 Go de mémoire), et
  fuzzing du décodeur via une cible dédiée, lancés à la main. Les fuites connues
  des bibliothèques tierces sont listées dans `tools/lsan.supp`.
- `IoThread::stop()` détruit les handlers encore en attente, et une connexion
  dont la lecture est abandonnée lâche ses handlers : un handler qui capture son
  propriétaire ne peut donc pas former un cycle qui survivrait à l'arrêt. Le
  thread réseau partage le contexte : relâcher le dernier `IoThread` depuis un de
  ses handlers est sûr, le contexte est détruit après la fin de `run()`.
- Interface publique : pas de `std::format`, `std::jthread` ni autre fonction
  mal prise en charge par Apple Clang ; pas d'exceptions pour les erreurs
  attendues (`cyeip::Result<T>`).

---

## 15. Dépendances et licences

| Dépendance | Usage | Licence |
|---|---|---|
| Boost.Asio + Boost.Beast | réseau, WebSocket, HTTP | BSL-1.0 |
| OpenSSL 3 | TLS, SHA-256 | Apache-2.0 |
| msgpack-cxx | encodage des trames | BSL-1.0 |
| reflect-cpp | réflexion des `struct` (msgpack, JSON) | MIT |
| nlohmann/json *(ou reflect-cpp seul)* | configuration (JSON uniquement) | MIT |
| *(tests)* | harnais interne minimal (`tests/Check.h`), sans dépendance | — |

Toutes sont compatibles avec une distribution MIT. `CyEIP::Core` doit rester
utilisable avec la seule dépendance JSON.

Sérialisation : **reflect-cpp** (C++20). Glaze est écarté, car il exige C++23
depuis sa version 3.0. Le backend msgpack de reflect-cpp s'appuie sur msgpack-c
6.0 ou plus récent.

---

## 16. Feuille de route

| Jalon | Contenu | État |
|---|---|---|
| **M0** | Squelette CMake, presets, scripts `tools/check` | terminé |
| **M1** | Core : capacités, runtime, fournisseur local, jobs, `poll()`, config | terminé |
| **M2** | Net + Host + Peer : poignée de main, jobs, annulation, TLS et épinglage, jetons, reconnexion | terminé |
| **M3** | Module optionnel `CyEIP::Std` (`llm.chat`) + adaptateur OpenAI-compatible | terminé |
| **M4** | Ressources : `BLOB_*`, cache de l'hôte, fichiers produits rapatriés | terminé |
| **M5** | Pont, connexion inversée, `CyEIP::Cli`, exemple `cyeip-demo` | terminé |
| **M6** | Durcissement : validation msgpack, fuzzing, reprise des jobs après une coupure, chiffrement de bout en bout via le pont, ressources dans les `Chunk` | terminé |

Vérifié sous Windows x64 (clang-cl et MSVC) par `tools/check.ps1`, et sous
Linux x64 (Ubuntu 24.04 : `tools/check.sh` complet avec Clang 18 et GCC 13, tests
sous ASan, LSan, UBSan et TSan, fuzzing). macOS : à vérifier avec `tools/check.sh`.

Limites connues de la v0.1 :

- la reprise n'est possible que si l'hôte est resté en marche pendant la
  coupure (la session vit en mémoire) ;
- la connexion directe et le tunnel ne sont pas chiffrés de bout en bout par
  CyEIP : ils reposent sur TLS (épinglé ou vérifié), le tunnel déchiffrant chez
  son opérateur.

Après la v1 : découverte des hôtes du réseau local (mDNS), plusieurs hôtes pour
une même capacité (répartition), plugins dynamiques, liaisons pour d'autres
langages.

---

## 17. Décisions

| Sujet | Décision |
|---|---|
| Capacités | Le cœur ne connaît aucune capacité : chaque app définit les siennes et sa propre logique. M1 se valide avec des capacités définies par l'exemple. Les capacités standard (`llm.chat` d'abord) sont un module optionnel, arrivé en M3 avec l'adaptateur OpenAI. |
| Format de configuration | JSON uniquement. |
| Empreinte des ressources | SHA-256 (OpenSSL), avec un champ `alg` dans le protocole pour évoluer. |
| Hôte multi-apps | Non : un hôte sert une seule app (`appId`). |
| Découverte réseau local (mDNS) | Après la v1. |
| Langue de la documentation publique | Bilingue comme CyUI : anglais par défaut, version `.fr.md`. Ce document de conception reste en français tant qu'il est un brouillon interne. |
| Bibliothèque de réflexion | reflect-cpp (C++20) ; Glaze exige C++23. |
| Intégration continue | Aucune CI hébergée : vérification locale par `tools/check.ps1` et `tools/check.sh`. |
| Tests | Harnais interne minimal, sans dépendance, enregistré dans `ctest`. |
