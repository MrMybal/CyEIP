---
id: quickstart
title: Compiler et essayer CyEIP
description: Compiler la bibliothèque et essayer les flux et les transferts de fichiers.
section: Démarrer
order: 1
sourceRevision: 2
parent: overview
kind: guide
previous: overview
next: integration
---

## Prérequis {#requirements}

**Objectif :** compiler CyEIP, lancer un premier job local en flux et obtenir un résultat fichier. Exécutez les commandes depuis la racine du dépôt. Choisissez la section Windows ou Unix, puis passez à **Lancer la démonstration**.

Utilisez CMake 3.25 ou ultérieur pour les presets fournis, Ninja, un compilateur C++20 et vcpkg. Clang est le compilateur de référence ; le projet prend aussi en charge MSVC 2022 et GCC 12+. Sous Windows, installez les outils C++ de Visual Studio. Le script Windows trouve automatiquement le vcpkg livré avec Visual Studio. Sur les autres systèmes, définissez `VCPKG_ROOT` vers votre installation de vcpkg.

Le manifeste fixe sa référence de dépendances et demande reflect-cpp avec MessagePack, Boost.Asio, Boost.Beast et OpenSSL. La compilation des dépendances peut être beaucoup plus longue que celle de CyEIP.

## Compiler sous Windows {#windows}

Depuis la racine du dépôt, dans PowerShell :

```powershell
.\tools\check.ps1
# Pour utiliser MSVC au lieu de clang-cl :
.\tools\check.ps1 -Preset windows-msvc -Config Release
```

Le script charge l'environnement Visual Studio, configure, compile, lance les tests, vérifie les modules isolés et installe un paquet consommé par `find_package`.

## Compiler sous Linux ou macOS {#unix}

Avec le compilateur, CMake, Ninja et vcpkg disponibles dans votre shell :

```sh
tools/check.sh
# Réduire la mémoire nécessaire sur une petite machine :
tools/check.sh -j 1
```

Le script choisit le preset Clang de la plateforme. macOS demande encore une validation sur la cible. Pour utiliser directement un preset, entrez d'abord dans l'environnement du compilateur et définissez `VCPKG_ROOT` :

```sh
cmake --preset linux-clang
cmake --build --preset linux-clang-release
```

## Lancer la démonstration {#demo}

```steps
{"items":[{"title":"Lancer un job local en flux","body":"Exécutez la commande `generate` ci-dessous avec 12 mots.","result":"Les mots arrivent progressivement. Le résumé final indique le fournisseur `local`.","troubleshooting":"Si l'exécutable manque, terminez la compilation de la configuration choisie. Consultez les [solutions de compilation](doc:troubleshooting#build)."},{"title":"Envoyer un fichier et lire son rapport","body":"Créez l'entrée de trois mots, puis lancez `wordcount` comme indiqué ci-dessous.","result":"La sortie annonce trois mots et affiche la ressource de rapport produite.","troubleshooting":"Le fichier d'entrée doit exister relativement au répertoire courant du terminal."},{"title":"Déplacer le même job sur un hôte","body":"Suivez le [tutoriel de boucle locale à deux terminaux](doc:network#loopback).","result":"La même génération indique le fournisseur `peer:remote`.","troubleshooting":"Un job réussi peut avoir utilisé le repli local. Vérifiez le fournisseur réel et le [tableau de diagnostic](doc:troubleshooting#diagnosis)."}]}
```

Les exécutables Windows Debug se trouvent dans `build/windows-clang/examples/Debug/` ; ceux de Linux Release dans `build/linux-clang/examples/Release/`. Le pont se trouve dans le dossier `Debug/` ou `Release/` à la racine du répertoire de compilation correspondant.

```powershell
.\build\windows-clang\examples\Debug\cyeip-demo.exe generate "bonjour" 12
.\build\windows-clang\examples\Debug\cyeip-demo.exe status
'un deux trois' | Set-Content .\build\sample.txt
.\build\windows-clang\examples\Debug\cyeip-demo.exe wordcount .\build\sample.txt
```

```sh
./build/linux-clang/examples/Release/cyeip-demo generate "bonjour" 12
printf 'un deux trois\n' > build/sample.txt
./build/linux-clang/examples/Release/cyeip-demo wordcount build/sample.txt
```

`generate` est une démonstration déterministe, pas un modèle de langage installé. Elle émet des mots et indique le fournisseur choisi. `wordcount` reçoit un fichier et produit une ressource contenant un rapport. `where` reste volontairement local. `status` affiche la sélection des fournisseurs. Pour un véritable service de discussion, consultez les [services](doc:services).

## Continuer {#next}

Essayez [un hôte sur la boucle locale](doc:network#loopback), puis [intégrez CyEIP](doc:integration). Dans les commandes du manuel, `cyeip-demo` désigne l'exécutable compilé ci-dessus, disponible dans votre PATH ou invoqué avec son chemin complet.
