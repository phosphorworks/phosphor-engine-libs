<!-- SPDX-FileCopyrightText: 2026 Phosphor Works Team -->
<!-- SPDX-License-Identifier: LGPL-2.1-or-later -->

<!-- BEGIN shared: tools/sync writes this block from workspace/sync/claude-header.md. Change it there. -->
# phosphor-engine-libs

This file has two parts. The rules that every phosphor-works repository follows come first, from the conventions of
the workspace repository, imported below. The sections after them belong to this repository only: what it is, its
layout, how to build and test it, and its own rules, code, skills and agents, and links to the other repositories.
A section here does not repeat a convention. When a section and the conventions disagree, change one of them so
that they agree.

The Claude Code tooling comes from the plugins that `.claude/settings.json` enables and `workspace/tools/setup`
installs. The `phosphor-works` plugin has the command guard, the shared skills (`phosphor-works:build`, `debug`,
`code-audit`, `record-lesson`, `new-repo`), the shared reviewers, and the lesson index, which adds the lessons that
fit each prompt.

@../workspace/claude/conventions.md
<!-- END shared -->

## Overview

phosphor-engine-libs holds the window-placement libraries. These include the snap engine, the placement-engine
contracts (including tiling and scrolling contracts), and the zone, tiling-algorithm and workspace models. It also
provides placement state, zone overlays and the engine runtime that a host embeds. It builds on phosphor-libs. An app
that places windows pins one commit of it. The libraries were split out of phosphor-libs, with their history, in
November 2026.

## Layout

- Each library is `libs/phosphor-<name>/` with its own `CMakeLists.txt`, `project()`, `include/`, `src/`, `tests/`
  and find_package config, so it also configures alone. The root `CMakeLists.txt` adds them in dependency order (a
  library that `find_package()`s a sibling comes after it).
- `phosphor-placement-ipc` also builds `PhosphorPlacementIpcHost` (`PHOSPHORPLACEMENTIPCHOST_EXPORT`) and
  `PhosphorPlacementIpcBridge` (`PHOSPHORPLACEMENTIPCBRIDGE_EXPORT`). Each is a CMake package of its own, with the
  headers in `<PhosphorPlacementIpc/...>` and the namespace `PhosphorPlacementIpc`.
- Headers are `<PhosphorX/...>`, the target `PhosphorX::PhosphorX`, the export macro `PHOSPHORX_EXPORT` and the
  namespace `PhosphorX`. `phosphor-context-resolver` uses `<PhosphorContext/...>`, the namespace `PhosphorContext` and
  `PHOSPHORCONTEXTRESOLVER_EXPORT`. `phosphor-workspaces` also builds `PhosphorWorkspacesPlasma`
  (`PHOSPHORWORKSPACESPLASMA_EXPORT`, `PhosphorWorkspaces::Plasma`) when PlasmaActivities is found.
- QML module: `org.phosphor.zonerendering`, STATIC for a program that links it and SHARED
  (`PhosphorZoneRenderingQmlShared`) for a program that loads plugins. The engine runtime ships the overlay QML and a
  translation catalog.
- `data/` holds the data the engines load: the snapping layouts (`layouts/`), the Luau tiling algorithms
  (`algorithms/`, with the `.luaurc` that declares the `pluau` global) and the scrolling templates
  (`scrolling-templates/`), with their schemas in `data/schemas/`. The root `CMakeLists.txt` installs them to
  `share/phosphor-works/{layouts,algorithms,scrolling-templates}`, as a subproject too, so the app that adds this
  tree ships them. It names the tree in `PHOSPHOR_ENGINE_LIBS_DATA_DIR` for an app's tests.
- `test_bundled_data` (in the engine runtime's tests) checks each layout and template against its schema and parser,
  and loads each algorithm. The app that pins this tree can check the pinned data again in its own CI. The layout
  contract itself (`ILayoutSource`, `LayoutPreview`, the zone JSON keys) is `phosphor-layout-api` in phosphor-libs.
- The layouts, algorithms and templates are user-facing text: names and descriptions follow the writing rules.
- `tools/phosphor-pack-validate/` is the checker of the shader packs of every family. It lives here because its overlay
  arm needs `phosphor-zone-rendering`. Its sources are the object library `phosphor_pack_validators`, which the
  program and the tests link. Its tests build broken fixture packs on the shared contracts of the pinned
  phosphor-shader-packs commit (`PHOSPHOR_<FAMILY>_PACKS_DIR`). phosphor-shader-packs runs the program over its packs
  in its own CI. It installs as a developer program, and an app that embeds this tree and ships it installs it itself.

## Build and test

```sh
../workspace/tools/run-slot cmake --workflow --preset dev     # configure into build/, build, test
../workspace/tools/run-slot ctest --test-dir build -R <name>  # one test
```

- Run builds and test runs through `../workspace/tools/run-slot` for the slot lock and 15 GB memory cap.
- `cmake --workflow --preset dev` configures into `build/`, builds phosphor-libs and every library here, and runs
  this repository's tests. The other presets are `release`, `relwithdebinfo` and `asan`.
- The suite runs only phosphor-engine-libs' tests (`PHOSPHOR_LIBS_TESTS` is `OFF` when phosphor-libs builds as a
  subproject).
