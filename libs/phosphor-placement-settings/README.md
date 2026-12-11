<!-- SPDX-FileCopyrightText: 2026 Phosphor Works Team -->
<!-- SPDX-License-Identifier: LGPL-2.1-or-later -->

# phosphor-placement-settings

The code of the `placement` settings control module of phosphor-control. It holds the stores, services, page
controllers, settings session, search, shader preview and value labels of the module.

## Responsibility

This directory holds the code of the `placement` settings control module of phosphor-control, in the static library
`PhosphorPlacementSettings`. The library is built with position-independent code, so that a module plugin can link
it. Only the tests of this directory link it now. Nothing installs the library.

The library holds these parts now:

| Part | What it does |
| --- | --- |
| `src/stores/` | The settings profiles (`ProfileStore`: save, inheritance, the diff and the revert), the shader sets of the three shader domains (`ShaderSetStore`), the bridge to the presets of a shader pack (`ShaderPresetBridge`) and the animation preset library. |
| `src/services/` | The Luau algorithm scaffolds and copies (`AlgorithmService`), the installs of shader packs, the motion-set domain, the connection of every edit signal of `Settings` to a sink (`connectSettingsEdits`), the layout store, the page registry, and the settings session (`SettingsSession`) with its staging. |
| `src/appstate/` | `ISettingsSession`: the interface of the settings session that the pages read. |
| `src/pageadapter.h` | `PageAdapter`: the page controller of a page that has no controller of its own, such as a parent page. |
| `src/pages/` | The page controllers and the page data: the key list, anchors and sections of each page (`pagedata`), the page tree (`pagetopology`), and the parts that the pages read, such as `AnimationsPageController`, `DecorationPageController`, `LayoutLibrary` and `NamedWorkspaces`. |
| `src/rules/` | The rule editor: the rule model, its controller and the lookups of its pickers. |
| `src/search/` | The search providers of the module's pages. |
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
| `PhosphorPlacementSettings::SettingsSession` | The dirty mark, Reset and Discard of each page, over `Settings` and the staging domains. |
| `PhosphorPlacementSettings::PageRegistry` | The pages of the module, with the visibility of each one. |
| `PhosphorPlacementSettings::ConfigPage` | A page over `Settings` with its page data: values, options and anchors. |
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
| `setConfigMigrationHost()` (`ConfigMigrationHost.h`) | The schema version of the config file. The oldest version of a profile file that the host reads (`oldestProfileVersion`). The migration of a profile delta in memory (`migrateProfile`). The copies that the host made of a config file that it could not read (`quarantineCopies`). |
| `setPlacementSettingsHost()` (`PlacementSettingsHost.h`) | The lattice that moves the window in the animation preview (`createMoveLattice`). Whether the host has dynamic workspaces, the prerequisite of the feature and a watch of it. The sources that import layouts from another program (`layoutImportSources`). |

The host adds a row for one of its own keys to a page through an extension (`ModuleContext::registerExtension`). The
extension has its own staging domain. No page of the module owns a key of the host, so an edit of one marks no page,
and the Reset and Discard of a page leave it alone. The domain of the extension follows these rules:

| Action | What the domain does |
| --- | --- |
| Dirty | It reads `Settings::isKeyModified()` for its keys, again on each `hostValueChanged` and after its own apply. The footer applies every dirty domain in one Apply (`ApplicationController::applyAll`), so a save of the module comes with that apply. |
| Apply | It calls `Settings::save()`, which writes the whole config file. A save of the module writes the edits of the host too. |
| Discard | It calls `Settings::discardKeys()` for its keys. A Discard of the module reloads the whole file, and drops the edits of the host too. |

An external change of the config file keeps an unsaved edit of a key of the host.

## Dependencies

- `QtCore`, `QtGui`, `QtDBus`, `QtQml`, `QtQuick`
- [`phosphor-engine-runtime`](../phosphor-engine-runtime/README.md), [`phosphor-engine-rules`](../phosphor-engine-rules/README.md), [`phosphor-zone-rendering`](../phosphor-zone-rendering/README.md), [`phosphor-tiles`](../phosphor-tiles/README.md), [`phosphor-zones`](../phosphor-zones/README.md)
- [`phosphor-animation`](https://github.com/phosphorworks/phosphor-libs/blob/main/libs/phosphor-animation/README.md), [`phosphor-audio`](https://github.com/phosphorworks/phosphor-libs/blob/main/libs/phosphor-audio/README.md), [`phosphor-shaders`](https://github.com/phosphorworks/phosphor-libs/blob/main/libs/phosphor-shaders/README.md), [`phosphor-protocol`](https://github.com/phosphorworks/phosphor-libs/blob/main/libs/phosphor-protocol/README.md), [`phosphor-screens`](https://github.com/phosphorworks/phosphor-libs/blob/main/libs/phosphor-screens/README.md), [`phosphor-identity`](https://github.com/phosphorworks/phosphor-libs/blob/main/libs/phosphor-identity/README.md), [`phosphor-rules`](https://github.com/phosphorworks/phosphor-libs/blob/main/libs/phosphor-rules/README.md), [`phosphor-config`](https://github.com/phosphorworks/phosphor-libs/blob/main/libs/phosphor-config/README.md), [`phosphor-control`](https://github.com/phosphorworks/phosphor-libs/blob/main/libs/phosphor-control/README.md), [`phosphor-layout-api`](https://github.com/phosphorworks/phosphor-libs/blob/main/libs/phosphor-layout-api/README.md), [`phosphor-pointer`](https://github.com/phosphorworks/phosphor-libs/blob/main/libs/phosphor-pointer/README.md), [`phosphor-rendering`](https://github.com/phosphorworks/phosphor-libs/blob/main/libs/phosphor-rendering/README.md), [`phosphor-shortcuts`](https://github.com/phosphorworks/phosphor-libs/blob/main/libs/phosphor-shortcuts/README.md), [`phosphor-surface`](https://github.com/phosphorworks/phosphor-libs/blob/main/libs/phosphor-surface/README.md)
