// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The own-workspace hold of a snapped window: the zones it gives back when the
// window returns from its own workspace (PlacementEngineBase::holdForOwnWorkspace).

#include <PhosphorSnapEngine/SnapEngine.h>
#include <PhosphorSnapEngine/SnapState.h>

#include <PhosphorEngine/OwnWorkspaceHoldLookup.h>

#include "pendingcarries_p.h"

#include <QJsonArray>
#include <QJsonObject>

namespace PhosphorSnapEngine {

void SnapEngine::holdForOwnWorkspace(const QString& windowId)
{
    const QString canonical = canonicalWindowId(windowId);
    // A new trip replaces a hold that an earlier one left.
    dropOwnWorkspaceHold(canonical);
    const std::optional<PhosphorEngine::PlacementStateKey> key = heldKeyForWindow(canonical);
    const SnapState* state = key ? m_states.stateForKey(*key) : nullptr;
    if (!state || !state->isWindowSnapped(canonical)) {
        return; // free or floating: no zone to give back
    }
    const QStringList zoneIds = state->zonesForWindow(canonical);
    if (zoneIds.isEmpty()) {
        return;
    }
    if (!m_pendingCarries) {
        m_pendingCarries = std::make_unique<SnapPendingCarries>();
    }
    m_pendingCarries->ownWorkspaceHolds.insert(canonical, OwnWorkspaceZoneHold{*key, zoneIds});
}

void SnapEngine::dropOwnWorkspaceHold(const QString& windowId)
{
    if (!m_pendingCarries) {
        return;
    }
    OwnWorkspaceHolds& holds = m_pendingCarries->ownWorkspaceHolds;
    if (const auto it = PhosphorEngine::findOwnWorkspaceHold(holds, canonicalWindowId(windowId)); it != holds.end()) {
        holds.erase(it);
    }
}

QJsonObject SnapEngine::ownWorkspaceHoldJson(const QString& windowId) const
{
    if (!m_pendingCarries) {
        return {};
    }
    const OwnWorkspaceHolds& holds = m_pendingCarries->ownWorkspaceHolds;
    const auto it = PhosphorEngine::findOwnWorkspaceHold(holds, canonicalWindowId(windowId));
    if (it == holds.constEnd()) {
        return {};
    }
    QJsonObject obj;
    // The canonical id: the import runs at start, before the registry knows
    // the window and could canonicalize it.
    obj[QLatin1String("id")] = it.key();
    obj[QLatin1String("screen")] = it->origin.screenId;
    obj[QLatin1String("desktop")] = it->origin.desktop;
    obj[QLatin1String("activity")] = it->origin.activity;
    obj[QLatin1String("zones")] = QJsonArray::fromStringList(it->zoneIds);
    return obj;
}

void SnapEngine::restoreOwnWorkspaceHold(const QString& windowId, const QJsonObject& hold)
{
    const QString screen = hold.value(QLatin1String("screen")).toString();
    const int desktop = hold.value(QLatin1String("desktop")).toInt(0);
    QStringList zoneIds;
    for (const QJsonValue& v : hold.value(QLatin1String("zones")).toArray()) {
        if (const QString zoneId = v.toString(); !zoneId.isEmpty()) {
            zoneIds.append(zoneId);
        }
    }
    if (windowId.isEmpty() || screen.isEmpty() || desktop <= 0 || zoneIds.isEmpty()) {
        return;
    }
    const QString id = hold.value(QLatin1String("id")).toString();
    if (!m_pendingCarries) {
        m_pendingCarries = std::make_unique<SnapPendingCarries>();
    }
    m_pendingCarries->ownWorkspaceHolds.insert(
        id.isEmpty() ? canonicalWindowId(windowId) : id,
        OwnWorkspaceZoneHold{
            PhosphorEngine::PlacementStateKey{screen, desktop, hold.value(QLatin1String("activity")).toString()},
            zoneIds, /*outbound=*/false});
}

} // namespace PhosphorSnapEngine
