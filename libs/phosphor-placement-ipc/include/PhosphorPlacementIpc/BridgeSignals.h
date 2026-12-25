// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorplacementipcbridge_export.h"

#include <QLatin1StringView>

#include <span>

namespace PhosphorPlacementIpc {

/// A signal of the engine that `bridge.signal` carries to the compositor.
struct BridgeSignal
{
    /// As in PhosphorProtocol::Service::Interface
    QLatin1StringView interface;
    QLatin1StringView name;
    /// As QMetaMethod::methodSignature() gives it
    const char* signature;
};

/// Each signal that a compositor uses. The host sends no other one, and
/// IpcPlacementTransport::connectSignal() takes no other one.
[[nodiscard]] PHOSPHORPLACEMENTIPCBRIDGE_EXPORT std::span<const BridgeSignal> bridgeSignals();

} // namespace PhosphorPlacementIpc
