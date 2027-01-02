<!-- SPDX-FileCopyrightText: 2026 Phosphor Works Team -->
<!-- SPDX-License-Identifier: LGPL-2.1-or-later -->

# phosphor-placement-settings

The code of the `placement` settings control module of phosphor-control. It holds the stores, services, page
controllers, settings session, search, shader preview and value labels of the module, and the QML of its pages.

## Responsibility

This directory holds the code of the `placement` settings control module of phosphor-control, in the static library
`PhosphorPlacementSettings`, and the QML of its pages, in the QML module `org.phosphor.placementsettings` of that
library. The library is built with position-independent code, so that a module plugin can link it with the static QML
plugin `PhosphorPlacementSettingsplugin`. The module plugin in `module/` links both, and it is the only part of this
directory that is installed.

The library holds these parts now:

| Part | What it does |
| --- | --- |
| `src/stores/` | The settings profiles (`ProfileStore`: save, inheritance, the diff and the revert), the shader sets of the three shader domains (`ShaderSetStore`), the sets of the Library page over those three (`LibrarySets`), the bridge to the presets of a shader pack (`ShaderPresetBridge`) and the animation preset library. |
| `src/services/` | The Luau algorithm scaffolds and copies (`AlgorithmService`), the installs of shader packs, the delete of a pack of the user (`PackRemoval`, `PackTrash`), the motion-set domain, the connection of every edit signal of `Settings` to a sink (`connectSettingsEdits`), host discovery (`resolvePlacementHost`), the layout store, the page registry, and the settings session (`SettingsSession`) with its staging. |
| `src/appstate/` | `ISettingsSession`, the interface of the settings session that the pages read. The slices of the state that the pages read as parts: `DirtyState` (`dirty`), `EditActions` (`edits`), `ViewState` (`view`) and `ConfigFileState` (`configFile`). `SettingsTransfer` (`transfer`) exports and imports all settings. |
| `src/pageids.h` | The page ids: `scopedPageId()` gives the id that the host knows (`placement:<local id>`), and `localPageId()` the local id that the module keys its data on. |
| `src/pageadapter.h` | `PageAdapter`: the page controller of a page that has no controller of its own, such as a parent page. |
| `src/pages/` | The page controllers and the page data: the key list, anchors and sections of each page (`pagedata`), the page tree (`pagetopology`), and the parts that the pages read, such as `AnimationsPageController`, `DecorationPageController`, `LayoutLibrary` and `NamedWorkspaces`. |
| `src/rules/` | The rule editor: the rule model, its controller and the lookups of its pickers. |
| `src/search/` | The search providers of the module's pages. |
| `src/shaderpreview/` | The live preview of a zone shader (`ShaderPreviewController`) and its feed from a shader registry. |
| `src/config/` | `SettingsValueLabels`: the words for the stored values of the settings, for the profile diff and the pickers. The groups of a config document in its nested shape (`jsongrouppath.h`). |
| `src/utils/` | Small helpers that several pages share: trigger lists, modifiers, screens, virtual screens and animation files. |
| `src/qml/` | The C++ types of the QML module: `PlacementI18n`, `PlacementContext`, `FileUrl` and the shader preview items. |
| `qml/` | The QML of the pages, their cards and dialogs, and the widgets that only these pages use. |
| `module/` | The module plugin `placement` (`PhosphorPlacementSettingsModule`): its metadata (`placement-module.json`), the composition that builds the objects of the module, their registration, and the chrome of the window. |

## Key types

