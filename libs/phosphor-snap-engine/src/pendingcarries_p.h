// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorEngine/EngineTypes.h>

#include <QHash>
#include <QRect>
#include <QSet>
#include <QString>
#include <QStringList>

#include <memory>

namespace PhosphorSnapEngine {

/// A snap waiting for the activity it was moved to (F550): the zones the
/// window held on each desktop of the activity it left, put into the matching
/// zones of the destination's layout the first time its desktop shows there.
struct PendingActivityCarry
{
    QString screenId;
    QHash<int, QStringList> zonesByDesktop;
    QString fromActivity;
    QString toActivity;
};

/// A float a snapped window kept on a desktop out of view when it moved there
/// (F780). No apply goes now: the client is suspended there and drops the
/// grow. Its frame still stands on the zone it left, so the float-back is
/// re-stated the first time @c key shows, unless the frame has moved since.
struct OwedFloatBack
{
    PhosphorEngine::PlacementStateKey key;
    QRect frame;
};

/// The zones a snapped window held in @c origin when it left for its own
/// workspace (holdForOwnWorkspace). A trip to a desktop that another engine
/// runs releases them, so the return takes them back from here.
struct OwnWorkspaceZoneHold
{
    PhosphorEngine::PlacementStateKey origin;
    QStringList zoneIds;
    /// True until the first arrival in another context, the trip out. Only
    /// that arrival leaves its zone behind: a later one is an ordinary move.
    bool outbound = true;
};

using OwnWorkspaceHolds = QHash<QString, OwnWorkspaceZoneHold>;

/// The snap engine's carries waiting for their context to show, per canonical
/// window id. The carries are not persisted: a restart leaves the window where
/// it is. The workspace controller's state file keeps the own-workspace holds
/// (ownWorkspaceHoldJson).
struct SnapPendingCarries
{
    QHash<QString, PendingActivityCarry> byWindow;
    QHash<QString, OwedFloatBack> owedFloatBacks;
    OwnWorkspaceHolds ownWorkspaceHolds;
    /// The windows that got a place back from the record while it did not show.
    /// The first pass over a context that shows one tells it to the host.
    QSet<QString> untold;
};

/// The carries of @p holder, made on the first use.
inline SnapPendingCarries& pendingCarriesOf(std::unique_ptr<SnapPendingCarries>& holder)
{
    if (!holder) {
        holder = std::make_unique<SnapPendingCarries>();
    }
    return *holder;
}

/// Whether @p arrival is the trip out of @p canonicalId to its own
/// workspace: the window has a hold for another context and has not arrived
/// anywhere since the hold began. Ends the trip out, so it is true once.
inline bool takeOwnWorkspaceTripOut(SnapPendingCarries* carries, const QString& canonicalId,
                                    const PhosphorEngine::PlacementStateKey& arrival)
{
    if (!carries) {
        return false;
    }
    const auto it = carries->ownWorkspaceHolds.find(canonicalId);
    if (it == carries->ownWorkspaceHolds.end() || it->origin == arrival || !it->outbound) {
        return false;
    }
    it->outbound = false;
    return true;
}

/// Takes the own-workspace hold of @p canonicalId back when the window
/// arrives in the context it left (@p arrival), and gives its zones. Any
/// other arrival (the trip out) keeps the hold and gives nothing.
inline QStringList takeOwnWorkspaceHold(SnapPendingCarries* carries, const QString& canonicalId,
                                        const PhosphorEngine::PlacementStateKey& arrival)
{
    if (!carries) {
        return {};
    }
    const auto it = carries->ownWorkspaceHolds.constFind(canonicalId);
    if (it == carries->ownWorkspaceHolds.constEnd() || !(it->origin == arrival)) {
        return {};
    }
    const QStringList zoneIds = it->zoneIds;
    carries->ownWorkspaceHolds.erase(it);
    return zoneIds;
}

} // namespace PhosphorSnapEngine
