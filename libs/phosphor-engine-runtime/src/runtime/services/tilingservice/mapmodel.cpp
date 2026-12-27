// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The placement-map surfaces of TilingService: the per-screen replay of the
// last tile batch (currentTilesJson) and the engine-managed focused window
// with its change signal (managedFocusedWindow / focusedWindowChanged).
// Split from tilingadaptor.cpp and relay.cpp by concern. The lifecycle
// dispatch and the engine relays stay where they were and call the hooks
// defined here.

#include <PhosphorEngineRuntime/TilingService.h>

#include <PhosphorEngineRuntime/Logging.h>
#include <PhosphorEngineRuntime/WindowTracker.h>
#include <PhosphorEngineRuntime/WindowTrackerInternal.h>

#include <PhosphorEngine/IPlacementEngine.h>
#include <PhosphorEngine/WindowRegistry.h>
#include <PhosphorIdentity/WindowId.h>
#include <PhosphorProtocol/WindowTypes.h>
#include <PhosphorScreens/ScreenIdentity.h>
#include <PhosphorZones/LayoutRegistry.h>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>

namespace PhosphorEngineRuntime {

namespace {
/// The replay's keys, spelled to match what relayTileRequestsJson PARSES
/// (relay.cpp reads the same literals off the engines' batch JSON), so a
/// client can feed a replay back through the same reader. zoneId is the one
/// key the reader does not parse: it is written for shape parity only. Kept beside the
/// serializer rather than in the protocol header because the batch JSON is
/// an in-process contract between the engines and this adaptor, not a wire
/// vocabulary the effect reads.
inline QLatin1String windowIdKey()
{
    return QLatin1String("windowId");
}
inline QLatin1String xKey()
{
    return QLatin1String("x");
}
inline QLatin1String yKey()
{
    return QLatin1String("y");
}
inline QLatin1String widthKey()
{
    return QLatin1String("width");
}
inline QLatin1String heightKey()
{
    return QLatin1String("height");
}
inline QLatin1String screenIdKey()
{
    return QLatin1String("screenId");
}
inline QLatin1String monocleKey()
{
    return QLatin1String("monocle");
}
inline QLatin1String floatingKey()
{
    return QLatin1String("floating");
}
inline QLatin1String zoneIdKey()
{
    return QLatin1String("zoneId");
}
} // namespace

// ═══════════════════════════════════════════════════════════════════════════
// currentTilesJson
// ═══════════════════════════════════════════════════════════════════════════

QList<QPair<QString, QStringList>> TilingService::recordTileBatch(const PhosphorProtocol::TileRequestList& requests)
{
    // One list per screen the batch names, REPLACED rather than merged: the
    // engines emit a screen's whole placement per batch (the emit-on-change
    // gate is per entry, but a batch that names a screen at all carries every
    // entry that moved on it), so the newest batch is the whole truth for
    // that screen and an older entry it does not repeat would be a stale
    // rect. Grouped in one pass so a batch naming two screens costs one walk.
    QHash<QString, PhosphorProtocol::TileRequestList> grouped;
    QHash<QString, QSet<QString>> nextTiled;
    QHash<QString, QSet<QString>> floatingInBatch;
    QHash<QString, QString> tiledScreenInBatch;
    QSet<QString> immediateScreens;

    for (const PhosphorProtocol::TileRequestEntry& entry : requests) {
        grouped[entry.screenId].append(entry);
        if (entry.floating) {
            floatingInBatch[entry.screenId].insert(entry.windowId);
        } else {
            nextTiled[entry.screenId].insert(entry.windowId);
            tiledScreenInBatch.insert(entry.windowId, entry.screenId);
            if (entry.viewImmediate) {
                immediateScreens.insert(entry.screenId);
            }
        }
    }
    for (auto it = grouped.cbegin(); it != grouped.cend(); ++it) {
        m_lastTileBatchPerScreen.insert(it.key(), it.value());
    }

    QList<QPair<QString, QStringList>> untiledPerScreen;
    QStringList screens = grouped.keys();
    screens.sort();

    const QString currentActivity = (m_windowTracker && m_windowTracker->layoutRegistry())
        ? m_windowTracker->layoutRegistry()->currentActivity()
        : QString();

    for (const QString& screenId : std::as_const(screens)) {
        const QSet<QString> floatedHere = floatingInBatch.value(screenId);
        if (!floatedHere.isEmpty()) {
            auto prevIt = m_lastTiledWindowsPerScreen.find(screenId);
            if (prevIt != m_lastTiledWindowsPerScreen.end()) {
                for (const QString& wid : floatedHere) {
                    prevIt.value().remove(wid);
                }
                if (prevIt.value().isEmpty()) {
                    m_lastTiledWindowsPerScreen.erase(prevIt);
                }
            }
            auto knownIt = m_knownTiledWindowsPerScreen.find(screenId);
            if (knownIt != m_knownTiledWindowsPerScreen.end()) {
                for (const QString& wid : floatedHere) {
                    const QString canonical = m_windowTracker ? m_windowTracker->shadowWindowId(wid) : wid;
                    knownIt.value().remove(wid);
                    knownIt.value().remove(canonical);
                }
                if (knownIt.value().isEmpty()) {
                    m_knownTiledWindowsPerScreen.erase(knownIt);
                }
            }
        }

        const QSet<QString> current = nextTiled.value(screenId);
        // Floats-only batches and immediate auto-scroll heartbeat ticks do not change tiled membership.
        if (current.isEmpty() || immediateScreens.contains(screenId)) {
            continue;
        }

        const QSet<QString> previous = m_lastTiledWindowsPerScreen.value(screenId);
        m_lastTiledWindowsPerScreen.insert(screenId, current);
        QSet<QString>& knownOnScreen = m_knownTiledWindowsPerScreen[screenId];
        for (const QString& wid : current) {
            const QString canonical = m_windowTracker ? m_windowTracker->shadowWindowId(wid) : wid;
            knownOnScreen.insert(canonical);
            m_owedFreePlacementFromTiling.remove(wid);
            m_owedFreePlacementFromTiling.remove(canonical);
        }

        // Single-owner sweep: a window tiled on this screen no longer belongs to another screen's tiled set.
        for (auto otherIt = m_lastTiledWindowsPerScreen.begin(); otherIt != m_lastTiledWindowsPerScreen.end();) {
            if (otherIt.key() == screenId) {
                ++otherIt;
                continue;
            }
            for (const QString& wid : current) {
                otherIt.value().remove(wid);
            }
            if (otherIt.value().isEmpty()) {
                otherIt = m_lastTiledWindowsPerScreen.erase(otherIt);
            } else {
                ++otherIt;
            }
        }
        for (auto otherIt = m_knownTiledWindowsPerScreen.begin(); otherIt != m_knownTiledWindowsPerScreen.end();) {
            if (otherIt.key() == screenId) {
                ++otherIt;
                continue;
            }
            for (const QString& wid : current) {
                const QString canonical = m_windowTracker ? m_windowTracker->shadowWindowId(wid) : wid;
                otherIt.value().remove(wid);
                otherIt.value().remove(canonical);
            }
            if (otherIt.value().isEmpty()) {
                otherIt = m_knownTiledWindowsPerScreen.erase(otherIt);
            } else {
                ++otherIt;
            }
        }

        QStringList released;
        const int shownDesktop = m_windowTracker ? WindowTrackingInternal::shownDesktop(*m_windowTracker, screenId) : 0;
        for (const QString& wid : previous) {
            if (current.contains(wid) || floatedHere.contains(wid)) {
                continue;
            }
            if (const auto movedIt = tiledScreenInBatch.constFind(wid);
                movedIt != tiledScreenInBatch.constEnd() && movedIt.value() != screenId) {
                continue;
            }
            if (m_windowTracker
                && (m_windowTracker->isInteractiveDragWindow(wid) || m_windowTracker->isWindowFloating(wid))) {
                continue;
            }
            bool heldElsewhere = false;
            const auto checkEngines = [&](const QVector<PhosphorEngine::IPlacementEngine*>& engines) {
                for (const PhosphorEngine::IPlacementEngine* engine : engines) {
                    const QString held = engine->heldScreenForWindow(wid);
                    if (!held.isEmpty() && !PhosphorScreens::ScreenIdentity::screensMatch(held, screenId)) {
                        heldElsewhere = true;
                        break;
                    }
                }
            };
            checkEngines(m_lifecycleEngines);
            if (!heldElsewhere) {
                checkEngines(m_membershipEngines);
            }
            if (!heldElsewhere && m_windowTracker) {
                QString resolvedScreen = m_windowTracker->resolveScreenForWindow(wid);
                if (resolvedScreen.isEmpty() && m_screenManager) {
                    const QRect frame = m_windowTracker->frameGeometry(wid);
                    if (frame.isValid()) {
                        resolvedScreen = WindowTrackingInternal::screenContaining(m_screenManager, frame.center());
                    }
                }
                if (!resolvedScreen.isEmpty()
                    && !PhosphorScreens::ScreenIdentity::screensMatch(resolvedScreen, screenId)) {
                    heldElsewhere = true;
                }
            }
            if (heldElsewhere) {
                continue;
            }
            if (m_windowTracker && m_windowRegistry) {
                const QString instanceId = PhosphorIdentity::WindowId::extractInstanceId(wid);
                if (m_windowRegistry->contains(instanceId)
                    && WindowTrackingInternal::ownDesktopOn(m_windowTracker->windowDesktopContext(wid), shownDesktop,
                                                            currentActivity)
                        != 0) {
                    continue;
                }
            }
            released.append(wid);
        }

        if (!released.isEmpty()) {
            if (auto knownIt = m_knownTiledWindowsPerScreen.find(screenId);
                knownIt != m_knownTiledWindowsPerScreen.end()) {
                for (const QString& wid : released) {
                    const QString canonical = m_windowTracker ? m_windowTracker->shadowWindowId(wid) : wid;
                    knownIt.value().remove(wid);
                    knownIt.value().remove(canonical);
                }
                if (knownIt.value().isEmpty()) {
                    m_knownTiledWindowsPerScreen.erase(knownIt);
                }
            }
            released.sort();
            untiledPerScreen.append({screenId, released});
        }
    }

    return untiledPerScreen;
}

QString TilingService::lastTiledScreen(const QString& windowId) const
{
    for (const auto* const tiled : {&m_lastTiledWindowsPerScreen, &m_knownTiledWindowsPerScreen}) {
        for (auto it = tiled->cbegin(); it != tiled->cend(); ++it) {
            if (it.value().contains(windowId)) {
                return it.key();
            }
        }
    }
    return {};
}

void TilingService::forgetTiledWindow(const QString& windowId)
{
    dropFromTiledSets(windowId, QString());
}

void TilingService::forgetTileOffScreen(const QString& windowId, const QString& keptScreenId)
{
    if (windowId.isEmpty() || keptScreenId.isEmpty()) {
        return;
    }
    dropFromTiledSets(windowId, keptScreenId);
    // A batch that waits, or one that the replay gives again, would put the window back on the screen that it left.
    const QString canonical = m_windowTracker ? m_windowTracker->shadowWindowId(windowId) : windowId;
    const auto isOldTile = [&](const PhosphorProtocol::TileRequestEntry& entry) {
        return (entry.windowId == windowId || entry.windowId == canonical)
            && !PhosphorScreens::ScreenIdentity::screensMatch(entry.screenId, keptScreenId);
    };
    for (PhosphorProtocol::TileRequestList& batch : m_tileBatchesHeldForAnnounce) {
        batch.removeIf(isOldTile);
    }
    m_tileBatchesHeldForAnnounce.removeIf([](const PhosphorProtocol::TileRequestList& batch) {
        return batch.isEmpty();
    });
    for (auto it = m_lastTileBatchPerScreen.begin(); it != m_lastTileBatchPerScreen.end();) {
        it.value().removeIf(isOldTile);
        if (it.value().isEmpty()) {
            it = m_lastTileBatchPerScreen.erase(it);
        } else {
            ++it;
        }
    }
}

void TilingService::dropFromTiledSets(const QString& windowId, const QString& keptScreenId)
{
    if (windowId.isEmpty()) {
        return;
    }
    const QString canonical = m_windowTracker ? m_windowTracker->shadowWindowId(windowId) : windowId;
    for (auto* const tiled : {&m_lastTiledWindowsPerScreen, &m_knownTiledWindowsPerScreen}) {
        for (auto it = tiled->begin(); it != tiled->end();) {
            if (!keptScreenId.isEmpty() && PhosphorScreens::ScreenIdentity::screensMatch(it.key(), keptScreenId)) {
                ++it;
                continue;
            }
            it.value().remove(windowId);
            it.value().remove(canonical);
            if (it.value().isEmpty()) {
                it = tiled->erase(it);
            } else {
                ++it;
            }
        }
    }
}

void TilingService::forgetTileEntriesForWindow(const QString& windowId)
{
    forgetTiledWindow(windowId);
    // Every screen's list, not just the one the window was last tiled on: a
    // window that moved across outputs can sit in an older screen's retained
    // batch as well as its current one, and the older entry would replay a
    // rect on a screen the window left.
    for (auto it = m_lastTileBatchPerScreen.begin(); it != m_lastTileBatchPerScreen.end();) {
        it.value().removeIf([&windowId](const PhosphorProtocol::TileRequestEntry& entry) {
            return entry.windowId == windowId;
        });
        // An emptied list is dropped rather than kept, so "no batch held" and
        // "every entry of the batch has since closed" read the same "[]".
        if (it.value().isEmpty()) {
            it = m_lastTileBatchPerScreen.erase(it);
        } else {
            ++it;
        }
    }
}

QString TilingService::currentTilesJson(const QString& screenId) const
{
    if (screenId.isEmpty()) {
        return QStringLiteral("[]");
    }
    using PhosphorScreens::ScreenIdentity::screensMatch;
    PhosphorProtocol::TileRequestList batch = m_lastTileBatchPerScreen.value(screenId);
    // A layout without tiles sends no batch, so the last one can have a window that left the screen, that floats now
    // or that is on another desktop. The engine of the screen decides for each open window. Another engine can have it,
    // or no engine can have it on its way to a desktop of another mode.
    const auto isOpen = [this](const QString& windowId) {
        const auto tracksIt = [&windowId](const PhosphorEngine::IPlacementEngine* const engine) {
            return engine->isWindowTracked(windowId);
        };
        return (m_windowRegistry && m_windowRegistry->contains(PhosphorIdentity::WindowId::extractInstanceId(windowId)))
            || std::ranges::any_of(m_lifecycleEngines, tracksIt) || std::ranges::any_of(m_membershipEngines, tracksIt);
    };
    for (const PhosphorEngine::IPlacementEngine* const engine : m_lifecycleEngines) {
        if (!engine->isActiveOnScreen(screenId)) {
            continue;
        }
        // Scrolling takes the held window out of its strip until the drop, and its batch can still have the column.
        const bool hasPreviewHere =
            engine->hasDragInsertPreview() && screensMatch(engine->dragInsertPreviewScreenId(), screenId);
        batch.removeIf([&](const PhosphorProtocol::TileRequestEntry& entry) {
            const bool isHere = screensMatch(engine->heldScreenForWindow(entry.windowId), screenId)
                && (entry.floating || engine->isWindowTiled(entry.windowId));
            const bool isHeld =
                hasPreviewHere && m_windowTracker && m_windowTracker->isInteractiveDragWindow(entry.windowId);
            return !isHere && !isHeld && isOpen(entry.windowId);
        });
    }
    for (const PhosphorEngine::IPlacementEngine* const engine : m_lifecycleEngines) {
        const auto held = engine->isActiveOnScreen(screenId) ? engine->heldTile(screenId) : std::nullopt;
        if (!held) {
            continue;
        }
        batch.removeIf([&held](const PhosphorProtocol::TileRequestEntry& entry) {
            return entry.windowId == held->windowId;
        });
        PhosphorProtocol::TileRequestEntry entry;
        entry.windowId = held->windowId;
        entry.x = held->rect.x();
        entry.y = held->rect.y();
        entry.width = held->rect.width();
        entry.height = held->rect.height();
        entry.screenId = screenId;
        entry.monocle = held->monocle;
        entry.maximizedToEdges = held->maximizedToEdges;
        batch.insert(std::min<qsizetype>(held->index, batch.size()), entry);
        break;
    }
    QJsonArray arr;
    for (const PhosphorProtocol::TileRequestEntry& entry : std::as_const(batch)) {
        QJsonObject obj;
        obj[windowIdKey()] = entry.windowId;
        // A floating entry carries no rect: the parser skips the four
        // geometry keys for it, and the struct's defaults are what it holds.
        // Written as the zeros they are rather than omitted, so a reader
        // sees one shape per entry and branches on `floating` alone.
        obj[xKey()] = entry.x;
        obj[yKey()] = entry.y;
        obj[widthKey()] = entry.width;
        obj[heightKey()] = entry.height;
        obj[screenIdKey()] = entry.screenId;
        obj[monocleKey()] = entry.monocle;
        obj[floatingKey()] = entry.floating;
        // The engine's declared maximize to edges (a scrolling column, or the
        // tile engine's override), the state the compositor mirrors onto the
        // maximize bit.
        obj[QLatin1String("maximizedToEdges")] = entry.maximizedToEdges;
        // Reserved and always empty on the signal (relay.cpp never parses
        // it); written for shape parity with the reader's key set.
        obj[zoneIdKey()] = entry.zoneId;
        arr.append(obj);
    }
    return QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact));
}