| Type | Purpose |
| --- | --- |
| `PhosphorPlacementSettings::ProfileStore` | Settings profiles on disk, each a delta against its parent, with activation, export and import. |
| `PhosphorPlacementSettings::ShaderSetStore` | The saved sets of one shader domain (motion, decoration or overlay). |
| `PhosphorPlacementSettings::ShaderPresetBridge` | The presets of one shader family, for the editors of a page. |
| `PhosphorPlacementSettings::AlgorithmService` | Creates, copies and imports Luau tiling algorithms in the user's folder. |
| `PhosphorPlacementSettings::SettingsSession` | The dirty mark, Reset and Discard of each page, over `Settings` and the staging domains. |
| `PhosphorPlacementSettings::PageRegistry` | The active page and the mode, which follow the `ApplicationController` of the host, and the dirty marks of the pages. It keys the pages on their local ids and passes the scoped ids to the host. |
| `PhosphorPlacementSettings::ConfigPage` | A page over `Settings` with its page data: values, options and anchors. It reports the dirty mark of its dirty scope in the session, and resets that scope through the session (`setSession()`). The scope of a condensed simple page is the group that it stands in for (`PageRegistry::dirtyScopeFor()`). A Reset that the session cannot do goes to `ISettingsSession::refuseReset()`. |
| `PhosphorPlacementSettings::DirtyState`, `EditActions`, `ViewState`, `ConfigFileState` | The slices that the pages read as the parts `dirty`, `edits`, `view` and `configFile`. `ViewState` reads the mode of the host and cannot set it. |
| `PhosphorPlacementSettings::SettingsTransfer` | The export and import of all settings. The host migrates an imported file through `ConfigMigrationHost`. It works on the config file of `Settings::configFilePath()` and the rule store beside it. |
| `PhosphorPlacementSettings::ShaderPreviewController` | Feeds the live preview of a zone shader from an `IShaderPreviewBackend`. |
| `PhosphorPlacementSettings::SettingsValueLabels` (namespace) | How to show the stored value of a key: its kind, unit and words. |
| `PlacementI18n` (QML singleton) | The translations of the QML of the module, in the context `PhosphorPlacementSettings` of its C++ strings. |
| `PlacementContext` (QML singleton) | The `Settings` of the session, which the composition of the module installs with `setSettings()`. |
| `PlacementWindow` (QML singleton) | What a page asks of its window: a short notification, and a hold of the back and forward input while a dialog of the page is open. |
| `PhosphorPlacementSettings::PlacementSettingsModule` (`module/`) | The `IControlModule` of the plugin. Each `registerInto()` builds a `PlacementComposition` for the application of the context. |

## Use

The tests link the library, except a test that loads the module plugin (`MODULE`). A test links the test host too
(`tests/helpers/TestHost.cpp`), which installs a settings host before `main`. A test that loads the QML of the module
also links its static QML plugin and the QML plugins of phosphor-control and phosphor-animation.
`phosphor_placement_settings_add_test(<source> QML)` in `tests/CMakeLists.txt` adds them:

```cmake
target_link_libraries(test_example PRIVATE PhosphorPlacementSettings phosphor_placement_settings_test_host)
target_link_libraries(test_example_qml PRIVATE PhosphorPlacementSettings PhosphorPlacementSettingsplugin
    PhosphorControl::PhosphorControlQml PhosphorControlQmlplugin PhosphorAnimationQmlplugin Qt6::Quick
    phosphor_placement_settings_test_host)
```

A test that loads the module plugin into a `ModuleHost` gives `MODULE`. It links `tests/helpers/ModuleHarness.cpp`
and `ModuleTestHost`, and builds the plugin first. The plugin has its own copy of the library, so such a test reads
the objects of the module through their properties and their `parts`, and never casts one to a type of the library.

## QML module

The pages import `org.phosphor.placementsettings`. Each file is served at its path in this directory, under
`qrc:/qt/qml/org/phosphor/placementsettings/qml/`, so the composition of the module gives each page its URL. The
pages take no context property from a host:

| Need | How the page gets it |
| --- | --- |
| The settings of the session | `PlacementContext.settings`. The composition installs the `Settings` object with `PlacementContext::setSettings()`. Settings that are destroyed leave null. |
| The zone colors of the user | When a host supplies `Phosphor.Components`, `PlacementContext` sets `ZoneColorDefaults.settingsSource` to the installed `Settings`. The pages do not import `Phosphor.Components` directly. |
| A translated string | `PlacementI18n.i18n()`, `i18nc()`, `i18np()` and `i18ncp()`. `%1` to `%5` take the arguments, and `%n` takes the count of a plural. The host installs the catalog of the context `PhosphorPlacementSettings`. |
| A notification, or a hold of page stepping | `PlacementWindow.showToast()` and `PlacementWindow.holdHistoryInput()`, which call `showPassiveNotification()`, `holdHistoryInput()` and `releaseHistoryInput()` of the window of the page (`SettingsAppWindow` of phosphor-control). A window without them ignores the call. |
| The layout context menu | `LayoutMenus.contextMenu()`: one menu for each window, which the layout pages of that window share. Each layout page reads the parts `catalog`, `library`, `algorithms`, `order`, `scope` and `edits` of its page object. The open menu holds page stepping. |
| A section of the host on a page | An `ExtensionSlot` of `Phosphor.Settings`. The General page has `after:onScreenDisplay`, and the Behavior page of the workspaces has `before:workspacesBehavior` and `after:workspacesBehavior`. The Windows tab of the Transitions animations page has the extension point `focused-event` below its events, and both Transitions and Motion expose `tabs`. |

