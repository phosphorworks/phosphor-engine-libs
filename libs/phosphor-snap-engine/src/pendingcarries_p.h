// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorEngine/EngineTypes.h>

#include <QHash>
#include <QObject>
#include <QRect>
#include <QString>
#include <QStringList>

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

/// The snap engine's carries waiting for their context to show, per canonical
/// window id. Not persisted: a restart leaves the window where it is.
struct SnapPendingCarries
{
    QHash<QString, PendingActivityCarry> byWindow;
    QHash<QString, OwedFloatBack> owedFloatBacks;
};

/// The own-workspace holds of the snap engine, per canonical window id. The
/// workspace controller's state file keeps them (ownWorkspaceHoldJson).
using OwnWorkspaceHolds = QHash<QString, OwnWorkspaceZoneHold>;

/// The holder of the own-workspace holds: a child object of the engine. On
/// this release branch no existing type changes its layout, so the holds
/// are not a member of SnapPendingCarries or of SnapEngine.
class OwnWorkspaceHoldStore : public QObject
{
public:
    using QObject::QObject;
    OwnWorkspaceHolds holds;
};

inline QString ownWorkspaceHoldStoreName()
{
    return QStringLiteral("phosphor-snap-engine-own-workspace-holds");
}

/// The holds of @p engine, or null when it has none yet.
inline OwnWorkspaceHoldStore* ownWorkspaceHoldStore(const QObject* engine)
{
    return dynamic_cast<OwnWorkspaceHoldStore*>(
        engine->findChild<QObject*>(ownWorkspaceHoldStoreName(), Qt::FindDirectChildrenOnly));
}

inline OwnWorkspaceHolds* ownWorkspaceHolds(QObject* engine)
{
    OwnWorkspaceHoldStore* const store = ownWorkspaceHoldStore(engine);
    return store ? &store->holds : nullptr;
}

inline const OwnWorkspaceHolds* ownWorkspaceHolds(const QObject* engine)
{
    const OwnWorkspaceHoldStore* const store = ownWorkspaceHoldStore(engine);
    return store ? &store->holds : nullptr;
}

/// The holds of @p engine, made on the first use.
inline OwnWorkspaceHolds& ensureOwnWorkspaceHolds(QObject* engine)
{
    if (OwnWorkspaceHolds* holds = ownWorkspaceHolds(engine)) {
        return *holds;
    }
    auto* const store = new OwnWorkspaceHoldStore(engine);
    store->setObjectName(ownWorkspaceHoldStoreName());
    return store->holds;
}

/// Whether @p arrival is the trip out of @p canonicalId to its own
/// workspace: the window has a hold for another context and has not arrived
/// anywhere since the hold began. Ends the trip out, so it is true once.
inline bool takeOwnWorkspaceTripOut(OwnWorkspaceHolds* holds, const QString& canonicalId,
                                    const PhosphorEngine::PlacementStateKey& arrival)
{
    if (!holds) {
        return false;
    }
    const auto it = holds->find(canonicalId);
    if (it == holds->end() || it->origin == arrival || !it->outbound) {
        return false;
    }
    it->outbound = false;
    return true;
}

/// Takes the own-workspace hold of @p canonicalId back when the window
/// arrives in the context it left (@p arrival), and gives its zones. Any
/// other arrival (the trip out) keeps the hold and gives nothing.
inline QStringList takeOwnWorkspaceHold(OwnWorkspaceHolds* holds, const QString& canonicalId,
                                        const PhosphorEngine::PlacementStateKey& arrival)
{
    if (!holds) {
        return {};
    }
    const auto it = holds->constFind(canonicalId);
    if (it == holds->constEnd() || !(it->origin == arrival)) {
        return {};
    }
    const QStringList zoneIds = it->zoneIds;
    holds->erase(it);
    return zoneIds;
}

} // namespace PhosphorSnapEngine
