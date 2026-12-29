// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorplacementipc_export.h"

#include <QLatin1StringView>
#include <QString>
#include <QtTypes>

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
inline constexpr int ApiMinor = 6;

/// The longest request line of the bridge, with a picture of a window or the list of
/// all windows in it. IpcPlacementTransport and the host set it.
inline constexpr qint64 BridgeRequestLineBytes = 8 * 1024 * 1024;

namespace Target {
inline constexpr QLatin1StringView Placement("placement");
inline constexpr QLatin1StringView Screens("screens");
inline constexpr QLatin1StringView Desktops("desktops");
inline constexpr QLatin1StringView Strip("strip");
inline constexpr QLatin1StringView Layouts("layouts");
inline constexpr QLatin1StringView Assignments("assignments");
inline constexpr QLatin1StringView Rules("rules");
inline constexpr QLatin1StringView Settings("settings");
inline constexpr QLatin1StringView Overlay("overlay");
inline constexpr QLatin1StringView Modes("modes");
/// Only when the compositor is another process, and only for it
inline constexpr QLatin1StringView Bridge("bridge");
/// Only when the host gives one of its functions
inline constexpr QLatin1StringView Daemon("daemon");
} // namespace Target

namespace Event {
inline constexpr QLatin1StringView Changed("changed");
inline constexpr QLatin1StringView StateChanged("stateChanged");
inline constexpr QLatin1StringView StatusChanged("statusChanged");
inline constexpr QLatin1StringView ActivitiesChanged("activitiesChanged");
inline constexpr QLatin1StringView WindowsChanged("windowsChanged");
inline constexpr QLatin1StringView FocusChanged("focusChanged");
inline constexpr QLatin1StringView TilesChanged("tilesChanged");
inline constexpr QLatin1StringView ShortcutsChanged("shortcutsChanged");
inline constexpr QLatin1StringView SlotsChanged("slotsChanged");
/// The engine read a file of settings.
inline constexpr QLatin1StringView Applied("applied");
/// A signal of the engine for the bridge
inline constexpr QLatin1StringView Signal("signal");
} // namespace Event

/// The errors of the targets, beside the ones of PhosphorIpc::ErrorCode.
namespace Error {
/// The engine did not do it. The detail has a word for it in `reason`, where the
/// engine gives one.
inline constexpr QLatin1StringView Refused("REFUSED");
/// The mode of the screen does not have the action, or the user turned the mode off.
inline constexpr QLatin1StringView WrongMode("WRONG_MODE");
/// The requested placement mode is not loaded or is disabled.
inline constexpr QLatin1StringView ModeUnavailable("MODE_UNAVAILABLE");
inline constexpr QLatin1StringView NoZone("NO_ZONE");
inline constexpr QLatin1StringView NoDesktop("NO_DESKTOP");
inline constexpr QLatin1StringView NoColumn("NO_COLUMN");
inline constexpr QLatin1StringView NoRule("NO_RULE");
/// No setting has the name.
inline constexpr QLatin1StringView NoKey("NO_KEY");
/// No compositor is connected, or it does not answer.
inline constexpr QLatin1StringView NoCompositor("NO_COMPOSITOR");
/// The number key has no layout for the mode.
inline constexpr QLatin1StringView EmptySlot("EMPTY_SLOT");
/// The program or its files own it, so no client can change it.
inline constexpr QLatin1StringView ReadOnly("READ_ONLY");
/// A file that the client named cannot be read or written, or it is no layout.
inline constexpr QLatin1StringView FileError("FILE_ERROR");
/// The host has no layout editor, or the editor did not start.
inline constexpr QLatin1StringView NoEditor("NO_EDITOR");
/// Nothing is in that direction.
inline constexpr QLatin1StringView NoTarget("NO_TARGET");
/// The caller is not the compositor, or another connection of it is the bridge.
inline constexpr QLatin1StringView NotCompositor("NOT_COMPOSITOR");
/// The compositor has a version of the bridge that the host does not take.
inline constexpr QLatin1StringView Version("VERSION");
/// The member of the detail of an error of bridge.call(), with the name that the
/// engine gives the error (PhosphorCompositor::TransportReply::errorName)
inline constexpr QLatin1StringView EngineName("engineName");
/// The member of the detail of Refused and NoTarget
inline constexpr QLatin1StringView Reason("reason");
} // namespace Error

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
/// On a monitor that is off. It gets its place when the monitor is on again.
inline constexpr QLatin1StringView Waiting("waiting");
} // namespace WindowState

/// How a screen places its windows.
namespace Mode {
inline constexpr QLatin1StringView Snapping("snapping");
inline constexpr QLatin1StringView Tiling("tiling");
inline constexpr QLatin1StringView Scrolling("scrolling");
/// The user turned the placement off. Only a live state has it, and never an assignment.
inline constexpr QLatin1StringView Off("off");
} // namespace Mode

/// The effective strip axis of a screen.
namespace StripAxis {
inline constexpr QLatin1StringView Horizontal("horizontal");
inline constexpr QLatin1StringView Vertical("vertical");
} // namespace StripAxis

/// The member `kind` of a layout.
namespace LayoutKind {
inline constexpr QLatin1StringView Zones("zones");
/// A template for a screen that scrolls
inline constexpr QLatin1StringView Template("template");
/// An algorithm for a screen that tiles. A client can only change its settings.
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
/// The compositor is another process, and uses the target `bridge`.
inline constexpr QLatin1StringView Bridge("bridge");
/// layouts.edit()
inline constexpr QLatin1StringView Editor("editor");
/// daemon.report()
inline constexpr QLatin1StringView SupportReport("supportReport");
/// daemon.quit()
inline constexpr QLatin1StringView Quit("quit");
} // namespace Capability

} // namespace PhosphorPlacementIpc
