<!-- SPDX-FileCopyrightText: 2026 Phosphor Works Team -->
<!-- SPDX-License-Identifier: LGPL-2.1-or-later -->

# phosphor-placement-ipc

The functions of the placement engine on a `phosphor-ipc` socket. A client that uses this library works with each host
of the engine, and it does not need the name of the host.

## Responsibility

The library holds the names of the socket, the targets, the events and the capabilities, and the objects that they
carry. The host and its clients share one codec for each object. The target `PhosphorPlacementIpc` links no engine, so
a client stays small.

The target `PhosphorPlacementIpcHost` has `PlacementIpcHost`. It puts the targets on the routers of a program that
runs the engine. The program makes the routers, opens their sockets, and knows whether the session is locked.

## Key types

| Type | Role |
| --- | --- |
| `Names.h` | The role socket (`roleSocketPath()`), the version of the interface, and the names of the targets, the events, the capabilities, the window states, the modes, the kinds of layout and the sources of an assignment. |
| `PlacementStatus` | The answer of `placement.status()`: the host, its capabilities, the lock state, and the screens of each engine. |
| `ScreenInfo`, `ScreenPart` | A monitor, and the parts that the user split it into. |
| `DesktopInfo`, `ActivityList` | The virtual desktops and the activities. |
| `WindowInfo`, `ZoneInfo`, `TileInfo` | A window, a zone with its windows, and a window of a screen that tiles or scrolls. |
| `ShortcutInfo` | An action that a key can start. |
| `AssignmentInfo` | The mode and the layout of a screen, and where they come from. |
| `PlacementIpcHost` | Registers the targets on one router or more, and decides which calls run while the session is locked. |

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

- The session is locked until the first `setSessionLocked()`. `setVirtual()` then fails with `SESSION_LOCKED`.
- The targets go away when the engine stops (`EngineRuntime::servicesClosing`).
- Ask for a capability, never for the name of the host.
- `fromJson()` ignores a member that it does not know, so an older client works with a newer host. It gives nothing for
  an object without its key member.
- `locked` is true when the object does not have it.

## Targets

| Function or event | What it gives |
| --- | --- |
| `placement.status()` | `PlacementStatus`. `tilingEnabled` and `managedScreens` are about the screens that tile or scroll. `scrollingEnabled` is the setting of the user. |
| `placement.statusChanged(status)` | The new status. A change of only `focusedWindow` or `revision` sends no event. |
| `placement.windows(filter)`, `placement.window(windowId)` | One `WindowInfo` for each window, or the one with the ID. `active` is the window with the focus. The filter has `screen` and `desktop`. A title is empty while the session is locked. |
| `placement.windowsChanged(change)` | `revision`, the new `WindowInfo` objects in `changed`, and the IDs in `removed`. A change of only the geometry sends no event. The titles of a locked session come after the unlock. |
| `placement.focusChanged(change)` | The `windowId` of the window with the focus, and its `screen`. |
| `placement.zones(screen)` | One `ZoneInfo` for each zone of the desktop that the screen shows. `windowsChanged` tells of other windows in them. New gaps or a new free area send no event. |
| `placement.tiles(screen)` | One `TileInfo` for each window of a screen that tiles or scrolls. |
| `placement.tilesChanged(change)` | The `screen` with another answer of `tiles()`. |
| `placement.shortcuts()`, `placement.shortcutsChanged()` | One `ShortcutInfo` for each action. |
| `screens.list()` | One `ScreenInfo` for each monitor, with its parts. |
| `screens.get(screen)` | One `ScreenInfo`, also for a part, which has a `monitor`. An empty `screen` is the screen with the focus. |
| `screens.setVirtual(screen, parts)` | Splits the monitor and saves it, or removes the split with an empty list. The position of a part in the list is the number in its ID. A part without a `name` gets a default one. The result is the monitor. |
| `screens.changed(change)` | `revision`, and the IDs of the monitors in `changed` and `removed`. |
| `desktops.list()` | One `DesktopInfo` for each desktop. |
| `desktops.activities()` | `ActivityList`. |
| `desktops.changed(change)` | `revision`. |
| `desktops.activitiesChanged(change)` | `current`, the ID of the current activity. |
| `strip.get(screen)` | The strip of a screen that scrolls: `model`, `visible`, `blueprint`, `presets` and `groups`. `WRONG_MODE` for another screen. |
| `strip.changed(change)` | The `screen` with a strip that can have changed. |
| `layouts.list(kind)` | The summary of each layout, with its preview. `kind` is `zones`, `template` or `algorithm`. |
| `layouts.get(id)` | One layout with everything that its file has. For an algorithm, it is the preview with the saved settings. |
| `layouts.changed(change)` | `revision`, and the IDs of the layouts in `changed` and `removed`. |
| `assignments.list()` | One `AssignmentInfo` for each saved assignment and each one of this session. |
| `assignments.resolve(screen, desktop, activity)` | The `AssignmentInfo` in effect, with the defaults filled in. |
| `assignments.changed(change)` | `revision`, and the IDs of the `screens`. A saved or session assignment changed, or another one is in effect on a desktop in the current activity. |
| `assignments.slots()`, `assignments.slotsChanged(change)` | The layouts of the number keys, for each mode. `slotsChanged` has a `revision` of its own. |
| `rules.status()` | `revision`, `count`, `persisted` and `windowRulesHeldOnRenumber`. |
| `rules.list()`, `rules.get(id)` | The rules. While the session is locked, they fail with `SESSION_LOCKED`, because a rule can hold the title of a window. |
| `rules.changed(change)` | `revision`, the IDs in `changed` and `removed`, and `persisted`. |

`revision` counts the events `changed` or `windowsChanged` of a target. To have a list and each later event of it,
subscribe with the query of the event (`IpcClient::subscribeWithQuery()`).

The host reads the engine only for a query, and for an event that a client has subscribed to. So the first event after
a subscription can tell of a change that came before it.

`windows()` has each window that the engine places. On a desktop with zones it also has the free ones, which are in no
zone. `state` tells them apart: `snapped`, `tiled`, `floating` or `free`. A dialog that the engine does not place is not
in the list.

The function table of the router has the arguments, the results and the errors, so the `schema` of a target shows them.

## Dependencies

- `PhosphorPlacementIpc`: `Qt6::Core`, `PhosphorIpc::PhosphorIpcCore`
- `PhosphorPlacementIpcHost`: `PhosphorPlacementIpc`, `phosphor-engine-runtime`, `phosphor-screens`,
  `phosphor-workspaces`, `phosphor-zones`, `phosphor-engine`, `phosphor-identity`, `phosphor-layout-api`, `Qt6::Gui`
