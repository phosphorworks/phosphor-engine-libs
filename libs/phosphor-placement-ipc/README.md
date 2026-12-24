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
| `Names.h` | The role socket (`roleSocketPath()`), the version of the interface, and the names of the targets, events and capabilities. |
| `PlacementStatus` | The answer of `placement.status()`: the host, its capabilities, the lock state, and the screens of each engine. |
| `ScreenInfo`, `ScreenPart` | A monitor, and the parts that the user split it into. |
| `DesktopInfo`, `ActivityList` | The virtual desktops and the activities. |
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
| `placement.statusChanged(status)` | The new status. A change of only `focusedWindow` sends no event. |
| `screens.list()` | One `ScreenInfo` for each monitor, with its parts. |
| `screens.get(screen)` | One `ScreenInfo`, also for a part, which has a `monitor`. An empty `screen` is the screen with the focus. |
| `screens.setVirtual(screen, parts)` | Splits the monitor and saves it, or removes the split with an empty list. The position of a part in the list is the number in its ID. A part without a `name` gets a default one. The result is the monitor. |
| `screens.changed(change)` | `revision`, and the IDs of the monitors in `changed` and `removed`. |
| `desktops.list()` | One `DesktopInfo` for each desktop. |
| `desktops.activities()` | `ActivityList`. |
| `desktops.changed(change)` | `revision`. |
| `desktops.activitiesChanged(change)` | `current`, the ID of the current activity. |

`revision` counts the `changed` events of a target. To have a list and each later event of it, subscribe with the query
of the event (`IpcClient::subscribeWithQuery()`).

The function table of the router has the arguments, the results and the errors, so the `schema` of a target shows them.

## Dependencies

- `PhosphorPlacementIpc`: `Qt6::Core`, `PhosphorIpc::PhosphorIpcCore`
- `PhosphorPlacementIpcHost`: `PhosphorPlacementIpc`, `phosphor-engine-runtime`, `phosphor-screens`,
  `phosphor-workspaces`, `phosphor-identity`, `Qt6::Gui`