// ═══════════════════════════════════════════════════════════════════════════
// managedFocusedWindow / focusedWindowChanged
// ═══════════════════════════════════════════════════════════════════════════

QString TilingService::ownerFocusedWindow(const QString& screenId) const
{
    // Strict claim, no primary fallback (the header says why). The first
    // engine whose live set claims the screen answers; the sets are disjoint
    // by construction (one mode per screen), so "first" is "only".
    for (const PhosphorEngine::IPlacementEngine* engine : m_lifecycleEngines) {
        if (engine->isActiveOnScreen(screenId)) {
            return engine->managedFocusedWindow(screenId);
        }
    }
    return {};
}

QString TilingService::trackedScreenForWindow(const QString& windowId) const
{
    for (const PhosphorEngine::IPlacementEngine* engine : m_lifecycleEngines) {
        if (engine->isWindowTracked(windowId)) {
            return engine->screenForTrackedWindow(windowId);
        }
    }
    return {};
}

QString TilingService::managedFocusedWindow(const QString& screenId) const
{
    // The LIVE answer, never the broadcast memory: the memory is the change
    // gate's, and it lags the engine between hooks by design.
    if (screenId.isEmpty()) {
        return {};
    }
    return ownerFocusedWindow(screenId);
}

void TilingService::refreshFocusedWindow(const QString& screenId)
{
    if (screenId.isEmpty()) {
        return;
    }
    const QString now = ownerFocusedWindow(screenId);
    // Absent and empty compare equal on purpose: a screen never broadcast
    // for whose answer is empty has nothing to announce, and a screen that
    // announced a window and then lost its owner announces the empty once.
    const QString last = m_lastFocusedBroadcast.value(screenId);
    if (now == last) {
        return;
    }
    if (now.isEmpty()) {
        m_lastFocusedBroadcast.remove(screenId);
    } else {
        m_lastFocusedBroadcast.insert(screenId, now);
    }
    qCDebug(lcDbusTiling) << "focusedWindowChanged:" << screenId << "->" << now;
    Q_EMIT focusedWindowChanged(screenId, now);
}

