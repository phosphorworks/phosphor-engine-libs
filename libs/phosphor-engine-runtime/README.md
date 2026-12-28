<!-- SPDX-FileCopyrightText: 2026 Phosphor Works Team -->
<!-- SPDX-License-Identifier: LGPL-2.1-or-later -->

# phosphor-engine-runtime

The placement engine runtime that a host embeds: the host of the snap, tile and scroll engines, its services, its
overlays and its settings. An app's placement daemon hosts it beside the compositor.

## Responsibility

- The settings schema that declares every engine setting (keys, defaults, types, coercion, choices).
- The config migration host. Through it, a host gives the schema version of its config files and the migration that
  brings an older file up to that version. The migration steps are the host's own.
- `Settings`, the store-backed model that the runtime reads and writes. It has a NOTIFY for each key, and announces
  changes on reload, discard and reset.
- The mistakes in the settings file. A wrong entry keeps the value from before, stays in the file, and gives a message
  (`configMistakes()`, `EngineRuntime::settingsFileMistake()`). The same signal tells the wrong rules in
  `rules.json`, the wrong values in `layout-settings.json` and `quicklayouts.json`, and each of these files that the
  runtime cannot use.
- The host settings extension. Through it, a host adds its own keys to the same file, names the keys that belong to
  one machine, and labels its token keys.
- The name of the host's config directory. Every config and data path is composed from it.
- The core:
  - the overlay interface that the runtime presents through (`IOverlayService`)
  - the screen-mode router, and the cross-surface and geometry resolvers
  - the geometry and layout-list helpers
  - the zone-selector and strip-selector layouts
  - the animation profile bootstrap and the zone-overlay shader registry
  - the logging categories of the runtime and its translation catalog (`RuntimeI18n`, context
    `PhosphorEngineRuntime`)
- Window tracking (`WindowTracker`): the placement of every managed window, its float state for each mode,
  persistence across restarts, evacuation when an output leaves, and the rules applied as windows open.
- The drag resolver (`DragResolver`): what a drag with a trigger held does, from zone highlighting to the drop, and
  the drop proxy.
- The services that a host binds to its transport (for example D-Bus): layouts, settings, snapping,
  tiling, autotile, scrolling, rules, shaders, overlays, zone queries and the convenience control API.
- The host interfaces that the runtime asks the host through:
  - `IWorkspaceHost`: the desktops of each output and the desktop shortcuts of the compositor
  - `IHostApps`: the settings app and the layout editor of the host
- The overlays (`OverlayService`): the zone overlay, the zone selector, snap assist, the layout picker, the OSDs, the
  cheatsheet and the scroll drop indicator. They are slots of one passive layer-shell surface for each screen, with
  their QML (`qrc:/phosphor-engine-runtime/overlay/`). The host presents them through a layer-shell transport and an
  `ISurfacePresentationHost` (the render backend and any GPU thumbnail import). Their layer-shell namespaces are the
  runtime's own, `phosphor-<family>` (`phosphor-osd`), under every host.
- The hub, `EngineRuntime`. It builds the settings, screens, engines, tracker, services, overlays and controllers. It
  sends each window to the engine that its screen runs, and connects all the parts.
- The controllers:
  - global shortcuts (`ShortcutManager`, over the PhosphorShortcuts backend of the host)
  - dynamic per-monitor workspaces (`WorkspaceController`)
  - the unified layout list and mode toggle (`UnifiedLayoutController`)
  - the construction of the engines (`createEngines`) and the adapters of the context resolver

## Key types

