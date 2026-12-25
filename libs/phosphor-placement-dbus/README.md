<!-- SPDX-FileCopyrightText: 2026 Phosphor Works Team -->
<!-- SPDX-License-Identifier: LGPL-2.1-or-later -->

# phosphor-placement-dbus

The D-Bus adaptor library for the `org.phosphor_works.Placement` interface. It binds an `EngineRuntime` instance to a
session bus connection for external-bridge daemons and in-process compositors.

## Responsibility

`phosphor-placement-dbus` owns the `QDBusAbstractAdaptor` server bindings, bus-caller authorization helpers, and
the `PlacementDBusHost` registration wrapper. `phosphor-placement-ipc` tells which process the compositor is. Keeping
these server bindings in this library prevents non-server consumers of `phosphor-engine-runtime` from pulling in the
D-Bus adaptors.

## Key types

| Type | Role |
| --- | --- |
| `PlacementDBusHost` | `QObject` and `QDBusContext` host that instantiates, wires, and exports every Placement adaptor on a `QDBusConnection`. |
| `CompositorBridgeAdaptor` | Handles compositor bridge registration for external hosts and refuses external bridges in in-process mode. |
| `ControlAdaptor` | Exposes placement control methods plus host-supplied support report and shutdown callbacks. |
| `DbusHelpers` | Reads `QDBusContext` from the exported host and enforces `admitCompositorReport()`. |
| `DBusVariantUtils` | Recursively unwraps `QDBusArgument` and `QDBusVariant` payloads into plain Qt variants. |

## Use

1. After `EngineRuntime::init()` succeeds, create a `PlacementDBusHost`.
2. When the compositor runs inside the same process, set `HostOptions::mode` to `HostMode::InProcessCompositor`.
3. Call `registerOnBus()` with the session bus connection.
4. Before tearing down the runtime, call `unregisterFromBus()` or `detach()`.

In `HostMode::InProcessCompositor`, `CompositorBridgeAdaptor` refuses external D-Bus `registerBridge()` calls, and
`DbusHelpers::admitCompositorReport()` refuses every external bus caller while permitting direct C++ calls.

## Dependencies

- `Qt6::Core`, `Qt6::DBus`
- `PhosphorEngineRuntime::PhosphorEngineRuntime`
- `PhosphorPlacementIpcHost::PhosphorPlacementIpcHost`, which tells the process of the compositor
- `PhosphorProtocol::PhosphorProtocol`
- `PhosphorScreens::PhosphorScreens`
