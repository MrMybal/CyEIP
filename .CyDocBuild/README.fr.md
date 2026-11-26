# Générer la documentation de CyEIP

[English](README.md) · [Français](README.fr.md)

Ce répertoire contient les sources maintenues et les outils de génération. Le lecteur généré est `../Documentation/Documentation.html`. Distribuez le dossier `Documentation/` complet ; CMake l'installe avec la documentation de la bibliothèque.

Utilisez Node.js 22 ou ultérieur :

```sh
cd .CyDocBuild
npm ci --ignore-scripts --no-audit --no-fund
npm run build
npm run check
npm run preview:readme
```

`build` et `check` régénèrent tous deux le lecteur. `preview:readme` crée des aperçus locaux ignorés dans `internal/readme/` ; il ne publie rien. Les dépendances npm servent à la génération et ne sont nécessaires ni à la lecture du manuel ni à la compilation C++.

L'archive officielle CyDoc 0.1.0 de `vendor/` a été produite depuis le checkout CyDoc déjà compilé, sans lancer ses scripts de compilation. Le lockfile fixe les outils installés. Ne la remplacez pas par un paquet homonyme du registre sans vérifier sa provenance. Conservez sa licence MIT et ses notices incluses.

Modifiez d'abord `manual/en/*.md`, puis la traduction complète `manual/fr/*.fr.md`. Gardez identifiants de pages, parents et ancres explicites identiques. Incrémentez ensemble `revision` et le `sourceRevision` traduit lorsque le sens change. Conservez les notices dans `assets/notices/`. Ne modifiez pas à la main les sorties de `../Documentation/`.

Le fichier `docs/DESIGN.md` reste la référence de conception historique en français. Le manuel décrit l'utilisation actuelle sans importer toute cette conception ni les sources d'implémentation. Les aperçus privés et notes de travail vont dans `internal/`, ignoré et situé hors des racines de contenu du manuel.
