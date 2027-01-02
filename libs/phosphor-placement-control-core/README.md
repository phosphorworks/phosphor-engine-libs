<!-- SPDX-FileCopyrightText: 2026 Phosphor Works Team -->
<!-- SPDX-License-Identifier: LGPL-2.1-or-later -->

# phosphor-placement-control-core

Shared session, host discovery, and IPC client library for placement settings control modules. Modules link it to share
one resolved host, config backend, rule store, and IPC client per application.

## Responsibility

The library resolves the active placement host through `PhosphorConfig::HostDirectory("placement")` or an installed
`PlacementSettingsHost`. It probes the peer process ID of the host's IPC socket to pick the running host.

It owns `PlacementControlSession`, the shared per-application session that opens the host's config backend and loads the
rule store beside it. Both the primary placement module and sibling per-mode modules share that session through
`PlacementControlSession::forApplication()`.

It also provides `PlacementIpcClient`, `PlacementServiceWatcher`, and `ISettingsSession` so control modules do not
duplicate socket reconnection, service status probing, or page-session coordination.

## Key types

| Type | Purpose |
| --- | --- |
| `ResolvedPlacementHost` | The resolved placement host: its source, config file path, IPC socket path, schema version, descriptor, and capability helpers. |
| `HostCapability` (namespace) | Well-known host capability tokens such as `DynamicWorkspaces`, `ExternalWindowDecorations`, `KWinEffects`, `CompositorOutputs`, and `VirtualScreens`. |
| `HostProgram` (namespace) | Well-known keys of the program names of a host, such as `LayoutEditor`. |
| `PlacementControlSession` | Per-application session owning `RuleStore`, `RuleStoreWatcher`, `PlacementIpcClient`, `PlacementServiceWatcher`, and `PlacementCoreSettings` over one shared config backend. |
| `PlacementIpcClient` | Asynchronous reconnecting client for the placement IPC socket with deduplicated subscriptions. |
| `PlacementServiceWatcher` | Tracks whether the placement service answers `placement.status()` as running over `PlacementIpcClient`. |
| `ISettingsSession` | Abstract interface for per-page dirty state, Reset, Discard, factory defaults, and config health. |

## Use

Link `PhosphorPlacementControlCore::PhosphorPlacementControlCore` from a control module target:

```cmake
target_link_libraries(my_placement_module PRIVATE PhosphorPlacementControlCore::PhosphorPlacementControlCore)
```

Resolve the active host and create a session in `IControlModule::registerInto()`:

```cpp
const auto host = PhosphorPlacementControlCore::resolvePlacementHost();
if (!host.isValid()) {
    return;
}
auto session = PhosphorPlacementControlCore::PlacementControlSession::create(context, host);
```

A sibling module looks up the active session for its application with `PlacementControlSession::forApplication(app)`.

## Dependencies

- `Qt6::Core`
- [`phosphor-engine-runtime`](../phosphor-engine-runtime/README.md)
- [`phosphor-placement-ipc`](../phosphor-placement-ipc/README.md)
- [`phosphor-config`](https://github.com/phosphorworks/phosphor-libs/blob/main/libs/phosphor-config/README.md),
  [`phosphor-control`](https://github.com/phosphorworks/phosphor-libs/blob/main/libs/phosphor-control/README.md),
  [`phosphor-ipc`](https://github.com/phosphorworks/phosphor-libs/blob/main/libs/phosphor-ipc/README.md),
  [`phosphor-protocol`](https://github.com/phosphorworks/phosphor-libs/blob/main/libs/phosphor-protocol/README.md),
  [`phosphor-rules`](https://github.com/phosphorworks/phosphor-libs/blob/main/libs/phosphor-rules/README.md)