- Follow `phosphor-works:build` for job counts, the warning count and the non-unity gate.
- CI is the shared C++ CI of the workspace repository (`cpp-ci.yml`): the `dev` preset on Arch and on Fedora 44 (older
  Qt), and `nix flake check`. Tests run with `QT_QPA_PLATFORM=offscreen`.

## Rules

### Layering

- These libraries depend on phosphor-libs and Qt only. Nothing here links phosphor-shell-libs or an app, and no
  library names an app's data directories. The app passes in the layout, algorithm and scrolling-template subdirs.
- No tracked file names an app of the suite, in code, tests, CMake, documents or comments. What is specific to one
  app is a parameter or a registration that the app supplies. `tools/check-app-names.py`, which `workspace/tools/sync`
  writes from the workspace repository, fails the `App names` CI job on an app name. The release history of
  `CHANGELOG.md` is the only exception.
- The engine QML firewall fails the configure when a target in `PHOSPHOR_ENGINE_TARGETS` reaches `Qt6::Qml` or
  `Qt6::Quick`. Today only `phosphor-zone-rendering` and `phosphor-engine-runtime` link Qml or Quick.
- The placement module firewall fails the configure when a target in `PHOSPHOR_PLACEMENT_MODULE_TARGETS` reaches a
  target or include directory of the host app. See `.claude/rules/cmake.md` for firewall registration details.

### License

- Everything here is `LGPL-2.1-or-later`, the tests included.

### Placement invariants

- A screen runs one mode at a time (snapping, tiling or scrolling), resolved per (screen, desktop, activity) through
  `phosphor-context-resolver`.
- Float is per mode. `WindowPlacement` (`libs/phosphor-engine/include/PhosphorEngine/WindowPlacement.h`) keeps one
  `EngineSlot` per engine, keyed by `IPlacementEngine::engineId()`, so floating in snap does not float in tiling. A
  verdict from one mode never gates another.
- The free/float geometry is shared across modes in `freeGeometryByScreen`, keyed per screen. It is written only from
  a real free frame and frozen while the window is snapped or tiled. A zone or tile rect never enters it.
- A new engine keys its own slot and needs no change to `WindowPlacement`. Core code compares an `EngineSlot::state`
  only for equality.
- A cross-cutting feature usually needs an arm in `phosphor-snap-engine` and in the `TileEngineBase`,
  `ScrollEngineBase`, or out-of-tree mode-plugin contracts. Check each before you call it done.
- Luau algorithms run through `phosphor-tiles` on phosphor-libs' `phosphor-scripting`. A zero-size or negative rect
  from a script reaches the engine directly, so validate it at the boundary.

### Pins and ABI

- `cmake/PhosphorEngineLibsDependencies.cmake` pins phosphor-libs, CPM.cmake and the test-only dependencies.
  `nix/package.nix` repeats those archives. See `.claude/rules/cmake.md` for Nix `PHOSPHOR_LIBS_INSTALLED=ON`,
  offline archives and local checkout flags.
- PlasmaActivities is optional. With it, `phosphor-workspaces` follows Plasma's activities.
- Each shared library has `SOVERSION 0`. There is no ABI check yet.

## Other repositories

### How apps consume it

- An app adds phosphor-libs first, then this tree, both with CPM from the commits that its
  `cmake/<App>Dependencies.cmake` pins. `phosphor_engine_libs_add_phosphor_libs()` sees the phosphor-libs targets
  already there and fetches nothing, so the app's phosphor-libs pin wins over the one here. Keep the two equal when
  you move either.
- After a change here merges, move each consumer's pin: VERSION, URL, FILE and SHA256 together, and the same archive in
  its recipes. Build it against a local checkout with `-DCPM_phosphor-engine-libs_SOURCE=<absolute path>`.
- Subproject CMake behavior (`PHOSPHOR_ENGINE_LIBS_TOP_LEVEL`, top-scope Qt private lookups and test helpers) lives in
  `.claude/rules/cmake.md`.

## Where things are

[README.md](README.md#libraries) lists all 13 libraries under `libs/` and links each library's own `README.md`.
Subproject, pin and firewall CMake details live in `.claude/rules/cmake.md`.

| Area | Path |
| --- | --- |
| Bundled data and schemas | `data/layouts/`, `data/algorithms/`, `data/scrolling-templates/`, `data/schemas/` |
| Shader pack validator | `tools/phosphor-pack-validate/` |
| Pins and CMake modules | `cmake/PhosphorEngineLibsDependencies.cmake`, `cmake/PhosphorEngineFirewalls.cmake` |
| Firewall tests | `tests/firewalls/` |
