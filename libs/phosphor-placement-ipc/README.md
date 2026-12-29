<!-- SPDX-FileCopyrightText: 2026 Phosphor Works Team -->
<!-- SPDX-License-Identifier: LGPL-2.1-or-later -->

# phosphor-placement-ipc

The functions of the placement engine on a `phosphor-ipc` socket. A client that uses this library works with each host
of the engine, and it does not need the name of the host.

## Responsibility

The library holds the names of the socket, the targets, the events and the capabilities, and the objects that they
carry. The host and its clients share one codec for each object. The target `PhosphorPlacementIpc` links no engine, so
a client stays small.

The target `PhosphorPlacementIpcBridge` has the transport of a compositor whose placement engine is another process.

The target `PhosphorPlacementIpcHost` has `PlacementIpcHost`. It puts the targets on the routers of a program that
runs the engine. The program makes the routers, opens their sockets, and knows whether the session is locked.

## Key types

| Type | Role |
| --- | --- |
| `Names.h` | The role socket (`roleSocketPath()`), the interface version, and the target, event, error, and capability names. It also defines the window states, modes, layout kinds, assignment sources, and strip axes. |
| `PlacementStatus` | The answer of `placement.status()`: the host, its capabilities, the lock state, the screens of each engine, loaded mode summaries, and active mode IDs by screen. |
| `ModeSummaryInfo`, `ModeOverviewActionInfo` | Dynamic summary of one loaded placement mode and its overview actions. |
| `ScreenInfo`, `ScreenPart` | A monitor, and the parts that the user split it into. |
| `DesktopInfo`, `ActivityList` | The virtual desktops and the activities. |
| `WindowInfo`, `ZoneInfo`, `TileInfo` | A window, a zone with its windows, and a window of a screen that tiles or scrolls. |
| `ShortcutInfo` | An action that a key can start. |
| `AssignmentInfo`, `ScreenStateInfo` | The mode and the layout of a screen, where they come from, and the live state per screen. |
| `PlacementIpcHost` | Registers the targets on one router or more, and decides which calls run while the session is locked. |
| `IpcPlacementTransport` | The `IPlacementTransport` of a compositor whose engine is another process. |
| `BridgeValues.h`, `BridgeSignals.h` | The JSON form of the arguments and results of the transport, and the signals that it carries. |
| `CompositorProcess.h` | Which process the compositor is, from the Wayland connection of the host. |

## Use

```cpp
PhosphorIpc::IpcReconnectingClient client(PhosphorPlacementIpc::roleSocketPath());
client.start();

// In the callback of a call to placement.status()
const auto status = PhosphorPlacementIpc::PlacementStatus::fromJson(reply.result.toObject());
if (status && status->capabilities.contains(PhosphorPlacementIpc::Capability::VirtualScreens)) {
    // The host can split a monitor.
}
```

A host registers the targets after `EngineRuntime::start()`:

```cpp
m_placement = std::make_unique<PhosphorPlacementIpc::PlacementIpcHost>(
    m_runtime.get(), PhosphorPlacementIpc::HostOptions{.hostName = name, .hostVersion = version});
router.setAccessCheck([this](const PhosphorIpc::IpcCallInfo& call) {
    return m_placement->hasTarget(call.target) ? m_placement->checkAccess(call) : checkOwnTarget(call);
});
if (!m_placement->registerOn(router)) {
    // Another target has one of the names.
}
m_placement->setSessionLocked(false);
```

A host whose compositor is another process sets the mode `ExternalBridge`, the check of the caller, and a socket for
the pictures of windows:

```cpp
PhosphorPlacementIpc::HostOptions{
    .mode = PhosphorPlacementIpc::HostOptions::Mode::ExternalBridge,
    .hostName = name,
    .hostVersion = version,
    .isCompositor = PhosphorPlacementIpc::waylandCompositorCheck(),
    .descriptorSocket = descriptorSocketPath}
```