| Type | Header | What it is |
| --- | --- | --- |
| `Settings` | `Settings.h` | The store-backed settings model (`ISettings` and the engines' settings interfaces) |
| `ISettings` | `ISettings.h` | The interface the runtime and its services read settings through |
| `ConfigDefaults` | `ConfigDefaults.h` | Default values and the config group and key accessors |
| `HostSettingsExtension` | `SettingsSchema.h` | A host's own keys, machine-scoped keys and labels |
| `ConfigMigrationHost` | `ConfigMigrationHost.h` | A host's schema version, its `configFilePath`, and its config migration hooks. `isMigrationHostConfigPath()` matches a path against that file after resolving symbolic links |
| `createConfigBackend`, `createDefaultConfigBackend` | `ConfigBackends.h` | The backend of a config file of the app's shape, at a given path or at the default path. A two-argument overload takes an optional schema version for another host |
| `configMistakes`, `withoutConfigMistakes` | `ConfigMistakes.h` | The wrong entries of the declared keys in a settings file, and the file without them. `Settings::withoutFileMistakes()` also corrects the settings of one screen and the splits |
| `PlacementSettingsHost` | `PlacementSettingsHost.h` | What a host gives the placement settings module: the preview lattice, dynamic workspaces, layout import sources |
| `parseDaemonScreenScale`, `queryDaemonScreenScale` | `DaemonScreenScale.h` | The scale and pixel size of a screen, from the daemon |
| `PerScreenResolver` | `PerScreenResolver.h` | Per-screen overrides resolved over the global values |
| `IOverlayService` | `IOverlayService.h` | The overlays, zone selector, snap assist, OSDs and pickers the runtime shows |
| `ScreenModeRouter` | `ScreenModeRouter.h` | Which placement mode each screen runs, per desktop and activity |
| `AnimationBootstrap` | `AnimationBootstrap.h` | Loads the curve and motion-profile registries the overlays animate with |
| `ShaderRegistry` | `ShaderRegistry.h` | The zone-overlay shader packs |
| `RuntimeI18n` | `RuntimeI18n.h` | The runtime's translation context and `loadRuntimeTranslations` |
| `WindowTracker` | `WindowTracker.h` | Window placement tracking, float state, persistence and evacuation |
| `DragResolver` | `DragResolver.h` | A drag's activation, zone highlight and drop |
| `WindowLifecycleRelay` | `WindowLifecycleRelay.h` | The window lifecycle signals the services listen to |
| `LayoutService`, `SettingsService`, `SnapService`, ... | `<Name>Service.h` | The services a host binds to its transport |
| `IWorkspaceHost`, `IHostApps`, `IShellCheatsheet`, `IIdleSource` | `IWorkspaceHost.h`, `IHostApps.h`, `IShellCheatsheet.h`, `IIdleSource.h` | What the runtime needs from its host |
| `EngineRuntime` | `EngineRuntime.h` | The hub a host constructs and starts |
| `EnginePlacementTransport` | `EnginePlacementTransport.h` | In-process `PhosphorCompositor::IPlacementTransport` over `EngineRuntime` with queued signal-before-reply delivery |
| `OverlayService` | `OverlayService.h` | The overlays, their surfaces, animation and QML |
| `ISurfacePresentationHost` | `ISurfacePresentationHost.h` | The host's render backend and GPU thumbnail import |
| `ShortcutManager` | `ShortcutManager.h` | The runtime's global shortcuts and the cheatsheet model |
| `WorkspaceController` | `WorkspaceController.h` | Dynamic per-monitor workspaces |
| `UnifiedLayoutController` | `UnifiedLayoutController.h` | The unified layout list and the mode toggle |

## Use

```cpp
// At the top of main(), before anything reads a path or builds a Settings.
PhosphorPaths::setAppDirectoryName(QStringLiteral("myhost"));
PhosphorEngineRuntime::setHostSettingsExtension({&appendMyHostSchema, &isMyMachineScopedKey, &myHostLabels});
PhosphorEngineRuntime::setConfigMigrationHost({MyConfigSchemaVersion, &myEnsureConfig});

PhosphorEngineRuntime::Settings settings;
settings.setWorkspacesEnabled(true);
settings.save();
```

The host's own keys go through `Settings::hostValue` and `setHostValue`. `hostValueChanged` announces each change,
whatever its cause. A host can serve its compositor choices and its rendering settings that way.

To start the runtime, a host follows these steps:

1. Construct `EngineRuntime` with an `EngineRuntime::Platform` (the layer-shell transport, panels, optional physical
   screen source, desktops, activities, shortcut backends, surface presentation and idle source).
2. Give it the host interfaces.
3. Bind the services to the host's transport.
4. Call `init()`.
5. Connect `EngineRuntime::settingsFileMistake()` and show its text to the user. `start()` does the first check of the
   settings files.
6. Call `start()`.

The title of that message is `PhosphorFsLoader::settingsFileMessageTitle()`, so the host links `PhosphorFsLoader`. A
translated host adds `src/settingsfile.cpp` of that library to the sources of its own catalog. The reasons for
`config.json` are in the catalog of the runtime. The reasons for `rules.json` come from `phosphor-rules`, and its README
lists the files that the host adds for them.

### Compositor hosts (in-process screens and panels)

A Wayland-client daemon leaves `Platform::physicalScreens` null and `Platform::useGeometrySensors` true, so
`ScreenManager` reads `QGuiApplication::screens()` and creates layer-shell sensor windows to measure available area and
fractional scale.

A compositor hosting `EngineRuntime` in its own process is not a Wayland client:

- **Physical screens:** supply a `PhosphorScreens::IPhysicalScreenSource` in `Platform::physicalScreens`. Emit
  `PhysicalScreen` value snapshots (connector `name`, stable EDID-based `identifier`, logical `geometry`, and the
  matching `QScreen*` when exposed through the compositor's QPA plugin).
- **Screen identity:** populate the `QScreen` fields (geometry, scale, refresh rate, connector name, and EDID
  manufacturer, model, and serial number) in the compositor's QPA plugin, or set `PhysicalScreen::identifier` directly
  on each snapshot returned by `IPhysicalScreenSource`.
- **Available geometry:** set `Platform::useGeometrySensors = false` so `ScreenManager` does not attempt to create
  layer-shell sensor windows. Supply panel exclusive zones through `Platform::panels` (`PhosphorScreens::IPanelSource`)
  and/or push authoritative per-output work areas directly via `ScreenManager::setCompositorAvailableGeometry()`.

## Design notes

- **Everything is under `phosphor-works`.** The data that the apps share is in common trees in each XDG data root:
  `phosphor-works/layouts`, `/algorithms`, `/scrolling-templates`, `/curves`, `/profiles`, and the motion,
  decoration and overlay sets. Every shader family is under `phosphor-works/shaders/` (`animations`, `overlays`,
  `pointer`, `presets`, and the surface packs in `surface`, which the host names). The runtime's translations are in
  `share/phosphor-works/translations`. What belongs to one app is in its folder, `phosphor-works/<app>`: config
  files (`~/.config/phosphor-works/<app>/config.json`), state (workspaces) and cache.
- **No default directory name.** If code reads the app directory name before a host sets it, the process aborts. It
  does not give out a path that every app shares.
- **The history of a config file is the host's.** The runtime declares the keys of the config file, and the host
  keeps the migration steps from each older shape of it. The host runs them with `PhosphorConfig::MigrationRunner`
  against `ConfigKeys::versionKey()`. A host's migration scratch data goes in a root key that starts with an
  underscore, which a save keeps.
- **Install the extension first.** A store built without the extension deletes the host's keys as undeclared on its
  next save. Thus the host installs the extension before the first `Settings`.
- **Logging** is under `phosphor.engineruntime.*`: `.config` for the model, `.core`, `.daemon` and its `.overlay` and
  `.shortcuts`, and `.dbus.*` for the services, by the interface that each one serves.

## Dependencies

| Dependency | Why |
| --- | --- |
| Qt Core, Gui, Qml and Quick | The runtime and its overlays |
| PhosphorPaths | Where the config and data live, named by the host's `PhosphorPaths::setAppDirectoryName` |
| PhosphorConfig | The store |
| PhosphorFsLoader | Privately, the watch of the settings files and the message about a mistake |
| PhosphorAnimation | Motion profiles |
| PhosphorSurface and PhosphorRegistry | Decoration and overlay trees |
| PhosphorRules | Per-mode disable rules |
| PhosphorZones, PhosphorScreens, PhosphorEngine and the three engines' settings interfaces, PhosphorTiles, PhosphorShaders, PhosphorCompositor, PhosphorIdentity, PhosphorLayoutApi and PhosphorProtocol | Their types are in the settings |
| PhosphorGeometry, PhosphorPlacement, PhosphorWorkspaces and PhosphorAudio | The core |
| PhosphorContextResolver and PhosphorShortcuts | Tracking, drag and the shortcuts |
| PhosphorLayer, PhosphorShellPatterns, PhosphorOverlay, and privately PhosphorSurfaces, PhosphorRendering and PhosphorZoneRendering | The overlays |
| PhosphorSurfaceQuick | The shader warm-up of the hub |

At run time, the overlay QML also imports org.phosphor.zonerendering, org.phosphor.animation, org.phosphor.surface, and
Phosphor.Components and Phosphor.Design (phosphor-components). The host process provides them.

The overlays follow the color scheme that the shell of the desktop publishes, and else the palette of the application
(`QGuiApplication::palette()`). A host whose platform theme does not set that palette sets it, and changes it when its
scheme changes. The overlays then change with it, also while they are open.
