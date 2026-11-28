<table width="100%">
  <tr>
    <td width="300" align="left" valign="top">
      <a href="Documentation/Documentation.html#/fr/overview">Manuel</a><br>
      <a href="Documentation/Documentation.html#/fr/quickstart">Démarrage rapide</a><br>
      <a href="Documentation/Documentation.html#/fr/api">API publique</a><br><br>
      <sub>README</sub><br>
      <a href="README.md">English</a> · <a href="README.fr.md">Français</a>
    </td>
    <td width="400" align="center" valign="middle">
      <strong>Cy External Interface Protocol</strong><br>
      <sub>C++20 · Local · Pair · Service</sub>
    </td>
    <td width="300" align="right" valign="top">
      <p><sub>Licence de la bibliothèque</sub><br><a href="LICENSE"><strong>MIT</strong></a></p>
      <p><sub>Version</sub><br><a href="VERSION.fr.md"><strong>0.1.0</strong></a><br><strong>EN DÉVELOPPEMENT</strong></p>
      <p><sub>Windows · Linux<br>Preset macOS ; pas encore vérifié</sub></p>
    </td>
  </tr>
</table>

<h1 align="center">CyEIP</h1>

Une bibliothèque C++20 pour les développeurs souhaitant exécuter une même tâche typée dans un moteur local, dans une autre instance de leur application ou via un service externe, en conservant le même code d'appel.

> **EN DÉVELOPPEMENT · 0.1.0**
>
> Le runtime local, le protocole pair/hôte, le pont et l'adaptateur de discussion optionnel sont implémentés. Les contrats publics évoluent encore. Consultez les [notes de version et limites connues](VERSION.fr.md).

## Ce que fait CyEIP

Votre application déclare ses capacités avec des structures C++ réfléchies et enregistre son moteur avec `provide<C>()`. Les appelants utilisent `start<C>()` et reçoivent un job typé. Les routes choisissent `local`, `peer:<name>` ou `service:<name>`, avec une liste explicite de replis.

L'hôte distant est **la même application** lancée avec `--serve`. Il n'exécute que les capacités enregistrées admissibles. Un service externe utilise un adaptateur ; celui compatible OpenAI réalise le contrat optionnel `llm.chat` de `Std`. Core ne contient aucune capacité propre à une application.

CyEIP n'impose aucune interface graphique. Les gestionnaires locaux s'exécutent sur des workers ; les callbacks applicatifs s'exécutent lorsque l'application dépile ou distribue ses événements.

## Fonctionnalités

- **Contrats typés** : formes unitaires, flux serveur, flux client et bidirectionnels, versions et contraintes de placement.
- **Jobs** : fragments incrémentaux, progression, annulation coopérative et flux d'entrée.
- **Ressources** : fichiers et mémoire, adressage SHA-256, cache de l'hôte et téléchargement des sorties.
- **Déploiement réseau** : connexions directes, tunnels TLS, connexions inversées et pont autonome.
- **Protection du transport** : TLS, épinglage de certificat, jetons d'hôte et chiffrement de bout en bout via le pont.
- **Reconnexion bornée** : reprise de session et rejeu durant le délai de conservation configuré de l'hôte.
- **Services optionnels** : discussion textuelle via une API compatible OpenAI, par exemple un serveur local de modèles configuré séparément.

### Une petite capacité locale

Liez `CyEIP::Core` pour cet exemple complet :

```cpp
#include <cyeip/Runtime.h>
#include <cstdio>

struct AddRequest { int left = 0; int right = 0; };
struct AddResult { int sum = 0; };
struct Add {
    static constexpr std::string_view name = "myapp.add";
    static constexpr cyeip::Version version = {1, 0};
    static constexpr cyeip::Shape shape = cyeip::Shape::unary;
    using Request = AddRequest;
    using Result = AddResult;
};

int main() {
    cyeip::Runtime runtime({.appId = "example.myapp", .appVersion = "1.0.0"});
    runtime.provide<Add>([](const AddRequest& request, cyeip::Emitter<Add>&) {
        return AddResult{request.left + request.right};
    });
    auto result = runtime.start<Add>({20, 22}).wait();
    if (!result) {
        std::fprintf(stderr, "%s\n", result.error().describe().c_str());
        return 1;
    }
    std::printf("%d\n", result->sum);
    return 0;
}
```