void TilingService::reconcileMapStateWithAnnounce(const QStringList& announced)
{
    // Screens that LEFT the managed set: their retained batch describes a
    // layout no engine owns any more, and their focus, if one was broadcast,
    // is nobody's. refreshFocusedWindow answers empty for an unowned screen,
    // so it is the one that announces the clear; the batch is dropped here.
    // Copied keys, since both maps are mutated in the walk.
    const QStringList held = m_lastTileBatchPerScreen.keys();
    for (const QString& screenId : held) {
        if (!announced.contains(screenId)) {
            m_lastTileBatchPerScreen.remove(screenId);
        }
    }
    const QStringList trackedScreens = m_lastTiledWindowsPerScreen.keys();
    for (const QString& screenId : trackedScreens) {
        if (!announced.contains(screenId)) {
            m_lastTiledWindowsPerScreen.remove(screenId);
        }
    }
    const QStringList broadcast = m_lastFocusedBroadcast.keys();
    for (const QString& screenId : broadcast) {
        if (!announced.contains(screenId)) {
            refreshFocusedWindow(screenId);
        }
    }
    // Screens in the set are re-read: a mode flip moves a screen between
    // engines in one pass, and the new owner's focus is a different window
    // than the old owner's was, or the same one under a different engine.
    for (const QString& screenId : announced) {
        refreshFocusedWindow(screenId);
    }
}

} // namespace PhosphorEngineRuntime
