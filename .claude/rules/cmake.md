---
paths:
  - "**/CMakeLists.txt"
  - "cmake/**"
  - "nix/**"
---

<!-- SPDX-FileCopyrightText: 2026 Phosphor Works Team -->
<!-- SPDX-License-Identifier: LGPL-2.1-or-later -->

# CMake, subproject and pin rules

These rules apply to `CMakeLists.txt` files and `cmake/` modules in phosphor-engine-libs.

## Subproject behavior

- Only when `PHOSPHOR_ENGINE_LIBS_TOP_LEVEL` is on does the tree set C++23, unity builds, `ENABLE_PCH`, ccache, ECM,
  the KDE settings, `BUILD_TESTING` (default `OFF`), `QT_NO_CAST_FROM_ASCII` and clang-format.
- When `PHOSPHOR_ENGINE_LIBS_TOP_LEVEL` is off, `PHOSPHOR_ENGINE_LIBS_TESTS` is off so an app or the workspace
  superbuild never builds these tests.
- The Qt lookups run at this tree's top scope before adding phosphor-libs, so the IMPORTED private Qt targets stay
  visible to the libraries here.
- The test helpers come from phosphor-libs through `PHOSPHOR_LIBS_CMAKE_DIR`, which is on `CMAKE_MODULE_PATH` here:
  `PhosphorTestIsolation` and `PhosphorTestPch`. A test tree that cannot find `PhosphorTestIsolation.cmake` (a
  standalone configure of one library) falls back to a stand-in with no isolation.

## Link firewalls

- Both firewalls live in `cmake/PhosphorEngineFirewalls.cmake` on phosphor-libs' `phosphor_link_firewall()`. They run
  at the end of the configure and fail for any list entry that matches no target.
- Add every new engine library to `PHOSPHOR_ENGINE_TARGETS` so it cannot reach `Qt6::Qml` or `Qt6::Quick`.
- Add each new settings module plugin target to `PHOSPHOR_PLACEMENT_MODULE_TARGETS` to block app targets and app
  include directories.
- `tests/firewalls` applies both firewalls to fixture targets and verifies that each one fails the configure.

## Pins and Nix builds

- `cmake/PhosphorEngineLibsDependencies.cmake` pins the phosphor-libs commit and CPM.cmake. For the tests only, it
  also pins a phosphor-shader-packs commit and a phosphor-components commit (`PHOSPHOR_ENGINE_LIBS_TEST_DEPS`), and
  the glslang release that `phosphor_engine_libs_put_glslang_on_test_path()` puts on `PATH`.
- The tests add the `phosphor-design` and `phosphor-components` libraries of that phosphor-components commit. The
  placement settings test and the overlay test link their QML modules, so every page and overlay compiles. Pin a
  phosphor-components commit that pins the same phosphor-libs commit as this file.
- Luau and jsoncons come from phosphor-libs' own pins at that commit. `nix/package.nix` repeats the phosphor-libs
  archive, and, for a build with tests, the phosphor-shader-packs and phosphor-components archives.
- The Nix package builds the pinned phosphor-libs as a derivation of its own (`nix/phosphor-libs.nix`), links it
  with `-DPHOSPHOR_LIBS_INSTALLED=ON` and propagates it. That build unpacks the pinned phosphor-libs tree only for its
  CMake modules. Any library or tool here that links a phosphor-libs target must call `find_package(... CONFIG)` first
  when the target does not exist.
- `-DCPM_phosphor-libs_SOURCE=<dir>` builds against a local phosphor-libs, `-DPHOSPHOR_LIBS_GIT_REF=<ref>` clones a
  branch or commit, and `-DPHOSPHOR_DEPS_ARCHIVES=<dir>` builds offline (fill it with
  `cmake -DPHOSPHOR_DEPS_FETCH=<dir> -P cmake/PhosphorEngineLibsDependencies.cmake`).
