// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// moveWindowToZone, swapWindowsById moved to SnapService
// (src/runtime/services/snapservice/commit.cpp).
//
// getWindowState, getAllWindowStates stay — they are cross-mode queries
// over every engine's state.

#include <PhosphorEngineRuntime/WindowTracker.h>
#include <PhosphorEngineRuntime/Logging.h>
#include <PhosphorPlacement/WindowTrackingService.h>
#include <PhosphorZones/LayoutRegistry.h>

#include <array>

namespace PhosphorEngineRuntime {

PhosphorProtocol::WindowStateEntry WindowTracker::stateRowFor(const QString& windowId) const
{
    // A window a tiling engine tracks reads as that engine has it, unless snap
    // holds it on a context that runs snapping: a snap zone kept on a context
    // that no longer runs snapping is memory for a return, not a placement.
    // The engine holding it in the context in view first, as
    // lastActiveScreenName reads it (F216): another context's tile or column
    // says nothing about where the window is. Else any engine tracking it.
    PhosphorEngine::PlacementEngineBase* tiling = nullptr;
    QString tilingScreen;
    const QList<PhosphorEngine::PlacementEngineBase*> engines = registeredEngines();
    for (PhosphorEngine::PlacementEngineBase* engine : engines) {
        if (!engine || engine == m_snapEngine.data()) {
            continue;
        }
        const QString held = engine->heldScreenForWindow(windowId);
        if (!held.isEmpty()) {
            tiling = engine;
            tilingScreen = held;
            break;
        }
    }
    for (PhosphorEngine::PlacementEngineBase* engine : engines) {
        if (!tiling && engine && engine != m_snapEngine.data() && engine->isWindowTracked(windowId)) {
            tiling = engine;
            tilingScreen = engine->screenForTrackedWindow(windowId);
        }
    }
    if (tiling) {
        const auto snapKey = m_snapEngine ? m_snapEngine->heldKeyForWindow(windowId) : std::nullopt;
        const bool snapPlaces = snapKey
            && (!m_layoutManager
                || m_layoutManager->assignmentEntryForScreen(snapKey->screenId, snapKey->desktop, snapKey->activity)
                        .effectiveModeId()
                    == PhosphorLayout::ModeId::Snapping);
        if (!snapPlaces) {
            return PhosphorProtocol::WindowStateEntry{
                windowId,
                QString(),
                tilingScreen, // where it is held in view, else where it is tracked
                !tiling->isWindowTiled(windowId),
                QString(), // changeType: empty for query
                QStringList(),
                m_service->isWindowSticky(windowId),
            };
        }
    }
    return PhosphorProtocol::WindowStateEntry{
        windowId,
        m_service->zoneForWindow(windowId),
        m_service->screenForWindow(windowId),
        m_service->isWindowFloating(windowId),
        QString(), // changeType: empty for query (not a state change event)
        m_service->zonesForWindow(windowId),
        m_service->isWindowSticky(windowId),
    };
}

PhosphorProtocol::WindowStateEntry WindowTracker::getWindowState(const QString& windowId)
{
    if (windowId.isEmpty()) {
        qCWarning(lcDbusWindow) << "getWindowState: empty window ID";
        return PhosphorProtocol::WindowStateEntry{};
    }
    return stateRowFor(windowId);
}

PhosphorProtocol::WindowStateList WindowTracker::getAllWindowStates()
{
    // Every window an engine holds: snap's snapped and floating windows, and
    // every registered window a tiling engine tracks in any context (a
    // background desktop's tile included).
    QSet<QString> allWindowIds;
    const QStringList snapped = m_service->snappedWindows();
    for (const QString& windowId : snapped) {
        allWindowIds.insert(windowId);
    }
    const QStringList floating = m_service->floatingWindows();
    for (const QString& windowId : floating) {
        allWindowIds.insert(windowId);
    }
    // m_shellWindowFacts holds a row for every registered window, keyed by its
    // canonical id; WindowRegistry has no walk over every id.
    QList<PhosphorEngine::PlacementEngineBase*> nonSnapEngines;
    for (PhosphorEngine::PlacementEngineBase* engine : registeredEngines()) {
        if (engine && engine != m_snapEngine.data()) {
            nonSnapEngines.append(engine);
        }
    }
    if (!nonSnapEngines.isEmpty()) {
        for (auto it = m_shellWindowFacts.cbegin(); it != m_shellWindowFacts.cend(); ++it) {
            const QString& windowId = it.key();
            for (const PhosphorEngine::PlacementEngineBase* engine : std::as_const(nonSnapEngines)) {
                if (engine->isWindowTracked(windowId)) {
                    allWindowIds.insert(windowId);
                    break;
                }
            }
        }
    }

    PhosphorProtocol::WindowStateList result;
    result.reserve(allWindowIds.size());
    for (const QString& windowId : std::as_const(allWindowIds)) {
        result.append(stateRowFor(windowId));
    }
    return result;
}

} // namespace PhosphorEngineRuntime