The compositor connects its signals, starts the transport, and registers each time that the host is there:

```cpp
PhosphorPlacementIpc::IpcPlacementTransport transport;
connect(&transport, &PhosphorPlacementIpc::IpcPlacementTransport::connected, this, &Effect::registerBridge);
connect(&transport, &PhosphorPlacementIpc::IpcPlacementTransport::disconnected, this, &Effect::forgetTheHost);
transport.start();
```

- The session is locked until the first `setSessionLocked()`. `setVirtual()` then fails with `SESSION_LOCKED`.
- `HostOptions::quit` and `HostOptions::supportReport` give the target `daemon` its functions. When the host sets
  neither, it has no such target. The function without its callback fails with `NOT_SUPPORTED`.
  `placement.status()` has the capability `quit` or `supportReport` for each one that is set.
- `quit` runs from the event loop, after the answer. Stop the routers with `IpcRouter::StopMode::Flush`, so that the
  client gets the answer.
- The targets go away when the engine stops (`EngineRuntime::servicesClosing`).
- Ask for a capability, never for the name of the host.
- `fromJson()` ignores a member that it does not know, so an older client works with a newer host. It gives nothing for
  an object without its key member.
- `locked` is true when the object does not have it.

## Targets

| Function or event | What it gives |
| --- | --- |
| `placement.status()` | `PlacementStatus`. `tilingEnabled` and `managedScreens` are about the screens that tile or scroll. `scrollingEnabled` is the setting of the user. `modes` and `activeModeByScreen` report all loaded modes dynamically. |
| `modes.list()` | Loaded placement mode descriptors, `fallbackModeId`, `hostCapabilities`, and `rejectedPlugins` diagnostics. The host omits `rejectedPlugins` while the session is locked. |
| `modes.state(screen, modeId)` | Runtime mode state, presets, and overview actions for a screen and mode. Empty `modeId` queries the screen's active mode. |
| `modes.invoke(actionId, params, modeId, screen)` | Invokes a mode action on the requested or active mode engine. |
| `modes.setScreenMode(screen, modeId, desktop, activity, sessionOnly)` | Assigns a screen context to any loaded placement mode by canonical mode ID. |
| `modes.changed(change)`, `modes.stateChanged(change)` | `changed` carries `revision` when loaded modes change. `stateChanged` carries `screen` and `modeId` when a screen's active mode or state changes. |
| `placement.statusChanged(status)` | The new status. A change of only `focusedWindow` or `revision` sends no event. |
| `placement.windows(filter)`, `placement.window(windowId)` | One `WindowInfo` for each window, or the one with the ID. `active` is the window with the focus. The filter has `screen` and `desktop`. A title is empty while the session is locked. |
| `placement.windowsChanged(change)` | `revision`, the new `WindowInfo` objects in `changed`, and the IDs in `removed`. A change of only the geometry sends no event. The titles of a locked session come after the unlock. |
| `placement.focusChanged(change)` | The `windowId` of the window with the focus, and its `screen`. |
| `placement.zones(screen)` | One `ZoneInfo` for each zone of the desktop that the screen shows. `windowsChanged` tells of other windows in them. The changes of the zones, the free area and the gaps come from `assignments`, `layouts`, `desktops`, `screens`, `settings` and `rules`. No event comes when the gaps of only one monitor change, so ask again after such a change. |
| `placement.tiles(screen)` | One `TileInfo` for each window of a screen that tiles or scrolls. |
| `placement.tilesChanged(change)` | The `screen` with another answer of `tiles()`. |
| `placement.shortcuts()`, `placement.shortcutsChanged()` | One `ShortcutInfo` for each action. |
| `placement.activate(windowId)`, `placement.moveToDesktop(windowId, desktop)` | They ask the compositor. The events tell when it did it. |
| `placement.setFloating(windowId, floating)`, `placement.toggleFloating(windowId)` | Take a window out of the layout, or put it back. |
| `placement.moveToZone(windowId, zone, screen)` | Puts a window into the zone with the number or the ID. |
| `placement.swap(windowId, otherWindowId)`, `placement.promote(windowId)`, `placement.restoreSize()` | Swap two windows, make a window the first tile, and take the window with the focus out of its place. |
| `placement.focusDirection(direction, screen)` | The `windowId` that gets the focus. `NO_TARGET` when no window is there. |
| `placement.resizeStep(windowId, edges, dx, dy)` | Moves one edge or one corner of a window, and what is next to it. |
| `placement.snapAll(screen)`, `placement.resnap(screen)`, `placement.retile(screen)` | Place the windows of a screen. |
| `placement.toggleTiling(screen)` | Changes between `snapping` and `tiling`, and gives the new `mode`. A screen that scrolls changes to `tiling`. A desktop that is off comes on. `REFUSED` has the `reason` `screen_off` or `activity_off` where the user turned one of the two modes off, `mode_disabled` when the other mode is off for all screens, `mode_rule` when a rule of the user sets the mode, or `no_layout`. `WRITE_FAILED` has `not_saved`. |
| `placement.setDropProxy(screen, proxy)`, `placement.clearDropProxy(screen)` | Registers a picture of the windows on a monitor, which takes the windows that the user drops on it. `screen` is the ID of a monitor. The proxy ends when its connection closes. |
| `screens.list()` | One `ScreenInfo` for each monitor, with its parts, device-pixel size (`pixelSize`, `pixelSizeKnown`), and configured strip axis (`stripAxis`). `stripAxis` uses scrolling settings and geometry, without per-desktop or per-activity rules. |
| `screens.get(screen)` | One `ScreenInfo`, also for a part, which has a `monitor`. An empty `screen` is the screen with the focus. No event tells that this is another screen. |
| `screens.setVirtual(screen, parts)` | Splits the monitor and saves it, or removes the split with an empty list. The position of a part in the list is the number in its ID. A part without a `name` gets a default one. The result is the monitor. |
| `screens.changed(change)` | `revision`, and the IDs of the monitors in `changed` and `removed`. |
| `desktops.list()` | One `DesktopInfo` for each desktop. |
| `desktops.activities()` | `ActivityList`. |
| `desktops.changed(change)` | `revision`. |
| `desktops.activitiesChanged(change)` | `current`, the ID of the current activity. |
| `strip.get(screen)` | The strip of a screen that scrolls: `model`, `visible`, `blueprint`, `presets` and `groups`. `WRONG_MODE` for another screen. |
| `strip.changed(change)` | The `screen` with a strip that can have changed. |
| `strip.focus(column, screen)`, `strip.focusStep(delta, screen)` | The `screen` and the `column` with the focus. A step at the end can go to the next monitor. |
| `strip.moveColumn(from, to, screen)`, `strip.moveToTab(windowId, column)` | Move a column, or a window into a column. |
| `strip.scroll(delta, screen)`, `strip.scrollPixels(pixels, screen)` | Move the view, and not the focus. `delta` is one step of the setting. |
| `strip.toggleMaximizeColumn(windowId)` | The action "Maximize column": the whole width of the strip, with the gaps. |
| `strip.toggleMaximizeToEdges(windowId)` | The action "Maximize to screen edges": no gaps, as the maximize button of a window. The model has it as `maximized`. |
| `strip.link(windowId, delta)`, `strip.unlink(windowId)` | Link a column with the next one (`delta` 1) or the one before (-1), or take it out of its group. |
| `overlay.show(screen)`, `overlay.hide()` | Show the zones of a screen, and hide them. With the setting for it, each monitor shows its zones. |
| `overlay.highlight(zones)` | Highlights only these zones, until the connection closes or another client highlights zones. An empty list ends the highlight of this client. |
| `bridge.open(bridge)` | Makes the connection the bridge, with the `name`, the `apiVersion` and the `capabilities` of the compositor. The result has the `apiVersion` of the host, and the `descriptorSocket` when it has one. A new bridge replaces the one before. |
| `bridge.call(interface, method, args)` | Runs one method of the placement transport. The `values` of the result have the form of `BridgeValues.h`. |
| `bridge.signal(event)` | A signal of the engine: `interface`, `name` and `args`. It goes only to the bridge, without a subscription, and before the answer of the call that caused it. |
| `daemon.quit()` | Ends the program, after the answer. |
| `daemon.report(sinceMinutes)` | The support report as a text. `sinceMinutes` is the age of the oldest log line, and 0 is the default of the program. `BUSY` while another one runs. |
| `layouts.list(kind)` | The summary of each layout, with its preview. `kind` is `zones`, `template` or `algorithm`. |
| `layouts.get(id)` | One layout with everything that its file has. For an algorithm, it is the preview with the saved settings. |
| `layouts.save(layout)` | Replaces the layout or the template with the same `id`, or makes a new one without an `id`. A new template has the `kind` `template`. A member that is left out gets its default. Of a layout with zones, `description`, `showZoneNumbers`, `defaultOrder`, `minAspectRatio`, `maxAspectRatio`, `hiddenFromSelector` and `autoAssign` stay. The `defaultOrder` 999 is none. Of an algorithm, only the gaps, `overlayDisplayMode` and the allowed screens, desktops and activities can change. Leave out its `zones`, because an old preview is `READ_ONLY`. An `id` that no layout has is `INVALID_ARG`. A zone with the ID of a zone in another layout gets a new ID. A zone without a `zoneNumber` gets the number of its place, and two zones with one number are `INVALID_ARG`. The result is the one of `get()`. |
| `layouts.setFlags(id, flags)` | Changes `hidden`, `autoAssign` and `aspectRatio`, all of the given ones or none. An algorithm has only `hidden`, and a template has none. `aspectRatio` of a layout of the program makes a file of the user. The result is the entry of `list()`. |
| `layouts.duplicate(id)`, `layouts.remove(id)` | Make a copy for each screen, desktop and activity, and delete the file of the user. A changed layout of the program is then as the program has it. |
| `layouts.importFile(path)`, `layouts.exportFile(id, path)` | Make a layout or a template from a file, and write one to a file. The path is absolute. An imported layout is for each screen, desktop and activity, and it is not hidden. It gets a new ID when a layout has its ID, and a template always gets one. A long name is cut. A wrong value that the format of the file allows is repaired or left out, and another file is `FILE_ERROR`. The export of an algorithm is `INVALID_ARG`. |
| `layouts.edit(id, screen, kind)` | Starts the layout editor of the host, when it has the capability `editor`. The host gives the editor with `EngineRuntime::setHostApps()`. The `kind` `template` without an `id` opens a new template. |
| `layouts.changed(change)` | `revision`, and the IDs of the layouts in `changed` and `removed`. |
| `assignments.list()` | One `AssignmentInfo` for each saved assignment and each one of this session. |
| `assignments.states()` | One `ScreenStateInfo` for each effective screen on its active desktop, with resolved and raw cascade slots, explicit flags and optional `tiledWindowCount`. `activeAlgorithmId` is the algorithm that tiles, and it is empty when nothing tiles. `mode` is `off` where the user turned the placement off, and `assignedMode` is the mode that runs when it is on. |
| `assignments.resolve(screen, desktop, activity)` | The `AssignmentInfo` in effect, with the defaults filled in. `enabled` is false where nothing places windows because the user turned the placement off for this screen, desktop or activity. A desktop where only tiling or scrolling is off snaps, and `mode` stays the assigned one. |
| `assignments.changed(change)` | `revision`, and the IDs of the `screens`. A saved or session assignment changed, another one is in effect on a desktop in the current activity, or the user turned the placement on or off there. The event also comes when the algorithm that tiles changes. `states()` and `resolve()` have what is in effect. |
| `assignments.apply(changes, sessionOnly)` | Changes assignments, all of them or none, and then moves the windows. A change is `{screen, desktop, activity, mode, layout}`, with `template` in place of `layout` for `scrolling`, or `{screen, desktop, activity, clear: true}`. `sessionOnly` saves nothing. A saved assignment takes effect also when the user switched its rule off. It switches the rule on, and the Rules page shows that. `clear` and `sessionOnly` switch no rule on. The result is the `revision` after it. |
| `assignments.choose(screen, desktop, activity, mode, layout)` | Gives a desktop the mode that the user picks in a shell. It also turns the placement on where the user turned it off for this desktop. Without a `layout`, the desktop keeps the one that it has, and a lock of the layout does not stop the choice. `apply` leaves the "off" lists alone. The result is the `AssignmentInfo` in effect. `REFUSED` has the `reason` `mode_off`, `screen_off`, `activity_off`, `mode_rule` or `wrong_value` in its detail, and `WRITE_FAILED` has `not_saved`. With the `reason` `no_layout`, the assignment is saved with the mode `tiling`, but the desktop has no algorithm. It snaps until it gets one. |
| `assignments.setSlots(changes)` | Changes the layouts of the number keys, all of them or none. A change is `{mode, slot, layout}` or `{mode, slot, clear: true}`. The result is the one of `slots()`. |
| `assignments.applySlot(mode, slot, screen)` | Gives the layout of a number key, and its mode, to the desktop that the screen shows. The user setting for layout switches decides whether it is saved. A saved one switches on a rule that the user switched off, as `apply` does. The result is the `AssignmentInfo` in effect. |
| `assignments.slots()`, `assignments.slotsChanged(change)` | The layouts of the number keys, for each mode. `slotsChanged` has a `revision` of its own. |
| `rules.status()` | `revision`, `count`, `persisted` and `windowRulesHeldOnRenumber`. |
| `rules.list()`, `rules.get(id)` | The rules. While the session is locked, they fail with `SESSION_LOCKED`, because a rule can hold the title of a window. |
| `rules.save(rule)` | Replaces the rule with the same `id`, or makes a new one without an `id`. The result is the rule. |
| `rules.setEnabled(id, enabled)`, `rules.remove(id)` | Turn a rule on or off, and delete it. |
| `rules.changed(change)` | `revision`, the IDs in `changed` and `removed`, and `persisted`. |
| `settings.get(keys)` | The value in effect for each name, or for all settings with an empty list. While the session is locked, a setting that can have a path is not in it. |
| `settings.schema(keys)` | The `type`, `default`, `min`, `max` and `values` of each setting, and `readOnly` and `preview`. |
| `settings.set(values)` | Changes the settings and writes them, all of them or none. Of the two names of a color, such as `highlightColor` and `highlightColorRaw`, the second one counts. The result has the values in effect. |
| `settings.preview(values)`, `settings.endPreview()` | Use values without a file, for one client at a time. `preview` in the schema tells which settings it takes. It ends when `set` or the file changes one of its settings, and when the connection closes. |
| `settings.status()` | `revision`, and in `applied` the last `settings.applied` of each file. |
| `settings.runningWindows()` | `appId`, `title` and `windowClass` of each window that the compositor has. |
| `settings.changed(change)` | `revision`, and the names in `keys`. After an unlock, it also names what an answer left out. |
| `settings.applied(file)` | The engine read `file` with another content. `revision` counts these events, and `hash` is the SHA-256 of the bytes. `errors` has the `key` and the `reason` of each value that is not in effect. Of an object, only the numbers and switches that the setting keeps are compared, and nothing of `motionProfileTree`. |