The pages also import `org.phosphor.control`, `org.phosphor.animation`, `org.phosphor.surface`,
`org.phosphor.zonerendering`, `Phosphor.Design`, `Phosphor.Settings` and `Phosphor.Style` at run time, from the
plugins that the host process links.

## Host contract

The library names no host. The host supplies what is its own at run time, through the registrations of the engine
runtime. It makes them at the top of its `main()`, before it uses the library:

| Registration | What the module gets from it |
| --- | --- |
| `PhosphorPaths::setAppDirectoryName()` | The directory of the host's config and data files. |
| `setHostSettingsExtension()` (`SettingsSchema.h`) | The host's own keys, which the module keeps in the config file. Its machine-scoped keys stay out of each profile. The labels of its token keys. |
| `setConfigMigrationHost()` (`ConfigMigrationHost.h`) | The schema version of the config file and its `configFilePath` when the host runs inside a neutral settings process. The oldest version of a profile file that the host reads (`oldestProfileVersion`). The migration of a profile delta in memory (`migrateProfile`). The copies that the host made of a config file that it could not read (`quarantineCopies`). The migration of an imported config file (`migrateImportedConfig`). Without it, an imported file older than the schema is refused. The conversion of an imported file in an earlier format (`convertLegacyConfig`), and the oldest version of an imported file that can replace the config while the rule store holds rules (`oldestImportOverRules`). |
| `PhosphorSurfaceShaders::setSurfacePackDataSubdir()` (phosphor-surface) | The data subdirectory of the surface packs. A host that does not set it gets the folder that the suite shares. |
| `setPlacementSettingsHost()` (`PlacementSettingsHost.h`) | The lattice that moves the window in the animation preview (`createMoveLattice`). Whether the host has dynamic workspaces, the prerequisite of the feature and a watch of it. The sources that import layouts from another program (`layoutImportSources`). Whether the host draws the borders, title bars, opacity, tint and focus fade of windows from these settings and applies the window filter (`appliesWindowAppearance`). When it does not, the module hides their cards. What the host binds to each `Settings` that the module makes (`settingsCreated`), for example its animation profiles with `AnimationBootstrap::bindToSettings()`. |

The host adds a row for one of its own keys to a page through an extension (`ModuleContext::registerExtension`). The
extension has its own staging domain. No page of the module owns a key of the host. The host attaches the domain to
the page of the extension. The dirty mark, the Reset and the Discard of that page reach it. A condensed simple page
that covers the page reaches it too (`ConfigPage::coveredPageIds`). The domain of the extension follows these rules:

| Action | What the domain does |
| --- | --- |
| Dirty | It reads `Settings::isKeyModified()` for its keys, again on each `hostValueChanged` and after its own apply. The footer applies every dirty domain in one Apply (`ApplicationController::applyAll`), so a save of the module comes with that apply. |
| Apply | It calls `Settings::save()`, which writes the whole config file. A save of the module writes the edits of the host too. |
| Discard | It calls `Settings::discardKeys()` for its keys. A Discard of the module reloads the whole file, and drops the edits of the host too. |

An external change of the config file keeps an unsaved edit of a key of the host.

The host owns the simple or advanced mode and the current page of its `ApplicationController`. The module follows both
and never sets the mode. When the module opens one of its pages, it asks the `ApplicationController` for the page and
then follows it. The host knows each page of the module by its scoped id, `placement:<local id>`, and every page
controller and search entry of the module gives that id.

