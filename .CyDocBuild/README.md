# Build the CyEIP documentation

[English](README.md) · [Français](README.fr.md)

This directory contains the maintained documentation sources and generation toolchain. The generated reader is `../Documentation/Documentation.html`. Distribute the complete `Documentation/` directory; CMake installs it with the library's documentation.

Use Node.js 22 or later:

```sh
cd .CyDocBuild
npm ci --ignore-scripts --no-audit --no-fund
npm run verify
npm run preview:readme
```

`build` and `check` both regenerate the reader. `verify` runs `check`, then validates the bilingual pages, reading path, links and local classic-script export without opening a browser. `preview:readme` writes ignored local previews under `internal/readme/`; it does not publish anything. npm dependencies are generation tools and are not needed to read the manual or build the C++ library.

The CyDoc 0.2.0 archive in `vendor/` is built from the official repository at commit `9837f815cdaa67e3206f68e15d04f4700f040dbf`. The release sources were compiled locally, then packed; the lockfile pins the archive integrity. Do not replace it with an unrelated registry package of the same name. Preserve its MIT license and bundled notices.

Edit `manual/en/*.md` first and the complete `manual/fr/*.fr.md` translation afterwards. Keep page IDs, parent IDs and explicit anchors identical. Increment `revision` and the translated `sourceRevision` together when updating meaning. Keep all notices under `assets/notices/`. Do not hand-edit generated files under `../Documentation/`.

The existing `docs/DESIGN.md` remains the historical French design reference. The authored manual documents current usage without importing that entire design or the implementation sources. Private previews and working records belong in ignored `internal/`, outside the manual's content roots.


The `parent` fields organize the topic tree; `previous` and `next` define the reading path independently. The only optional reader is `graph`, used for the module dependency map. Static flow and sequence diagrams need no additional module. The generated `DocAI.md` stays outside human navigation and search. Open the exported HTML directly with a file URL; no server is needed.
