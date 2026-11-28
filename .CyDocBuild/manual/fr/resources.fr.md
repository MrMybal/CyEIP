---
id: resources
title: Transférer des fichiers et des données
description: Utiliser Resource pour les envois, les entrées en cache et les sorties téléchargées.
section: Développement
order: 5
sourceRevision: 2
parent: capabilities
kind: guide
previous: jobs
next: routing
---

## Placer des ressources dans les données typées {#inputs}

`Resource` représente un fichier existant, des octets en mémoire ou une référence de contenu. Incluez-la directement dans les agrégats de requête, de fragment ou de résultat pour que le fournisseur choisi gère le transfert. Localement, les ressources fichier conservent leur chemin et celles en mémoire partagent leurs données. Avec un pair, elles circulent par empreinte SHA-256 et métadonnées, et non par un chemin de destination contrôlé par l'appelant.

```cpp
auto input = cyeip::Resource::fromFile("input.txt", "text/plain");
if (!input) { /* signaler input.error() */ }
else {
    auto job = runtime.start<MyFileCapability>({*input});
    // Garder le fichier accessible jusqu'à sa consommation par le job.
}
```

`fromFile()` peut échouer. `fromBytes(bytes, mime, name)` construit une ressource mémoire. `fromRef()` ne télécharge pas le contenu à lui seul ; `available()` indique si les données sont lisibles ici. `localPath()` est vide pour une ressource mémoire.

## Produire une sortie {#outputs}

Dans un gestionnaire, créez un fichier sous `out.outputPath("report.txt")`, fermez ou videz le flux d'écriture, puis appelez `Resource::fromFile()` et retournez cette ressource dans votre résultat. Utilisez un nom contrôlé par l'application plutôt qu'un chemin non fiable fourni dans une requête. La couche pair télécharge les ressources produites avant de livrer le résultat ou fragment qui les contient.

```cpp
auto path = out.outputPath("report.txt");
{ std::ofstream stream(path); stream << "Completed\n"; }
auto report = cyeip::Resource::fromFile(path, "text/plain");
if (!report) return report.error();
return MyFileResult{*report};
```

Ce fragment suppose `<fstream>` et un gestionnaire retournant `cyeip::Result<MyFileResult>`. `MyFileResult` doit contenir un champ `Resource`. `examples/demo/main.cpp` fournit l'implémentation complète de `wordcount`.

## Lire ou conserver les données {#retention}

`readAll()` charge toute la ressource ; vérifiez son résultat et évitez-le pour des fichiers trop volumineux en mémoire. `read(offset, span)` réalise des lectures bornées. `saveTo(path)` crée les répertoires parents et copie le contenu vers une destination choisie par l'application. Utilisez-le pour conserver des sorties au-delà des répertoires temporaires et de la durée de vie du cache.

`RuntimeOptions::workDirectory` choisit la racine de travail ; son défaut se trouve dans la zone temporaire du système. Définissez la conservation et le nettoyage dans l'application au lieu d'utiliser un cache temporaire comme stockage durable.

## Limites de l'hôte {#limits}

La limite par défaut d'une ressource envoyée est de 4 Gio ; celle du cache est de 16 Gio, avec éviction des fichiers les plus anciens. `HostOptions::limits` limite aussi les clients, les jobs et les trames. Ces plafonds configurables ne garantissent pas que la machine dispose de la mémoire ou du disque nécessaires à toute charge admise.
