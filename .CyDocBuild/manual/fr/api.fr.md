---
id: api
title: Référence de l'API publique
description: Retrouver les points d'entrée du runtime, des jobs, des ressources, des pairs et de l'hôte.
section: Référence
order: 11
sourceRevision: 2
kind: api
previous: cli
next: troubleshooting
---

## Runtime et contrats {#runtime}

Incluez `<cyeip/Runtime.h>` ; liez `CyEIP::Core`. Les signatures omettent les espaces de noms lorsque le contexte suffit. Les en-têtes restent la référence pour les surcharges et valeurs par défaut.

| Point d'entrée | Entrées et résultat |
| --- | --- |
| `Runtime(RuntimeOptions options = {})` | Possède registre, workers locaux, fournisseurs et événements |
| `declare<C>()` | Enregistrer un contrat de capacité |
| `provide<C>(handler, ProvideOptions = {})` | Enregistrer un gestionnaire retournant `C::Result` ou `Result<C::Result>` |
| `start<C>(C::Request, StartOptions = {})` | Retourner un `Job<C>` typé |
| `setRoute(const std::string&, RouteConfig)` | Définir la route d'une capacité ou d'un groupe |
| `setDefaultRoute(RouteConfig)` | Définir le fournisseur et les replis par défaut |
| `resolve(std::string_view) const` | Retourner un fournisseur choisi ou une chaîne vide |
| `configure(const Config&)` / `configureFromFile(const std::filesystem::path&)` | Retourner `Result<void>` |
| `poll()` / `pollFor(std::chrono::milliseconds)` | Livrer les événements et retourner leur nombre |
| `setDispatcher(std::function<void(std::function<void()>)>)` | Transmettre les closures à votre boucle |
| `onConnection(std::function<void(const ConnectionEvent&)>)` | Ajouter un écouteur de connexion |

`RuntimeOptions` fournit identité et version applicatives, nombre de workers, répertoire de travail, journalisation et résolution des secrets. `ProvideOptions` règle concurrence et exposition. `StartOptions` impose un fournisseur ou active l'annulation à la destruction du handle.

## Interface du job et du gestionnaire {#job}

Incluez `<cyeip/Job.h>`. N'utilisez un job construit par défaut qu'après avoir vérifié `valid()`.

| Interface | Résultat ou effet |
| --- | --- |
| `Job<C>::wait(milliseconds = milliseconds::max())` | `Result<C::Result>` ; dépile les événements sur ce thread |
| `result() const` | `std::optional<Result<C::Result>>` |
| `state()`, `finished()`, `progress()`, `provider()`, `error()` | Observer l'état livré du job |
| `onChunk(fn)`, `onProgress(fn)`, `onDone(fn)` | Enregistrer les callbacks applicatifs |
| `cancel()` | Demander l'annulation |
| `send(Input)` / `closeInput()` | Ajouter une entrée / terminer les entrées |
| `takeChunks()` | Récupérer les fragments livrés sans callback |
| `Emitter<C>::chunk(Chunk)` / `progress(float, stage, message)` | Émettre un fragment / une progression |
| `cancelled() const` / `nextInput()` | Observer l'annulation / attendre une entrée |
| `outputPath(const std::string&)` | Retourner un chemin de sortie propre au job |

Les méthodes d'entrée et de fragments sont contraintes par la forme de la capacité. Les [jobs](doc:jobs) détaillent les threads et les délais.

## Fichiers et erreurs {#resources}

Incluez `<cyeip/Resource.h>` et `<cyeip/Error.h>`. `Resource::fromFile(path, mime)` retourne `Result<Resource>` ; `fromBytes(vector<char>, mime, name)` retourne `Resource`. `readAll()`, `read()` borné et `saveTo()` signalent les erreurs par des `Result`. `digest()` retourne l'identifiant SHA-256 mis en cache et `ref()` les métadonnées sérialisables.

`Result<T>` fournit `ok()`, conversion booléenne, `value()`, déréférencement/flèche et `error()`. Vérifiez la réussite avant d'accéder à la valeur et l'échec avant d'accéder à l'erreur. `Error` contient `code`, `message`, `provider` et `describe()`.

## Interfaces de déploiement {#deployment}

| En-tête / cible | Points d'entrée |
| --- | --- |
| `<cyeip/Peer.h>` / `CyEIP::Peer` | `peer::addPeer(Runtime&, const std::string&, PeerOptions)` retourne `Peer&` ; `install(Runtime&)` active le JSON ; `Peer::connect()`, `disconnect()`, `connection()` |
| `<cyeip/Host.h>` / `CyEIP::Host` | `host::Host(Runtime&, HostOptions)` ; `start()` retourne `Result<void>` ; `run(const std::atomic<bool>* = nullptr)` bloque ; `stop()`, `token()`, `room()`, `fingerprint()`, `describe()` |
| `<cyeip/adapters/OpenAI.h>` / `CyEIP::OpenAI` | `adapters::openai::addService(Runtime&, const std::string&, Options)` retourne `Service&` ; `install(Runtime&)` active le JSON |
| `<cyeip/Cli.h>` / `CyEIP::Cli` | `cli::parse(argc, argv)` retourne `Result<Options>` ; `apply(Runtime&, const Options&)` retourne `Result<void>` ; `serve()` exécute la boucle hôte ; `Reporter` affiche les événements |

## Fournisseurs personnalisés {#providers}

Incluez `<cyeip/Provider.h>`. Un `Provider` personnalisé implémente `label()`, `status()`, `supports(const CapabilityBinding&)`, `start(std::shared_ptr<detail::JobCore>)` et `shutdown()`. Enregistrez-le avec `Runtime::addProvider()`. Cette interface avancée utilise la passerelle du cœur de job ; gardez les callbacks applicatifs dans la file d'événements et libérez les travaux asynchrones à l'arrêt. Un fournisseur personnalisé ne demande pas d'ajouter des capacités applicatives à Core.
