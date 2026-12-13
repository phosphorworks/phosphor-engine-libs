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

phosphor-engine-libs holds the window-placement libraries: the snap, tile and scroll engines, the zone,
tiling-algorithm and workspace models they place against, placement state, the zone overlays and the engine runtime a
host embeds. It builds on phosphor-libs. An app that places windows pins one commit of it. The libraries
were split out of phosphor-libs, with their history, in November 2026.

## Layout

- Each library is `libs/phosphor-<name>/` with its own `CMakeLists.txt`, `project()`, `include/`, `src/`, `tests/`
  and find_package config, so it also configures alone. The root `CMakeLists.txt` adds them in dependency order (a
  library that `find_package()`s a sibling comes after it).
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
  contract itself (`ILayoutSource`,
  `LayoutPreview`, the zone JSON keys) is `phosphor-layout-api` in phosphor-libs.
- The layouts, algorithms and templates are user-facing text: names and descriptions follow the writing rules.
- `tools/phosphor-pack-validate/` is the checker of the shader packs of every family. It lives here because its overlay
  arm needs `phosphor-zone-rendering`. Its sources are the object library `phosphor_pack_validators`, which the
  program and the tests link. Its tests build broken fixture packs on the shared contracts of the pinned
  phosphor-shader-packs commit (`PHOSPHOR_<FAMILY>_PACKS_DIR`). phosphor-shader-packs runs the program over its packs
  in its own CI. It installs as a developer program, and an app that embeds this tree and ships it installs it itself.

## Build and test

- `cmake --workflow --preset dev` configures into `build/`, builds phosphor-libs and every library here, and tests.
  The other presets are `release` and `relwithdebinfo`. Follow `phosphor-works:build` for the memory cap, jobs, the
  warning count and the non-unity gate.
- The suite includes phosphor-libs' tests, because that tree builds as a subproject with tests on.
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
- The engine QML firewall fails the configure when a target in `PHOSPHOR_ENGINE_TARGETS` (zones, the three engines,
  `PhosphorEngine`, workspaces, placement) reaches `Qt6::Qml` or `Qt6::Quick` anywhere in its link closure, and names
  the chain. Add a new engine library to that list. Today only `phosphor-zone-rendering` and `phosphor-engine-runtime`
  link Qml or Quick.
- The placement module firewall fails the configure when a target in `PHOSPHOR_PLACEMENT_MODULE_TARGETS` reaches a
  target of the app that adds this tree, or compiles with an include directory of that app. It guards
  `PhosphorEngineRuntime` and the zone rendering, the libraries that a settings module plugin may build on. Add the
  target of each such plugin to that list.
- Both firewalls are in `cmake/PhosphorEngineFirewalls.cmake`, on phosphor-libs' `phosphor_link_firewall()`. They run
  at the end of the configure, and fail for a list entry that matches no target. `tests/firewalls` applies them to
  fixture targets and shows that each one fails the configure.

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
- A cross-cutting feature usually needs an arm in all three engines. Check each before you call it done.
- Luau algorithms run through `phosphor-tiles` on phosphor-libs' `phosphor-scripting`. A zero-size or negative rect
  from a script reaches the engine directly, so validate it at the boundary.

### Pins and ABI

- `cmake/PhosphorEngineLibsDependencies.cmake` pins the phosphor-libs commit and CPM.cmake. For the tests only, it
  also pins a phosphor-shader-packs commit and a phosphor-components commit (`PHOSPHOR_ENGINE_LIBS_TEST_DEPS`), and
  the glslang release that `phosphor_engine_libs_put_glslang_on_test_path()` puts on `PATH`. The placement settings
  test builds the `Phosphor.Components` QML of that phosphor-components commit, so that every page compiles. Pin a
  phosphor-components commit that pins the same phosphor-libs commit as this file. Luau and jsoncons come from
  phosphor-libs' own pins at that commit. `nix/package.nix` repeats the phosphor-libs archive, and, for a build
  with the tests, the phosphor-shader-packs and phosphor-components archives.
- The Nix package builds the pinned phosphor-libs as a derivation of its own (`nix/phosphor-libs.nix`), links it
  with `-DPHOSPHOR_LIBS_INSTALLED=ON` and propagates it. The tree is then only unpacked, for its CMake modules. A
  library or tool here that links a phosphor-libs target finds its package first (`find_package(... CONFIG)` when
  the target does not exist), or that build fails.
- `-DCPM_phosphor-libs_SOURCE=<dir>` builds against a local phosphor-libs, `-DPHOSPHOR_LIBS_GIT_REF=<ref>` clones a
  branch or commit, and `-DPHOSPHOR_DEPS_ARCHIVES=<dir>` builds offline (fill it with
  `cmake -DPHOSPHOR_DEPS_FETCH=<dir> -P cmake/PhosphorEngineLibsDependencies.cmake`).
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

### As a subproject

- Only when `PHOSPHOR_ENGINE_LIBS_TOP_LEVEL` is on does the tree set C++20, unity builds, `ENABLE_PCH`, ccache, ECM,
  the KDE settings, `BUILD_TESTING` (default `OFF`), `QT_NO_CAST_FROM_ASCII` and clang-format.
- The Qt lookups run at this tree's top scope before phosphor-libs is added, so the IMPORTED private Qt targets are
  visible to the libraries here.
- The test helpers come from phosphor-libs through `PHOSPHOR_LIBS_CMAKE_DIR`, which is on `CMAKE_MODULE_PATH` here:
  `PhosphorTestIsolation` and `PhosphorTestPch`. A test tree that cannot find
  `PhosphorTestIsolation.cmake` (a standalone configure of one library) falls back to a stand-in with no isolation.

## Where things are

| Library | What it holds |
| --- | --- |
| `phosphor-engine` | Engine contracts (`IPlacementEngine`, `IPlacementState`), window registry, `WindowPlacement` |
| `phosphor-snap-engine` | Zone-based snap placement engine |
| `phosphor-tile-engine` | Autotile placement engine (`AutotileEngine`, config, navigation) |
| `phosphor-scroll-engine` | niri-style scrolling engine (`ScrollStrip` model of columns on an endless strip) |
| `phosphor-zones` | Zone and layout primitives, `LayoutManager`, zone detection |
| `phosphor-tiles` | Tiling-algorithm layer (`TilingAlgorithm`, `AlgorithmRegistry`, `SplitTree`, `LuauTileAlgorithm`) |
| `phosphor-workspaces` | Virtual desktops and workspaces, optional Plasma activities |
| `phosphor-placement` | Placement state tracking (window to zone, floating, auto-snap, resnap) |
| `phosphor-engine-rules` | The rule action vocabulary (placement, context, appearance), its registration and evaluator scopes |
| `phosphor-context-resolver` | Frozen per-screen snapshot of the effective mode and the disable and lock cascade |
| `phosphor-zone-rendering` | Zone overlays drawn with shader packs (`ZoneShaderItem`, `org.phosphor.zonerendering`) |
| `phosphor-engine-runtime` | Runtime a host embeds (settings, window tracking, services, overlays, `EngineRuntime`) |
| `phosphor-placement-dbus` | `org.phosphor_works.Placement` D-Bus adaptors, bus authorization helpers, and `PlacementDBusHost` |
| `phosphor-placement-settings` | The code of the `placement` settings control module (stores, services, shader preview), a static library |
