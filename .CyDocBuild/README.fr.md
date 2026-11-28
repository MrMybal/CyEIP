# Générer la documentation de CyEIP

[English](README.md) · [Français](README.fr.md)

Ce répertoire contient les sources maintenues et les outils de génération. Le lecteur généré est `../Documentation/Documentation.html`. Distribuez le dossier `Documentation/` complet ; CMake l'installe avec la documentation de la bibliothèque.

Utilisez Node.js 22 ou ultérieur :

```sh
cd .CyDocBuild
npm ci --ignore-scripts --no-audit --no-fund
npm run verify
npm run preview:readme
```

`build` et `check` régénèrent tous deux le lecteur. `verify` lance `check`, puis valide les pages bilingues, le parcours, les liens et l'export local en scripts classiques sans ouvrir de navigateur. `preview:readme` crée des aperçus locaux ignorés dans `internal/readme/` ; il ne publie rien. Les dépendances npm servent à la génération et ne sont nécessaires ni à la lecture du manuel ni à la compilation C++.

L'archive CyDoc 0.2.0 de `vendor/` est construite depuis le dépôt officiel au commit `9837f815cdaa67e3206f68e15d04f4700f040dbf`. Les sources de cette version ont été compilées localement, puis empaquetées ; le lockfile fixe l'intégrité de l'archive. Ne la remplacez pas par un paquet homonyme du registre. Conservez sa licence MIT et ses notices incluses.

Modifiez d'abord `manual/en/*.md`, puis la traduction complète `manual/fr/*.fr.md`. Gardez identifiants de pages, parents et ancres explicites identiques. Incrémentez ensemble `revision` et le `sourceRevision` traduit lorsque le sens change. Conservez les notices dans `assets/notices/`. Ne modifiez pas à la main les sorties de `../Documentation/`.

Le fichier `docs/DESIGN.md` reste la référence de conception historique en français. Le manuel décrit l'utilisation actuelle sans importer toute cette conception ni les sources d'implémentation. Les aperçus privés et notes de travail vont dans `internal/`, ignoré et situé hors des racines de contenu du manuel.


Les champs `parent` organisent l'arbre ; `previous` et `next` définissent indépendamment le parcours. Le seul lecteur optionnel est `graph`, pour la carte des modules. Les schémas statiques de flux et de séquence ne demandent aucun module supplémentaire. Le `DocAI.md` généré reste hors navigation et recherche humaines. Ouvrez directement le HTML exporté avec une URL de fichier ; aucun serveur n'est nécessaire.