## Module plugin

`module/` builds the plugin `placement` of the `control` seam. A `ModuleHost` of phosphor-control finds it in the
`control` plugin directory and loads it when the user opens one of its pages. The plugin installs with
`phosphor_install_seam_plugin()`, and its metadata comes from `module/placement-module.json` through
`phosphor_add_control_module_metadata()`.

The plugin registers these items with the host:

| Item | What the module registers |
| --- | --- |
| Pages | Each page of the metadata that is not a group gets its page controller and its QML file. The host shows each group itself. |
| Omitted pages | `workspaces` and its pages, when the host has no dynamic workspaces (`PlacementSettingsHost::supportsDynamicWorkspaces`). |
| Staging domains | The profiles controller, attached to the Profiles page. The animations, decoration and overlays controllers, and the settings session (`SettingsStagingDomain`). |
| Search | The providers of the layouts, the rules and the profiles, each with a `SearchProviderNotifier`. |
| Page toggles | The enable switch of Snapping, Tiling, Scrolling, and of Workspaces when it is shown. A switch-off asks first and discards the unsaved edits of the group. |
| Notice | A warning while the config file cannot be read. |
| Footer message | The name of the profile that a Save applies, while a profile switch is staged. |
| Sidebar header | The profile switcher (`ProfileSwitcherHeader.qml`), over the Profiles page, when the module is the primary module of the host. |
| Notifications | A refused Reset or Discard, a failed Save, a config file that the service set aside, a refused or unreadable settings apply from the placement service, the toasts of the controllers and the profile store, and a failed layout operation while no layout library page is current. |

The host keeps these items, because they are its own:

| Item | Why the host keeps it |
| --- | --- |
| The migration of the config file | The host runs it before it starts the `ModuleHost`. The module opens the config file as it is. |
| The registrations of the host contract | The plugin reads them from the engine runtime, which the host process links. |
| The sections of the host on a page | The host adds them through extensions (`ModuleContext::registerExtension`). |
| The start and stop of the placement service, the rendering settings, and other pages of the host | They are not placement settings. |

The module discovers its placement host through `PhosphorConfig::HostDirectory` for the `placement` API. It reads the
installed descriptors in `<datadir>/phosphor-works/placement-hosts/*.json`, probes the peer process ID of the socket
role, and calls `HostDirectory::resolve()` with the host record and `XDG_CURRENT_DESKTOP`. That lets a neutral
settings process edit the active placement host without adopting its app directory name. When `HostDirectory` finds no
host and the process installed an explicit `PlacementSettingsHost`, the module falls back to
`ConfigDefaults::configFilePath()`. When neither gives a host, the module omits all of its pages cleanly and registers
no domains or search providers.

The module opens the resolved config file through `ModuleContext::configBackend()` and passes the resolved host's
config version to `createConfigBackend()`. It reads `HostDescriptor::configVersion` when present. When a descriptor
omits it, the module uses the migration host's `schemaVersion` for the migration host's own config path and `1` for
other hosts. The rule store (`ConfigDefaults::rulesFilePathBeside()`), profile directory
(`ConfigDefaults::profilesDirBeside()`), session file (`ConfigDefaults::sessionFilePathBeside()`), and layout sidecars
sit beside that config file. When the backend reads no file, the module registers nothing. Each application gets its
own composition. A composition goes when its application goes. When the host refuses the registration of a composition,
the composition goes at the next turn of the event loop or at the next load. `PlacementContext` holds one `Settings`
for the process. A new composition installs its own. When a composition goes, the newest composition that the host
bound installs its `Settings` again.
This repository has no translations. A host that builds the plugin gives the catalogs that translate the page names
and the search entries of `placement-module.json` (context `PhosphorControlModule`), before it adds this tree:

| Variable | What it holds |
| --- | --- |
| `PHOSPHOR_PLACEMENT_SETTINGS_MODULE_TS_FILES` | The `.ts` files. The build writes their translations into the metadata as `Name[<locale>]`, `Title[<locale>]` and `Keywords[<locale>]`. |
| `PHOSPHOR_PLACEMENT_SETTINGS_MODULE_TS_UNFINISHED` | `ON` when the catalogs ship their unfinished translations, so that the metadata uses them too. |

