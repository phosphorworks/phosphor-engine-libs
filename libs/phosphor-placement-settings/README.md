<!-- SPDX-FileCopyrightText: 2026 Phosphor Works Team -->
<!-- SPDX-License-Identifier: LGPL-2.1-or-later -->

# phosphor-placement-settings

The code of the `placement` settings control module of phosphor-control. It holds the stores, services, shader
preview and value labels of the module.

## Responsibility

This directory holds the code of the `placement` settings control module of phosphor-control, in the static library
`PhosphorPlacementSettings`. The library is built with position-independent code, so that a module plugin can link
it. Only the tests of this directory link it now. Nothing installs the library.

The library holds these parts now:

| Part | What it does |
| --- | --- |
| `src/stores/` | The settings profiles (`ProfileStore`: save, inheritance, the diff and the revert), the shader sets of the three shader domains (`ShaderSetStore`), the bridge to the presets of a shader pack (`ShaderPresetBridge`) and the animation preset library. |
| `src/services/` | The Luau algorithm scaffolds and copies (`AlgorithmService`), the installs of shader packs, the motion-set domain, and the connection of every edit signal of `Settings` to a sink (`connectSettingsEdits`). |
| `src/shaderpreview/` | The live preview of a zone shader (`ShaderPreviewController`) and its feed from a shader registry. |
| `src/config/` | `SettingsValueLabels`: the words for the stored values of the settings, for the profile diff and the pickers. |
| `src/utils/` | Small helpers that several pages share: trigger lists, modifiers, screens, virtual screens and animation files. |

## Key types

| Type | Purpose |
| --- | --- |
| `PhosphorPlacementSettings::ProfileStore` | Settings profiles on disk, each a delta against its parent, with activation, export and import. |
| `PhosphorPlacementSettings::ShaderSetStore` | The saved sets of one shader domain (motion, decoration or overlay). |
| `PhosphorPlacementSettings::ShaderPresetBridge` | The presets of one shader family, for the editors of a page. |
| `PhosphorPlacementSettings::AlgorithmService` | Creates, copies and imports Luau tiling algorithms in the user's folder. |
| `PhosphorPlacementSettings::ShaderPreviewController` | Feeds the live preview of a zone shader from an `IShaderPreviewBackend`. |
| `PhosphorPlacementSettings::SettingsValueLabels` (namespace) | How to show the stored value of a key: its kind, unit and words. |

## Use

The tests link the library. A test links the test host too (`tests/helpers/TestHost.cpp`),
which installs a settings host before `main`:

```cmake
target_link_libraries(test_example PRIVATE PhosphorPlacementSettings phosphor_placement_settings_test_host)
```

## Host contract

The library names no host. The host supplies what is its own at run time, through the registrations of the engine
runtime. It makes them at the top of its `main()`, before it uses the library:

| Registration | What the module gets from it |
| --- | --- |
| `PhosphorPaths::setAppDirectoryName()` | The directory of the host's config and data files. |
| `setHostSettingsExtension()` (`SettingsSchema.h`) | The host's own keys, which the module keeps in the config file. Its machine-scoped keys stay out of each profile. The labels of its token keys. |
| `setConfigMigrationHost()` (`ConfigMigrationHost.h`) | The schema version of the config file. The oldest version of a profile file that the host reads (`oldestProfileVersion`). The migration of a profile delta in memory (`migrateProfile`). |

## Dependencies

- `QtCore`, `QtGui`, `QtDBus`, `QtQuick`
- [`phosphor-engine-runtime`](../phosphor-engine-runtime/README.md), [`phosphor-zone-rendering`](../phosphor-zone-rendering/README.md), [`phosphor-tiles`](../phosphor-tiles/README.md), [`phosphor-zones`](../phosphor-zones/README.md)
- [`phosphor-animation`](https://github.com/phosphorworks/phosphor-libs/blob/main/libs/phosphor-animation/README.md), [`phosphor-audio`](https://github.com/phosphorworks/phosphor-libs/blob/main/libs/phosphor-audio/README.md), [`phosphor-shaders`](https://github.com/phosphorworks/phosphor-libs/blob/main/libs/phosphor-shaders/README.md), [`phosphor-protocol`](https://github.com/phosphorworks/phosphor-libs/blob/main/libs/phosphor-protocol/README.md), [`phosphor-screens`](https://github.com/phosphorworks/phosphor-libs/blob/main/libs/phosphor-screens/README.md), [`phosphor-identity`](https://github.com/phosphorworks/phosphor-libs/blob/main/libs/phosphor-identity/README.md), [`phosphor-rules`](https://github.com/phosphorworks/phosphor-libs/blob/main/libs/phosphor-rules/README.md)