These errors are in `Names.h`, beside the ones of `phosphor-ipc`:

| Error | When |
| --- | --- |
| `REFUSED` | The engine declines the action. The member `reason` of the detail is one word, where the engine gives one. |
| `WRONG_MODE` | The mode of the screen does not have the action, or the user turned the mode off. |
| `MODE_UNAVAILABLE` | The requested placement mode is not loaded or is disabled. |
| `NO_ZONE`, `NO_DESKTOP`, `NO_COLUMN`, `NO_RULE`, `NO_KEY` | There is no such thing. |
| `NO_COMPOSITOR` | No compositor is connected, or it does not answer. |
| `READ_ONLY` | The program owns the layout, or a client cannot change this member of it. |
| `FILE_ERROR` | The file that the client named cannot be read or written, or it is no layout. |
| `NO_EDITOR` | The host has no layout editor, or the editor did not start. |
| `EMPTY_SLOT` | The number key has no layout for the mode. |
| `NOT_COMPOSITOR` | The caller is not the compositor, or its connection is not the bridge. |
| `VERSION` | The host does not take the version of the bridge. The detail has the `apiVersion` of the host. |
| `NO_TARGET` | Nothing more is in that direction, for the focus or for the view of a strip. The detail can have a `reason` too. |

`active` is the window with the focus, for each window of an action. While the session is locked, each
action fails with `SESSION_LOCKED`, except `overlay.hide()` and `daemon.quit()`.

