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
inline constexpr QLatin1StringView Strip("strip");
inline constexpr QLatin1StringView Layouts("layouts");
inline constexpr QLatin1StringView Assignments("assignments");
inline constexpr QLatin1StringView Rules("rules");
} // namespace Target

namespace Event {
inline constexpr QLatin1StringView Changed("changed");
inline constexpr QLatin1StringView StatusChanged("statusChanged");
inline constexpr QLatin1StringView ActivitiesChanged("activitiesChanged");
inline constexpr QLatin1StringView WindowsChanged("windowsChanged");
inline constexpr QLatin1StringView FocusChanged("focusChanged");
inline constexpr QLatin1StringView TilesChanged("tilesChanged");
inline constexpr QLatin1StringView ShortcutsChanged("shortcutsChanged");
inline constexpr QLatin1StringView SlotsChanged("slotsChanged");
} // namespace Event

/// The member `state` of a window.
namespace WindowState {
/// In one zone or more
inline constexpr QLatin1StringView Snapped("snapped");
/// In the layout of a screen that tiles or scrolls
inline constexpr QLatin1StringView Tiled("tiled");
/// Out of the layout, because the user or a rule says so
inline constexpr QLatin1StringView Floating("floating");
/// On a desktop with zones, and in none of them
inline constexpr QLatin1StringView Free("free");
} // namespace WindowState

/// How a screen places its windows.
namespace Mode {
inline constexpr QLatin1StringView Snapping("snapping");
inline constexpr QLatin1StringView Tiling("tiling");
inline constexpr QLatin1StringView Scrolling("scrolling");
} // namespace Mode

/// The member `kind` of a layout.
namespace LayoutKind {
inline constexpr QLatin1StringView Zones("zones");
/// A template for a screen that scrolls
inline constexpr QLatin1StringView Template("template");
/// An algorithm for a screen that tiles. No client can write it.
inline constexpr QLatin1StringView Algorithm("algorithm");
} // namespace LayoutKind

/// The member `source` of an assignment.
namespace AssignmentSource {
/// In the rules
inline constexpr QLatin1StringView Saved("saved");
/// Until the host stops
inline constexpr QLatin1StringView Session("session");
/// No assignment
inline constexpr QLatin1StringView Default("default");
} // namespace AssignmentSource

/// The optional parts of a host, as placement.status() lists them.
namespace Capability {
inline constexpr QLatin1StringView Activities("activities");
inline constexpr QLatin1StringView VirtualScreens("virtualScreens");
} // namespace Capability

} // namespace PhosphorPlacementIpc
