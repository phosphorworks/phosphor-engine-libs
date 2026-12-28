// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QHash>
#include <QList>
#include <QMetaObject>
#include <QSet>
#include <QString>

#include <functional>

namespace PhosphorEngineRuntime {

/// The daemon's evacuee ledger. When an output disconnects, KWin moves its
/// windows to another one and each engine parks what it held of them there
/// (IPlacementEngine's evacuee park). This keeps what classifies a window
/// when the output comes back: which output it was parked for, and the KWin
/// state it had before the output went away (S0). A window KWin returns with
/// that state unchanged is re-seated from the park; one the user touched is
/// not. The record of the window keeps the entry and the parked places over a
/// restart (WindowPlacement::waiting).
struct EvacueeLedger
{
    struct Entry
    {
        /// The physical id of the output the window was parked for.
        QString physicalId;
        /// KWin's uuid of that output, once a settle row carried it.
        QString outputUuid;
        /// S0: the window's KWin state when the output went away. Each time that it goes away with the window on it,
        /// the state ends, and the next report that has one sets it again.
        bool hasS0 = false;
        /// The output went away since the last report on the window.
        bool leftNow = false;
        int moveResizeCount = 0;
        int maximizeMode = 0;
        int quickTileMode = 0;
        bool fullscreen = false;
        /// Snap held the window floating there when the output went away. Read
        /// at the park, since the removed-screen prune drops that float (F670).
        bool snapFloating = false;
        /// The user floated the window there, in any mode. The float that it
        /// gets where it lands is then the word of the user too.
        bool userFloating = false;
        /// The window floated there, by the user, a rule or the engine.
        bool isFloating = false;
        /// The entry comes from the record. The first arrival of the window
        /// after the restart is no touch of the user.
        bool isRestored = false;
        /// The entry comes from the record, which names this output. So the
        /// window arrived nowhere since, and its float there is still owed.
        bool owesArrival = false;
    };

    /// By canonical window id: one entry per output the window is parked for.
    QHash<QString, QList<Entry>> entries;
    /// Windows a placement verb placed while an output they were parked for
    /// was away, with the physical ids of those outputs. KWin may pull them
    /// back onto one when it returns, and the settle then re-asserts where
    /// the daemon put them. Dropped once every output it names is back and a
    /// settle was read, and on close (F1049).
    QHash<QString, QStringList> placedAfterEvacuation;
    /// A float an evacuee could not take when its output went away: where it
    /// landed, and which mode's float it is. A known mode is a tiling one: a
    /// snap float in a known context is stated at once.
    struct PendingFloat
    {
        QString screenId;
        /// On several desktops none of which was in view, or on another
        /// activity: the mode it arrives in decides (F1105).
        bool modeUnknown = false;
        /// Snap held it floating, so an arrival in snapping with the mode
        /// unknown floats it there.
        bool snapFloat = false;
        /// The user floated it on the output that went away.
        bool userFloating = false;
    };
    /// Evacuees that could not be adopted floating when their output went away
    /// (minimized, or on a desktop or activity out of view): their first
    /// arrival on the output they landed on, in a mode that owes them the
    /// float, adopts them floating instead of placing them (F643, F1047).
    QHash<QString, PendingFloat> evacueeFloatPending;
    /// Set while the ledger or the runtime itself places a window, so the
    /// engines' announcements from that placement do not read as the user's touch.
    bool adoptInProgress = false;
    /// The daemon's retire primitive, for a settle that reports an output
    /// gone before the daemon's own screen-removed handler ran.
    std::function<void(const QString&)> retirer;
    /// The touch watches on the engines, dropped on every rewire.
    QList<QMetaObject::Connection> touchConnections;
};

} // namespace PhosphorEngineRuntime
