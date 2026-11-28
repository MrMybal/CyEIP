---
id: integration
title: Intégrer la bibliothèque C++
description: Lier les modules choisis et créer une application locale ou distante complète.
section: Développement
order: 2
sourceRevision: 3
kind: guide
previous: quickstart
next: capabilities
---

## Ajouter les sources {#cmake}

Pour un moteur de modèles ou de calcul existant, suivez le [guide d'implémentation des moteurs](doc:engine-integration) : durée de vie des modèles, ordonnancement GPU, callbacks d'interface et application de référence exécutable.

Placez CyEIP dans `external/CyEIP`. Le projet parent fournit la chaîne de dépendances ; l'ajout du sous-répertoire n'initialise pas vcpkg pour le parent.

```cmake
cmake_minimum_required(VERSION 3.25)
project(MyApp LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CYEIP_MODULES "Core;Cli" CACHE STRING "" FORCE)
add_subdirectory(external/CyEIP)
add_executable(myapp main.cpp)
target_link_libraries(myapp PRIVATE CyEIP::CyEIP)
```

`Cli` entraîne `Peer`, `Host`, `Net` et `Core`. Pour une application exclusivement locale, choisissez `Core` et liez `CyEIP::Core`. Ajoutez `OpenAI` seulement si vous utilisez l'adaptateur de discussion. reflect-cpp fait partie de l'interface publique des types ; les cibles CMake liées transmettent ses en-têtes aux consommateurs. Aucun type Boost ou OpenSSL n'apparaît dans les en-têtes publics de CyEIP.

## Une application complète {#example}

Enregistrez ce code dans `main.cpp` pour le projet CMake ci-dessus. Le même binaire effectue une addition locale, devient un hôte ou sélectionne un pair avec les options CLI communes.

```cpp
#include <cyeip/CyEIP.h>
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

int main(int argc, char** argv) {
    auto options = cyeip::cli::parse(argc, argv);
    if (!options) {
        std::fprintf(stderr, "%s\n", options.error().describe().c_str());
        return 2;
    }
    if (options->help) {
        std::fputs(cyeip::cli::usage().c_str(), stdout);
        return 0;
    }
    cyeip::Runtime runtime({.appId = "example.myapp", .appVersion = "1.0.0"});
    runtime.provide<Add>([](const AddRequest& request, cyeip::Emitter<Add>&) {
        return AddResult{request.left + request.right};
    });
    cyeip::cli::Reporter reporter(runtime, stderr, options->verbose);
    auto applied = cyeip::cli::apply(runtime, *options);
    if (!applied) {
        std::fprintf(stderr, "%s\n", applied.error().describe().c_str());
        return 2;
    }
    if (options->serve)
        return cyeip::cli::serve(runtime, *options);
    auto job = runtime.start<Add>({20, 22});
    auto result = job.wait();
    if (!result) {
        std::fprintf(stderr, "%s\n", result.error().describe().c_str());
        return 1;
    }
    std::printf("%d via %s\n", result->sum, job.provider().c_str());
    return 0;
}
```

Gardez le runtime en vie pendant l'utilisation de ses jobs, fournisseurs et hôte. Gardez un `Reporter` en vie tant que son écouteur enregistré peut être appelé. Les gestionnaires locaux s'exécutent sur des workers ; les callbacks applicatifs en attente s'exécutent lorsque vous [dépilez les événements ou attendez](doc:jobs#events).

## Utiliser un paquet installé {#package}

Après compilation et installation de CyEIP, faites pointer `CMAKE_PREFIX_PATH` vers le préfixe d'installation et conservez votre chaîne de dépendances :

```cmake
find_package(CyEIP CONFIG REQUIRED)
target_link_libraries(myapp PRIVATE CyEIP::CyEIP)
```

`CyEIP::Cli` lie transitivement ses dépendances. La cible globale `CyEIP::CyEIP` définit aussi les macros `CYEIP_HAS_<MODULE>` utilisées par `<cyeip/CyEIP.h>` et `installAll()`. Si vous liez seulement des cibles individuelles, incluez leurs en-têtes spécifiques et installez explicitement les fabriques de fournisseurs nécessaires.
