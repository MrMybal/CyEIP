# Build the CyEIP documentation

[English](README.md) · [Français](README.fr.md)

This directory contains the maintained documentation sources and generation toolchain. The generated reader is `../Documentation/Documentation.html`. Distribute the complete `Documentation/` directory; CMake installs it with the library's documentation.

Use Node.js 22 or later:

```sh
cd .CyDocBuild
npm ci --ignore-scripts --no-audit --no-fund
npm run build
npm run check
npm run preview:readme
```

`build` and `check` both regenerate the reader. `preview:readme` writes ignored local previews under `internal/readme/`; it does not publish anything. npm dependencies are generation tools and are not needed to read the manual or build the C++ library.

The official CyDoc 0.1.0 archive in `vendor/` was packed from the existing built CyDoc checkout, without running its build scripts. The lockfile fixes the installed toolchain. Do not replace it with an unrelated registry package of the same name. Preserve its MIT license and bundled notices.

Edit `manual/en/*.md` first and the complete `manual/fr/*.fr.md` translation afterwards. Keep page IDs, parent IDs and explicit anchors identical. Increment `revision` and the translated `sourceRevision` together when updating meaning. Keep all notices under `assets/notices/`. Do not hand-edit generated files under `../Documentation/`.

The existing `docs/DESIGN.md` remains the historical French design reference. The authored manual documents current usage without importing that entire design or the implementation sources. Private previews and working records belong in ignored `internal/`, outside the manual's content roots.