Le [guide d'intégration](Documentation/Documentation.html#/fr/integration/example) ajoute une ligne de commande client/hôte complète. Pour une interface, appelez `runtime.poll()` à chaque frame au lieu d'attendre dans celle-ci.

---

## Installation

Compilez depuis ce dépôt source et liez les modules nécessaires à votre application. Prérequis : CMake 3.25+ pour les presets, Ninja, un compilateur C++20 et vcpkg. Clang est la référence ; MSVC 2022 et GCC 12+ sont pris en charge. Windows demande les outils C++ de Visual Studio ; le script trouve son vcpkg intégré. Sous Linux/macOS, définissez `VCPKG_ROOT`.

```powershell
.\tools\check.ps1
.\build\windows-clang\examples\Debug\cyeip-demo.exe generate "bonjour" 12
```

```sh
tools/check.sh
./build/linux-clang/examples/Debug/cyeip-demo generate "bonjour" 12
```

Les scripts configurent, compilent, testent, vérifient les modules isolés et consomment le paquet installé avec `find_package`. Le projet utilise des vérifications locales plutôt qu'une CI hébergée. macOS possède un preset mais reste non vérifié. Le [démarrage rapide](Documentation/Documentation.html#/fr/quickstart) précise chemins et prérequis.

## Sources, compilation et bibliothèques nécessaires

Le [manifeste vcpkg fixé](vcpkg.json) fournit reflect-cpp (MessagePack), Boost.Asio/Beast et OpenSSL. Un projet parent utilisant `add_subdirectory()` fournit sa propre chaîne de dépendances.

```cmake
set(CYEIP_MODULES "Core;Cli" CACHE STRING "" FORCE)
add_subdirectory(external/CyEIP)
add_executable(myapp main.cpp)
target_compile_features(myapp PRIVATE cxx_std_20)
target_link_libraries(myapp PRIVATE CyEIP::CyEIP)
```

| Cible | Rôle | Dépendances CyEIP |
| --- | --- | --- |
| `CyEIP::Core` | Runtime, contrats, routage, jobs, ressources, configuration JSON | Aucune |
| `CyEIP::Std` | Contrat optionnel `llm.chat` | Core |
| `CyEIP::Net` | Protocole, WebSockets, TLS, pont et chiffrement | Core |
| `CyEIP::Peer` | Fournisseur distant pour les appelants | Net |
| `CyEIP::Host` | Exposition des implémentations locales de l'application | Net |
| `CyEIP::OpenAI` | Adaptateur de discussion textuelle compatible OpenAI | Std, Net |
| `CyEIP::Cli` | Options communes, messages de connexion et boucle hôte | Peer, Host |
| `CyEIP::CyEIP` | Tous les modules activés et leurs macros de disponibilité | Modules choisis |

`cyeip-demo` illustre l'exécution locale, par pair et par service. `cyeip-relay` est un pont réseau distinct. Les dépendances de modules s'ajoutent automatiquement. Le paquet installé expose les mêmes cibles de bibliothèque.

<details>
<summary>Autres compilateurs, petites machines et sanitizers</summary>

```powershell
.\tools\check.ps1 -Preset windows-msvc -Config Release
```

```sh
tools/check.sh -j 1
tools/check.sh -p linux-gcc
tools/check.sh -p linux-asan --skip-isolation --skip-package
tools/check.sh -p linux-tsan --skip-isolation --skip-package
```

Les cibles Clang libFuzzer sont disponibles avec `windows-clang-fuzz` et `linux-fuzz`. Ce sont des outils de développement, pas des dépendances d'exécution de l'application.

</details>

## Exécuter un travail sur une autre machine

| Mode | Connexion | Guide |
| --- | --- | --- |
| Direct | Le client rejoint un hôte TLS | [Connexion directe TLS](Documentation/Documentation.html#/fr/network/direct) |
| Tunnel | Un tunnel TLS public rejoint la boucle locale de l'hôte | [Tunnel / notebooks](Documentation/Documentation.html#/fr/network/tunnel) |
| Inversé | L'hôte rejoint un client en attente | [Connexion inversée](Documentation/Documentation.html#/fr/network/reverse) |
| Pont | Les deux rejoignent `cyeip-relay` | [Pont](Documentation/Documentation.html#/fr/network/relay) |

Les clients doivent connaître le jeton de l'hôte. Épinglez les certificats auto-signés du point que vous joignez. L'hôte conserve les sessions déconnectées 60 secondes par défaut ; la reprise est bornée et ne survit pas à son redémarrage. Un repli local peut exécuter le job si le pair est indisponible : vérifiez son fournisseur lors du diagnostic.

---

## Licence

CyEIP est sous **[licence MIT](LICENSE)**. Copyright (c) 2026 Cyberalien. Conservez les notices de copyright et d'autorisation lors de la redistribution du logiciel.

### Bibliothèques tierces

| Bibliothèque · sources | Licence · texte | Utilisation / périmètre |
| --- | --- | --- |
| [reflect-cpp 0.20.0](https://github.com/getml/reflect-cpp) | [MIT](.CyDocBuild/assets/notices/reflect-cpp.txt) | Réflexion publique et sérialisation ; tous les modules |
| [MessagePack C 6.1.0](https://github.com/msgpack/msgpack-c) | [Boost Software License 1.0](.CyDocBuild/assets/notices/msgpack-c.txt) | Backend de sérialisation de reflect-cpp |
| [CTRE 3.10.0](https://github.com/hanickadot/compile-time-regular-expressions) | [Apache 2.0](.CyDocBuild/assets/notices/ctre.txt) | Dépendance de compilation transitive |
| [Boost 1.88.0](https://www.boost.org/) | [Boost Software License 1.0](.CyDocBuild/assets/notices/boost.txt) | Asio, Beast et bibliothèques associées ; modules réseau |
| [OpenSSL 3.5.2](https://www.openssl.org/) | [Apache 2.0 et notices](.CyDocBuild/assets/notices/openssl.txt) | TLS et cryptographie ; modules réseau |
| [CyDoc 0.2.0](https://github.com/MrMybal/CyDoc) | [MIT](.CyDocBuild/assets/notices/cydoc.txt) | Lecteur et génération de documentation |
| [Marked](https://github.com/markedjs/marked), [Prism](https://prismjs.com/), [esbuild](https://github.com/evanw/esbuild) | [MIT](.CyDocBuild/assets/notices/marked.txt), [MIT](.CyDocBuild/assets/notices/prism.txt), [MIT](.CyDocBuild/assets/notices/esbuild.txt) | Compilation, coloration et assemblage de la documentation |

Cet index correspond à la résolution installée du manifeste. Conservez les notices complètes de tous les composants distribués. Les conditions des services, modèles, compilateurs et composants système sont distinctes de la licence MIT de CyEIP.

## Références et liens

Le manuel hors ligne utilise CyDoc 0.2.0. Commencez par la [compilation et les premiers jobs](Documentation/Documentation.html#/fr/quickstart), suivez l'[intégration C++](Documentation/Documentation.html#/fr/integration) ou ouvrez le [diagnostic des connexions](Documentation/Documentation.html#/fr/troubleshooting/diagnosis). Le lecteur propose un arbre de sujets, une recherche, un graphe des modules et un parcours guidé. Copiez tout le dossier `Documentation/` puis ouvrez directement `Documentation.html` ; la lecture ne demande ni Node.js ni serveur.

- [Guide d'implémentation pour les applications IA et de calcul](Documentation/Documentation.html#/fr/engine-integration) · [Référence moteur exécutable](examples/engine-reference/README.fr.md).
- [Manuel français](Documentation/Documentation.html#/fr/overview) · [Manuel anglais](Documentation/Documentation.html#/en/overview) : ouvrez le HTML local avec son dossier `DocData/` complet.
- [Notes de version](VERSION.fr.md) · [Dépannage](Documentation/Documentation.html#/fr/troubleshooting).
- [Document de conception](docs/DESIGN.md) — conception originale en français ; le manuel décrit l'utilisation publique actuelle.
- [Démonstration complète](examples/demo/main.cpp) · [En-têtes publics](include/cyeip).

<details>
<summary><strong>AI Usage</strong></summary>

- [Instructions du projet](AGENTS.md) — règles du dépôt et points d'entrée des vérifications locales.
- [Guide de documentation pour les agents](Documentation/DocAI.md) — structure du lecteur généré et routes des pages.

</details>
