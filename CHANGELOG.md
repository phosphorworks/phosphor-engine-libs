<!-- SPDX-FileCopyrightText: 2026 Phosphor Works Team -->
<!-- SPDX-License-Identifier: LGPL-2.1-or-later -->

# Changelog

This file records each release of phosphor-engine-libs, the placement engine libraries: zones, tiles, scrolling and snapping.

The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/). The versions follow
[Semantic Versioning](https://semver.org/spec/v2.0.0.html), as the phosphor-works conventions say.

## [Unreleased]

### Added

- `phosphor-placement-settings`: the dialog of a pack has the button "Delete pack" when the pack is one that the user
  added. The folder of the pack goes to the trash, and nothing is deleted for good. A setting or a rule that uses the
  pack goes on with "None", and a chain goes on with its other packs. These changes wait for Apply. When an included
  pack has the same id, the settings go on with that pack. The settings of another program that uses the same packs do
  not change. ([workspace#481](https://github.com/phosphorworks/workspace/issues/481))
- `phosphor-placement-settings`, `phosphor-engine-runtime`: the page `library` shows the effects, the decorations, the
  overlays, the curves and the sets in one place, with a tab for each. The dialog of a pack shows its preview and its
  parameters, and it saves the values as a preset. A set holds the animations, the decorations and the overlays
  together. The set files of the earlier versions show as sets with one part, and they stay where they are. The
  extension point `library/tabs` takes more tabs. `ConfigDefaults::userLibrarySetsSubdir()` gives the folder of the new
  set files. ([workspace#57](https://github.com/phosphorworks/workspace/issues/57))
- `phosphor-scroll-engine`: `ScrollStripPlacedTile::overflows` is true for a tile that the stack of its column pushes
  past the screen. The engine shows no part of such a tile, also when its column is in view. A host that draws the whole
  strip can leave it out. The new field changes the size of the struct. Programs that use the library need a rebuild.
- `phosphor-placement-ipc`, `phosphor-engine-runtime`: a window on a monitor that is off has the new state `waiting` in
  `placement.windows()`, with the ID of that monitor as `screen`. Before, a window without a zone was on another monitor
  in the list, and the windows of tiling and scrolling were not in it. A host gives the monitor with
  `WindowTracker::setWaitingScreenResolver()` and the signal `waitingWindowsChanged()`. Without them, nothing changes.
  The version of the contract is 1.5. Programs that use the libraries need a rebuild.
- `phosphor-engine-runtime`: `ConfigMigrationHost::configFilePath` names the config file that the installed migration
  host owns. `configMigrationHostConfigFilePath()` returns that path, or `ConfigDefaults::configFilePath()` when null.
  `isMigrationHostConfigPath()` compares a path against it after resolving symbolic links component by component. A
  neutral settings host applies `conversionIsDue`, schema versions, and host migration hooks only to the migration
  host's config file. Adding this field changes the size and layout of `ConfigMigrationHost`, which breaks the ABI.
  Rebuild consumers against the new header.
- `phosphor-engine-runtime`: a two-argument overload of `createConfigBackend()` takes an optional schema version. The
  backend stamps and checks that version instead of the process-wide `configSchemaVersion()`.
  `Settings::configSchemaVersion()` returns the backend's effective schema version.
  `Settings::usesConfigMigrationHost()` reports whether the instance edits the installed migration host's config.
  ([workspace#26](https://github.com/phosphorworks/workspace/issues/26))
- `phosphor-workspaces`: `VirtualDesktopManager::isAwaitingFirstList()` tells that the first list of the desktops is not
  there yet after `init()` and `start()`. `firstListSettled()` tells that it came, or that the manager gave it up.
  Programs that use the library need a rebuild.
- `phosphor-scroll-engine`: `ScrollEngine::isInColumnMaximizedToEdges()` tells if the column of a window is maximized,
  also when the column holds several windows. `isMaximizedToEdges()` is false for those.
- `phosphor-zones`, `phosphor-engine-runtime`: `EngineRuntime::setSaveRetryInterval()` tries a save of the rules, the
  layouts or the settings again when another program held the lock of the file. Until then the change stays in memory,
  also through a reload of the files, unless another program deletes the file of the layout. The stop of the engine
  tries the waiting saves once more. It is off by default. `LayoutRegistry::setRetryInterval()` and
  `Settings::setRetryInterval()` do the same for one of them, and `LayoutRegistry::savePending()` tries the layouts at
  once. `LayoutSettingsStore::mergeChanges()` gives the settings that such a save writes.
- `phosphor-engine-runtime`: `ConfigMigrationHost::conversionIsDue` tells that the program could not convert older settings
  yet. Until then, no save writes the settings, the rules, the layouts or the quick layouts, so the next start tries
  again.
- `phosphor-engine`: `WindowPlacementStore::takeForReopen()` takes the desktops and activities of the new window, and
  `DesktopSpan::orOnly()` gives those of one desktop when none are known.
- `phosphor-engine`: `IPlacementEngine::focusReported()` tells each engine which window got the focus, also when another
  engine has the screen. `windowFocused()` still goes to one engine only.
- `phosphor-engine-runtime`: `OverlayService::setAnimationsEnabled()` turns the animations of the overlays on or off
  without a change of the setting. The next change of the setting wins again.
- `phosphor-engine`, `phosphor-snap-engine`, `phosphor-tile-engine`, `phosphor-scroll-engine`,
  `phosphor-engine-runtime`: the places of a window on a monitor that goes away wait for it over a restart of the
  program. They wait too when the monitor goes away while the program does not run. A window that comes back to the
  monitor gets them. They end when the user moves the window, and on each desktop that the window leaves.
  - The record of a window has the optional key `waiting` with them (`WindowPlacement::waiting`). An older program
    ignores it. A damaged value costs only these places.
  - `IPlacementEngine::parkedPlaces()` and `IPlacementEngine::restoreParked()` read and write the park of an engine.
  - `ScrollEngine::serializeStripState()` also gives the strips of a monitor that is away.
  - `PlacementEngineBase::forgetRecordedUserFloats()` is public.
  - Programs that use these libraries need a rebuild.
- `phosphor-engine`, `phosphor-tile-engine`: `IPlacementEngine::heldTile()` gives the place that the last layout keeps
  for the window that the user holds.
- `phosphor-engine`, `phosphor-placement`: `IWindowTrackingService::recordPlace()` writes the place of a window in one
  context to its record. `recordPlacement()` writes what an engine captured of a window.
- `phosphor-engine`: `IPlacementEngine::takeRecordedPlaces()` lets an engine take the recorded places of a window before
  a move. A host calls it before `reconcileWindowMemberships()`.
- `phosphor-engine-runtime`: `EngineRuntime::settingsFileMistake()` gives the text of a message for each faulty save of
  `config.json` and `rules.json`, and for a `layout-settings.json` that is empty, too large or no JSON. A wrong rule
  keeps its version from before, or does not count when it has none, and stays in the file. All other rules count. The
  text has the file and the reason, and the host shows it. `setFileMessagesHeld()` lets it wait, for example while the
  session is locked. `configMistakes()` finds the wrong entries of the declared keys in a settings file, and
  `withoutConfigMistakes()` corrects them for the migration of an old version. `Settings::withoutFileMistakes()` also
  corrects the settings of one screen and the splits of a screen.
  ([workspace#251](https://github.com/phosphorworks/workspace/issues/251))
- `phosphor-engine-runtime`: `WindowTracker::endOpenRouting()` tells that the host placed a new window by the rules. The
  rules then send the window to no other monitor or desktop when a tiling engine takes it later, for example when it
  leaves fullscreen.
- `phosphor-scroll-engine`: `ScrollEngine::stripTilesForDesktop()` gives each tile of a strip at its place on the strip,
  also for a tile outside the screen and for a desktop that is not in view. A host can draw a picture of a whole desktop
  with it. The host can name the windows, such as minimized ones, that leave the strip when the desktop comes into view.
- `phosphor-engine`, `phosphor-tile-engine`: a tiling desktop that is not in view is laid out again after a change there,
  so its windows have their size before the desktop shows. The frames come with `hiddenWindowsTileRequested()`, once for
  each pass of the event loop. The engine does this only when the host has set a function with
  `PlacementEngineBase::setHiddenLeftOutProvider()`. Without it, nothing changes for the host. The function names the
  windows that lose their place at the switch, such as minimized ones, and the host calls `queueHiddenLayout()` when
  these windows change. The state of the desktop stays as it is, and the switch still lays it out.
- `phosphor-placement`: `WindowTrackingService::buildOccupiedZoneSetWithout()` gives the occupied zones of a desktop as if
  some windows had no zone. A host names the minimized windows of a desktop that is not in view.
- `LayoutRegistry::assignsMode()` tells whether a rule or an assignment gives a context its engine mode. It is false when
  the mode comes from the default. A shell can so keep the choice of a monitor that comes on.
- `phosphor-engine`, `phosphor-placement`, `phosphor-engine-runtime`: `isSuspendedPlace()` says whether a window floats in
  one context of an engine only because it was minimized there.
- `phosphor-engine`: `PlacementEngineBase::pinnedStateMoved()` tells that the state of a screen, which sticky windows kept
  on one desktop, belongs to another desktop now.
- `phosphor-engine`: `PlacementEngineBase::pinnedStateCopied()` tells that another desktop got a copy of the state that
  sticky windows kept on one desktop, with the windows that are there.
- `phosphor-zones`, `phosphor-engine-runtime`: `LayoutComputeService::isIdle()` and `EngineRuntime::isLayoutComputeIdle()`
  say whether each layout that was asked for is computed.
- `phosphor-placement-ipc`: `assignments.choose(screen, desktop, activity, mode, layout)` gives one desktop the mode
  that the user picks in a shell, as `chooseMode()` does. The detail of a refusal has the same `reason`. The minor
  version of the interface is 3. `placement.toggleTiling` turns a desktop on that is off. Its error now has
  the `reason` `screen_off`, `activity_off`, `mode_rule` or `not_saved` for these cases, and `mode_disabled` only when
  the other mode is off for all screens. ([workspace#200](https://github.com/phosphorworks/workspace/issues/200))
- `phosphor-engine-runtime`: `chooseMode()` gives one desktop the mode that the user picks
  in a shell, and turns the placement on there. It removes the entries of this desktop from the "off" lists of all
  modes. An entry for the whole screen or the activity stays, and the result then names it (`screen_off` or
  `activity_off`). It is `mode_off` for a mode that is off for all screens, and `mode_rule` when a rule of the user with
  a higher priority sets another mode. A save of the settings still leaves the lists alone.
  The mode and the lists are one write, so a refused write changes nothing. A client gets one `screenLayoutChanged` for
  each screen and desktop that the choice changes, also for the parts of a split monitor. It gets none when the choice
  writes nothing. The lock of a layout does not stop a choice of only the mode, and the layouts of all modes stay.
  The result is `no_layout` for tiling when the desktop has no algorithm and gets no default one. The assignment is
  saved then, but the desktop snaps until it gets an algorithm. `applyAssignmentChangesFor()` can leave out the message
  of the engine for this case, so that the caller tells it.
  `IZoneVisualizationSettings` has the new `removeDisabledDesktops()`, which each settings class of a host implements.
- `phosphor-engine-runtime`, `phosphor-placement-ipc`: `getScreenStates` and `assignments.states` have
  `activeAlgorithmId`, the algorithm that tiles. It is empty when nothing tiles. A change of it sends
  `assignments.changed`.
- `phosphor-engine-runtime`: the key for the next mode turns a desktop on that is off. Before, it only showed the reason.
  A screen or an activity that is off stays off, and the key shows the reason. The mode is then saved, also with
  "This session only". When a rule of the user sets the mode, the key shows that and saves nothing.
- `phosphor-engine`: `EngineSlot::userFloat` marks a float that the user made in a tiling engine. A window that floated
  and never moved now floats again when its application opens it again or after a restart. Before, it opened as a tile,
  because the saved float had no position. `WindowPlacement::hasPlacedContent()` says whether a record places a
  window by itself.
- `phosphor-placement-settings`: the module calls `ApplicationController::notifyFilesWritten()` after each action that
  writes files outside a save: the restore of the defaults, the import of settings, a new, copied, imported or removed
  tiling script, the overwrite of the rules, and a change of a layout while no engine is on the bus. A host whose engine
  does not watch its files can then reload them.
- `phosphor-placement-ipc`: the schema of each target has the type of each result field, the allowed values, the ranges
  and the units of the arguments, and tells which functions save. `assignments.resolve` has `enabled`, which is false
  where nothing places windows because the user turned the placement off for the screen, the desktop or the activity.
  The event `assignments.changed` also comes when the user turns the last mode off, because `layoutsAvailable` changes
  then.
  ([workspace#200](https://github.com/phosphorworks/workspace/issues/200))
- `phosphor-placement-ipc`: the event `screens.changed` also comes when the compositor tells the scale of a screen and no
  pixel size is known, because `pixelSize` comes from the scale then.
- `phosphor-engine-runtime`: `LayoutService::isPlacementOff()` is public.
- `phosphor-placement-ipc`: new library for the placement engine on a `phosphor-ipc` socket. `PhosphorPlacementIpc` has
  the names of the socket, the targets, the events and the capabilities, and the data types with their JSON form.
  `PhosphorPlacementIpcHost` has `PlacementIpcHost`, which gives the routers of a host the targets `placement`,
  `screens` and `desktops`.
  ([workspace#200](https://github.com/phosphorworks/workspace/issues/200))
- `phosphor-placement-ipc`: the target `placement` gives the windows, the zones, the tiles and the shortcuts. It sends
  an event when the windows, the focus, the tiles or the shortcuts change. The new target `strip` gives the strip of a
  screen that scrolls. `placement.status()` has `revision`, the number of the last event of the windows.
  ([workspace#200](https://github.com/phosphorworks/workspace/issues/200))
- `phosphor-placement-ipc`: the new targets `layouts`, `assignments` and `rules` give the layouts, the mode and the
  layout of each screen, and the rules. Each one has an event for its changes.
  ([workspace#200](https://github.com/phosphorworks/workspace/issues/200))
- `phosphor-placement-ipc`: the targets `placement` and `strip` have the actions for windows, zones, tiles and columns.
  The new target `overlay` shows and highlights zones. The new target `daemon` ends the program and gives its support
  report, when the host sets `HostOptions::quit` or `HostOptions::supportReport`. `Names.h` has the errors of
  the targets (`Error`) and the capabilities `supportReport` and `quit`.
  ([workspace#200](https://github.com/phosphorworks/workspace/issues/200))
- `phosphor-placement-ipc`: the target `assignments` has `apply`, `setSlots` and `applySlot`, and the target `rules` has
  `save`, `setEnabled` and `remove`. Each one checks all its values before it changes anything, and a file that cannot
  be written leaves the engine as it was. `Names.h` has the error `EMPTY_SLOT`.
  ([workspace#200](https://github.com/phosphorworks/workspace/issues/200))
- `phosphor-placement-ipc`: the new target `settings` reads and changes the settings of the engine. A call changes all its
  values or none. A preview shows values that are in no file. The event `applied` has the SHA-256 of the file that the engine read,
  and the keys with a value that is not in effect. `Names.h` has the errors `NO_KEY` and `NO_COMPOSITOR`.
  ([workspace#200](https://github.com/phosphorworks/workspace/issues/200))
- `phosphor-placement-ipc`: the new target `bridge` is for a compositor in another process, when the host has the mode
  `ExternalBridge`. `IpcPlacementTransport`, in the new library `PhosphorPlacementIpcBridge`, is the
  `IPlacementTransport` of the compositor. The host gives `HostOptions::isCompositor` and
  `HostOptions::descriptorSocket`, and `CompositorProcess.h` has the check of the process. `BridgeValues.h` has the JSON
  form of each type of `phosphor-protocol`. `Names.h` has the errors `NOT_COMPOSITOR` and `VERSION`, and the capability
  `bridge`.
  ([workspace#200](https://github.com/phosphorworks/workspace/issues/200))
- `phosphor-engine-runtime`: add `EnginePlacementTransport::call()` and `observeSignal()`, and
  `EngineRuntime::compositorDisconnected()`.
  ([workspace#200](https://github.com/phosphorworks/workspace/issues/200))
- `phosphor-engine-runtime`: add `Settings::changeTogether()`, `preview()`, `endPreview()`, `hasPreview()`, `readDefaults()`
  and `lastReadFile()`, and the signal `Settings::configFileRead()`. Add `SettingsService::changeSettings()`,
  `previewSettings()`, `endSettingsPreview()`, `hasSettingsPreview()`, `settingInfos()` and `settingsFile()`. Add
  `EngineRuntime::hasCompositor()`.
  ([workspace#200](https://github.com/phosphorworks/workspace/issues/200))
- `phosphor-zones`: `LayoutRegistry::AssignmentUpdate::isCleared` clears an assignment in the batch of
  `saveAssignmentEntries()`. `setSessionAssignmentEntries()` takes the same batch for this session only.
  `rereadQuickLayoutsAfterFailure()` reads a repaired `quicklayouts.json` before a write.
  ([workspace#200](https://github.com/phosphorworks/workspace/issues/200))
- `phosphor-engine-runtime`: add `LayoutService::applyAssignmentUpdates()`, `RuleService::rulesForEdit()` and
  `RuleService::commitRules()`.
  ([workspace#200](https://github.com/phosphorworks/workspace/issues/200))
- `phosphor-placement-ipc`: the target `layouts` has `save`, `setFlags`, `duplicate`, `remove`, `importFile`,
  `exportFile` and `edit`. All but `setFlags` also take scrolling templates, and `save` takes the settings of an
  algorithm. `Names.h` has the errors `READ_ONLY`, `FILE_ERROR` and `NO_EDITOR`, and the capability `editor`.
  ([workspace#200](https://github.com/phosphorworks/workspace/issues/200))
- `phosphor-zones`: `LayoutRegistry::addSavedLayout()` and `changeLayout()` write the files first, and change nothing
  when a file is not written. `setLayoutFlags()` changes the switches of a layout with one save. `importLayoutJson()`
  imports the content of a file. `readJsonFile()` and `writeJsonFile()` are for the files that a user names.
  `purgeLayoutIdFromAssignments()` tells whether the files are written, and `assignmentSource()` tells which screen has
  the assignment. `duplicateLayout()` takes the name of the copy, and `ScrollingTemplateStore::removeTemplate()` takes
  a function that can still refuse the removal.
  ([workspace#200](https://github.com/phosphorworks/workspace/issues/200))
- `phosphor-engine-runtime`: add `LayoutService::importLayoutJson()`, `setLayoutFlags()` and `hasHostApps()`.
  `exportLayout()` also exports a scrolling template. `updateLayout()` takes the description, the zone numbers, the
  order, the limits of the aspect ratio and the two switches too, when the client gives them.
  ([workspace#200](https://github.com/phosphorworks/workspace/issues/200))
- `phosphor-zones`: add `LayoutRegistry::hasEnabledAssignment()`.
  ([workspace#200](https://github.com/phosphorworks/workspace/issues/200))
- `phosphor-engine-runtime`: add `DragResolver::hasDropProxy()`.
  ([workspace#200](https://github.com/phosphorworks/workspace/issues/200))
- `phosphor-zones`: add `LayoutRegistry::screenAssignments()`, `sessionAssignments()` and `assignmentSource()`, which
  tells whether an assignment is saved, for this session or a default.
  ([workspace#200](https://github.com/phosphorworks/workspace/issues/200))
- `phosphor-engine-runtime`: add `WindowTracker::openWindows()`, the rows of `getWindowStatesForDesktop()` for every
  desktop at once.
  ([workspace#200](https://github.com/phosphorworks/workspace/issues/200))
- `phosphor-engine-runtime`: add `EngineRuntime::focusedScreenId()`, the screen with the focus, and
  `Settings::saveVirtualScreenConfig()`, which applies a split only after the file is written.
  ([workspace#200](https://github.com/phosphorworks/workspace/issues/200))
- `phosphor-engine-runtime`, `phosphor-zones`, `phosphor-tiles`: `EngineRuntime::setFileReloadEnabled` turns the reload
  of a file that another program changed off and on. It is for the settings, the rules, the layouts, the quick slots,
  the layout settings, the scrolling templates and the scripts of tiling algorithms. When it goes on again, the runtime
  reads what changed meanwhile. It is on by default. A write of the runtime can still take the changes of others in
  the settings and the layout settings. When the identifier of a screen or the number of a desktop changes, it also
  changes in the rules and layouts of others that wait. `EngineRuntime::reloadChangedFiles` reads the files at once,
  also while the reload is off. For this, `LayoutRegistry`, `ScrollingTemplateStore` and `ScriptedAlgorithmLoader`
  have `setReloadHeld`, and the first two have `reloadChangedFiles`.
- `phosphor-engine-runtime`: on a host that draws a blur behind the overlays, the shortcut sheet, the layout picker, the
  zone selector, the on-screen displays and the picture of the layout in a zone are glass, as in the design system.
  Such a host sets `backdropBlurred` of each card to true. On every other host they stay solid. This needs a
  `phosphor-components` with `PopupFrame.backdropRadius`.
- `phosphor-engine-runtime`: `SettingsService::removeSettings` takes the settings that a host does not apply out of the
  service. A write to one of them is refused, as a write to an unknown key.
- `phosphor-engine-runtime`, `phosphor-placement-settings`: `PlacementSettingsHost::appliesWindowAppearance`. A host that
  draws its own window decorations sets it to false, and the General page of the decorations then hides the cards for
  the borders, the opacity and tint, the title bars with the focus fade, and the window filter. A new decoration pack
  then takes no values from them. It is true by default.
- `phosphor-engine-runtime`: `IWorkspaceHost::runsOwnDynamicWorkspaces`. A host that adds and removes desktops itself
  answers true, and a renumber then leaves the window rules as they are. It is false by default.
- `phosphor-placement`: `WindowTrackingService::resizeFreeGeometry` gives each free geometry on a window's record a new
  size and keeps its top-left corner.
- `phosphor-engine-runtime`: the compositor-only Snap verb `windowResizedItselfInZone`. The
  compositor reports the size that the client of a window in a zone gave itself, and that size becomes the free size
  of the window.
- `phosphor-scroll-engine`: `ScrollEngine::columnCount` gives the number of columns that take a place on the strip of a
  screen. A column whose tiles are all minimized takes none.
- `phosphor-engine-runtime`: `StripZones::numberMapsForTiles` takes the column count as a second argument.
- `phosphor-placement-settings`: `ScreenAssignments::layoutsInUse` gives the library cards that a screen runs. Each card
  comes with the labels of its screens. A screen where placement is off in the mode of the page, on its monitor, its
  current desktop or its current activity, runs no card. The library pages get the screen assignments as the
  `assignments` part.
- `phosphor-scroll-engine`: `ScrollVisibleTile::tileNumber` and `tileCount` give the place of a tile among the shown
  tiles of its column, and the number of those tiles. `ScrollVisibleTile::columnNumber` gives the place of its column
  among the columns that `columnCount` counts, and `groupColumnNumber` gives that place for the first column of its
  linked group.
- `phosphor-engine-runtime`: `getScreenStates` gives `activeScrollingTemplateId`, the template that the strip of each
  screen runs, with the default template in force when the screen names none.
- `phosphor-engine-runtime`: `DmabufThumbnailResult`, the answer to a dma-buf thumbnail:
  `Accepted`, `Refused` or `NotReady`. The overlay service answers `NotReady` while
  `ISurfacePresentationHost::thumbnailImportReady` is false, which is when the host does not know yet whether it can
  import. That function is true by default. The Overlay verb `setWindowThumbnailDmabuf` gives `NotReady` as a second
  answer, `notReady`. A caller that reads only the first answer sees a refusal.
- `phosphor-tile-engine`: `AutotileEngine::setLiveMinSizeReports()`. A host that reports each change of a minimum size
  at once turns it on. A window that returns to the tiles then keeps its minimum. The default drops the minimum on the
  return, as before. `phosphor-engine-runtime` sets it from `EngineRuntime::Platform::liveMinSizeReports`.
- `phosphor-tile-engine`: `OverflowManager` keeps the tiling contexts (`TilingStateKey`) of each overflow mark:
  `markOverflow()` takes a context, `isOverflowIn()` and `clearOverflowIn()` work on one context, and
  `renameScreen()`, `moveContext()` and `dropContexts()` follow the states. A mark on another screen drops the
  contexts of the old screen, and `clearOverflowIn()` leaves a mark on another screen alone.
  `AutotileEngine::overflowMarks()` gives read access to the marks. The engine clears a mark in one context only.
  These events each clear the mark of their own context: a float toggle, a minimize, a desktop that the window leaves,
  a focus move to another desktop and a drag to another screen.
- `phosphor-placement`: an overload of `WindowTrackingService::recordFloatingClose` that marks the float of the
  owning engine's slot `EngineSlot::engineDecided`.
- `phosphor-zones`: `LayoutRegistry` and `ScrollingTemplateStore` watch `quicklayouts.json`, `layout-settings.json`,
  `layouts/*.json`, and `scrolling-templates/*.json` for external edits. They lock writes with
  `PhosphorFsLoader::FileLock`, merge concurrent sidecar edits across writers, and preserve loaded entries across
  transient unreadable files.
- `phosphor-engine-runtime`: `EngineRuntime` watches `config.json` with `PhosphorFsLoader::WatchedFileSet` and reloads
  external edits through `Settings::reloadPreservingLocalEdits()`. A reload that arrives during a screen rename waits
  until `Settings::endScreenRename()` finishes. `Settings` adds `isScreenRenaming()`, `adoptExternalChanges()`, and
  `screenRenameFinished()`.
- `phosphor-placement-settings`: `RuleController` accepts a `PhosphorRules::RuleStore*` to read and persist `rules.json`
  directly through locked, three-way-merged writes.

### Changed

- `phosphor-placement-settings`: a set keeps the name of an effect or an overlay that is not installed, as the settings
  file does. The look comes back with the pack. Before, a set with such a name could not be used or imported.
  A set of animations also replaces all of the effect of an event. Before, a preset that the user picked later stayed.
  ([workspace#455](https://github.com/phosphorworks/workspace/issues/455))
- `phosphor-placement-settings`: the pages `animations-transitions` and `animations-motion` show the values for all events
  of a tab at the top, and each event as a closed row below. A row tells if the event has the same values, or it names its
  own curve, duration and shader pack. It opens to change them, and each own value has a reset button. The extension point
  `focused-event` is now below the events. Both pages also mark, reset and discard the values that the settings file has
  for `global` and `window`. An event has no live preview there any more: the Library has the preview of each pack. The
  messages about values from other events are gone, and the two buttons that removed the values of all events below a group
  are gone with them. ([workspace#438](https://github.com/phosphorworks/workspace/issues/438))
- `phosphor-placement-ipc`: the description of each query without an event of its own names the event that covers it, or
  tells the reason why there is none. ([workspace#199](https://github.com/phosphorworks/workspace/issues/199))
- `phosphor-placement-ipc`: while the session is locked, the answers of `placement.windows` and `placement.window` have no
  `title`. Before, they had an empty one. The table marks the field as private, so the reference tells it too.
- `phosphor-placement-ipc`: when another program holds the lock of the file, `WRITE_FAILED` of the rules, the assignments
  and `placement.toggleTiling` says so and names the file, as `config.set` of the host does. Another reason keeps its
  text.
  `RuleService::fileInUse()` and `LayoutRegistry::quickLayoutsFileInUse()` tell the same to a program.
  Programs that use the library need a rebuild.
- `phosphor-engine`, `phosphor-snap-engine`, `phosphor-engine-runtime`: a window that comes from tiling or scrolling and
  was never in a zone of snapping counts as a new window there. Where new windows get a free zone by themselves
  (`autoAssignAllLayouts` or the option of the layout), it gets the first free zone. That holds for a change of the
  mode, when the window opens again, and after a restart. Before, it stayed out of the zones.
  A window that the user floated stays as it was. A zone rule and the zones that windows had before go first. When no
  zone is free, the last used zone and the overflow setting count as for a new window. A change of the mode sends no
  window to another desktop or monitor. A window that snapping floated by itself counts as new at a change of the mode.
  When it opens again or after a restart, it floats as before. A window with a place on a monitor that is away does not
  count as new at a change of the mode or when it comes from tiling after a restart.
  After a restart, a new window takes no zone that the record gives to another open window.
  `SnapEngine::calculateSnapForNewcomer()`, `WindowPlacement::isNewToSnapping()` and
  `WindowPlacement::isUserFloatInTiling()` are new. `calculateSnapToEmptyZone()` has a new last parameter, `reserved`.
  Programs that use these libraries need a rebuild.
- `phosphor-engine-runtime`: `WindowTracker::applyOpenScreenRouting()` has a new last parameter, `isNewWindow`. Programs
  that use the library need a rebuild.
- `phosphor-engine`, `phosphor-tile-engine`, `phosphor-scroll-engine`: on a desktop that is new to a window, only its
  state in the same mode counts. A window that floats on each of its desktops in tiling floats there too. Before, a zone
  or a tile in another mode gave it a tile.
- `phosphor-engine`, `phosphor-snap-engine`, `phosphor-tile-engine`, `phosphor-scroll-engine`,
  `phosphor-engine-runtime`: tiling and scrolling start from the state in snapping when they have no state of the
  window on any desktop yet. A window that the user floated with a key, a menu or a command starts as a float. A window
  that was only dragged out of a zone, or that opened without one, starts as a tile. After that, each mode keeps its own
  state. Before, each window that floated in snapping started as a tile.
  - The record of a window has the optional key `unchosen` in `placeByDesktop`, and in the snapping slot when places
    ended. An older program ignores it.
  - An older record does not tell who made a float. A float of snapping with a saved zone counts as one of the user, and
    one without a saved zone starts as a tile.
  - A float in tiling or scrolling no longer takes the zone to which a float of snapping on that desktop goes back.
  - `SnapEngine::isUserFloat()` and `WindowTracker::isUnchosenFloat()` tell who made a float.
- `phosphor-snap-engine`: `SnapEngine::ShouldRestorePredicate` gets the activity as a third argument. The engine asks it
  for activities out of view too. `resolveCrossDesktopZone()` gets the activity of the layout as an optional argument.
- `phosphor-engine-runtime`: a wrong value in `config.json` keeps the value from before, or the default at the start.
  Before, it took the default or the nearest limit, and the next save removed it from the file. Now the entry stays in
  the file until the user corrects it or changes that setting in a program. The settings of one screen and the splits
  of a screen do the same.
  ([workspace#251](https://github.com/phosphorworks/workspace/issues/251))
- `phosphor-tile-engine`, `phosphor-scroll-engine`: a window that floats on one desktop and has a tile on another gets a
  tile on a desktop that is new to it. Before, it floated there. A window that floats on every desktop where it is still
  floats on a new one.
- **Breaking.** `phosphor-engine-runtime`: `ControlService::toggleAutotileForScreen()` returns the reason when the
  screen does not get the other mode, as a `std::expected`. The handler of `setModeToggleHandler()` returns it too, so a
  handler that returned nothing needs `return {};`. The function is no longer a slot, so it cannot be called by its
  name. The fault `NoLayout` is new in `LayoutService::ModeChoiceFault`.
- `phosphor-engine-runtime`: the key for the next mode shows "No layout for this mode" when tiling has no algorithm.
  Before, it showed "No layout assigned". It shows the same text when a layout cannot be applied, which only the log
  had. A screen that scrolls and gets tiling without an algorithm puts its snapped windows in the zones of
  its layout in effect.
- `phosphor-engine-runtime`: `getScreenStates` and `getModeForScreenDesktop` give the mode -1, off, where the user turned
  the placement off for a monitor, a desktop or an activity, and no mode runs there. Before, they gave the mode of the
  assignment, so a shell showed the wrong mode. `getScreenStates` gives that one as `assignedMode`.
- `phosphor-placement-ipc`: the `mode` of `assignments.states()` is `off` (`Mode::Off`) in that case, and
  `ScreenStateInfo::assignedMode` is the mode of the assignment.
- `phosphor-placement-ipc`: `compositorAt()` still recognizes the KWin wrapper when an update replaces its
  program. ([workspace#200](https://github.com/phosphorworks/workspace/issues/200))
- The build needs CMake 3.24 or later. Before, it needed 3.23. The tests build `phosphor-design`, which asks for it.
- `phosphor-engine-runtime`: the zones in a preview of an algorithm keep their IDs from one
  `LayoutService::getLayout()` to the next.
  ([workspace#200](https://github.com/phosphorworks/workspace/issues/200))
- **Breaking:** `phosphor-engine-runtime`: `setDisabledMonitors()`, `setDisabledDesktops()` and
  `setDisabledActivities()` of the settings interfaces return whether the list was written.
  `SettingsService::setSetting()` passes this on for the keys of these lists.
  ([workspace#198](https://github.com/phosphorworks/workspace/issues/198))
- The libraries need phosphor-libs dfc77c22. A save of `rules.json` or `config.json` now takes a lock and keeps the
  changes of another process. A `rules.json` that has an error or became empty is no longer overwritten. The rules in
  memory stay in effect, and a save fails until the file is correct.
  ([workspace#198](https://github.com/phosphorworks/workspace/issues/198))
- The strong weight of a text is 600 in place of 700, as in Phosphor.Design. It is the new default of the numbers of the
  zones (`labelFontWeight`) and of the labels of the tabs (`scrollingTabIndicatorFontWeight`). A saved
  weight stays. The settings did not save the weight 700, because it was the default. A user who wants it must select it
  again.
- `phosphor-engine-runtime`: the shortcut list underlines the text that matches a search, as the palette of the design
  does. Before, that text was bold.
- `phosphor-engine-runtime`: the default tabs of a group are those of the design system. The gap between two tabs is
  4 pixels, not 0. The corner radius is 2 pixels for bars and 6 pixels for chips, not 0, and it follows a change of the
  style as the thickness does. A saved value stays. The old defaults were never saved, so a user who had them gets the
  new values. A user who had already chosen chips gets a radius of 2 pixels, until that user changes the radius or goes
  to bars and back to chips.
- `phosphor-tiles`, `phosphor-tile-engine`: a `TilingState` has a `TuningSource`, the algorithm and the overrides that
  gave its values. `PerScreenConfigResolver::forgetScreen` and `forgetRememberedAlgorithmsForUnknownScreens` are gone,
  because the resolver remembers no algorithm. `applyGlobalAlgorithmChange` takes no argument.
  `StashedScriptState` has `tuning` in place of `algorithmId`. `applyPerScreenConfig` and `clearPerScreenConfig` no
  longer make a state for a screen that has none. `AutotileDefaults::SplitRatioHysteresis` is gone. This breaks the API.
- `phosphor-engine-runtime`: the picture of the layout in a zone has the size of the design system, 132 pixels wide, on a
  card with the color `surface`, not `desktop`.
- `phosphor-engine-runtime`: the names of the shortcuts and of their groups use sentence case, such as "Move window
  left". The names are the source texts of the translations. An app that translates them must change the source texts in
  its catalogs when it moves its pin, or the names show in English.
- `phosphor-engine-runtime`, `phosphor-placement-settings`: the switch `showOsd` (`ShowOsd`) turns all displays on or
  off, in place of the setting `osdStyle` and the enum `OsdStyle`. The library does not read the key `OsdStyle` of an old
  file. A host that has such files moves it to `ShowOsd` in its migration (`ConfigMigrationHost`). `ISystemOsd` and
  `EngineRuntime::setSystemOsd` are gone, because every display is an overlay. This breaks the API.
- `phosphor-engine-runtime`: the overlays use Phosphor.Design in place of Kirigami. A host links the QML modules
  Phosphor.Components and Phosphor.Design (`PhosphorDesignQmlplugin`). The colors follow the scheme that the shell of
  the desktop publishes, and else the palette of the application, both live. The zone colors of the user still apply to
  the zones.
- `phosphor-engine-runtime`: the displays are at the bottom of the screen. The answer to a key is a zone with its
  picture, a level, a state, or one sentence. A key whose result the user sees has no display. The displays and the
  layout cards have no "Manual" or "Dynamic" badge, and a zone shows its number only. In the layout picker, a layout
  for another shape of screen has the shape in a chip after its name, such as "21:9". `buildUnifiedLayoutList` marks each
  manual layout as recommended when the shape of the screen is unknown.
- `phosphor-engine-runtime`: the layout picker and the shortcut list shade the screen behind them, as snap assist does.
- `phosphor-engine-runtime`: a card has a thin border and no shadow by default, as in Phosphor.Design. The shadow
  pack stays available. A list of packs that the user saved does not change. If the user changed only parameters, the
  shadow goes away until the user adds the pack, and the saved parameters then apply again.
- `phosphor-engine-runtime`: the snap assist card shows the name and the icon of the application, or the picture of the
  window. The label font settings apply to the zone numbers only.
- `phosphor-engine-runtime`: the shortcut list shows the actions that have a key, with a list of the modes that are on.
  A search finds the actions of all these modes. `showCheatsheet` and `refreshCheatsheet` take `snappingAvailable`.
  This breaks the API.
- `phosphor-engine-runtime`: `OverlayService::showLayoutOsd` takes no category and no `autoAssign` flag,
  `showScrollingTemplateOsd` takes no id, and `showMessageOsd` takes the place of `showDisabledOsd` and `showInfoOsd`.
  This breaks the API.
- `phosphor-engine`: `SnapAssist::thumbnailBoxPx` takes only the output scale, because the picture of a window has one
  largest size. This breaks the API.
- `phosphor-engine-runtime`: the default look of a zone is the one of the design system: a thin fill in the color of a
  surface, an edge of 1 px in a weak tone of the text, and corners of 14 px. A value that the user saved still
  applies. A zone that gets the window always has an edge in the highlight color. A zone in a picture of a layout is a
  solid tile. In a light scheme the default fill is stronger, so that a dark wallpaper does not make the names hard to
  read. In each scheme, snap assist draws the border of a zone over its fill, as the zone overlay does.
  `IZoneVisualizationSettings` has `inactiveColorRaw` and `borderColorRaw`, which breaks the API.
- The bundled layout "BSP" has the name "Offset Grid", and "Master + Stack" has the name "Main and Stack", also in its
  portrait and ultrawide forms. The ids stay the same.
- `phosphor-scroll-engine`: `ScrollVisibleTile` has four new fields. The struct changes size and member layout, so this
  breaks the ABI. Rebuild consumers against the new header.
- `phosphor-engine-runtime`: `IOverlayService::setWindowThumbnailDmabuf` returns `DmabufThumbnailResult` instead of
  `bool`, and `ISurfacePresentationHost` has the new virtual `thumbnailImportReady`. This breaks the API and the ABI. An
  implementation of `IOverlayService` returns the new type. A presentation host compiles with no source change,
  because `thumbnailImportReady` returns true by default.
- `phosphor-tile-engine`: when the minimum sizes of the tiled windows do not all fit on a screen, the layout tiles fewer
  windows. The tail of the window order floats as overflow, as it does past `maxWindows`. Before, the min-size pass
  squeezed every tile below its minimum, and the windows overlapped at their minimum sizes. Overflow recovery returns
  the windows when a minimum, a close, the screen, the gaps or the algorithm settings open room. It does not return
  them while nothing changed, so the split ratios and the last tiled focus of a memory layout stay. Each desktop and
  activity of a screen keeps its own count. A minimum larger than the area inside the outer gaps does not push the
  windows behind it out. A window with no minimum still keeps a tile of at least 50 px, or the size that the
  algorithm gives it. The engine refuses an unfloat of an overflowed window while the minimums still leave no room,
  as it refuses one past `maxWindows`.
- `phosphor-tile-engine`: `OverflowManager::applyOverflow()` and `recoverIfRoom()` take an optional context (new default
  parameters, an ABI change). `applyOverflow()` marks and returns every window past the tile count, also a window with
  a mark from another context. `recoverIfRoom()` with a context returns only the marks of that context. The engine
  logs a mark at the info level only when the mark is new.
- `phosphor-tile-engine`, `phosphor-engine-runtime`: `OverflowManager`, `AutotileEngine`, `EngineRuntime` and
  `EngineRuntime::Platform` have new members, so they change size and this breaks the ABI. Rebuild a host against the
  new headers.
- `phosphor-engine-runtime`, `phosphor-placement-settings`: audio spectrum capture now uses
  `PhosphorAudio::PipeWireSpectrumProvider` instead of the removed `CavaSpectrumProvider`. `CavaOptions.h` and
  `cavaOptionsFromSettings()` are now `AudioSpectrumOptions.h` and `audioSpectrumOptionsFromSettings()`. This breaks the
  API and the ABI. Rebuild consumers against the new header.
- **Breaking:** `phosphor-zones`, `phosphor-engine-runtime`: `LayoutRegistry`, `LayoutSettingsStore`,
  `ScrollingTemplateStore`, and `EngineRuntime` add watcher and baseline members, which breaks the ABI.
  `LayoutSettingsStore::saveToFile()` is no longer `const` (API and ABI break), `LayoutSettingsStore::loadFromFile()`
  adds an optional `bool* changed = nullptr` parameter (ABI break), and `LayoutRegistry::saveAutotileOverrides()` now
  returns `bool`. Rebuild consumers against the new headers.
- `phosphor-placement-settings`: `SettingsSession::save()`, `SettingsSession::defaults()`,
  `SettingsTransfer::importAll()`, `RuleController::apply()`, and `LayoutStore` flag updates write directly through
  locked, merged stores instead of post-save D-Bus calls. `VirtualScreenStaging::flushToDaemon()`,
  `DaemonDBus::notifyReload()`, and `DaemonDBus::notifyRulesReload()` are gone.
- **Breaking.** `phosphor-scroll-engine`: the focus functions of `ScrollStrip` have the optional parameter `TakesNoFocus`,
  which names the windows that get no focus. This breaks the ABI, so build the users of the library again.

### Fixed

- `phosphor-placement-settings`: a settings program that only loads the placement module now shows the surface packs and
  the previews of the overlay packs. It also keeps each decoration of the config file, and knows the rule actions and
  fields of placement. Before, only a program that registered them itself did. The registrations are in one function,
  `PhosphorEngineRuntime::registerEngineRuntime()`, and the placement session calls it.
  ([workspace#465](https://github.com/phosphorworks/workspace/issues/465))
- `phosphor-placement-settings`: the preview in the dialog of a pack has round corners.
  ([workspace#455](https://github.com/phosphorworks/workspace/issues/455))
- `phosphor-placement-settings`: the first change of a shader parameter on an animation event keeps the other values that
  the event has from the events above it. Before, they went to the defaults of the pack. When all values are again those
  from above, the event follows the events above it again.
  ([workspace#460](https://github.com/phosphorworks/workspace/issues/460))
- `phosphor-placement-settings`: the zoom of the pack `fade` on an overlay or an on-screen display shows the value that
  plays when the event has none of its own. Before, it showed the default of the pack.
  ([workspace#438](https://github.com/phosphorworks/workspace/issues/438))
- `phosphor-pack-validate`: a `usesHighlights` of a surface pack that is not true or false gives a warning, as the other
  flags do. ([workspace#332](https://github.com/phosphorworks/workspace/issues/332))
- `phosphor-placement-settings`: Update preset keeps each value of the preset that you did not change, also when you
  selected the preset after None. Save as new preset keeps these values too. Before, the preset then kept only the
  changed values.
  ([workspace#315](https://github.com/phosphorworks/workspace/issues/315))
- `phosphor-placement-settings`: the step of a slider for a shader parameter fits the range when the pack gives no step.
  Before, it was 0.01 for each range. The number of such a slider keeps its decimals after a drag.
  ([workspace#28](https://github.com/phosphorworks/workspace/issues/28))
- `phosphor-placement-settings`: a change of a shader parameter by less than 0.0001 shows the reset button and goes into
  a new preset. ([workspace#28](https://github.com/phosphorworks/workspace/issues/28))
- `phosphor-placement-settings`: the tooltip of a shader parameter starts with the name when the row cuts it.
  ([workspace#28](https://github.com/phosphorworks/workspace/issues/28))
- `phosphor-placement-settings`: the names of the parameters in the details of a shader pack have more room. The
  sliders are shorter, and the reset button no longer takes its place from the name after a change. With a preview, the
  details are 980 wide instead of 940.
  ([workspace#28](https://github.com/phosphorworks/workspace/issues/28))
- `phosphor-placement-settings`: a row that you drag in a priority list hides the rows below it. Before, their text showed
  through it. The page scrolls when you hold the row at the edge of the view. The keyboard does not move a row during
  the drag. Before, the release could then move the wrong row.
  ([workspace#28](https://github.com/phosphorworks/workspace/issues/28))
- `phosphor-placement-settings`: the focus ring of a row in a priority list is complete. Before, the edge of the list cut
  it, and the row below the pointer could cover it.
  ([workspace#377](https://github.com/phosphorworks/workspace/issues/377))
- `phosphor-placement-settings`: a decoration that inherits shows the visible name of its parent, for example "All
  Windows". Before, it showed the internal name.
  ([workspace#28](https://github.com/phosphorworks/workspace/issues/28))
- `phosphor-placement-settings`: a shortcut field records Shift with a letter. Before, Meta+Shift+T became Meta+T. A
  shortcut of the settings window, such as Ctrl+PgDown, does not run while the field records.
  ([workspace#28](https://github.com/phosphorworks/workspace/issues/28))
- `phosphor-engine-runtime`: `WindowTracker::openWindows()` and `placement.windows()` say that a float on a scrolling
  desktop floats, also when its monitor goes away again before somebody looks at that desktop. Before, they said that it
  does not float.
- `phosphor-engine-runtime`, `phosphor-placement-ipc`: a floating window that snapping keeps no screen for, such as one
  whose monitor went away, has the screen in `placement.windows()` that the center of its frame is on. Before, `screen`
  was empty, the filter for one screen did not find the window, and a move to another monitor sent no `windowsChanged`.
- `phosphor-engine-runtime`: a place that waits for its monitor stays when the window gets other desktops. Before, a zone
  or a float of snapping on that monitor was lost when the window also left the desktop that showed.
- `phosphor-engine-runtime`: a minimized tile gets one place when the mode key ends tiling. Before, a window with a zone
  on another desktop got a second one, so the client had two orders for it.
- `phosphor-engine-runtime`: with automatic zones, a tile gets a zone of the new screen when a split of its monitor
  starts or ends and the new screens snap. Before, the zone named the screen that was gone, and the window could stay
  without one.
- `phosphor-engine-runtime`: when the user gives a window a zone on a monitor that came back, its older places in
  snapping do not wait for that monitor any more. The window keeps the new zone and gets the zones and floats of its
  other desktops back at once. Before, the older zone replaced the new one after a restart or after the monitor went
  away again. On a split monitor, the new zone also stays when a tile of another desktop comes back.
- `phosphor-tile-engine`, `phosphor-scroll-engine`: a tile or a column that waits for its monitor goes on waiting when
  the monitor goes away a second time. Before, it was lost when another window had gone back to the monitor.
- `phosphor-scroll-engine`: a column that did not come back yet keeps its place in the strip when the state is saved,
  and a stacked window its column. Before, it went to the end of the strip after a restart, in a column of its own. A
  linked column that waits stays in its linked group, unless the user changed the group.
- `phosphor-scroll-engine`: the columns of a hidden desktop keep their places when the monitor goes away more than one
  time before somebody shows that desktop. Before, the second absence lost their order, widths and stacks.
- `phosphor-scroll-engine`: a window that floats on several desktops goes back to its own column on each one. Before,
  the desktops shared one remembered column. The float also keeps the minimum size of the window when the window leaves
  its column on another desktop. The column also stays while the desktop has another mode, when the window has a place on
  another desktop. `PerScreenStates` has a second template parameter for it. `ScrollState::floatSlot()`,
  `ScrollState::setFloatSlot()` and `ScrollState::setFloatMinimumSize()` replace `ScrollState::markFloatWithoutSlot()` and
  `ScrollState::isFloatWithoutSlot()`. Programs that use the library need a rebuild.
- `phosphor-tile-engine`, `phosphor-scroll-engine`: a program that ends the float of a window on the desktop that shows
  no longer ends a float of the user on another desktop. In scrolling, a float of the engine now ends on each desktop.
- `phosphor-engine-runtime`: a zone that waits for its layout also waits for its monitor when that goes away, also after
  the window left its other desktops, and while tiling or scrolling holds the window on another desktop.
- `phosphor-zones`, `phosphor-engine-runtime`: a wrong value in `layout-settings.json` or `quicklayouts.json` keeps the
  one from before, or has the default at the start. Before, it reset the setting, so a hidden layout came back, or it
  emptied the slot. The entry stays in the file until the user or a change of the same setting corrects it.
  `EngineRuntime::settingsFileMistake()` tells each of these values, and a `quicklayouts.json` that the runtime cannot
  use. `WrongSetting` has the checks, and `LayoutRegistry::layoutSettingsFileRead()` and `quickLayoutsFileRead()` give
  the wrong values of each read. Programs that use the libraries need a rebuild.
  ([workspace#251](https://github.com/phosphorworks/workspace/issues/251))
- `phosphor-snap-engine`: a window that is only on desktops out of view keeps its zone there after a restart, also when
  such a desktop has another layout at that time. Before, the window got a float on the desktop that showed, and this
  float replaced the zone. A file of a version that did not record each desktop has no such place.
- `phosphor-snap-engine`: a zone on a desktop that does not show also waits for its layout or its mode when the monitor
  comes back first. Before, the window lost that zone.
- `phosphor-engine-runtime`, `phosphor-placement-settings`: `placement` resolves each host's config schema version from
  `HostDescriptor::configVersion` and passes it to `createConfigBackend()`. A foreign host without a declared version
  defaults to `1`. A version-1 host config loads and saves cleanly when a higher-version `ConfigMigrationHost` is
  installed in the same process, in either write order. `SettingsTransfer`, `ProfileStore`, and `SettingsSession` no
  longer apply the migration host's version checks or hooks to another host's config.
  ([workspace#26](https://github.com/phosphorworks/workspace/issues/26))
- `phosphor-engine-runtime`: the rows of the zone selector have room for the names of the layouts at a larger text size.
  Before, the name in the last row of a long list could be cut. `IOverlayService::selectorLabelHeight()` gives the
  height to the code that opens and closes the selector. This new virtual function breaks the ABI.
- `phosphor-engine-runtime`: a program that starts while older settings wait for their conversion does not write
  `session.json` until the conversion ended. When the conversion brings another `session.json`, that file stays for the
  next start. Before, the next save replaced it, and the places of the windows from the last session were lost.
- `phosphor-engine-runtime`: `LayoutService::daemonReady()` waits for the first list of the virtual desktops, or for the
  end of the last try to read it. Before, a host could tell its windows ahead of that list. When a desktop went while the
  program did not run, a window then lost its zone. A host lets its compositor connect only after this signal.
- `phosphor-engine-runtime`: the end of `OverlayService` does not crash when a layout file or a shader file changes at
  that moment, or when one of its timers is due. Its windows went in an event loop that ran after most of its data was
  gone, and a program could crash there when it closed.
- `phosphor-zones`: a change of one layout file does not replace the layouts that did not change, and
  `activeLayoutChanged` comes only when the active layout changes. Before, each layout got a new object, and the zone
  selection of a drag ended.
- `phosphor-zones`: a layout file gets its corrected zone IDs again when another program puts the old file back. Before,
  the file kept zone IDs of another layout.
- `phosphor-zones`: a new layout without zones, or one whose first save failed, stays when the program reads the layout
  files again. Before, the program dropped it.
- `phosphor-engine-runtime`: a save no longer deletes the settings of an old `config.json` whose migration failed, for
  example because the disk was full. Before, the first save removed each entry of the old version, and the user got the
  defaults for them. Such a file now counts as one that cannot be read. Nothing writes it, and the next start tries the
  migration again. `Settings::configWaitsForConversion()` tells this state from a faulty file. The rules and
  the quick layouts are not written until then either, because the conversion keeps files that exist. A
  `config.json` that the program cannot write, such as a link into a read-only store, does not wait. It applies as
  before. `isConfigReadOnly()` tells this. A file without a version applies too, because a user can make it by hand. The
  host tells in its conversion check whether its migration failed on such a file.
- `phosphor-placement-settings`: the messages tell when the old settings could not be converted.
- `phosphor-placement`, `phosphor-engine-runtime`: a window has a zone after the user gave its desktop another layout
  while placement was off there. It goes to the zone with the same number when placement comes on. Before, the next
  change of any layout ended the zone. This is the same for a monitor or an activity that is off, and for snapping that
  is off. The windows of a desktop or an activity that gets another layout out of view go to its zones when it shows.
  A window whose zone number the new layout lacks goes to its free position. When the user deletes the old layout in
  between, the zone ends.
  - `SnapEngine::snapsInContext()` is public, and `WindowTrackingService::screensWithZonesOfAnotherLayout()` is new.
- `phosphor-placement`, `phosphor-engine-runtime`: a window keeps its zone when a layout is new, edited or read again
  from its file between a change of the assignment and the move of the windows. Before, the window lost its zone and did
  not go to the new layout. This occurred when a program saved a layout and `rules.json` together.
  - `WindowTrackingService::pruneGoneZones()` drops only the zones that no layout has. On the screens that it gets, it
    also drops the zones of other layouts.
- `phosphor-engine-runtime`: when the file of a layout comes back, the windows of its monitors go to its zones. Before,
  they lost their zones.
- `phosphor-engine-runtime`: when a client gives a split monitor another layout with one write, the windows on its parts
  go to the new zones. Before, they lost their zones.
- `phosphor-engine-runtime`: a sanitizer build with GCC reports no error when a program reads or writes a gap in
  `SettingsService`. The code was correct, but the vptr check of GCC did not know the kind of call.
- `phosphor-engine-runtime`, `phosphor-placement-ipc`: the tiles of a tiling screen (`currentTilesJson()`,
  `placement.tiles`) keep the tile of the window that the user holds. A shell that draws its picture of the tiles again
  during a drag had no cell below the pointer, so a window dropped there floated and did not take the tile.
- `phosphor-engine-runtime`, `phosphor-placement-ipc`: the tiles of a screen are empty when its last tile went to another
  screen, floats, or is on another desktop. The list had this window until the next layout with a tile.
- `phosphor-engine-runtime`: a window with a place on a monitor that is away keeps that place when the other monitor goes
  from a tiling mode to snapping, also when it has a tile or a column there. It keeps the place too when that monitor
  shows another desktop, and when the windows get their zones again. Before, these ended it. The shortcut that puts the
  windows back in their zones does not end it either.
- `phosphor-engine-runtime`: a window keeps its zone on a monitor that goes away a second time. Before, it lost the zone
  when the user had put it back on that monitor after the first time. For this, the host reports the state of the window
  at each departure (`OutputSettleRow::hasS0`).
- `phosphor-engine-runtime`: when a window waits for two monitors, a move by the user on the one that came back ends only
  the place on the other one.
- `phosphor-engine-runtime`: a tile goes to its free position when the user chooses snapping as the mode of a monitor, or
  a snapping layout for it. Before, a window that opened as a tile stayed at the place of the tile. Only the shortcut
  for the mode moved it.
- `phosphor-engine-runtime`: when a tiling monitor is split into virtual screens, or a split ends, and the new screens
  tile too, a window no longer gets its free position or a zone of the old screen.
- `phosphor-engine-runtime`: a tile that floats on another desktop gets its free position too when the user chooses
  snapping. Before, the float on the other desktop kept it at the place of the tile.
- `phosphor-engine-runtime`: when a monitor is split while a window with a zone floats in a tiling mode, a later move of
  the window in snapping is kept over a visit to tiling. Before, the window did not go back there.
- `phosphor-engine-runtime`: when a monitor is split and the new screens snap, clients hear that a window that floated in
  a tiling mode and has a zone floats no more. Before, they still took it for a float.
- `phosphor-engine-runtime`: a tile gets its free position too when the user chooses snapping right after the restore of
  the minimized window. Before, it could stay at the place of the tile.
- `phosphor-engine-runtime`: a window that was just restored gets no zone, by a rule or as the fallback, when the user
  chooses snapping before the compositor ends the float of the minimize. A later float of the window does not count as
  one of that minimize.
- `phosphor-snap-engine`: a window that the user floated in snapping, and that was a tile at a restart, keeps its zone at
  the first change to snapping. Before, it did not go back to the zone when the user ended the float. After an update
  from an older version, the float also did not count as one of the user.
- `phosphor-engine`: a zone that waits for its layout ends when the window goes to another monitor while the program does
  not run. Before, its old desktop took the window back to the old monitor when it showed.
- `phosphor-snap-engine`: a zone that waits for its layout in an activity out of view stays when the window leaves another
  desktop or activity. Before, the place that the window left replaced it.
- `phosphor-snap-engine`: a window that goes to the activity in view takes its zone along when its record also has an old
  zone from a time without an activity. Before, it could have none there.
- `phosphor-snap-engine`: a zone or a float in snapping ends when the window leaves its desktop or activity while snapping
  is off, or while a rule or its size excludes the window. This is the same after a restart now. Before, the window could
  get it back when it returned.
  - `SnapEngine::setDesktopNumbersPredicate()` and `VirtualDesktopManager::isDesktopListChanging()` are new.
- `phosphor-snap-engine`, `phosphor-engine-runtime`: without the restore to zones, a window that opens gets no old zone
  later. Before, it could get that of another desktop when it went there: in a tiling mode, by a rule for a zone, or
  after a restart. The next window of an app could get the zone of the closed one. The floats stay.
  - `SnapEngine::forgetDeclinedZones()` is new.
- `phosphor-engine-runtime`: a window keeps its places on its desktops when it tells its new desktop number before the
  list of the desktops is complete, as after the removal of a desktop. Before, it counted as a window that went to
  another desktop, and lost them.
  - `TilingService::holdMembershipChanges()`, `takeHeldZonesAlong()` and `takeHeldMembershipChanges()` are new.
- `phosphor-scroll-engine`: a window that floats on another monitor gives up its waiting column on the monitor that it
  left. Before, only a window with a column there did.
- `phosphor-engine`, `phosphor-tile-engine`, `phosphor-scroll-engine`: a window that opens where tiling runs can take the
  record of a closed window of its app. It then gets the zones that the closed one had on its own desktops and in its
  own activities, and no float of snapping. Before, a change of the mode could lose the zone, and after a restart it
  counted in every activity.
- `phosphor-engine`: the next window of an app gets no zone of a desktop that the closed window had left.
- `phosphor-tile-engine`, `phosphor-scroll-engine`: a drag on a desktop where the window has no place changes only that
  desktop. Before, a drop with the insert key took the place that the window had on another desktop. A drop without the
  key floated the window there. This occurred with a window on all desktops when the setting for such windows gave
  them no place.
- `phosphor-scroll-engine`: the float shortcut and the restore shortcut leave a window alone that has a place on another
  desktop only, as in tiling. Before, they changed the place on the desktop out of view.
- `phosphor-engine-runtime`: a late announce from the old output leaves a window that scrolling took to another output
  where it is, also before the next save. Before, a window with a rule for its old output went back there.
- `phosphor-engine-runtime`: a late announce does not run the open rules again for a window that scrolling holds on a
  desktop out of view, also before the next save. Before, the window went to the output of its rule. The window also
  takes no place of an older window of its app.
- `phosphor-engine`, `phosphor-snap-engine`: a window that was placed in one mode takes no float and no zone of an older
  window of its app when it comes to another mode. Before, it could float at the place of the older one.
- `phosphor-engine-runtime`: a late announce on a part of a split monitor leaves a window of the other tiling engine
  where it is. Before, the window could get the place of an older window of the app on another part, and two engines had
  it then.
- `phosphor-snap-engine`: a window that moves while the program is stopped gets the same places as after a move in a
  running session. Each new desktop and activity gets a place. Before, only the one that showed first got one.
  A window from the file of an older program is restored as before at the first start.
- `phosphor-snap-engine`: a window that goes to another desktop keeps its zone when the layout there has it. Else it gets
  the zone at the same position, or its free size. This is so after a restart too. Before, a window whose zone was not in
  that layout counted as new after a restart. In a running session, it could get a zone that the layout does not have.
- `phosphor-snap-engine`: without the restore to zones, a window that opens on a tiling desktop gets no old zone when that
  desktop snaps later.
- `phosphor-snap-engine`, `phosphor-engine-runtime`: after a restart, a window that went to another screen while the
  program was stopped is not pulled back when the desktop of its zone shows.
- `phosphor-placement`, `phosphor-snap-engine`: a window that is minimized when the program stops keeps its place, also
  when it goes to another desktop before it shows again.
- `phosphor-engine-runtime`: a removed desktop that tiled ends the float of snapping there, not only the zone. Before,
  the float showed on the next desktop when the desktop went while the program was stopped.
  A record from the file of an older program keeps the float, because it does not tell the desktop of the float.
- `phosphor-tile-engine`, `phosphor-scroll-engine`: with only sticky windows on a screen, a window that opens on another
  desktop keeps its place there when the screen shows its first desktop again. Before, that desktop had no layout until
  the user showed it.
- `phosphor-zones`: a save of a layout keeps the keys of its entry in `layout-settings.json` that are no settings of a
  layout. Before, it removed them, also when the host still had to migrate them.
- `phosphor-engine`: after a restart, a window that leaves a desktop out of view also leaves its zone there. Before, the
  record kept the zone when the desktop did not snap at that time, and the window got the zone on another desktop.
- `phosphor-placement`, `phosphor-engine-runtime`: a window that closes before its tiling or scrolling desktop shows, and
  that the user did not float, leaves no float. Before, the next window of the app floated there.
- `phosphor-engine-runtime`: a window at the place that its scrolling strip gave it belongs to the output of the strip,
  also when that place is past the edge of the output. Before, a minimize, a float or a command for such a window went to
  the next output or to the primary one, or the window kept its place. With `setMinimizeFloatPolicy()`, the window also
  gets its place back when it is shown again.
- `phosphor-engine-runtime`: a window whose frame is past all outputs has no output. Before, it had the primary one of Qt.
  `placement.moveToZone` still takes such a window when the caller names the output.
- `phosphor-placement`: `WindowTrackingService::buildOccupiedZoneSet()`, `buildOccupiedZoneSetWithout()` and
  `findEmptyZoneInLayout()` count the zone of a window that floats on another of its desktops as used. Before, that zone
  was free. A host gives the float of one desktop with `setContextFloatResolver()`.
- `phosphor-engine-runtime`: a window that snapping takes on another output is no tile of its old output. Before, it could
  go back to its old output when that output stopped tiling, also after it left its zone.
- `phosphor-tile-engine`: a window that its host announces again, or hands over again, with a new minimum size gets a new
  layout on each desktop that holds it. Before, the desktop in view kept the old layout until its next change.
- `phosphor-tile-engine`: a maximize to the edges that comes back after a float ends with one toggle also while the
  desktop is not in view. Before, the window stayed maximized. `AutotileEngine::isMaximizedToEdges()` is true for it, and
  a saved tile keeps the maximize.
- `phosphor-zones`: `LayoutSettingsStore` does not write over an empty `layout-settings.json`, also when it starts on it.
  Before, the settings of the other layouts were lost.
- `phosphor-placement-settings`: an import of settings names a `rules.json` that does not load, and its mistake. Before,
  it said that the upgrade could not be saved.
- `phosphor-engine`, `phosphor-scroll-engine`: of two windows of one app on a scrolling screen, the one that floats also
  floats after a restart. Before, both could be tiles, when the state was saved before the window floated.
- `phosphor-scroll-engine`: a strip that moves from a lost output to a desktop with no settings of its own now uses the
  global settings to decide if it keeps its scroll position. It used the settings of the desktop in view.
- `phosphor-engine-runtime`: a switch to a desktop with tiling or scrolling that is off for all screens gives a message
  that names the settings. The message at the start does too. Before, it said that there is no layout, or it named the
  algorithm of a tiling that does not run.
- `phosphor-engine-runtime`: tiling without an algorithm gives one message, also where snapping is off for the screen.
  Before, the screen got a second message about snapping.
- `phosphor-engine-runtime`: an apply of an assignment tells why its mode does not run. It says "Tiling is off in the
  settings" when the mode is off for all screens, and the same for snapping and scrolling. Before, it said "No layout
  assigned" or showed the card of a layout. Snapping without any layout says "No layout assigned". Before, it said
  nothing.
- `phosphor-engine-runtime`: a window goes to the zone at the position of the release. Before, the engine used the last
  position that it got during the drag. A quick drop on the picture of the zones in a bar then did not snap the window.
  The same is true for a tile, for the zone selector, and for a drag from a tiling or scrolling screen to a zone of
  another screen.
- `phosphor-engine-runtime`: a window that is minimized when `setMinimizeFloatPolicy` goes off gets its place back when
  it is shown again. Before, it stayed a float.
- `phosphor-engine-runtime`: the policy of `setMinimizeFloatPolicy` leaves no empty place and no float behind in three
  more cases. A full screen tile gets its place back when it is shown again. A window that is minimized while its
  desktop is out of view gives its space away when the desktop comes into view. A window gives its space away when the
  user ends its float while it is minimized, or when its desktop snaps again and gives the window its zone back.
- `phosphor-engine-runtime`: with `setMinimizeFloatPolicy`, a minimize ends no float that a rule, the engine or a client
  made. A window that a client snaps while it is minimized gets that zone when it is shown again.
- `phosphor-tile-engine`, `phosphor-scroll-engine`: a desktop that changes its mode while a window is minimized records
  the window as a tile. Before, it recorded the float of the minimize, so the window floated when the desktop had its
  earlier mode again.
- `phosphor-engine-runtime`: a quick drag to another screen with tiling or scrolling has the same result as a slow one.
  Where the settings insert a dragged window, it gets the slot at the release. Before, it floated when the drag ended
  before a report came from that screen. A window that the settings do not insert floats. Before, it could be tiled when
  the drag showed the zones of a snapping screen.
- `phosphor-engine-runtime`: a quick drag also ends as a slow one on a screen that does not tile. The answer to a tile
  that gets no zone there is `NoOp`, where a quick drag got `ApplyFloat` before. On a screen where nothing places
  windows, the engine of the old screen lets the window go at the drop.
- `phosphor-engine-runtime`: a tile that is dropped on a screen that does not tile, and gets no zone there, gets its
  size from before the tile. The engine asks for it with `applyGeometryRequested()` after the drop returns.
- `phosphor-engine-runtime`: a window on a tiling screen forgets its zone or float from before the tiling when the user
  drops it on another screen. Before, the drop treated it as a window of the snapping mode, and could end a float. The
  end of the zone is announced with `windowZoneChanged()`, and then with `windowStateChanged()` (`screen_changed`).
- `phosphor-engine-runtime`: a window that floats on one desktop or activity and has a tile or a zone on another gets its
  place back when the one where it floats comes into view. Before, it stayed at the place and size of the tile or zone.
  A compositor whose border depends on the state of a window reports a frame where only the border changed with the new
  `WindowTracker::restateFrameGeometry()`.
- `phosphor-engine`, `phosphor-tile-engine`, `phosphor-scroll-engine`: a window on several desktops gets its own state
  back on each desktop after a restart, and after all its desktops had another mode for a time. Before, one state
  counted for all desktops, so a float of the user could end or show on another desktop. The new
  `EngineSlot::placeByContext` holds the state and the zones for each desktop. The saved file has it as
  `placeByDesktop`. An earlier version ignores this key, and a file without it loads as before. Its zones have no
  activity, so they count for the activity that shows first.
- `phosphor-engine-runtime`, `phosphor-snap-engine`: a desktop whose tiling or scrolling turns off gives a window the
  zone or the float that it had on that desktop, also after a restart. Before, it could give the zone of another
  desktop.
- `phosphor-snap-engine`: a snapping desktop that shows for the first time after a restart gives a window the zone or the
  float that it had there. Before, a window that started on a tiling desktop got nothing, and a float was lost.
- `phosphor-snap-engine`: a change on one desktop or in one activity keeps the recorded places of the others that were not
  shown since a restart. Before, an unsnap, a mode that goes off, or a removed desktop or zone could take them. An opening
  window gets the place of the desktop where it opens, and not that of another desktop.
- `phosphor-snap-engine`: a window that is on a hidden desktop or in a hidden activity at a restart keeps its zones and
  floats there, and takes its zone along when it moves. Before, it got a zone or a float in the context in view.
- `phosphor-engine-runtime`, `phosphor-zones`: the key for the next mode changes nothing when the mode cannot be saved,
  and shows "Could not save the mode". Before, the mode changed until the next start. A `LayoutSwitchScope` with
  `RefusedSave::Undo` does this for each assignment inside of it, and the functions that assign one context return false.
- `phosphor-snap-engine`: a window that goes to a hidden activity takes its zone along at once. Before, the zone waited in
  memory until the activity was shown, so a restart lost it. A place in a hidden activity also goes along when the window
  goes to another desktop. A desktop where the window had no place gets none from another desktop.
- `phosphor-snap-engine`: after a restart, a window that moves keeps its zones and floats in the activities that did not
  show yet. Before, the move could end them or write another zone over them. A window that goes from all activities to
  one also keeps its zone there. A window that goes to several activities gets its place in each of them.
- `phosphor-engine`: a window whose last place was in a removed activity has no zone and no float after a restart.
  Before, it got the zone of the removed activity in another one.
- `phosphor-snap-engine`, `phosphor-engine-runtime`: a float that the user gives to a minimized window is in the record at
  once, as one of the user. Before, a restart could give the window its zone back.
- `phosphor-snap-engine`: a window that goes to another desktop or activity while the program is stopped takes its zone,
  or the float of the user, along from the place that it left. Before, only the desktop of the last save counted, and a
  tiling mode started the window as a tile. From a desktop that tiles, the float of snapping does not go along.
- `phosphor-snap-engine`, `phosphor-tile-engine`, `phosphor-scroll-engine`: what an engine writes to the record of a
  window is saved. Before, the file got it only with the next change of another place.
- `phosphor-snap-engine`: after a restart, a window is free on a desktop where it has no zone, and no float. It still gets
  its own position and size back. Before, it came back as a float. A move then took this float to the next activity, and
  the window lost the zone that it had in another one.
- `phosphor-snap-engine`: a zone on a desktop out of view no longer ends a float that the window has in another context.
- `phosphor-engine-runtime`: when tiling ends in one activity, a window no longer reads as if it had the zone of another
  activity.
- `phosphor-engine-runtime`: a window does not get the zone of a removed desktop that tiled. Before, a restart could give
  the window this zone on the desktop that took the number.
- `phosphor-engine-runtime`, `phosphor-workspaces`: the activity of the last session counts until the activity service
  names one (`ActivityManager::setLastKnownActivity()`). An empty report of the service changes nothing. Before, a zone
  that the user left in that time came back, a save lost the zones of the other activities, and a float of one activity
  could count in another one.
- `phosphor-engine-runtime`: the key for the next mode goes past a mode that is off for the screen or the activity only.
  When no other mode is left, it shows for example "Tiling is off for this screen". Before, it saved that mode, and the
  mode started later, when the user turned it on again. It also shows a text when each other mode is off in the
  settings. Before, it did nothing.
- `phosphor-placement-ipc`: a save that is refused gives `placement.toggleTiling` the `reason` `not_saved` also when the
  desktop was on. Before, it changed the mode until the next start.
- `phosphor-tile-engine`, `phosphor-scroll-engine`: a window on several desktops keeps its tile, its column or its float
  on one desktop when another one changes its mode. Before, it lost its place on every other desktop. A desktop that has
  its earlier mode again also floats the window again when the user floated it there.
- `phosphor-tile-engine`, `phosphor-scroll-engine`: a float that the user makes of a minimized window stays when the
  window is restored. `markUserFloat()` of the engines ends the mark of `markEngineFloat()`.
- `phosphor-engine-runtime`, `phosphor-snap-engine`: only the user ends a float that the user made. A window on several
  desktops floats on one, is minimized on another and is restored on the first. It now floats there again, in each
  combination of snapping, tiling and scrolling. Before, the end of the minimize ended that float. In snapping, a
  minimize that ended on another desktop also left the window floating on the desktop where it was minimized.
  `SnapState::isMinimizeFloat()` says whether a minimize made a float in snapping.
  `WindowTracker::setWindowFloatingForScreen()` with `false` and no external caller now says that a minimize ended, and
  it ends no float of the user. A host calls `WindowTracker::setWindowFloating()` when the user floats a window or ends
  a float.
- `phosphor-engine-runtime`: a window that is minimized while its screen shows another desktop keeps its place. Before,
  the engine of the desktop in view could take the window over when that desktop has another mode.
- `phosphor-snap-engine`, `phosphor-tile-engine`, `phosphor-scroll-engine`: the actions that focus and cycle windows
  pass over minimized windows. So do a swap of zones and a swap with a screen of another mode. Before, these shortcuts
  chose such a window in a compositor that does not float minimized windows. `ScrollStrip::TakesNoFocus` tells the
  focus functions of a strip about these windows.
- `phosphor-placement-ipc`: `placement.focusDirection` and `strip.focus` do not choose a minimized window.
  `placement.focusDirection` gives an error when no other window can have the focus, and `strip.focus` when each window
  of the column is minimized.
  ([workspace#200](https://github.com/phosphorworks/workspace/issues/200))
- `phosphor-placement-settings`: a save keeps an edit from outside the open page whose key belongs to another page.
  Before, that page showed the edit as unsaved, but a save did not write it. The Discard of the open page keeps such an
  edit too. `Settings::hasUnsavedOwnEdits()` and `hasUnsavedScreenEdits()` of `phosphor-engine-runtime` say whether a
  save has an edit to write.
- `phosphor-placement-settings`: a value that goes back to its saved state no longer stays unsaved when a page with no
  settings of its own is open, or when it is an override of one screen.
- `phosphor-engine-runtime`, `phosphor-tile-engine`, `phosphor-scroll-engine`: a window that the engine floats does not
  count as a float of the user after a restart. The engine floats a tile when its output goes away, and it keeps such a
  float when the window moves between a screen that tiles and one that scrolls. Before, the saved float made other
  windows of the same application float. `IPlacementEngine::HandoffContext::isEngineFloat` tells an engine about it.
  The float of a minimized window does not count either.
  The scrolling engine keeps this mark for each desktop of a window: `ScrollState::isEngineFloat()` takes the place of
  `FloatRestore::engineDecided`.
- `phosphor-engine-runtime`, `phosphor-scroll-engine`: a window that is minimized on a desktop that snaps does not float
  for good on a scrolling desktop that the user looks at before the restore. The new list
  `MembershipReconcileResult::suspended` names these windows.
- `phosphor-scroll-engine`, `phosphor-tile-engine`: a window that floats on one desktop and has a place on another gets
  both back when its output returns.
- `phosphor-scroll-engine`: a window on several desktops that floats on one of them no longer counts as floating on the
  next one that comes into view. A minimized window no longer gets an empty column there.
- `phosphor-engine-runtime`: a window that the user floated on several desktops stays floating when it is minimized,
  the user visits another desktop and then shows the window.
- `phosphor-tile-engine`: a window that floats on one desktop and is minimized on another is saved with the float of the
  desktop in view, and not with the state of the other one.
- `phosphor-tile-engine`: a window that floats past the window limit on a hidden desktop does not become a float of the
  user when the screen stops tiling or the desktop or the activity goes away.
  `OverflowManager::clearForRemovedScreens()` is gone, and `dropContexts()` takes its
  place.
- `phosphor-engine-runtime`: a float call for another screen moves the window there also when an engine still has a place
  for it on a hidden desktop of the old screen.
- `phosphor-tile-engine`, `phosphor-scroll-engine`: the return of a window to an output no longer crashes when the
  output goes away again during the return. The newest place of the window on that output counts.
- `phosphor-engine-runtime`: a rule edit from outside, such as one of the rules editor, now sends `screenLayoutChanged`
  for each desktop of a changed rule that sets a layout or a mode, turns a mode off, or decides on the default layout.
  Desktop 0 is each desktop of the screen. Before, a client did not learn about a desktop out of view.
  `LayoutRegistry::outsideRuleEdit` has the screens and desktops of the changed rules.
- `phosphor-tile-engine`: a layout of all screens no longer crashes when a screen goes away in the middle of it, for
  example because a monitor is unplugged just after a change of the settings.
  The same is true for the end of a pin of windows on all desktops, when the desktop that comes has windows of its own.
- `phosphor-placement-settings`: the Layouts page tells the user when the engine refuses to delete or to copy a layout.
  Before, nothing happened and nothing told why.
  ([workspace#200](https://github.com/phosphorworks/workspace/issues/200))
- `phosphor-engine-runtime`: the frame of a zone or a tile does not become the free position of a window that floats
  before the compositor reports that frame. Before, this happened when the gaps changed before or after the report, and
  to a client with limits for its size. The engine also knows such a frame after a restart. `session.json` has it in the
  new key `ManagedFrames`.
  ([workspace#200](https://github.com/phosphorworks/workspace/issues/200))
- `phosphor-zones`, `phosphor-engine-runtime`: a layout that cannot be saved is refused. Before, a new, copied, imported
  or edited layout stayed in memory without its file, and the caller got a success. `saveLayout()` returns false when a
  file is not written, and it puts the layout file back when the settings file fails after it. `deleteLayout()` returns
  whether the file of the user is deleted.
  ([workspace#200](https://github.com/phosphorworks/workspace/issues/200))
- `phosphor-zones`, `phosphor-engine-runtime`: a layout or a template stays when the assignments or the quick slots that
  name it cannot be saved. Before, it was deleted, and the files still had its ID. When one of its files cannot be
  deleted, the others come back.
  ([workspace#200](https://github.com/phosphorworks/workspace/issues/200))
- `phosphor-zones`: a layout is saved in the file that it comes from, also when the file is not named after the ID. The
  removal deletes each file of the user with the ID. Before, the removed layout came back with the next load.
  ([workspace#200](https://github.com/phosphorworks/workspace/issues/200))
- `phosphor-zones`: an assignment takes effect also when the user switched its rule off. It switches the rule on, and an
  open Rules page shows that at once. Before, the caller got a success, and the screen kept its layout. The other
  actions of the rule stay off, and the assignment gets a rule of its own. When several rules assign the same context,
  the readers tell the assignment in effect, a write changes that one, and a clear takes the assignment from each
  enabled rule. An assignment for a rule without a mode, or for a rule that lost its own assignment, goes above the
  others. Before, the assignment of the whole screen could hide it.
  ([workspace#200](https://github.com/phosphorworks/workspace/issues/200))
- `phosphor-zones`: the `setAll…Assignments()` functions change only the rules whose layout changes. Before, they deleted
  the other rules of a context. A context that is not in the list loses its assignment also when its rule has other
  actions.
  ([workspace#200](https://github.com/phosphorworks/workspace/issues/200))
- `phosphor-engine-runtime`: when the user turns snapping off and tiling on, a rule of a desktop or an activity that the
  user switched off stays off. The rule of an activity no longer hides the change of the rule of the desktop.
  ([workspace#200](https://github.com/phosphorworks/workspace/issues/200))
- `phosphor-zones`: `LayoutRegistry::saveAssignmentEntries()` announces each change with its layout. Before, a program
  that runs the engine did not compute the zones of that layout for the screen.
  ([workspace#200](https://github.com/phosphorworks/workspace/issues/200))
- `phosphor-engine-runtime`: after a repair of a broken `rules.json`, the next change of a disable list reads the file
  again first. Before, a host that holds the reload of changed files got a refusal for each change until a restart. The
  change keeps the entries that the file got or lost in the repair.
- `phosphor-zones`: a new layout does not replace the other layouts in memory. When its file came before theirs, the
  registry built each layout again after its own save, and the highlighted zones were lost.
  ([workspace#200](https://github.com/phosphorworks/workspace/issues/200))
- `phosphor-zones`: `ZoneHighlighter` no longer writes to a highlighted zone that was deleted with its layout.
  ([workspace#200](https://github.com/phosphorworks/workspace/issues/200))
- `phosphor-engine-runtime`: `OverlayControlService::highlightZone()` and `highlightZones()` find a zone in every
  layout. Before, they ignored a zone of a screen with another layout than the active one.
  ([workspace#200](https://github.com/phosphorworks/workspace/issues/200))
- `phosphor-tile-engine`, `phosphor-engine-runtime`: a screen that changes to tiling keeps its focused window. Before,
  `managedFocusedWindow` was empty until the user changed the focus, so a window map marked the wrong window.
- `phosphor-placement-settings`: the switches for the visibility, the automatic assignment and the aspect ratio of a
  layout go through the engine, so they also apply at once in an engine that does not watch its files. Without an
  engine, the page saves the change itself, as before. `LayoutService::setLayoutHidden()`, `setLayoutAutoAssign()` and
  `setLayoutAspectRatioClass()` return whether the change is saved, also on D-Bus. The first two no longer make a copy
  of a bundled layout file.
- `phosphor-zones`: when the visibility or the automatic assignment of a layout changes, the registry first tries again
  to save the earlier edits of layouts that failed. Before, the change made the registry forget the edit.
- `phosphor-tile-engine`: `placementChanged` also tells of a tile that comes to or leaves a desktop that is not on
  screen. Before, a rule on the number of tiles gave another layout there, and no signal told of it.
  ([workspace#200](https://github.com/phosphorworks/workspace/issues/200))
- `phosphor-tile-engine`: a desktop whose layout waits for the geometry of its screen is laid out when it comes back
  into view. Before, it kept its old layout when the desktop changed before the geometry came back.
  ([workspace#200](https://github.com/phosphorworks/workspace/issues/200))
- `phosphor-zones`, `phosphor-engine-runtime`: when another program deletes a layout, its windows go to the layout that
  the screen shows then, as they do when the runtime deletes it. A reload now emits `layoutRemoved`. Before, the windows
  lost their zones.
- `phosphor-engine-runtime`: a new screen identifier or desktop number no longer drops an edit of the rules that another
  program saved a moment before.
- `phosphor-zones`: when the identifier of a screen changes, the registry announces a change of the layouts after the
  rules have moved. Before, a listener found the default layout on the screen, and the windows there could lose their
  zones.
- `phosphor-engine-runtime`: when another process saves a layout for a monitor with a layout switch of this session
  only, the snapped windows move to the zones of the saved layout. Before, the layout changed and the windows stayed.
  The same goes for a layout that it saves together with a gap rule or with a setting.
  `ScreenReshapeTracker` has `noteEdited()`, `dropSwitchedModes()`, `noteLeftTiling()`, `noteBackOnZones()`,
  `leftTiling()`, `remapDesktops()`, `isEmpty()` and `renameRecords()` for this. `takeVerdictChanges()` takes the
  screens of the diff before it, and `Lookups` and `SnapshotEntry` have a new member each. The new signal
  `DragResolver::layoutPicked()` tells of a layout that a drop on the zone selector picked, and `pickLayout()` does
  what such a drop does.
- `phosphor-engine-runtime`: a settings change that takes the shown desktop of a monitor off tiling puts the snapped
  windows of the monitor on the zones of the layout that each desktop has then. Before, they kept the tile positions
  when snapping was turned on, and went to the zones of the old default layout when the same change had a new one.
  The windows of the shown desktop that were never snapped go back to their free positions when snapping is turned on,
  as they do when tiling is turned off. `SnapService::layOutAfterTiling()` does this for the snapped windows.
  `SnapService::reapplySnapZones()` has no `restatement` parameter any more, because no caller needs it.
- `phosphor-engine-runtime`: when tiling or scrolling is turned off, the windows of a desktop that is not on screen go
  to their zones or free positions, also when the desktop on screen keeps another mode. Before, they kept the tile
  positions, and the tiling engine held them. A window that is also on the desktop on screen does not move.
  Tiling that is turned on again finds the order of these windows.
  The new functions `IPlacementEngine::releaseHiddenContext()`, `SnapEngine::calculateResnapForContext()` and
  `WindowTrackingService::isOnDesktop()` do this, and `SnapService::layOutAfterTiling()` takes the hidden desktops.
  `IPlacementEngine::managedWindowOrder()` also takes a context.
  The same happens now when the desktop gets a snapping layout, by an assignment, a switch for the session or a rule.
- `phosphor-engine-runtime`: a desktop that is not on screen and goes from tiling to scrolling, or back, leaves the
  engine of its old mode, and `windowsReleased` names its windows. Before, the old engine held them, and the new one
  never got them. The new engine finds their order, also when the screen scrolls on the desktop in view.
- `phosphor-engine-runtime`: a desktop that gets another mode while its activity is not on screen leaves the engine of
  its old mode when the activity is shown. Its windows go to their zones or free positions, or to the new engine.
  Before, the old engine held them, and they kept their old positions.
- `phosphor-engine-runtime`: windows that get their places back out of view, or because another activity is shown, go
  there in a `restate` batch and not in a `resnap` batch. So Snap Assist does not open after it.
- `phosphor-engine-runtime`: a window on several desktops has a place on each desktop that tiles or scrolls, also when
  another desktop of it has the other mode. Before, only the engine that got the window first had it. Each engine keeps
  its own float of the window, and the window tracker has the one of the desktop on screen.
- `phosphor-engine-runtime`: a window on several desktops that is minimized on one desktop and restored on another one is
  a tile again on the first one. Before, it floated there. The new function
  `IPlacementEngine::liftFloatInHiddenContext()` does this.
- `phosphor-tile-engine`, `phosphor-scroll-engine`: a screen with only windows that are on all desktops keeps their
  places when it switches to a desktop with another mode. Before, the engine released them there.
- `phosphor-engine-runtime`: such a screen also keeps the order of its tiles when the desktop in view gets another mode
  with no switch. Before, the desktop with the tiles got a new order when it was shown again.
- `phosphor-zones`: a saved assignment that ends a session switch of a whole monitor also sends `layoutAssigned` for
  that switch. Before, the layout shortcuts continued from the old layout on the other desktops of the monitor.
  A batch that leaves a saved assignment out ends the session switch that covers it, as a single clear does.
  The new signal `LayoutRegistry::outsideRuleEdit` tells of a rule edit that did not come from the registry.
- `phosphor-engine-runtime`, `phosphor-placement-settings`: Restore Defaults changes nothing when `rules.json`
  cannot be written. Before, it reset the other settings and said that nothing was reset. The message now names
  `rules.json`. When `config.json` cannot be written, it puts the lists in `rules.json` back. If that also fails, only
  these lists are reset, and the message says so. `Settings::resetProblem()` gives the cause.
  The reset also takes a list or a setting that another process just wrote. A reset that fails announces each value
  that it took from the file.
  ([workspace#198](https://github.com/phosphorworks/workspace/issues/198))
- `phosphor-engine-runtime`: a list of monitors, desktops or activities without placement stays as it was when
  `rules.json` cannot be written. Before, with a file that has an error, it changed until the next start only.
  ([workspace#198](https://github.com/phosphorworks/workspace/issues/198))
- `phosphor-placement-settings`, `phosphor-zones`: when `rules.json` cannot be written, a second save on the Rules page
  or of the assignments no longer says that it worked. The next save keeps a rule that another process added
  meanwhile, or the page warns about it. Before, that save deleted the rule.
  `LayoutRegistry::saveAssignmentEntries()` announces an entry that ends a layout switch of the session, also when no
  rule changes.
  ([workspace#198](https://github.com/phosphorworks/workspace/issues/198))
- `phosphor-zones`: when `rules.json` cannot be written, a cleared assignment still updates the screen at once. A new
  assignment of a screen no longer hides the ones of its desktops. The same assignment or clear again tries the refused
  save again. `LayoutRegistry::rereadRulesAfterFailure()` reads the file again when the last read failed.
  ([workspace#198](https://github.com/phosphorworks/workspace/issues/198))
- `phosphor-engine-runtime`: a config file with only a style of the tab indicator gets the thickness and the corner
  radius of that style. Before, `"Style": 0` alone gave chips of 4 px with cut titles, because the defaults were those
  of the bar. The stored default of `Width` is now 0 and that of `CornerRadius` is -2, which mean "of the style". The
  getters, `Settings::value()` and the pages give the number. A file, a profile, a reset and the settings all follow
  the style. A number that the user saved stays through a new start, also when it is the default of the other style. A
  change of the style in the settings still drops a number that is the default of the old style. An older version
  stored 28 and 6 when the user selected chips, and these count as numbers of the user. Thus an edit of only `Style` in
  such a file keeps them. A reset of the two values removes them, and so does a change from chips to bars in the
  settings.
- `phosphor-engine-runtime`: a reload that keeps the unsaved edits, and a reset that fails, announce only the values that
  moved, and each one once. Before, `Settings::valueChanged()` also came for each edit that was put back.
- `phosphor-placement-settings`: the comparison of profiles shows words for a tab radius that is fully rounded and for
  a value that follows the style. Before, a fully rounded tab was "-1 px".
- `phosphor-engine-runtime`: on a snapping desktop, `getWindowStatesForDesktop` has the application windows that no
  engine holds, with no zone. Before, the windows of a desktop that changed from tiling to snapping were not in the
  list until they got a zone, so a map of the desktop was empty. `windowStateChanged` tells when such a window opens
  (`opened`), goes to a different desktop or screen (`desktop_changed`, `screen_changed`) and closes (`closed`). A
  floating window that skips the taskbar is not in the list.
- `phosphor-placement-settings`: a change of the tab style on the settings pages also changes the thickness of the tabs,
  as a change over the settings service does. It left chips with the thickness of a bar.
- `phosphor-engine-runtime`: `getWindowStatesForDesktop` has only the windows of the current activity, also those in a
  zone or floating. `windowStateChanged` tells `closed` for a dialog too when an engine held it.
- `phosphor-tile-engine`: two desktops of one screen can run different algorithms, and each keeps its split ratio, its
  master count and the layout that a script saved. Before, a switch between them set these back on both. A desktop also
  keeps its values when only another desktop has a ratio or a master count from a rule. A screen with an algorithm of
  its own starts with the values that the user saved for that algorithm.
- `phosphor-tiles`: a layout with memory, such as "Dwindle (Memory)", uses the split ratio of a rule or of the user from
  its first window on. Before, a ratio more than 5% from the default went back to the default.
- `phosphor-tile-engine`: a screen keeps the split ratio and the master count that the user tuned when tiling goes off
  and on again. A desktop also keeps them when another desktop shows while the output is away. A layout with memory
  also gets the splits back that the user resized before the output went away. Before, a new global
  algorithm reset the desktops of a screen without tiling that have the old one as their own.
- `phosphor-tile-engine`: a settings change that has nothing to do with the split ratio, such as a new color scheme,
  no longer sets the ratio and the master count of a screen that runs its own algorithm to the values of the global one.
- `phosphor-tile-engine`: such a change also no longer drops the ratios and master counts that the user tuned, or the
  values that a program set for all screens. Only another value of the setting itself replaces them. An edited script
  with another default ratio also replaces a value for all screens, but not a tuned one.
- `phosphor-tile-engine`: a new value that the user saves for an algorithm reaches each screen that runs it, also when
  another algorithm is the global one.
- `phosphor-tile-engine`: a new `autotileSplitRatio` or `autotileMasterCount` sets the value of the global algorithm. It
  is saved for this algorithm, so its settings page shows it and it stays when another algorithm becomes the global one.
  Before, a saved value of the algorithm hid it, and a new default algorithm at the same time replaced it.
- `phosphor-tile-engine`: a new `autotileMaxWindows` also reaches an algorithm that has saved values.
- `phosphor-tile-engine`: the engine no longer copies the ratio and the master count of the global algorithm to
  `autotileSplitRatio` and `autotileMasterCount`. They hold only what a user or a program set, and go back to their
  defaults when another algorithm becomes the global one or when the saved values of the global one change. So the
  screens follow when the user sets the global algorithm back to its defaults.
- `phosphor-tile-engine`: an `autotileMaxWindows` that the user set counts from the switch to an algorithm without a
  saved limit on. Before, the next change of a setting moved the limit.
- `phosphor-tile-engine`: a reload of the settings no longer loses a value that the engine saved for an algorithm but has
  not written to disk yet.
- `phosphor-tile-engine`: a window limit that is saved for an algorithm stays when it equals `autotileMaxWindows` but not
  the default of the algorithm. Before, a screen that runs this algorithm beside another global one lost it.
- `phosphor-engine-runtime`: the picture of the layout in each zone shows the zones at their places. Before, it took the
  place of a zone in pixels for a share of the picture, so every zone was a small tile at the lower right corner. Only
  the zone below the pointer has the accent color.
- `phosphor-placement-settings`: the field for a new preset size shows "55%", with no gap before the sign.
- Four texts of the overlays show at weight 500, as the design says: the number of the navigation OSD, a shader error,
  and the notes for no zones and no layouts. They set no weight, so they showed at 400.
- `phosphor-engine-runtime`, `phosphor-placement-settings`: the zone numbers that a zone shader draws, on the screen and
  in the preview of a shader, have the font of the plain overlay when the user selected none. They had the font of the
  process. The preview also shows the font that the user selected. `extractLabelFontSettings()` takes the overlay slot,
  which breaks the API.
- `phosphor-scroll-engine`: a cancelled interactive resize leaves the strip as it is. Before, the strip went back to the
  start of the resize. It lost each window that opened since then and showed a gap for each window that closed.
- `phosphor-tile-engine`: an interactive resize that ends after a window opened or closed changes no split ratio. Before,
  the ratio could go to another split. When it finishes, the engine lays the screen out again.
- `phosphor-placement-settings`: the font dialog of the zone and tab labels has a row for the default font. The user can
  select the font of the application by name, and a saved font with that name stays. Before, the dialog replaced it with
  an empty value.
- `phosphor-zones`: `LayoutRegistry::readQuickLayouts()` now parses the file before replacing in-memory quick-layout
  slots, so missing, blank, or corrupt files no longer clear loaded slots.
- `phosphor-engine-runtime`: virtual-screen assignments survive and activate in both reload orders when `rules.json`
  reloads before `config.json` creates the virtual screens.
- `phosphor-placement-settings`: `SettingsSession::onExternalSettingsChanged()` ignores delayed daemon echoes whose
  on-disk state matches the committed baseline, so newly staged edits survive asynchronous reloads.
- `phosphor-scroll-engine`: the answer to `toggleColumnTabbed` gives the new state, "on" or "off". Before, the reason
  was empty, so the display did not say which one it was.
- `phosphor-engine-runtime`: the Snap bus verbs that take a window id now resolve a bare instance id or a stale id to
  the canonical id first. Earlier, `toggleFloatForWindow` with a bare id floated a second entry and left the window at
  its zone geometry. `resnapFromAutotileOrder` and `handleBatchedResnap` sent the bare id to the compositor, which moved
  no window. They also stored a second placement record under that id. A window that a resnap or
  `calculateSnapAllWindows` names twice, by its bare id and by its canonical id, now gets one entry, at the place of its
  first name.
- `phosphor-engine-runtime`: on a scrolling strip, the navigation OSD now names the column for focus, move and swap,
  such as "Focus on Column N of M". In a stacked column, focus also names the window, such as "Focus on Window 2 of 3
  in Column 3". A column swap names the moved linked group by its first column. When the other window is out of
  view, the swap names the column of the moved window only. A swap inside a stacked column names no column. Earlier,
  the OSD showed the visible slot as "Focus on Zone 2" on each step.
- `phosphor-scroll-engine`: the feedback of a move and a column swap along the strip now names a target window. A move
  names the moved window. A column swap names the first window of the neighbor group, which is the window that really
  traded places when a column is linked. A minimized active tile there gives way to the first shown tile of its
  column. Earlier, the target was empty, and the OSD showed only "Moved" or "Swapped".
- `phosphor-placement-settings`: the layout pages now mark the card that a screen runs as in use, with the active card
  look and an "In use" label. Earlier, the page highlighted the default layout or the first card, also when another
  layout was assigned. The selection is now the border of the card, and a separate inset frame shows focus from the
  keyboard. The corner buttons of a card take no focus, so Space on a card never toggles a flag of the layout.
- `phosphor-placement-settings`: the small text of the pages has the font of the application. It takes only its size from
  the small font of the desktop, and is never larger than the normal text.
- `phosphor-tile-engine`: a drag-insert preview into a screen that the minimum sizes fill no longer floats the dragged
  window. The window ahead of it in the order gives way.
- `phosphor-tile-engine`: an overflow mark belongs to the desktop and activity where the window overflowed. A retile
  on another desktop of the same screen no longer drops it, so the window returns when room opens on its own desktop.
  This also holds when the window tiles on the other desktop, returns there, or a drag holds it on another screen.
  A recovery returns only the marks of its own desktop. Before, a desktop could tile a window that the user floated
  there, because the window overflowed on another desktop.
- `phosphor-placement-settings`: the links that revert an animation override show a line under the text when they have
  the keyboard focus. Before, they showed no sign of focus.
- `phosphor-tile-engine`: every window past the tile count floats, also a window with an overflow mark from another
  desktop. Before, such a window that arrived on a full desktop stayed tiled with no zone. A window that arrives on a
  desktop no longer carries an overflow float from the desktop it left.
- `phosphor-tile-engine`: a minimum that changed while the window was parked keeps to the screen cap when the window
  is seated again on a desktop out of view.
- `phosphor-scroll-engine`: a minimum lowered while the window is parked drops the committed floor in the park, as it
  does for a window in a strip.
- `phosphor-tile-engine`, `phosphor-scroll-engine`: a window parked with its output comes back with its minimum size,
  also a minimum that changed while the output was away. The autotile park lost the minimum, and neither park took a
  new one. `phosphor-engine-runtime` sends a minimum to each engine that parked the window.
- `phosphor-engine-runtime`: `TilingService::windowMinSizeUpdated` now updates an open that waits for the panel
  geometry or that a mode flip parked. Before, the engine got the minimum from the open.
- `phosphor-engine`, `phosphor-engine-runtime`, `phosphor-placement`, `phosphor-snap-engine`, `phosphor-tile-engine`:
  a window that closes outside its tiling engine no longer makes the next window of its app open floating. A title
  rule can exclude a browser pop-out, and the compositor bridge then takes it out of tiling before a save captures its
  tile. Its close recorded a floating autotile slot at its spawn frame. The app's next window took that record through
  the reopen's same-app fallback and opened floating at the pop-out's size. The close capture, also of a minimized
  window, now marks such a float `EngineSlot::engineDecided`. It does the same when an exclude rule matches the window
  at close. The autotile reopen and its overflow query refuse another window's engine float, unless a float rule
  matches the opening window. The snap reopen and the free-size restore refuse another window's unsnapped record that
  holds such a float. The open claim no longer pairs a window with such a float, so the app's user floats stay free to
  it. A float of a "Float this app" rule in autotile carries the mark too. The close of a user float no longer takes
  in a sibling's engine float, and a full app bucket drops a closed record that holds only engine floats first.
- `phosphor-engine-runtime`: the cleanup slot of `OverlayService` for a destroyed priming surface no longer casts the
  argument of `QObject::destroyed` to `Surface`. The object is a plain `QObject` at that point, so the cast was
  undefined behavior, which UBSan reported at shutdown. The slot takes the pointer from its capture and uses it as a
  key only.
- `phosphor-engine-runtime`: `LayoutService::deleteScrollingTemplate` emits `quickLayoutSlotsChanged` once when deleting a
  template clears a quick slot, and zero times when no slot changes.
- `phosphor-placement-settings`: `LayoutStore` calls `saveScrollingTemplate`, `deleteScrollingTemplate`, and
  `duplicateScrollingTemplate` over D-Bus to match `LayoutService`.
- `phosphor-engine`, `phosphor-tile-engine`, `phosphor-scroll-engine`, `phosphor-zones`, `phosphor-engine-runtime`: a
  rule on the number of tiled windows uses the count of the desktop and activity that the registry is asked about, also
  for a hidden desktop. Before, a hidden desktop got the count of the desktop in view, so its mode and its algorithm
  could be wrong. `IPlacementEngine` has the new virtual `stateForContext()`, which both tiling engines override, and
  `EngineRuntime` has a new private member. Both break the ABI. Rebuild consumers against the new headers. The provider
  that `LayoutRegistry::setTiledWindowCountProvider()` takes must answer for the context in its arguments.
- A configure tries the download of CPM.cmake again after a network fault, and the fetch script
  (`-DPHOSPHOR_DEPS_FETCH=<dir>`) does the same for each archive. Each makes three tries at most. A 404 or a wrong
  hash still stops it at once.
- `phosphor-scroll-engine`: a window on several desktops keeps its column on each of them after a restart. Before, a
  restart kept the column of one desktop only. A save in another mode, or before the user went to the other desktop
  again, lost the other columns too. A screen where all windows are on all desktops no longer keeps the strip of one
  desktop when the strip of another one waits.
- `phosphor-placement-settings`: functions that the pages lost with their move to Phosphor.Design are back:
  - The quick shortcuts and the algorithm picker show a picture of each layout.
  - A shader parameter shows the description of its pack in a tooltip. The parameters of an overlay shader are in the
    groups of the pack.
  - An image parameter shows the name of its file, has a button that clears it, and has a size for a vector image.
  - Reset parameters keeps the locked values when no preset is selected. Randomize parameters keeps the size of a
    vector image.
  - The slider of a parameter shows up to three decimals of its value. Before, a value of 0.25 became 0.3.
  - Return in a number field of the shader parameters does not close the dialog.
  - Buttons that have only an icon show a tooltip. Two buttons of the shader presets also say what they change.
  - The capture of a trigger shows what to press, and says when it does not support a mouse button.
  - The two font dialogs have a size for the sample text.
  - The list of the screens names the primary monitor.
  - Ctrl+F goes to the search field of the layouts, the shaders and the window picker.
  - A text with a count uses the plural forms of the catalog again (`PlacementI18n.i18np()`).
- `phosphor-placement-settings`: the fields of a rule for the zone names and for the value of a condition have room for
  a name in a window of any size. The buttons of the rule editor stay visible under the pointer when no KDE color
  scheme is set. Escape in the color window no longer reaches the rule editor behind it.
- `phosphor-placement-settings`: the entries of the sidebar and the search results show their icons.

### Removed

- **Breaking.** `phosphor-placement-settings`: remove the pages `animations-presets`, `animations-motionsets`,
  `animations-shaders`, `decorations-sets`, `decorations-shaders`, `overlays-sets` and `overlays-shaders`. The page
  `library` replaces them, and their addresses open its tabs. The sort order, the groups, the filter by type, the button
  that opens the shader folder and the drop of a pack folder are gone.
- **Breaking.** `phosphor-placement-settings`: remove the QML types `EasingPreview`, `SpringPreview` and
  `AnimatedBoxTrack`. `CurveEditorDialog` is now `CurveDialog` of Phosphor.Settings. It shows the curves of the user in
  the group "Mine", below the included ones. It does not offer the easing styles Smooth, Aggressive, Circular and
  Bounce. A curve that has one of them stays as it is.
- **Breaking.** `phosphor-placement-settings`: remove the QML types `WizardConfigCard`, `WizardFooter`,
  `WizardPreviewBadge`, `WizardPreviewFrame`, `WizardStepIndicator` and `WizardTemplateCard`, and the key `icon` of
  `RuleController::ruleTemplates()`. The rule dialogs use `DialogCard` and `Stepper` of Phosphor.Design, and the
  starting points have no picture.
- **Breaking.** `phosphor-placement-settings`: remove the QML types `ReorderableColumn`, `ShortcutCaptureField` and
  `AccessibleExpansion`. Use `SettingsReorderList`, `SettingsShortcutField` and `AccessibleExpansion` of
  `org.phosphor.control` (phosphor-control). The `shortcuts` of the field is optional there.
  ([workspace#28](https://github.com/phosphorworks/workspace/issues/28))
- **Breaking.** `phosphor-engine-runtime`: remove `DaemonScreenScale.h` (`parseDaemonScreenScale()` and
  `queryDaemonScreenScale()`) and the namespace `JsonKeys` of `Constants.h`. They read an answer of the removed D-Bus
  interface, and nothing uses them now. `screens.list` of the IPC socket gives the geometry and the pixel size. The
  scale is the pixel size divided by the size of the geometry.
- **Breaking.** `phosphor-snap-engine`: remove `SnapEngine::seedPersistedDesktopZones()`. A restore gives a window the
  places of its other desktops itself. A host that needs them earlier calls `takeRecordedPlaces()`.
- **Breaking.** `phosphor-placement-dbus`: remove the library (`PlacementDBusHost`, the `org.phosphor_works.Placement`
  D-Bus adaptors, `DbusHelpers`, and `DBusVariantUtils`). Hosts expose the placement engine through
  `phosphor-placement-ipc`. ([workspace#209](https://github.com/phosphorworks/workspace/issues/209))
- `phosphor-engine-runtime`: `Lookups::getZoneFromActiveLayout()`, for which `findZoneInAnyLayout()` is the replacement,
  and `Lookups::getActiveLayoutOrWarn()`. Call `activeLayout()` of the registry for it.
  ([workspace#200](https://github.com/phosphorworks/workspace/issues/200))
- `phosphor-engine-runtime`, `phosphor-placement-settings`: the `Shaders.Audio/InputMethod` (`audioInputMethod`) setting,
  its `ISettings` and `Settings` accessors, its `ConfigDefaults` helpers, and its settings UI picker are gone.
  `GeneralPageController::cavaAvailable` and the missing-CAVA warning banner on the General page are also gone. Existing
  config files that still hold `InputMethod` load cleanly and ignore the key.

## [0.3.0] - 2026-12-19

### Added

- `phosphor-engine`, `phosphor-tile-engine`, `phosphor-scroll-engine`, `phosphor-engine-runtime`, `phosphor-placement-dbus`:
  extend `WindowDrag.registerDropProxy` across snapping, tiling, and scrolling modes and add Shift-drop scrolling column
  tab creation. `IPlacementEngine::computeDragInsertTargetForProxyCell`, `DragInsertTarget::tabbed`,
  `AutotileEngine::computeDragInsertTargetForProxyCell`, and `ScrollEngine::computeDragInsertTargetForProxyCell` resolve
  placement-map proxy cells directly. `ScrollEngine::moveWindowToColumnAsTab`,
  `ScrollingService::moveWindowToColumnAsTab`, `ScrollingAdaptor::moveWindowToColumnAsTab`, and
  `EnginePlacementTransport` move a window into another scrolling column as a tab. `DragResolver` resolves proxy origins
  through `ScreenManager` on outputs without a `QScreen` and promotes pending drags over registered proxies. It streams
  cursor updates on engine-owned screens while proxies exist and cancels active proxy previews when a proxy retires or
  `cancelSnap` runs.
- `phosphor-engine`, `phosphor-tiles`, `phosphor-engine-rules`, `phosphor-zones`, `phosphor-tile-engine`,
  `phosphor-snap-engine`, `phosphor-engine-runtime`, `phosphor-placement-settings`: add overflow window relocation across
  screens and desktops in Autotiling and Snapping modes. `PhosphorEngine::resolveOverflowTarget`,
  `orderScreensGeometrically`, `wrappedScreensAfter`, and `wrappedDesktopsAfter` select the next same-mode surface with
  room. `AutotileOverflowBehavior` adds `NextScreen`, `NextDesktop`, and `NextScreenThenDesktop`.
  `SnappingOverflowBehavior` adds `Leave`, `NextScreen`, `NextDesktop`, and `NextScreenThenDesktop`, active when
  auto-assign is enabled. `Tiling.Behavior/OverflowFollowWindow` and `Snapping.Behavior.WindowHandling/OverflowFollowWindow`
  optionally switch to the destination desktop and focus the moved window. Otherwise `EngineRuntime` shows a source-screen
  OSD. `CrossSurfaceResolver` exposes `orderedScreens` and `orderedDesktopsForScreen`, and `WorkspaceController` adds
  `orderedDesktopsForScreen` and `switchScreenToDesktopId`.
- `phosphor-engine`, `phosphor-scroll-engine`, `phosphor-engine-runtime`, `phosphor-placement-dbus`,
  `phosphor-placement-settings`: add configurable touchpad gestures across Scrolling, Autotiling, and Snapping modes.
  `PhosphorEngine::TouchpadGestures` provides the compositor-independent gesture state machine, default bindings,
  conflict detection, and velocity-preserving column landing math. `ScrollStrip::commitPan`,
  `ScrollEngine::commitScrollPan`, `ScrollingService::commitScrollPan`, `ScrollingAdaptor::commitScrollPan`, and
  `EnginePlacementTransport` commit interactive scrolling strip pans. `ControlService::triggerGestureAction` and
  `ControlAdaptor::triggerGestureAction` dispatch discrete gesture actions through `EngineRuntime`. The `Gestures`
  settings group and Gestures settings page configure global thresholds, natural scroll polarity, and per-mode bindings.
  Gestures are off by default. `defaultBindings()` binds only the 3-finger pan along the strip in Scrolling mode,
  and leaves Autotiling and Snapping unbound. `hasKwinGestureConflict()` marks a binding that a KWin 6 built-in
  gesture also uses, such as any 3-finger or 4-finger swipe or a 3-finger pinch.
- `phosphor-scroll-engine`, `phosphor-engine`, `phosphor-engine-rules`, `phosphor-zones`, `phosphor-engine-runtime`,
  `phosphor-placement-dbus`, `phosphor-placement-settings`: add linked columns in scrolling mode. Adjacent columns
  with the same non-zero `linkId` act as one unit along the strip axis for centering, viewport fit, no-scroll focus
  changes and block moves. Centered interactive resize, persistence, stash restore and float or own-workspace rejoin
  preserve linked column groups. `DragInsertTarget::link` and inner side-band hit testing link dropped columns,
  controlled by `DropSideLinks` and `SetScrollDropSideLinks`. `OpenColumnPlacement` adds `"link"`. `ScrollingService`,
  `ScrollingAdaptor` and `EnginePlacementTransport` expose `linkColumn`, `unlinkColumn`, `scrollColumnGroups`,
  `scrollColumnGroupsChanged` and `link` fields on strip JSON payloads. Five unbound scrolling shortcuts link, leave,
  dissolve and equalize linked column groups.
- `phosphor-engine-runtime`: `GeometryUtils::resolveEffectiveGaps` resolves effective inner and outer gaps once per
  screen without intermediate `QVariantMap` allocations. `LayoutUtils::countUnifiedLayouts` counts visible selector
  layouts directly without constructing or sorting `LayoutPreview` records.
- `phosphor-snap-engine`: `SnapStateTable`, `SnapWindowHandle`, `SnapState::table`, `SnapState::reserve`, and
  `SnapState::findHandle` add a QObject-free Structure-of-Arrays (SoA) table with generational handles and O(1)
  open-addressed `QStringView` lookup. Pre-reserved `SnapState` hot paths run without `operator new` allocations when
  caller scratch buffers hold bulk query results.
- `phosphor-scroll-engine`: `ScrollStrip::relayoutInto` writes resolved column and tile geometry into a caller-owned
  `ResolvedStrip` buffer. `ScrollStrip::viewOffsetFor` is now public for offset-only queries, and `visibleColumnsInto`
  writes visible column pointers into caller scratch storage.
- `phosphor-engine-runtime`, `phosphor-placement-dbus`: `WindowTracker::setMinimizeFloatPolicy` moves minimize-to-float
  and unminimize-to-unfloat handling into the engine from `WindowRegistry` minimize transitions, with configurable
  minimize debounce, unminimize grace and immediate cross-mode restore. `WindowContextEdge`
  (`PhosphorEngineRuntime/WindowContextEdge.h`) classifies desktop and activity edits.
  `TilingService::applyWindowContextEdit` reconciles single-window desktop or activity edits in one engine call, and
  `TilingService::applyDesktopSwitch` computes desktop-switch demote and pre-tile restore lists in one call.
  `EnginePlacementTransport`, `WindowTrackingAdaptor` and `TilingAdaptor` expose these APIs.
- `phosphor-engine`: `WindowRegistryTable`, `WindowHandle`, `WindowMetadata.h`, and `WindowRegistry::table` add a
  QObject-free Structure-of-Arrays (SoA) window metadata table with generational handles and O(1) open-addressed
  `QStringView` lookup. `WindowPlacementStore::reserve` pre-allocates flat placement tables and lookup indices.
  Pre-reserved `WindowRegistryTable` queries run without `operator new` allocations up to 64 live windows per app when
  caller scratch buffers hold the results. Above 64 live windows per app, `collectHandlesWithAppId` falls back to heap
  sorting.
- `phosphor-zones`: `ZoneGeometryTable`, `ZoneHandle`, `ZoneHit`, and `Layout::geometryTable` add a QObject-free
  Structure-of-Arrays (SoA) spatial table with generational handles and single-pass hit testing. Pre-reserved
  `ZoneGeometryTable` queries and updates run without `operator new` allocations up to 256 zones when caller scratch
  buffers hold the results.
- `phosphor-engine-runtime`, `phosphor-placement-dbus`: `WindowTracker::reportWindowScreenCrossing` routes screen
  crossings to `windowCrossedScreens` or `windowScreenChanged` based on active tiling management.
  `WindowTracker::requestReapplyWindowGeometries` emits `updatedWindowGeometriesReady` with updated snap geometries
  alongside `reapplyWindowGeometriesRequested`. `TilingService` emits `windowsUntiledOnScreen` when a tile batch drops
  previously tiled windows on a screen. `WindowTracker::hasPreTileGeometry` and
  `WindowTracker::getValidatedPreTileGeometry` resolve screens across all placement modes, and
  `WindowTracker::getValidatedPreTileGeometryForScreen` adds screen-scoped lookup with cross-output size fallback.
  `EnginePlacementTransport`, `WindowTrackingAdaptor` and `TilingAdaptor` expose these APIs.
- `phosphor-tiles`: `TilingStateStore`, `TiledWindowHandle`, `SplitNodeHandle`, `SplitTree::applyGeometryInto`,
  `SplitTree::rebuildFromOrderSpan`, `SplitTree::reserveNodes`, `TilingState::store`, and `applyFlatGeometryInto` add
  generational handle accessors and buffer-reusing geometry paths. Pre-reserved `SplitTree` and `TilingStateStore` hot
  paths run without per-operation `operator new` allocations.
- `phosphor-engine-runtime`, `phosphor-placement-dbus`: `WindowEligibility` (`PhosphorEngineRuntime/WindowEligibility.h`)
  evaluates structural manageability, tiling eligibility and minimum-size thresholds from reported window facts.
  `WindowTracker::isWindowExcluded`, `WindowTracker::isWindowEligibleForTiling` and
  `WindowTracker::getSnapAssistCandidates` expose user placement exclusion verdicts, tiling eligibility verdicts and
  Snap Assist candidate generation in process, through `EnginePlacementTransport` and through `WindowTrackingAdaptor`.
  `TilingService` rejects windows that fail `isWindowEligibleForTiling`.
  `SnapService::snapAllWindows` collects eligible unsnapped windows, commits assignments and emits
  `applyGeometriesBatch` with action `"snap_all"` in one engine call. `SnapEngine::snapAllWindowsRequested`
  routes into `SnapService::snapAllWindows` so shortcuts and bus calls use one path.
- `phosphor-tiles`, `phosphor-tile-engine`, `data/algorithms`: `AutotileEngine::updateInteractiveResize` now reflows
  neighbor windows live during drags for non-tree algorithms that define `onWindowResized`. It runs the hook on a
  scratch `TilingState` without mutating live state. `HookState` exposes the last applied `zones` array. The bundled
  `bsp`, `three-column`, `centered-master`, `columns`, and `rows` algorithms now define `onWindowResized` hooks for
  live interactive resizing.
- `phosphor-engine`, `phosphor-tiles`, `phosphor-tile-engine`, `phosphor-scroll-engine`, `phosphor-engine-runtime`: add
  live interactive resize sessions. `PhosphorEngine/InteractiveResize.h` adds `ResizeEdges`, `ResizeSessionHandle` and
  `LayoutProposal`. `IPlacementEngine::beginInteractiveResize`, `updateInteractiveResize`, `commitInteractiveResize`
  and `cancelInteractiveResize` drive an edge drag frame by frame. An update changes no engine state until the commit,
  and a cancel restores the saved ratios. `AutotileEngine` and `ScrollEngine` implement the session. `WindowTracker`
  routes the same calls to the engine of the window, and `WindowTracker::resizeWindowInteractiveStep` runs one
  keyboard resize step. `PhosphorTiles/SplitTreeResize.h` adds `FlatSplitTree` and the split ratio helpers of a resize.
- `phosphor-engine-runtime`: `EnginePlacementTransport` (`PhosphorEngineRuntime/EnginePlacementTransport.h`) implements
  `PhosphorCompositor::IPlacementTransport` in process over `EngineRuntime` without D-Bus. It routes signals over
  queued connections and queues call replies after dispatch so signals arrive before replies. It enforces the
  `CompositorBridge.registerBridge` API version gate and detaches on `EngineRuntime::servicesClosing`.
- `phosphor-placement-dbus`: new shared D-Bus adaptor library for `org.phosphor_works.Placement`
  (`PlacementDBusHost`, `CompositorBridgeAdaptor`, `ControlAdaptor`, `DbusHelpers`, `DBusVariantUtils`, and all
  placement service adaptors). It supports external-bridge daemons and in-process compositors. In in-process mode,
  `admitCompositorReport` refuses all external bus callers and `registerBridge` refuses external registrations.
- `phosphor-placement-dbus`: the `org.phosphor_works.Placement.LayoutRegistry` interface has `getVirtualDesktopIds`
  and `virtualDesktopIdsChanged`, and the `org.phosphor_works.Placement.Rules` interface has
  `windowRulesHeldOnRenumber`. They export the functions of `LayoutService` and `RuleService` that 0.2.4 added.
- `phosphor-engine-runtime`: a compositor that hosts `EngineRuntime` in its own process gives its outputs through
  `EngineRuntime::Platform::physicalScreens`, a `PhosphorScreens::IPhysicalScreenSource`. With
  `Platform::useGeometrySensors` set to false, `ScreenManager` makes no layer-shell sensor windows, and the host gives
  the work areas. `Utils::primaryScreenId` and `Utils::resolvePhysicalScreenId` ask the `ScreenManager` before
  `QGuiApplication`.
- `phosphor-engine-runtime`: a compositor can render the overlays offscreen through a `QQuickRenderControl`. The root
  of `PassiveOverlayShell.qml` is an `Item`, and `LayerSurfaceParams::windowFlags` sets the flags of the window that
  holds it. `ISurfacePresentationHost` documents the contracts of such a host.
  `ISurfacePresentationHost::importThumbnailTexture` imports a thumbnail from a `QRhiTexture` of the host without a
  dma-buf. `EngineRuntime::shaderWarmupCompleted` and `EngineRuntime::isShaderWarmupComplete` tell when the first
  shader warm-up pass is done.
- `phosphor-engine-runtime`: `PlacementSettingsHost::settingsCreated` gives the host each `Settings` that the
  `placement` module makes. A host can bind its animation profiles to it, so that a preview plays the timing of the user.
- `phosphor-placement-settings`: the `PlacementContext` singleton of each QML engine gives the installed `Settings` to
  `ZoneColorDefaults` of `Phosphor.Components`. The zone previews of the pages show the colors of the user, and the
  host does not set them.
- `phosphor-placement-settings`: a host that builds the `placement` module plugin can translate its metadata. It names
  its catalogs in `PHOSPHOR_PLACEMENT_SETTINGS_MODULE_TS_FILES`, and sets
  `PHOSPHOR_PLACEMENT_SETTINGS_MODULE_TS_UNFINISHED` when they ship unfinished translations. The page names and the
  search entries then show in the language of the user.
- `phosphor-placement-settings`: the start of the `placement` settings control module, the static library
  `PhosphorPlacementSettings`. It holds the settings profiles, the shader sets and presets, the animation preset
  library, the algorithm and shader pack services, the zone shader preview and the value labels of the settings. The
  placement module firewall checks it. The host supplies its own keys and config history through the engine runtime.
- `phosphor-placement-settings` has the page controllers and the search of the `placement` module. Each page of the
  module has its controller and its page data. The page registry and the page topology list the pages. The settings
  session keeps the dirty mark, Reset and Discard of each page. It also stages the pages that write outside the
  config file. The library also has the rule editor, the layout store and the search providers. The host supplies its
  part of these pages through `setPlacementSettingsHost()`.
- `phosphor-placement-settings` has the QML of the pages of the `placement` module, in the QML module
  `org.phosphor.placementsettings`. The pages use the settings page kit of phosphor-control. They read the settings
  through `PlacementContext`, translate through `PlacementI18n` in the context of the module, and reach their window
  through `PlacementWindow`. The sections of the host show in extension slots of the General page and the Behavior
  page of the workspaces. The layout import menu lists the import sources of the host.
- `phosphor-engine-runtime`: `PlacementSettingsHost.h` holds what the host gives the placement settings module.
  `createMoveLattice` makes the lattice that moves the window in the animation preview. Without it, the preview does
  not move. `supportsDynamicWorkspaces` and the prerequisite of that feature control the workspaces pages. Without
  dynamic workspaces, the module shows no workspaces page. `layoutImportSources` lists the formats of other programs
  that the host imports layouts from. Without a source, the module offers no import.
- `phosphor-engine-runtime`: `DaemonScreenScale.h` asks the daemon for the scale and the pixel size of a screen, and
  reads its reply.
- `phosphor-engine-runtime`: `Settings::hasModifiedKeys()` says whether a key of the schema carries an unsaved edit.
- `phosphor-engine-runtime`: `ConfigDefaults::rulesFilePathBeside()` gives the path of the rule store beside a given
  config file.
- `phosphor-engine-runtime`: `createConfigBackend(path)` in `ConfigBackends.h` opens a config file of the app's shape
  at a given path, with the resolver, root group and version stamp of the default config backend.
- `phosphor-placement-settings` has the slices of the state that the pages read: `DirtyState`, `EditActions`,
  `ViewState` and `ConfigFileState`, and `SettingsTransfer`, the export and import of all settings. The host migrates
  an imported file through `ConfigMigrationHost`. A file older than the schema is refused when the host gives no
  `migrateImportedConfig`. The export, the import and the settings profiles use the folder of the config file that
  `Settings` opens, also when the host gives a config backend at another path.
- `phosphor-placement-settings`: a `ConfigPage` reports the dirty mark of its dirty scope in the settings session, and
  its Reset resets that scope through the session. The scope of a condensed simple page is the group that it stands
  in for. A Reset that the session cannot do reaches the user as `pageResetFailed` with the reason
  `reset-unsupported`. A page whose session is destroyed first reports clean.
- `phosphor-placement-settings` has the module plugin `placement` of the `control` seam (`module/`). It builds the
  settings session, the stores, the page controllers and the pages of the module, and registers them with the
  `ModuleHost` of the host. It registers the staging domains, the search providers, the enable switches of the
  placement groups, the notice of an unreadable config file, the footer message of a staged profile switch, and the
  profile switcher as the sidebar header of the primary module. It leaves out the workspaces pages when the host has
  no dynamic workspaces. The host keeps the migration of the config file. The module reads no installed or user
  surface pack while the host has not called `PhosphorSurfaceShaders::setSurfacePackDataSubdir()`. In that case, the
  import of a surface pack and the opening of the pack folder are refused with a message. The module registers nothing
  when the config backend of the host reads no file.
- `phosphor-placement-settings` has the Shell pages of Animations and Decoration (`animations-shell`,
  `decorations-shell`), for the surfaces that the desktop shell owns.
- `org.phosphor.zonerendering` has a SHARED form, `PhosphorZoneRenderingQmlShared`, for a program that loads plugins
  and links no QML module. It is built when `PHOSPHOR_ZONE_RENDERING_QML_INSTALL` is on (the default), and installs
  with phosphor-libs' `phosphor_install_qml_module()`.
- The placement module firewall fails the configure when `PhosphorEngineRuntime` or the zone rendering reaches a
  target or an include directory of the app that adds this tree. These are the libraries that a settings module
  plugin may build on. `tests/firewalls` shows that it and the engine QML firewall each fail the configure.
- `phosphor-pack-validate` reports a parameter description of more than 20 words or of more than one sentence, in
  the surface, animation and pointer packs. The settings app shows each description under the parameter name.
- `phosphor-pack-validate` reports a pack description of more than 40 words or with a sentence of more than 25
  words, and British spelling (such as "colour", "grey", "centre" or "randomise") in the pack name and description and
  in each parameter name, group and description. It checks the packs of every family, the overlay packs too. The
  report prints these lints and the parameter description lints under one `text` header.
- `phosphor-placement-settings`: the rules editor shows the "Window tag" field and the "Exclude from own workspaces"
  action.

### Changed

- **Breaking:** `phosphor-engine`, `phosphor-engine-runtime`, `phosphor-scroll-engine`, `phosphor-snap-engine`,
  `phosphor-tile-engine`: interfaces have new virtual functions with default bodies. They are in `IPlacementEngine`,
  `PlacementEngineBase`, `IWindowRegistry`, `ICrossSurfaceResolver`, `ISettings`, `IWindowBehaviorSettings`,
  `IScrollSettings`, `ISnapSettings`, `IAutotileSettings`, `IOverlayService` and `ISurfacePresentationHost`. An
  implementation still builds, but the vtables change, so this breaks the ABI. Rebuild each implementation against
  the new headers.
- **Breaking:** `phosphor-engine`, `phosphor-scroll-engine`, `phosphor-engine-runtime`: adding `DragInsertTarget::link`,
  `IPlacementEngine::dragInsertTargetIsLinked`, `IScrollSettings::scrollingDropSideLinks`, `ScrollStrip::m_nextLinkId`,
  `ISettings::scrollingDropSideLinks`, `ISettings::setScrollingDropSideLinks` and
  `ScrollingService::m_lastScrollColumnGroups` changes exported struct layouts and vtables. Rebuild consumers against
  the new headers.
- `phosphor-engine-runtime`: `Settings` per-screen lookups and `PerScreenPathResolver` avoid temporary string and list
  allocations. `GeometryUtils`, `DaemonGeometryResolver`, `OverlayService`, `DragResolver`, and `ZoneQueryService`
  hoist per-screen gap resolution out of per-zone loops. `classifyStripSelectorPoint` transposes vertical strip
  coordinates in place without heap buffers. `DropProxyRegistry::find` checks exact screen keys in constant time before
  alias fallback. `findQmlItemByName` and `collectQmlItemsByName` walk item trees iteratively on a 64-entry inline stack
  that spills to heap storage past 64 items. `patchZonesWithHighlight` mutates zone lists lazily on the first highlight
  change. `OverlayService::visibleLayoutCount` uses `countUnifiedLayouts`. `LayoutPreviewSerialize`,
  `StripCardSerialize`, and `WindowTracker` rule helpers cache static map keys and avoid heap-allocated admission
  lambdas.
- `phosphor-placement-dbus`: `DBusVariantUtils::convertDbusArgument`, `SettingsAdaptor`, `TilingAdaptor`, and
  `WindowTrackingAdaptor::setWindowMetadata` unwrap D-Bus variants lazily without copying plain maps or lists.
  `DbusHelpers` resolves `PlacementDBusHost` context and bridge checks in constant time. It tracks up to 32 warned
  callers in a flat array and logs further callers at debug. `OverlayAdaptor` parses `/proc/<pid>/status` into a
  4 KiB stack buffer without heap allocations. `ControlAdaptor` copies callbacks before invocation to stay safe under
  reentrant `detach()`.
- `phosphor-engine-rules`: `ContextRuleBridge` derives ASCII v5 rule UUIDs on a 256-byte stack buffer and falls back to
  heap storage above 256 bytes or for non-ASCII inputs. It inspects single-leaf matches without allocating lists.
  `pinsNonDimensionContextField` traverses match trees iteratively with a 32-node inline stack that spills to heap
  storage past 32 nodes. `remapContextRules` allocates the remapped rule list lazily on the first change. It tracks
  UUIDs on a 32-entry inline set and moved flags on a 64-rule inline buffer before spilling to heap storage.
  `Registration.h` caches the action descriptor catalog by domain for `registerAllActions` and domain helpers, and
  `placementFieldDefinitions` returns a cached implicitly shared list. `ExclusionRules` skips empty-slice allocations
  and deduplicates up to 32 patterns linearly before spilling to a set.
- **Breaking:** `phosphor-workspaces`: `WorkspaceMap` unifies screen order and slices in a contiguous vector with a
  direct `(screenIndex, sliceIndex)` desktop index. `VirtualDesktopManager` stores per-screen desktops in parallel
  vectors for zero-allocation `QStringView` lookups on physical and virtual screens. Both classes change size and member
  layout, so this breaks the ABI. Rebuild consumers against the new headers.
- `phosphor-placement`: `WindowTrackingService` reads `SnapState::table()` and `Layout::geometryTable()` directly on
  assignment, occupancy, empty-zone, resnap, frame-check, and stale-virtual-screen paths. These paths avoid
  materializing legacy `QHash` views on `SnapState`. `findEmptyZoneInLayout` tracks occupancy on the stack up to 64
  zones and falls back to a heap set above 64 zones.
- **Breaking:** `phosphor-zone-rendering`: `ZoneShaderItem` parses zone payloads in one pass with cached `QString` keys
  and double-buffers its parse scratch vectors. It caches intrinsic highlight flags for zero-allocation hover moves and
  reuses its sync vector in `updatePaintNode`. `ZoneLabelTextureBuilder::build` uses cached keys, hoists `QFont` and
  `QPen` out of the zone loop, and uses stack-backed decoration bounds. `ZoneShaderItem` changes size and member layout,
  so this breaks the ABI. Rebuild consumers against the new header.
- **Breaking:** `phosphor-snap-engine`: `SnapState` wraps `SnapStateTable` and lazily synchronizes legacy `QHash` views
  on read. Internal resnap, rotation, and reapply paths read `SnapState::table()` directly. Resnap, rotation, and span
  paths use stack-backed scratch arrays. `SnapState` changes size and member layout, so this breaks the ABI. Rebuild
  consumers against the new header.
- `phosphor-scroll-engine`: `ScrollStrip::relayout` measures column extents and view offset in one pass using
  stack-backed arrays. `windowTileCrossExtentPx` resolves only the target column, and `stripModel` walks resolved
  columns with a monotonic cursor. `ScrollEngine::updateInteractiveResize` reuses a per-slot scratch strip and resolved
  buffer.
- **Breaking:** `phosphor-engine-runtime`: `EngineRuntime`, `EngineRuntime::Platform`, `LayerSurfaceParams`,
  `WindowTracker` and `TilingService` have new members. `WindowTracker` keeps the state of the minimize policy, and
  `TilingService` keeps `m_owedFreePlacementFromTiling`, `m_knownTiledWindowsPerScreen` and
  `m_lastTiledWindowsPerScreen`. `Utils::warnDuplicateScreenIds` takes an optional `ScreenManager`, which changes its
  symbol. The classes are larger, so this breaks the ABI. Rebuild a host against the new headers.
- `phosphor-tile-engine`: `AutotileEngine` uses `SplitTree` generational handles for tree resize reflow and reuses
  pre-reserved scratch buffers and a persistent scratch `TilingState` during interactive resize frames.
  `recalculateLayout`, `applyTiling`, `computeDragInsertIndexAtPoint`, and `NavigationController` read
  `TilingState::store()` directly to avoid per-tick list and vector allocations.
- **Breaking:** `phosphor-engine`: `WindowRegistry` wraps `WindowRegistryTable`, and `WindowPlacementStore` stores
  placements in contiguous slot-indexed arrays with open-addressed instance and app-ID indices. Both classes change size
  and member layout, so this breaks the ABI. Rebuild consumers against the new headers.
- **Breaking:** `phosphor-zones`: `Layout` holds a lazily synchronized `ZoneGeometryTable` and delegates spatial and
  ID/number queries to it, and `ZoneDetector` runs single-pass detection and intersection expansion on
  `Layout::geometryTable()`. `Layout` changes size and member layout, so this breaks the ABI. Rebuild consumers against
  the new header.
- **Breaking:** `phosphor-tiles`: `SplitTree` and `TilingState` store hot fields in contiguous Structure-of-Arrays (SoA)
  slot-map tables instead of recursive pointer trees and `QSet` containers, and `TilingState` delegates to
  `TilingStateStore`. Both classes change size and member layout, so this breaks the ABI. Rebuild consumers against the
  new headers.
- **Breaking:** `phosphor-engine`, `phosphor-tiles`, `phosphor-tile-engine`, `phosphor-scroll-engine`, `phosphor-zones`,
  `phosphor-engine-runtime`: the screen rename functions of 0.2.2 are member functions. `AutotileEngine::renameScreen`,
  `PerScreenConfigResolver::renameScreen`, `ScrollEngine::renameScreen`, `LayoutRegistry::renameScreen`,
  `ScreenContextTracker::renameScreen` and `TilingState::setScreenId` replace the free functions.
  `ScrollState::setScreenId` is new. `Settings::renamePerScreenSettings`, `Settings::beginScreenRename` and
  `Settings::endScreenRename` replace `ScreenRenameHold`. `TilingState::screenId` is no longer `CONSTANT`, and
  `TilingState::screenIdChanged` announces a new id.
- **Breaking:** `phosphor-engine`, `phosphor-scroll-engine`, `phosphor-tile-engine`, `phosphor-engine-runtime`:
  `returnFromOwnWorkspace` and `prepareReveal` are virtual functions of `PlacementEngineBase`, which `ScrollEngine`
  and `AutotileEngine` override. `WorkspaceController::setOwnWorkspaceHoldHandler` takes an `OwnWorkspaceHoldChange`
  (`Hold`, `Return` or `Drop`) instead of a bool, so that the engines also hear of a return. Rebuild an engine and a
  host against the new headers.
- **Breaking:** `phosphor-engine`, `phosphor-engine-runtime`: `WindowMetadata` has a new member, `windowTag`, the
  xdg-toplevel tag of the window. `buildRuleQueryForWindow()` copies it into the `windowTag` field of the rule query.
  `WorkspaceController::OwnWorkspaceWindowState` has a new member, `excludedByRule`, which carries the
  `excludeOwnWorkspace` rule. Both structs are larger, so this breaks the ABI. `WindowMetadata` is in the new header
  `PhosphorEngine/WindowMetadata.h`, which `WindowRegistry.h` includes.
- The libraries build against phosphor-libs `30baff1d`, and the test suite builds Phosphor.Components from
  phosphor-components `0a7280a5`. The test suite reads the packs of phosphor-shader-packs `61fd41d9`.
- **Breaking:** `phosphor-engine-runtime`: `ConfigMigrationHost` has two new members, `oldestProfileVersion` and
  `migrateProfile`, and `migrateHostProfile()` runs the second. A settings module brings an older settings profile up to
  the host's schema version with them. The struct is larger, so this breaks the ABI. Rebuild a host against the
  new header.
- **Breaking:** `phosphor-engine-runtime`: `ConfigMigrationHost` has a new member, `quarantineCopies`, and
  `hostQuarantineCopies()` calls it. A settings module lists the copies that the host made of a config file that it
  could not read. The struct is larger again, so this breaks the ABI too.
- **Breaking:** `phosphor-engine-runtime`: `ConfigMigrationHost` has three new members for an imported config file:
  `migrateImportedConfig` migrates it, `convertLegacyConfig` converts a file in an earlier format, and
  `oldestImportOverRules` is the oldest version of a file that can replace the config while the rule store holds rules.
  `migrateImportedHostConfig()` and `convertLegacyHostConfig()` call the first two. The struct is larger again, so this
  breaks the ABI too.
- The engine QML firewall uses phosphor-libs' `phosphor_link_firewall()`, from `cmake/PhosphorEngineFirewalls.cmake`.
  It runs at the end of the configure, so it also sees a link that an app adds to an engine library.
- **Breaking:** the libraries need Qt 6.11 or newer. The configure stops with an error on Qt 6.10. `QT_MIN_VERSION` is
  6.11.0, and each installed CMake package config asks for Qt 6.11.
- `phosphor-pack-validate` reads its list of British spellings from `tools/british-spelling.txt`.
  `workspace/tools/sync` writes that file from the one list of the suite, which the prose check of an app reads too.
- `phosphor-pack-validate` reports more British spellings, from the extended list of the suite: the -ise verbs
  with a prefix or with an -able or -er ending, more -ise stems, and words such as "centring" and "licence".

### Removed

- **Breaking:** `phosphor-engine-runtime`: `ScreenRenameHold` and its header
  `PhosphorEngineRuntime/ScreenRenameHold.h`, and `ScreenRenameRelease::of` and `ScreenRenameRelease::find`. Use the
  screen rename members of `Settings`. `EngineRuntime` owns its `ScreenRenameRelease` as a member.
- **Breaking:** `phosphor-engine-runtime`: `PhosphorEngineRuntime/WindowTags.h` with `setWindowTag()` and
  `windowTag()`, `WorkspaceController::setOwnWorkspaceRefusal` and `WorkspaceController::setOwnWorkspaceReturnHandler`.
  `WindowMetadata::windowTag`, `OwnWorkspaceWindowState::excludedByRule` and the `Return` change of the hold handler
  replace them.
- **Breaking:** `phosphor-engine-rules`: `MatchField::WindowTag`. `registerPlacementFields()` no longer registers the
  `windowTag` field, because phosphor-rules has it now. The wire string in `rules.json` does not change.

### Fixed

- `phosphor-snap-engine`: `SnapEngine::calculateSnapAllWindowEntries` and `SnapEngine::calculateRotation` check
  `PhysicalScreen::isValid()` instead of requiring a non-null `QScreen*`, so hosts backed by `IPhysicalScreenSource`
  without `QScreen` objects compute snap-all and rotation assignments.
- `phosphor-engine-runtime`: `WindowTracker::resolveBusScreen` resolves connector names through
  `ScreenManager::physicalScreenFor` as well as `ScreenIdentity::idForName`, so connector-named screen queries work on
  hosts backed by `IPhysicalScreenSource`.
- `phosphor-engine-runtime`: `Settings` in a program that runs a plain `QCoreApplication` reads no palette and
  installs no palette event filter. The color scheme stays unknown there, and the theme colors use their fallback
  constants.

## [0.2.4] - 2026-12-16

### Added

- `phosphor-engine`: `EngineSlot::engineDecided` marks a scrolling float that the engine set by its own verdict, and
  `session.json` keeps it as `engineDecided`. `WindowPlacementStore::takeForReopen` has an overload with
  `fallbackUserFloatsOnly`, which gives such a float to no other window.
- `phosphor-scroll-engine`: `FloatRestore::engineDecided` holds the same mark for a live float.
- `phosphor-workspaces`: `VirtualDesktopManager::screenDesktopReported` goes out for every screen report that the
  manager applies, changed or not, before the manager records it. A report that arrives during a desktop list change
  goes out after the next commit.
- `phosphor-zones`: `LayoutRegistry::renumberDesktops` moves the session layout switches with their desktops after a
  virtual desktop renumber and writes the renumbered rules as the registry's own write. `renumberAllowedDesktops` moves
  the desktops that each layout is allowed on. `LayoutUtils::renumberAllowedDesktopList` moves one such list.
- `phosphor-engine-runtime`: the functions of the new header `DesktopLayoutRemap.h` move the session layout switches
  and the allowed desktops of the layouts through a `DesktopRemap`. `WindowTracker::saveStateNow` saves at once in
  place of the debounced save, and does nothing after the shutdown save.
- `phosphor-engine-runtime`: `LayoutService::getVirtualDesktopIds` and `virtualDesktopIdsChanged` give the stable
  desktop ids, so that a client can map a desktop number that it keeps through a renumber. A host can export them over
  D-Bus.
- `phosphor-engine-runtime`: `DesktopRuleRemap.h` has `holdWindowRulesWhile`, the filter that holds the window rules
  through a desktop renumber while dynamic workspaces run. `RuleService::windowRulesHeldOnRenumber` tells whether the
  last renumber held them, so that a host can tell its settings client over D-Bus.

### Changed

- `phosphor-engine`, `phosphor-scroll-engine`: `EngineSlot` and `FloatRestore` gain a member, so this breaks the ABI of
  `PhosphorEngine` and `PhosphorScrollEngine`. Rebuild a host against the new headers.
- `phosphor-engine-runtime`: `OverlayService::currentVirtualDesktopForScreen` returns 0 when the service has no layout
  registry. `OverlayService` loses a member, and `EngineRuntime` and `LayoutService` gain one each. The classes change
  size, so this breaks the ABI. Rebuild a host against the new headers. `SOVERSION` stays 0. The owner chose a patch
  release of the branch `v0.2` for this fix, because the one app that ships these libraries builds them from its pin.
- `phosphor-engine-runtime`: `EngineRuntime`, `RuleService` and `WorkspaceController` gain a member each, so this
  breaks the ABI. Rebuild a host against the new headers.
- `phosphor-engine-runtime`: every desktop move goes out as `windowWorkspaceMoveRequested` with the desktop's stable
  id, which the daemon resolves when it decides the move. The signal also carries the number, which the compositor uses
  when the runtime has no id for the desktop. `WindowTracker` and `WindowLifecycleRelay` change, so this breaks the ABI
  too.
- `phosphor-workspaces`: `VirtualDesktopManager` gains members and changes size, so this breaks the ABI. Rebuild a host
  against the new headers.

### Removed

- `phosphor-engine-runtime`: `OverlayService::setCurrentVirtualDesktop` and the unused `ZoneSelectorController`. The
  overlay service reads each screen's desktop from the layout registry. Its own copy was set once at start-up and was
  stale after the first desktop switch.
- `phosphor-engine-runtime`: `WindowLifecycleRelay::screenDesktopReported`, which went out before the hold of a screen
  report during a desktop list change. Connect to `VirtualDesktopManager::screenDesktopReported`.
- `phosphor-engine-runtime`: `WindowTracker::windowDesktopMoveRequested`. `windowWorkspaceMoveRequested` carries every
  desktop move.

### Fixed

- `phosphor-engine-runtime`: a window that maps maximized keeps its maximize on its own workspace when an autotile
  or scrolling engine runs that workspace. `WindowTracker::moveWindowToOwnWorkspace` now hands the maximize to that
  engine even when no engine had adopted the window yet. Before, the engine adopted the window as a plain tile or
  column. That ended the maximize, and the own workspace closed again at once.
- `phosphor-scroll-engine`: a window of the same app as a column maximized to the edges opens in a column of its own,
  not as a tab of that column. A tab group that a rule names still joins. `ScrollEngine::isMaximizedToEdges` is true
  only for a window that has its maximized column to itself. A tab or a stacked tile of a maximized column does not
  carry the maximize to an own workspace or to another placement mode. Before, a tab of a maximized column read as
  maximized. With the option that gives a maximized window its own workspace, the tab went to a new workspace,
  arrived there not maximized and came back at once. The loop added a desktop on each pass until the desktop limit.
- `phosphor-engine-runtime`: a floating window that the user maximizes keeps its maximized frame on its own workspace.
  The move there releases the window, and its open on the own workspace takes its floating record. The free spot of
  that record moved the window back to its floating frame, while the compositor still reported it maximized. The
  restore of a free spot or a free size now leaves a maximized window (also on one axis) or a fullscreen window
  alone, for every engine.
- `phosphor-scroll-engine`, `phosphor-engine`: a window that the scrolling engine floated by its own verdict no longer
  makes the next window of its app open floating. The engine floats a window that no column can hold. It also floats a
  window for a float rule, for the sticky handling, or when the strip refuses it. The close capture recorded such a
  float as the window's float. The reopen gave that record to the app's next window. That window opened floating at the
  closed window's frame, on top of the strip. The record now carries a mark. The reopen gives another window's record
  only when the user made its float. The close of an engine float keeps the app's older float records. The window's own
  record still floats it, after a move to another output or a daemon restart.
- `phosphor-engine-runtime`: `WorkspaceController` gives the engines the own-workspace holds from
  `own-workspaces.json` under the number that the origin desktop's id has now. After a restart, a desktop removed
  before the origin no longer puts the window's place (its zones, tiling order or strip slot) on another desktop.
  `WorkspaceController` does not restore the holds of an origin that is gone. When it has no desktop list at start, it
  keeps the holds until the first list arrives.
- `phosphor-engine-runtime`: `WindowTracker::setKnownDesktopIds` also writes the scroll strips and the placement
  records again when the new list moves a desktop number. The saved strips and the saved desktop ids then use the
  same numbering, so the next start does not restore the strips under old numbers.
- `phosphor-engine`, `phosphor-placement`: a placement record or a buffered resnap row of a removed desktop takes
  the desktop that KWin moves the windows to (`DesktopRemap::successor`). `WindowRegistry` already does this.
  Before, it took 0, which a record reads as all desktops and a resnap row reads as the current desktop of the screen.
  The zones of the removed desktop still go. When only the removed number is known (`renumberDesktopZones`), a record
  or a row on it keeps that number. That is the successor unless the removed desktop was the last.
- `phosphor-engine-runtime`: a removed virtual desktop no longer moves layout state to the wrong desktop. A session
  layout switch follows its desktop when the desktops after a removed one are renumbered. The renumber's own rule write
  no longer drops it. The switch of the removed desktop goes. The allowed desktops of a layout move with their
  desktops too, and the changed layouts are saved. When another desktop takes the number of a removed desktop, the
  allowed-desktop entry of the removed desktop goes, as its context rules do. A layout that loses every entry is allowed
  on every desktop again. The layout picker builds its cached list again after such a change. The known desktop ids,
  the moved placement records and the moved strips are saved when the renumber is done, not with the debounced save.
  A stop before the debounced save no longer leaves new ids beside records in the old numbering.
- `phosphor-engine-runtime`: a desktop move that the daemon decides carries the desktop's id. Before, a desktop removed
  before the compositor applied the move sent the window to the wrong desktop. This applies to the desktop shortcut,
  a `RouteToDesktop` rule, an engine's cross-desktop crossing and the shell's move once the daemon takes it.
- `phosphor-engine-runtime`: the routing verdict that an open latches until the window closes follows its desktop by
  id. A re-announce after a desktop removal publishes the desktop at its new number, and the snap placement of a
  routed open uses that desktop.
- `phosphor-engine-runtime`: a snap assist computed after a desktop renumber reads the desktop of the drop at its new
  number. `DragResolver::remapDesktops` moves the number, and also drops the per-drag suppression memo.
- `phosphor-workspaces`: `VirtualDesktopManager` no longer moves a per-screen desktop twice when the screen reports or
  is seeded while a desktop list change is pending. It holds such a report from the start of a change until a change
  commits, also across a change that it gives up. Every number that it gives out before the commit is in the old
  numbering.

## [0.2.3] - 2026-12-14

### Added

- `phosphor-scroll-engine`: `ScrollStrip::columnHoldsArrival` answers whether a column has room for one more tile,
  and `ScrollStrip::tilesFitAsStack` whether tiles fit a column as a stack. `ScrollStrip::toggleActiveColumnTabbed`
  has an overload with layout parameters that refuses to leave tabbed display when the tabs do not fit as a stack.
  `ScrollStrip::consumeCandidateTileIndex` names the tile that a consume takes.
- `phosphor-workspaces`: `WorkspaceReconciler::setKeepDesktopPredicate` lets the owner keep an empty desktop that
  its configuration names, and `WorkspaceReconciler::onKeptDesktopsChanged` makes the reaper check the desktops again.
  `WorkspaceReconciler` keeps the predicate in a new data member. The sizes of `WorkspaceReconciler` and of
  `WorkspaceController`, which holds one, change. This breaks the ABI of `PhosphorWorkspaces` and
  `PhosphorEngineRuntime`, and `SOVERSION` stays 0. Code that creates either class must build against these headers.
  The release stays a patch release of the branch `v0.2`, because each app builds these libraries from its pin.
- `phosphor-engine-runtime`: `PhosphorEngineRuntime/DesktopRuleRemap.h` adds `contextSettingDesktop`,
  `isContextSettingRule` and `contextSettingsNameDesktop`. They tell which rules are context settings and which
  desktops those rules name. `keepDesktopsThatRulesName` (`PhosphorEngineRuntime/WorkspaceRuleKeep.h`) makes a
  reconciler keep the desktops that the rules of a `RuleStore` name.
- `phosphor-engine-rules`: `ContextRuleBridge::contextSettingDims` is the one test of a context setting.
  `remapContextRules`, `renameScreenRules` and `contextSettingDesktop` use it.
- `phosphor-scroll-engine`, `phosphor-tile-engine`, `phosphor-engine-runtime`: `ScrollEngine::returnFromOwnWorkspace`
  and `AutotileEngine::returnFromOwnWorkspace` tell an engine that a window moves back from its own workspace.
  `ScrollEngine::prepareReveal` lays out a desktop before the daemon shows it, and sends the layout on
  `ScrollEngine::hiddenWindowsTiled`. `TilingService` relays it as `hiddenWindowsTileRequested`.
  `WorkspaceController::setOwnWorkspaceReturnHandler` and `WorkspaceController::setRevealHandler` inject the two steps.
  The functions and signals are new and come after the existing ones. They do not change the ABI.

### Fixed

- `phosphor-scroll-engine`, `phosphor-tile-engine`: a window that comes back from its own workspace takes its slot and
  the focus when the screen switches to its origin. It does this before the switch is laid out. Before, it took them
  only when the compositor announced the window there, so the view scrolled from a neighbor to the window. The scroll
  engine also lays out the hidden origin before the switch, so the desktop shows already laid out.
- `phosphor-scroll-engine`, `phosphor-engine-runtime`: a window no longer goes off the screen when it joins a column
  that has no room for it. Before, a join stacked the window even when the column was too small. The minimum sizes of
  the tiles across the strip and the gaps between them did not fit. The last tile was then laid out past the work area
  and parked off the screen. Now a drop on the middle of such a column opens a new column, and so does an open into
  the active column. Consume and consume or expel refuse the join. Leaving tabbed display and a rotate also refuse a
  stack that does not fit. The navigation OSD says that the column has no room.
- `phosphor-workspaces`, `phosphor-engine-runtime`: dynamic workspaces no longer delete the context settings of a
  desktop (its mode, layout or disable switch). Before, the reaper removed an empty desktop that was not the last one.
  The next desktop took its number, and the renumber dropped the settings of that number. The reaper now keeps an
  empty desktop that a context setting names.
- `phosphor-engine-rules`: a desktop insert no longer deletes the context setting of a desktop number past the end of
  the desktop list. Before, `remapContextRules` dropped such a rule when a moved rule took its number. The rule now
  moves to the next free number past its own. Dynamic workspaces insert desktops on their own, so this loss could
  happen without a user action.

## [0.2.2] - 2026-12-13

### Added

- `phosphor-engine-runtime`, `phosphor-engine`, `phosphor-tiles`, `phosphor-tile-engine`, `phosphor-scroll-engine`,
  `phosphor-zones`: new free functions move the state of an output to its new id.
  `PhosphorTileEngine::renameScreen` moves the state of `AutotileEngine` and of `PerScreenConfigResolver`.
  `PhosphorScrollEngine::renameScreen` moves the state of `ScrollEngine`. `PhosphorZones::renameScreen` moves the
  session layout switches and allowed screens of `LayoutRegistry`. `PhosphorEngine::renameScreen` moves the records of
  `ScreenContextTracker`. `PhosphorTiles::setScreenId` gives a `TilingState` its new id.
  `PhosphorEngineRuntime::renameScreenRules` moves the rules. The new type `ScreenRenameHold` moves the per-screen
  settings and named workspace pins of `Settings`. It also holds the change signals of `Settings` until every store has
  moved. The headers `PhosphorEngine/ScreenRename.h`, `PhosphorEngineRuntime/ScreenRuleRename.h` and
  `PhosphorEngineRuntime/ScreenRenameHold.h` are new. The release adds functions and types only, so the ABI stays the
  same.
- `phosphor-engine-runtime`: `ScreenRenameRelease` (`PhosphorEngineRuntime/ScreenRenameRelease.h`) decides when the
  held signals of `Settings` go after a screen rename. They go at the end of the rename handler, or from the workspace
  wiring after the workspace controller has the new id. It is a new type, so the ABI stays the same.
- `phosphor-engine`: `PhosphorEngine/CenteredResize.h` gives the symmetric resize of a window that an engine centers
  after a resize. A drag of one edge moves the other edge by the same distance in the other direction, so the size
  changes by twice the cursor distance. The size stops at the span, at the span's minimum and at the window's minimum
  and maximum size. A window larger than the span starts at the low edge of the span.
- `phosphor-scroll-engine`: `ScrollEngine::centeredResizeSpan` gives the span for the column that the relayout centers
  after a resize. That is the focused column under `CenterFocusedColumn::Always`, or a lone column under
  `alwaysCenterSingleColumn`, until the user pans the view away. The span leaves out the space that a tab indicator
  takes along the strip. Its minimum is the largest declared minimum in the column less that space, at most the extent
  of the span. `ScrollingService::centeredResizeSpan` gives it to a compositor. When a compositor resizes the window
  symmetrically in the span, nothing moves at the release.
- `phosphor-engine-rules`: the `excludeOwnWorkspace` window action keeps a matching window out of the own workspaces.
  The registered window field `MatchField::WindowTag` (`windowTag`) matches the tag that an app gives a window
  (xdg-toplevel-tag-v1).
- `phosphor-engine-runtime`: `WindowTracker::refusesOwnWorkspace()` and `WorkspaceController::setOwnWorkspaceRefusal()`
  let the workspace controller ask whether a rule keeps a window out of the own workspaces. `WindowTags.h` adds
  `setWindowTag()` and `windowTag()`, which keep the tag of each window beside its metadata.
  `buildRuleQueryForWindow()` stamps the tag, so a consumer reads it after a rebuild against these headers. The
  release adds functions and constants only. No type changes its layout, so the ABI stays the same.

### Changed

- The libraries build against phosphor-libs 0.3.2, which adds the `windowTag` window metadata key and
  `applyQmlRuntimeFixes()`. In it, a flush of `JsonBackend` writes only the changes of the backend over the file, so
  `Settings` keeps a change that another process saved.

### Fixed

- `phosphor-engine-runtime`: a reload of `Settings` that keeps the unsaved edits (`reloadPreservingLocalEdits()`) now
  also reads the per-screen overrides and the virtual screens from the file, and keeps the unsaved edits of them.
  Before, it kept the old values, and the next save removed a per-screen override that another process had saved.
  A reload that changes the virtual screens emits `virtualScreenConfigsChanged`, held while a `ScreenRenameHold` is open.
- `phosphor-engine-runtime`, `phosphor-engine`, `phosphor-tiles`, `phosphor-tile-engine`, `phosphor-scroll-engine`,
  `phosphor-snap-engine`, `phosphor-zones`: a second monitor of the same model that connects or disconnects flips the id
  of the first output between its bare and its connector-qualified form. The output now keeps its tiling and scrolling
  state on each desktop and activity, and its stashed strips. Its rules, per-screen settings, named workspace pins and
  session layout switches also move to the new id. Each layout that allows the output lists the new id. The record
  of the screen that had focus last moves too, and each disable list that names the output sends its change signal.
  Before, the engines laid out only the current desktop again, and the other desktops lost the order of their windows.
- `phosphor-snap-engine`: a window snapped only on a desktop out of view gets its zone stated again when its output
  returns and the window is re-seated, as a window in view does. Before, only its assignment came back, so the
  compositor did not mark it snapped again and did not re-apply its zone.
- `phosphor-scroll-engine`: a maximize request that names a window in a shared column now takes only that tile out of
  the column. This also holds for a hidden tab and for a column without the focus. Before, such a request maximized the
  whole column, so every tab of it read as maximized. With an own-workspace option on, each tab then got a workspace of
  its own. `ScrollStrip::expelTileFromColumn` expels a tile by its id and keeps the focus.
- `phosphor-engine-runtime`: a window keeps its maximize when it moves to its own workspace and that workspace runs a
  placement mode that is different from the mode of the desktop it came from. A snapping own workspace takes the
  window with no zone, so its frame stays the frame of the maximize. A tiling own workspace of the other tiling engine
  takes a maximized window as maximized to the edges, so the window no longer goes back at once. This holds for a
  window that its tiling engine maximized and for a snapped window that the compositor maximized. The workspace
  controller moves the window with the new `WindowTracker::moveWindowToOwnWorkspace()`.
  `AutotileEngine::maximizeToEdgesOnArrival()` and `ScrollEngine::maximizeToEdgesOnArrival()` keep the maximize for
  the arrival. Any other move of the window drops a maximize kept for an arrival that did not come
  (`dropMaximizeOnArrival()` of both engines).
- `phosphor-snap-engine`: a snapped window that goes to its own workspace gets its zone back when it returns. Before,
  a trip to an own workspace that autotiled or scrolled lost the zone, and the return put the window into the zone at
  the edge that it came from. `SnapEngine` keeps the zones in its own-workspace hold
  (`PlacementEngineBase::holdForOwnWorkspace()`), and the state file of the workspace controller keeps the hold. An
  own workspace that snaps no longer keeps the zone in its own state, so no read there finds the maximized window in
  a zone.
- `phosphor-snap-engine`, `phosphor-tile-engine`, `phosphor-scroll-engine`: the own-workspace hold of a window that
  closed while the daemon was down is found by the bare instance id of the window. The workspace controller drops it
  at start, and a save keeps it. The new `PhosphorEngine/OwnWorkspaceHoldLookup.h` does the lookup.
- `phosphor-engine`, `phosphor-engine-runtime`, `phosphor-snap-engine`: a window on its own workspace goes back to its
  output after the identifier of that output changed. The identifier flips when a monitor of the same model connects
  or leaves. Before, the workspace controller kept the old id, so the output stayed on the own workspace. The
  own-workspace hold of each engine also named a context that the return never reached. Now the records, the
  visitors and the holds follow the new id. The snap engine also moves a snap carried to another activity and a
  float-back owed on a hidden desktop. The new functions `PhosphorEngine::screenIdAfterRename()` and
  `PhosphorEngine::renameOwnWorkspaceHoldScreen()` in `PhosphorEngine/OwnWorkspaceHoldLookup.h` do the rename.
- `phosphor-tile-engine`: a window that comes back from its own workspace to an autotiling desktop is no longer
  maximized there. Before, a window restored on an own workspace that the tile engine did not run came back
  maximized, and so went to a new own workspace again and again.
- `phosphor-engine-runtime`: a dialog, a notification or a window that keeps out of the task bar no longer gets an own
  workspace when it goes fullscreen, is maximized or covers its screen with no frame. A window of this kind already
  did not follow another window to its own workspace.

## [0.2.1] - 2026-12-10

### Added

- phosphor-engine-runtime: `WindowTracker::ownWorkspaceHoldChanged(windowId, held)` says when the placement engines
  start or stop holding a window for its own workspace. A hold starts just before the move there, so a compositor
  can let the window keep its maximize through the move instead of un-maximizing it while it moves. The signal adds to
  the API and changes no existing API or ABI, so this release is a patch release.

### Changed

- The setting descriptions of phosphor-engine-runtime, the messages of `phosphor-pack-validate` and the log messages
  use American spelling, for example "Color of the zone under the cursor". The setting keys do not change.
- The libraries build against phosphor-libs 0.3.1, and the test suite reads the packs of phosphor-shader-packs 0.2.0.

### Fixed

- phosphor-scroll-engine: a window that comes back to its strip from its own workspace is the strip's active column
  again. The compositor reported the window's focus before the window was back in the strip, so the strip kept the
  neighbor that took the focus when the window left, and showed that neighbor.
- phosphor-engine-runtime: the compositor activates the windows that the own workspaces ask for. These are the window
  that comes back from its own workspace, the owner of an own workspace after a visitor closes, and the window that was
  active before an own workspace opened. The request named the window by its bare instance id, and the compositor finds
  a window only by its full id, so it ignored the request.

## [0.2.0] - 2026-12-09

### Added

- `phosphor-engine-runtime`: `ISurfacePresentationHost::RenderBackend::shareGraphicsDevice`. A host that runs the basic
  render loop sets it, and every overlay window then renders through one graphics device
  (`SurfaceManagerConfig::shareGraphicsDevice`) in place of one device for each screen.
- phosphor-zones: `LayoutRegistry::assignmentWriteSeed()`, the entry a read-modify-write of one tuple starts from,
  so that it keeps the session entry inside a layout switch. `setAssignmentEntryDirect()` follows the session-only
  setting inside a `LayoutSwitchScope`. An outside edit of an assignment rule (the rules editor, a reload of the rule
  file) drops the session entries that the changed rule covers. phosphor-engine-runtime opens a `LayoutSwitchScope`
  around the mode toggle and the zone selector drop, so they follow the `SessionOnlyLayoutSwitches` setting too.
- phosphor-zones: session-only layout switches. A write that `LayoutRegistry` makes inside a
  `LayoutRegistry::LayoutSwitchScope` (the cycle, a quick slot, or a caller that opens the scope) goes to an
  in-memory session layer when `setSessionOnlyLayoutSwitchProvider()` returns true. The resolver reads that layer
  before the rule cascade, the rule store does not change, and a saved write drops the session entries that cover it.
  phosphor-engine-runtime: the `SessionOnlyLayoutSwitches` setting (off by default) turns it on for the layout
  shortcuts and the layout picker.
- phosphor-engine-rules: the placement match fields (`MatchFields.h`): `isFloating`, `isSnapped`, `zone`,
  `isTiled`, `mode`, `tiledWindowCount` and `activeLayout`, with the wire strings that `rules.json` holds, as
  `MatchField` ids, and `ModeToken` and `kModeTokens`. A process registers them at its composition root with
  `registerPlacementFields(PhosphorRules::FieldRegistry::instance())`, beside `registerAllActions()`.
- `phosphor-engine-rules`, a new library: the rule action vocabulary of the placement engines and of the compositor
  that hosts them, moved from phosphor-rules with the same wire strings. It holds the action type ids, param keys,
  bounds, token sets, slot ids and tags, the descriptors, `ContextRuleBridge`, `ExclusionRules` and
  `ruleHasLiveEffectAction()`. `registerPlacementActions()`, `registerContextActions()`, `registerAppearanceActions()`
  and `registerAllActions()` register the descriptors and the evaluator scopes, and `evaluatorScope()` gives an
  evaluator its terminal types. It needs only phosphor-rules, so a program that writes rules for a placement host
  can build this library alone.
- `phosphor-engine-runtime`: `test_rules_golden` loads a rules file written before the vocabulary moved and checks
  that it loads, saves and resolves as it did.

- The CMake option `PHOSPHOR_LIBS_INSTALLED` links an installed phosphor-libs, built from the pinned commit, instead
  of building the pinned tree. The Nix package builds phosphor-libs as a derivation of its own, links it with this
  option and propagates it, so the CI caches phosphor-libs. `phosphor-pack-validate` now finds the phosphor-libs
  packages that it links.

- `phosphor-engine-runtime`: `Settings::value()`, `setValue()` and `schema()` give generic access to every declared
  key. `setValue()` fires the same signals as the setter of the key. The new `valueChanged(group, key)` signal
  announces each key that moved, from any writer and from a reload. The range validators of the schema are
  phosphor-config's `RangeValidator`, so a settings page reads each range from the schema.
  ([workspace#58](https://git.phosphor-works.org/phosphor-works-archive/workspace/issues/58))

- `phosphor-pack-validate`, in `tools/phosphor-pack-validate/`: the offline checker of the surface, animation, overlay
  and pointer shader packs, moved from an app and relicensed as
  LGPL-2.1-or-later. It parses each pack's metadata with its runtime's parser and compiles each stage for the Qt RHI
  and, through glslang, for the compositor.

- `phosphor-scroll-engine`: `ScrollEngine::announcedStripEpochs()` gives the strip epoch that `stripContextChanged`
  last announced for each screen. `phosphor-engine-runtime`: `ScrollingService` publishes it as the `stripEpochs`
  property, so a consumer that connects late can read each epoch before the next switch.
  ([workspace#29](https://git.phosphor-works.org/phosphor-works-archive/workspace/issues/29))
- `phosphor-tiles`: shared split-scheme parameters for the algorithms that build a layout from successive splits.
  `pluau.splitSchemeParam`, `splitOrderParam` and `mirrorParam` give the `customParams` definitions, and
  `pluau.splitScheme`, `splitOrder` and `mirrored` read the saved value with a fallback to the default.
  `pluau.splitHorizontally` gives the axis of a split under a scheme, and `pluau.mirrorZones` mirrors a layout from
  left to right. BSP takes `splitScheme` (`Longest side`, the default, or `Alternate`, which turns at each level, so a
  32:9 screen gets a 2 x 2 grid instead of four columns) and `splitOrder` (which of two equal regions splits next).
  Dwindle takes `splitScheme` (`Alternate` by default) and `mirror`, and spiral takes `mirror`.
- `phosphor-tiles`: `ctx.portrait` and `HookState.portrait` tell a script that the screen is taller than wide, from one
  `TilingState::screenPortrait` flag the tile engine sets before each retile. `SplitTree::setRootSplitHorizontal` sets
  the axis the tree alternates from. `pluau.gridShape(count, portrait)` turns the grid on a portrait screen, and
  `pluau.dwindleLayout` takes an optional scheme.
- `phosphor-tiles`, `phosphor-tile-engine` and `phosphor-engine-runtime`: the single-window shape. With the
  `Tiling.Algorithm` key `SingleWindowAspect` (per screen too) at 16:9 or 21:9, a lone tiled window on a wider screen
  keeps the full height at that ratio and is centered (`PhosphorTiles::fitSingleWindow`). The default, Fill, keeps
  the whole screen. An algorithm with `supportsSingleWindow` lays out its own lone window and is not changed.
- An app can embed the libraries (phosphor-libs' `PHOSPHOR_EMBED_APP`): the install then holds only the shared
  libraries that the app's programs link, in the app's own directory. With phosphor-tiles, the type definitions for
  tiling scripts (`pluau.d.luau`) go in `share/phosphor-works/<app>`. Every install rule goes through the functions of
  phosphor-libs' `cmake/PhosphorSuite.cmake`.
- `phosphor-tile-engine`: `AutotileEngine::toggleMaximizeToEdges` maximizes one tiled window to the screen's available
  area with no gaps. The window keeps its tile and its place in the order, and the other tiles keep their rects,
  because the engine applies the maximize after the algorithm. Every algorithm gets it with no change. The batch
  entry carries the `maximizedToEdges` flag, as a scrolling column does. The state ends when the window closes,
  leaves the engine, joins a monocle stack or moves to another desktop or screen. A float sets it aside until the
  window tiles again. `phosphor-engine-runtime`: `AutotileService::toggleMaximizeToEdges`
  is the verb behind it. ([workspace#28](https://git.phosphor-works.org/phosphor-works-archive/workspace/issues/28))
- `phosphor-engine-runtime`: own workspaces. With the `Workspaces.Behavior` option `FullscreenOwnWorkspace`,
  `MaximizedOwnWorkspace` or `BorderlessOwnWorkspace` on (all off by default), `WorkspaceController` moves a window that
  goes fullscreen, that the user maximizes, or that has no decoration and covers its whole screen, to a new workspace
  directly after the one it was on, and shows it. When the window leaves that state it moves back and the monitor shows
  the origin again. When it closes, the monitor shows the origin and the window last active there takes focus. A new
  ordinary window that opens on an own workspace goes to the origin, and its close shows the own workspace again with
  its owner focused. The records and the engines' holds are kept in `own-workspaces.json` in the app's state
  directory, so a daemon restart keeps them.
- `phosphor-engine`: `PlacementEngineBase::holdForOwnWorkspace` and `dropOwnWorkspaceHold`, and the
  `windowMaximizedToEdgesChanged` signal. `phosphor-tile-engine` and `phosphor-scroll-engine` implement the hold: the
  window keeps its maximize across the trip and comes back to its place in the order or its column slot.
  `ScrollEngine::isWindowedFullscreen` and `ScrollEngine::isMaximizedToEdges` answer for one window.
- `phosphor-workspaces`: `WorkspaceReconciler::reorderWorkspace` moves any workspace to a slot of its monitor's list.
- `phosphor-engine`: `EngineSlot::maximizedToEdges`, saved in the placement store. `phosphor-tile-engine` records a
  tile's maximize to edges there and gives it back on the window's first insert after a daemon restart.
- `phosphor-engine`: `<PhosphorEngine/PlacementDecorationPaths.h>` names the decoration path of a window in each
  placement state (`window.tiled`, `window.snapped`, `window.floating`). phosphor-surface held them before.
- `phosphor-engine`: `<PhosphorEngine/SnapAssistSizing.h>` holds the size that the snap-assist card draws a thumbnail
  at, `SnapAssist::thumbnailBoxPx()`, with its constants. phosphor-protocol held them before. A compositor captures
  at this size.
- `phosphor-engine-runtime`: `<PhosphorEngineRuntime/DecorationSurfaces.h>` names the OSD and popup decoration paths
  that the runtime draws, and `registerDecorationSurfaces()` registers the surfaces of a host of the runtime with
  the decoration surface table of phosphor-surface: the placement states, the OSD, the four popups and the `shell`
  family as an open subtree. A host calls it at the start of `main()`.

### Changed

- `phosphor-zones`, `phosphor-engine-runtime` and `ContextRuleBridge` stamp and read the placement fields through
  `WindowQuery::registeredValues` and `MatchField`. A host of `phosphor-engine-runtime` also registers the placement
  match fields: `PhosphorEngineRules::registerPlacementFields(PhosphorRules::FieldRegistry::instance())`.
  `ContextRuleBridge::pinsNonDimensionContextField()` counts a registered context field and an opaque leaf as a pin.
- `phosphor-engine-runtime` takes the config migration from its host. A host installs the schema version of its
  config files and its migration with `setConfigMigrationHost()` from `<PhosphorEngineRuntime/ConfigMigrationHost.h>`.
  The owning `Settings` constructor runs that migration, and the schema and the config backends stamp that version.
  A save keeps each root key whose name starts with an underscore, the host's migration scratch data. The disable rule
  names are a public header, `DisableRuleNames.h`.
- A host of `phosphor-engine-runtime` registers the rule vocabulary before it runs the config migration or constructs
  the runtime: `PhosphorEngineRules::registerAllActions(PhosphorRules::ActionRegistry::instance())`. phosphor-rules
  registers no action of its own any more. The evaluators of the runtime and of `phosphor-zones` take their terminal
  scopes from `evaluatorScope()`.
- phosphor-pack-validate: the compositor bake declares the color hook with the generic names
  `PHOSPHOR_FINALIZE_COLOR` and `phosphorFinalizeColor`, and the lint for a `main()` pack names
  `PHOSPHOR_FINALIZE_COLOR`. The bake and the lint accept no other name of the hook, so the packs must be at a commit
  that uses the generic names.
- The schemas in `data/schemas/` have the `$id` values `urn:phosphor-works:schema:layout` and
  `urn:phosphor-works:schema:scrolling-template`, and titles that name no app. No tracked file names an app, and the
  `App names` CI job checks it.

- Dwindle, dwindle-memory, spiral, grid and aligned-grid start with a top/bottom split on a portrait screen. They used
  to put the first two windows side by side on every screen. A landscape screen is unchanged.
- BSP: two regions within 1% of the same area tie, so the region that splits next is the first one, or the last with
  `splitOrder`. An odd width that floored the first half a pixel short used to send the next split to the second half.
- The libraries' tests build only in this repository's own build, or in a library configured on its own. An app or
  the workspace superbuild that adds the tree with `BUILD_TESTING` on no longer builds them.
- Builds on phosphor-libs `bf8bf88b`, which installs the license notices of the Wayland protocols that
  phosphor-wayland compiles in.
- `phosphor-engine-runtime`: `scrollingCropStraddlers` is on by default, and so is the `IScrollSettings` getter.

### Removed

- `phosphor-engine-runtime`: the migration steps of one app's config file. `ConfigMigration`, `ConfigMigrationUtil.h`,
  `ConfigSchemaVersion`, `ConfigKeys::Legacy` and `ConfigDefaults::legacyConfigFilePath()` are removed. The app
  keeps its steps and installs them with `setConfigMigrationHost()`.
- `phosphor-engine-runtime`: `pruneDisabledDesktopEntries()` and `pruneDisabledActivityEntries()`. The disable rules
  of a desktop or an activity that is absent now stay in the rule store.

### Fixed

- `phosphor-engine-runtime`: `OverlayControlService::highlightZone()`, `highlightZones()` and `clearHighlight()`
  change the overlay's highlight through `IOverlayService` as well as the zone detector's. They set the highlight on the
  detector alone and rebuilt the zone lists, which take the highlight from the overlay's own state, so no zone lit
  up ([workspace#182](https://git.phosphor-works.org/phosphor-works-archive/workspace/issues/182)).
- phosphor-engine-runtime: the layout picker shortcut toggles the picker. A press while the picker is visible hides it,
  as the cheatsheet shortcut does (`closeLayoutPickerOnPress`, `LayoutPickerToggle.h`). Before, the handler always
  called `showLayoutPicker`, which keeps a visible picker open, so the picker stayed open on the second press.
  ([workspace#181](https://git.phosphor-works.org/phosphor-works-archive/workspace/issues/181))
- phosphor-scroll-engine: a mouse resize of a column that the strip centers (the focused column under
  `CenterFocusedColumn::Always`, a lone column under `alwaysCenterSingleColumn`, or a short column under
  `centerShortColumns`) keeps the width or height that the user released it at, bounded to the work area, and the
  relayout centers it. `onWindowResized` read a drag of one edge as a drag from the center and changed the extent by
  twice the drag, so the window got wider or narrower at the release than the user dragged it.
- `phosphor-engine-runtime`: the zone highlight of the zone overlay animates again with the `widget.zoneHighlight`
  profile. Each highlight change writes a new `zones` list, and the zone `Repeater` of `ZoneOverlayContent.qml` and
  of the fallback in `RenderNodeOverlayContent.qml` used that list as its model, so it created every zone delegate
  again and their Behaviors never ran. The model is now the number of zones, and each delegate reads its zone by
  index ([workspace#180](https://git.phosphor-works.org/phosphor-works-archive/workspace/issues/180)).
- `phosphor-engine-runtime`: the overlay shell no longer destroys its swapchain when it unmaps. Qt 6.12 does not free
  the command buffers of a destroyed Vulkan swapchain
  ([QTBUG-153065](https://qt-project.atlassian.net/browse/QTBUG-153065)), so each overlay show and hide leaked GPU
  memory for each screen. A host saves the per-screen device memory with `RenderBackend::shareGraphicsDevice` instead.
  The release on hide can come back once the minimum Qt version has the fix.
- phosphor-engine-runtime: `LayoutService::getLayoutForScreenDesktop()`, `getModeForScreenDesktop()`,
  `getSnappingLayoutForScreenDesktop()` and `getTilingAlgorithmForScreenDesktop()` resolve under the current activity.
  They used the empty activity, so they missed an assignment or a session-only layout switch on the current activity.
  The description of the `SessionOnlyLayoutSwitches` setting names the zone selector and the mode toggle.
- `phosphor-engine-runtime`: the passive overlay shell of each screen releases its swapchain when it unmaps. Before,
  each hidden shell kept its screen-sized color and depth-stencil buffers in GPU memory for as long as the host ran.
  The shell now sets `SurfaceConfig::releaseSwapchainOnHide`.
- `phosphor-engine-runtime`: the rules of a virtual desktop or an activity that is absent now stay in the rule store,
  and apply again when it is back. Before, a start with fewer desktops (a new session, another machine, a nested
  session) or a missing activity deleted their layouts, modes and disable rules from the rules file. A renumber of the
  desktop list still moves the rules with their desktops. Only a removed desktop whose number another desktop holds
  now loses its context rules. `DesktopRemap::settingTarget()` and `renumberDesktopRules()` give this mapping.
- `phosphor-engine-runtime`: a window that closes on a scrolling or autotile screen before its engine adopted it,
  with no placement record of its own, leaves no record. At login, an app's splash screen that opened while the
  daemon started and closed before the engine took it left a floating record, and the app's main window took that
  record and floated instead of taking a column or a tile.
- `phosphor-scroll-engine`: with crop mode off, a column that is partly past a screen edge is resized or parked only
  when another output lies past that edge. Past a free edge it keeps its true rect. On a single screen, a column whose
  minimum size was larger than its part on screen parked although most of it was visible, and its neighbor was resized
  at each focus change. An engine that does not know the other outputs keeps the clamp at each edge.

- `phosphor-placement`, `phosphor-snap-engine`: in the first 60 seconds of a desktop session, a window that opens on a
  monitor where KWin put it before any window had focus is restored to its app's snapped record on another connected
  monitor that snaps. The open claim takes the newest record of the app, on either monitor.
  `WindowTrackingService::setSessionStart()`, `inLoginPhase()` and `LoginPhaseDuration`,
  `SnapEngine::setLoginPhasePredicate()`, `EngineRuntime::setSessionStart()` and
  `PhosphorEngine::loginCrossOutputSnapRestore()` are new. With no session start, nothing changes.

- `phosphor-engine-runtime`: the size an engine restores when a floated window reopens (`sizeRestoreRequested`) follows
  the same policy as the move back to the old position: the mode's `RestoreFloatedWindowsOnLogin` setting and any
  `RestorePosition` rule. It was applied in every case, so a window came back at its old size with the setting off.
  The snapping and tiling descriptions of that setting now name the size and the in-session reopen.
- `phosphor-engine-runtime`: the trigger-list setters of `SettingsService` (`dragActivationTriggers`,
  `zoneSpanTriggers`, `snapAssistTriggers`, `autotileDragInsertTriggers`, `scrollingDragInsertTriggers`,
  `scrollingWheelFocusTriggers` and `scrollingWheelViewTriggers`) refuse a value that is not a list, and a list that
  the schema would shrink: a malformed entry, a wheel entry with no modifier and no button, or more entries than the
  cap. Before, they stored what was left and answered true, so a bad write cleared the binding. Two of them accepted
  a value that was not a list at all. The new `isWholeTriggerList` is the shared check.
- `phosphor-tile-engine`: a tiling state made for a context that is not in view (a desktop the screen does not show,
  as after a daemon restart) starts with the screen's split ratio and master count: its override, or the default of the
  algorithm the screen is pinned to. It took the global values, so such a desktop came back with another ratio.
- `phosphor-engine-runtime`: the snap channel routes a window that opened before the daemon was ready. The daemon-ready sweep counts as a first placement for a window that no engine placed, which `WindowTracker::wasPlacedByAnyEngine` decides from engine slots, not from the geometry-only record. The tiling channel uses the same test.
- `phosphor-scroll-engine`: a saved strip tile outranks another window's floating record when a window opens. `ScrollEngine::stripStashHasTileFor` tells the open path that the stash has a tile for the window.
- `phosphor-scroll-engine`: the own-fullscreen hold (`setWindowFullscreenFloat`) keeps the tile in its column and announces no float, so no other column moves. An opening window does not join the held column, and committed-size and minimum-size reports wait for the end of the hold. `isFullscreenFloated` is renamed `isFullscreenHeld`.
- `phosphor-snap-engine`, `phosphor-tile-engine`: a directional move that takes a window to the next virtual desktop then activates it, so the compositor shows that desktop and the window keeps the focus.
- `phosphor-scroll-engine`: a window that the stash restore focuses as the strip's stashed focus keeps the focus and the stashed view when it is re-seated as a re-placement, such as at a monitor's return. The open path rewound the focus to the column seated first, which left the focused window parked off the screen.

## [0.1.0] - 2026-11-26

The first release. It has 11 libraries: `phosphor-context-resolver`, `phosphor-engine-runtime`, `phosphor-engine`, `phosphor-placement`, `phosphor-scroll-engine`, `phosphor-snap-engine`, `phosphor-tile-engine`, `phosphor-tiles`, `phosphor-workspaces`, `phosphor-zone-rendering`, `phosphor-zones`. The tag `v0.1.0` is commit `bc9c772c`, which PlasmaZones pins.

[Unreleased]: https://github.com/phosphorworks/phosphor-engine-libs/compare/v0.3.0...HEAD
[0.3.0]: https://github.com/phosphorworks/phosphor-engine-libs/compare/v0.2.4...v0.3.0
[0.2.4]: https://github.com/phosphorworks/phosphor-engine-libs/compare/v0.2.3...v0.2.4
[0.2.3]: https://github.com/phosphorworks/phosphor-engine-libs/compare/v0.2.2...v0.2.3
[0.2.2]: https://github.com/phosphorworks/phosphor-engine-libs/compare/v0.2.1...v0.2.2
[0.2.1]: https://github.com/phosphorworks/phosphor-engine-libs/compare/v0.2.0...v0.2.1
[0.2.0]: https://github.com/phosphorworks/phosphor-engine-libs/compare/v0.1.0...v0.2.0
[0.1.0]: https://github.com/phosphorworks/phosphor-engine-libs/releases/tag/v0.1.0