Without catalogs, the host shows the names in English. The `MODULE_STRINGS_FILE` property of the target
`PhosphorPlacementSettingsModule` names the strings of the metadata, for the `lupdate` run of the host.

The config file is shared with the host and its other modules. The module reparses the whole config document when it
loads, on a Discard and on an external reload. Across that reparse it keeps only its own unsaved keys and the keys
that the host declares through `setHostSettingsExtension()`. So another module that writes this file must write only
keys that the host declares.

The host discards the staged edits, or asks the user, before it destroys the `ApplicationController`. Otherwise the
config backend saves the staged edits when it is destroyed.

The redirect of `ModuleHost::setConfigRedirect()` moves `config.json` and the files beside it (`rules.json`,
`session.json`, `profiles/`, `quicklayouts.json` and `layout-settings.json`). Layouts, presets and templates stay in
the XDG data folders. So a test that loads the module isolates the XDG folders too.

## Dependencies

- `QtCore`, `QtGui`, `QtQml`, `QtQuick`, and at run time `QtQuick.Dialogs`, `QtQuick.Layouts`,
  `QtQuick.Templates`, and `Phosphor.Design`, `Phosphor.Settings` and `Phosphor.Style` of [phosphor-components](https://github.com/phosphorworks/phosphor-components)
- [`phosphor-workspaces`](../phosphor-workspaces/README.md), for the module plugin
- [`phosphor-engine`](../phosphor-engine/README.md), [`phosphor-engine-runtime`](../phosphor-engine-runtime/README.md), [`phosphor-engine-rules`](../phosphor-engine-rules/README.md), [`phosphor-placement-control-core`](../phosphor-placement-control-core/README.md), [`phosphor-placement-ipc`](../phosphor-placement-ipc/README.md), [`phosphor-zone-rendering`](../phosphor-zone-rendering/README.md), [`phosphor-tiles`](../phosphor-tiles/README.md), [`phosphor-zones`](../phosphor-zones/README.md)
- [`phosphor-animation`](https://github.com/phosphorworks/phosphor-libs/blob/main/libs/phosphor-animation/README.md), [`phosphor-audio`](https://github.com/phosphorworks/phosphor-libs/blob/main/libs/phosphor-audio/README.md), [`phosphor-fs-loader`](https://github.com/phosphorworks/phosphor-libs/blob/main/libs/phosphor-fs-loader/README.md), [`phosphor-ipc`](https://github.com/phosphorworks/phosphor-libs/blob/main/libs/phosphor-ipc/README.md), [`phosphor-shaders`](https://github.com/phosphorworks/phosphor-libs/blob/main/libs/phosphor-shaders/README.md), [`phosphor-protocol`](https://github.com/phosphorworks/phosphor-libs/blob/main/libs/phosphor-protocol/README.md), [`phosphor-screens`](https://github.com/phosphorworks/phosphor-libs/blob/main/libs/phosphor-screens/README.md), [`phosphor-identity`](https://github.com/phosphorworks/phosphor-libs/blob/main/libs/phosphor-identity/README.md), [`phosphor-rules`](https://github.com/phosphorworks/phosphor-libs/blob/main/libs/phosphor-rules/README.md), [`phosphor-config`](https://github.com/phosphorworks/phosphor-libs/blob/main/libs/phosphor-config/README.md), [`phosphor-control`](https://github.com/phosphorworks/phosphor-libs/blob/main/libs/phosphor-control/README.md), [`phosphor-layout-api`](https://github.com/phosphorworks/phosphor-libs/blob/main/libs/phosphor-layout-api/README.md), [`phosphor-pointer`](https://github.com/phosphorworks/phosphor-libs/blob/main/libs/phosphor-pointer/README.md), [`phosphor-rendering`](https://github.com/phosphorworks/phosphor-libs/blob/main/libs/phosphor-rendering/README.md), [`phosphor-shortcuts`](https://github.com/phosphorworks/phosphor-libs/blob/main/libs/phosphor-shortcuts/README.md), [`phosphor-surface`](https://github.com/phosphorworks/phosphor-libs/blob/main/libs/phosphor-surface/README.md)
