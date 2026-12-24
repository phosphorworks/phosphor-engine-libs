// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorplacementipc_export.h"

#include <QLatin1StringView>
#include <QString>

// The names that a placement host and its clients share. A client asks for
// a capability and never for the name of the host.

namespace PhosphorPlacementIpc {

/// The socket name of the program that places the windows of a display.
/// Each host opens it, so a client needs no app name.
inline constexpr QLatin1StringView SocketRole("phosphor-placement");

/// $PHOSPHOR_PLACEMENT_SOCKET, else
/// $XDG_RUNTIME_DIR/phosphor-placement-<display>.sock. Empty when the
/// environment names no runtime directory.
[[nodiscard]] PHOSPHORPLACEMENTIPC_EXPORT QString roleSocketPath();

/// The version of the functions and events. A break raises the major number,
/// and a new function or field raises the minor number.
inline constexpr int ApiMajor = 1;
inline constexpr int ApiMinor = 0;

namespace Target {
inline constexpr QLatin1StringView Placement("placement");
inline constexpr QLatin1StringView Screens("screens");
inline constexpr QLatin1StringView Desktops("desktops");
} // namespace Target

namespace Event {
inline constexpr QLatin1StringView Changed("changed");
inline constexpr QLatin1StringView StatusChanged("statusChanged");
inline constexpr QLatin1StringView ActivitiesChanged("activitiesChanged");
} // namespace Event

/// The optional parts of a host, as placement.status() lists them.
namespace Capability {
inline constexpr QLatin1StringView Activities("activities");
inline constexpr QLatin1StringView VirtualScreens("virtualScreens");
} // namespace Capability

} // namespace PhosphorPlacementIpc