A write checks all its values first. With one wrong value it changes nothing. The detail of `INVALID_ARG` then has the
place. `index` is the position in a list, and `path` is the member, for example `actions[1]`. A change in a list can
have both. When the file cannot be written, the error is `WRITE_FAILED`, and the engine keeps what it had.

`revision` counts the events `changed` or `windowsChanged` of a target. To have a list and each later event of it,
subscribe with the query of the event (`IpcClient::subscribeWithQuery()`).

The host reads the engine only for a query, and for an event that a client has subscribed to. So the first event after
a subscription can tell of a change that came before it.

`windows()` has each window that the engine places. On a desktop with zones it also has the free ones, which are in no
zone. `state` tells them apart: `snapped`, `tiled`, `floating` or `free`. A dialog that the engine does not place is not
in the list.

A monitor that is off is no screen of the engine, but its windows can stay on it. In each mode, such a window has the
state `waiting`, no zones, and the ID of that monitor as `screen`. `screens.list()` does not have the monitor, and the
filter `screen` does not take it. With `desktop` 0, the list has only the windows of the screens that are on. Do not
show the window on another monitor. The state ends when the monitor is on again, or when the window goes to another one.
A host tells of these windows with `WindowTracker::setWaitingScreenResolver()`. A host that does not know them never
sends the state.

The target `bridge` exists only in the mode `ExternalBridge`, with the capability `bridge`. For each caller that is not
the compositor, it fails with `ACCESS_DENIED`. The bridge can call each function while the session is locked. When its
connection closes, its drag ends, and `EngineRuntime::hasCompositor()` is false.

The function table of the router has the arguments, the results and the errors, so the `schema` of a target shows them.

## Dependencies

- `PhosphorPlacementIpc`: `Qt6::Core`, `PhosphorIpc::PhosphorIpcCore`
- `PhosphorPlacementIpcBridge`: `PhosphorPlacementIpc`, `phosphor-compositor`, `phosphor-protocol`, and `Qt6::DBus` for
  the type of a file descriptor
- `PhosphorPlacementIpcHost`: `PhosphorPlacementIpc`, `PhosphorPlacementIpcBridge`, `phosphor-engine-runtime`,
  `phosphor-screens`, `phosphor-workspaces`, `phosphor-zones`, `phosphor-context-resolver`, `phosphor-scroll-engine`,
  `phosphor-engine`, `phosphor-identity`, `phosphor-layout-api`, `phosphor-rules`, `phosphor-protocol`, `Qt6::DBus`,
  `Qt6::Gui`, `Wayland::Client`
