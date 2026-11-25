# CyEIP — Cy External Interface Protocol

<sub>[English](README.md) · [Français](README.fr.md)</sub>

> **EN DÉVELOPPEMENT · 0.1.0** — les jalons M0 à M6 sont implémentés et testés
> sous Windows et Linux. macOS n'est pas encore vérifié (voir [État](#état)).

CyEIP est une bibliothèque C++20 (MIT) qui permet à une application de choisir
**qui exécute chacune de ses tâches lourdes**, sans changer son code d'appel :

- son propre moteur, dans le processus (**local**, le défaut) ;
- **la même application** lancée sur une autre machine — PC du réseau, VPS,
  Google Colab — via le protocole CyEIP (**pair**) ;
- **un service externe**, par exemple une API compatible OpenAI (**service**).

Le cœur ne connaît aucune capacité : chaque application déclare ses propres
capacités, sa logique et, si besoin, ses propres fournisseurs. CyEIP fournit le
mécanisme : routage avec repli, jobs en flux et annulables, transfert de
fichiers, protocole réseau, TLS, jetons, pont. Il n'a pas d'interface et ne
dépend ni de Dear ImGui ni de CyUI. La conception est dans
[docs/DESIGN.md](docs/DESIGN.md).

## En cinq étapes

L'exemple de code complet est dans le [README anglais](README.md#in-five-steps) :

1. déclarer une capacité avec de simples `struct` (sérialisées par nom de champ) ;
2. enregistrer l'implémentation locale avec `rt.provide<C>(...)` ;
3. la même application devient un hôte avec `--serve` ;
4. l'appeler avec `rt.start<C>(requête)` : en local ou à distance, même code ;
   les fichiers d'entrée partent vers l'hôte et les résultats reviennent ;
5. dans une frame CyUI / ImGui : `rt.poll()`, puis lire `job.state()`,
   `job.progress()`, `job.result()`.

## Joindre un hôte distant

| Mode | Hôte (la machine puissante) | Application (votre PC) |
|---|---|---|
| Direct (réseau local, VPS, port ouvert) | `monapp --serve --listen 0.0.0.0:7777` | `monapp --remote wss://hote:7777 --fingerprint sha256:… --token …` |
| Tunnel (Colab, sans serveur) | `monapp --serve --listen 127.0.0.1:7777 --no-tls` + `cloudflared tunnel --url http://127.0.0.1:7777` | `monapp --remote https://xxxx.trycloudflare.com --token …` |
| Inversé (votre PC est joignable) | `monapp --serve --no-listen --connect-to wss://mon-pc:7777 --fingerprint …` | `monapp --wait-host 0.0.0.0:7777 --token …` |
| Pont (aucun n'est joignable) | `monapp --serve --no-listen --relay wss://pont:8443 --relay-key …` | `monapp --relay wss://pont:8443 --room … --token …` |

L'hôte affiche son jeton, l'empreinte de son certificat et, avec un pont, sa
salle. En mode inversé, c'est l'application qui attend qui affiche l'empreinte à
épingler ; elle ne change pas d'un lancement à l'autre. Le jeton peut aussi venir de la variable d'environnement `CYEIP_TOKEN`.
Pour le mode pont, lancez `cyeip-relay --listen 0.0.0.0:8443 --key …` sur une
petite machine publique.

La recette complète pour Google Colab est dans le
[README anglais](README.md#google-colab).

## Sécurité

- Chaque client doit présenter le **jeton d'accès** de l'hôte, comparé en temps
  constant.
- **TLS** partout sauf en boucle locale. Les certificats auto-signés sont
  épinglés par empreinte, les certificats publics sont vérifiés avec les racines
  du système. Un hôte refuse d'écouter en clair sur une adresse publique sans
  `--insecure`.
- Seules les capacités enregistrées avec `provide` et non `Placement::localOnly`
  sont exposées (`--expose` restreint la liste). Aucun code n'est envoyé ni
  exécuté.
- Via un pont, les sessions sont **chiffrées de bout en bout** (X25519 +
  AES-256-GCM, clés liées au jeton) : le pont ne voit que des données chiffrées
  et ne peut pas s'interposer.
- Le msgpack est validé avant décodage (les longueurs annoncées doivent tenir
  dans le message), puis décodé vers les types déclarés ; une entrée malformée
  est refusée. Les cibles de fuzzing sont dans `fuzz/`. Les fichiers sont rangés
  sur l'hôte par empreinte, jamais à un chemin fourni par le client. Tailles,
  clients et jobs sont limités.
- Une coupure ne fait pas perdre les jobs en cours : l'hôte garde la session
  60 s, le client se reconnecte et chacun rejoue ce que l'autre n'a pas reçu.

## État

| Jalon | Contenu | État |
|---|---|---|
| M0 | CMake, presets, scripts de vérification locaux | terminé |
| M1 | Cœur : capacités, runtime, routage avec repli, jobs, configuration JSON | terminé |
| M2 | Protocole, hôte, pair, TLS et épinglage, jetons, reconnexion | terminé |
| M3 | `llm.chat` optionnel + adaptateur compatible OpenAI (OpenAI, Ollama, vLLM…) | terminé |
| M4 | Ressources : envoi par empreinte, cache de l'hôte, fichiers produits rapatriés | terminé |
| M5 | Pont (`cyeip-relay`), connexion inversée, `cyeip::cli` | terminé |
| M6 | Durcissement : validation msgpack, fuzzing, reprise des jobs après une coupure, chiffrement de bout en bout via le pont, ressources dans les résultats intermédiaires | terminé |

Vérifié :

- Windows x64 avec clang-cl et MSVC (`tools/check.ps1`) ;
- Linux x64, Ubuntu 24.04 : `tools/check.sh` complet avec Clang 18 et GCC 13,
  les tests sous AddressSanitizer, LeakSanitizer et UBSan (`linux-asan`) et sous
  ThreadSanitizer (`linux-tsan`), et les deux fuzzers (`linux-fuzz`, 25 millions d'entrées, aucun plantage).

**Pas encore vérifié : macOS.** Le code et les presets le visent, mais
`tools/check.sh` n'a pas encore été lancé sur un Mac.

## Compilation

Prérequis : CMake 3.25+, Ninja, un compilateur C++20 (Clang en référence, MSVC
2022, GCC 12+) et [vcpkg](https://vcpkg.io) (`VCPKG_ROOT`), qui fournit
reflect-cpp, Boost.Beast et OpenSSL d'après `vcpkg.json`. Sous Windows, le vcpkg
livré avec Visual Studio 2022 est utilisé automatiquement.

```powershell
.\tools\check.ps1                 # Windows : configuration, compilation, tests, isolation des modules, find_package
```

```sh
tools/check.sh                    # Linux, macOS
tools/check.sh -j 1               # une compilation ou édition de liens à la fois (machines à 4 Go de RAM)
tools/check.sh -p linux-asan --skip-isolation --skip-package   # tests sous ASan + UBSan
tools/check.sh -p linux-tsan --skip-isolation --skip-package   # tests sous ThreadSanitizer
```

Le projet n'utilise **aucune CI hébergée** : lancez le script avant chaque commit.

Fuzzing (Clang) : `cmake --preset windows-clang-fuzz` (ou `linux-fuzz`, avec
AddressSanitizer), `cmake --build --preset windows-clang-fuzz-release`, puis
`build/windows-clang-fuzz/fuzz/Release/cyeip-fuzz-frame -max_total_time=300` et
`cyeip-fuzz-codec`.

`examples/demo` est une application complète (`cyeip-demo`) pour essayer chaque mode.

## Licence

[MIT](LICENSE).
