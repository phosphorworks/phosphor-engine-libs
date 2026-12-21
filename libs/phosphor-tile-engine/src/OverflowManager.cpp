// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// Project headers
#include <PhosphorTileEngine/OverflowManager.h>

// KDE/Qt logging
#include "tileenginelogging.h"

#include <algorithm>

namespace PhosphorTileEngine {

void OverflowManager::markOverflow(const QString& windowId, const QString& screenId)
{
    if (windowId.isEmpty() || screenId.isEmpty()) {
        return;
    }

    // If the window was previously tracked on a different screen, remove the
    // stale entry to avoid ghost references in the old screen's set.
    auto it = m_windowToScreen.find(windowId);
    if (it != m_windowToScreen.end() && it.value() != screenId) {
        // The contexts belong to the old screen.
        m_contexts.remove(windowId);
        auto sit = m_overflow.find(it.value());
        if (sit != m_overflow.end()) {
            sit->remove(windowId);
            if (sit->isEmpty()) {
                m_overflow.erase(sit);
            }
        }
    }
    m_overflow[screenId].insert(windowId);
    m_windowToScreen[windowId] = screenId;
}

void OverflowManager::markOverflow(const QString& windowId, const PhosphorEngine::TilingStateKey& context)
{
    if (windowId.isEmpty() || context.screenId.isEmpty()) {
        return;
    }
    // A mark on another screen starts over (the screen mark drops the old
    // contexts). A mark without a context, which counts for every context,
    // narrows to this one.
    markOverflow(windowId, context.screenId);
    m_contexts[windowId].insert(context);
}

void OverflowManager::clearOverflow(const QString& windowId)
{
    auto it = m_windowToScreen.find(windowId);
    if (it == m_windowToScreen.end()) {
        return;
    }
    const QString screenId = it.value();
    m_windowToScreen.erase(it);
    m_contexts.remove(windowId);

    auto sit = m_overflow.find(screenId);
    if (sit != m_overflow.end()) {
        sit->remove(windowId);
        if (sit->isEmpty()) {
            m_overflow.erase(sit);
        }
    }
}

bool OverflowManager::isOverflow(const QString& windowId) const
{
    return m_windowToScreen.contains(windowId);
}

bool OverflowManager::isOverflowIn(const QString& windowId, const PhosphorEngine::TilingStateKey& context) const
{
    const auto it = m_windowToScreen.constFind(windowId);
    if (it == m_windowToScreen.constEnd() || it.value() != context.screenId) {
        return false;
    }
    const auto cit = m_contexts.constFind(windowId);
    return cit == m_contexts.constEnd() || cit->contains(context);
}

void OverflowManager::clearOverflowIn(const QString& windowId, const PhosphorEngine::TilingStateKey& context)
{
    // A mark on another screen is not in this context, also a mark without
    // a context.
    if (m_windowToScreen.value(windowId) != context.screenId) {
        return;
    }
    const auto cit = m_contexts.find(windowId);
    if (cit != m_contexts.end()) {
        cit->remove(context);
        if (!cit->isEmpty()) {
            return;
        }
    }
    clearOverflow(windowId);
}

void OverflowManager::renameScreen(const QString& oldScreenId, const QString& newScreenId)
{
    if (oldScreenId == newScreenId || newScreenId.isEmpty()) {
        return;
    }
    const QSet<QString> windows = m_overflow.take(oldScreenId);
    for (const QString& windowId : windows) {
        m_overflow[newScreenId].insert(windowId);
        m_windowToScreen[windowId] = newScreenId;
        if (const auto cit = m_contexts.find(windowId); cit != m_contexts.end()) {
            QSet<PhosphorEngine::TilingStateKey> renamed;
            for (PhosphorEngine::TilingStateKey key : std::as_const(*cit)) {
                key.screenId = newScreenId;
                renamed.insert(key);
            }
            *cit = renamed;
        }
    }
}

void OverflowManager::moveContext(const PhosphorEngine::TilingStateKey& from, const PhosphorEngine::TilingStateKey& to)
{
    if (from == to) {
        return;
    }
    for (auto cit = m_contexts.begin(); cit != m_contexts.end(); ++cit) {
        if (cit->remove(from)) {
            cit->insert(to);
        }
    }
}

void OverflowManager::dropContexts(const std::function<bool(const PhosphorEngine::TilingStateKey&)>& pred)
{
    QStringList emptied;
    for (auto cit = m_contexts.begin(); cit != m_contexts.end(); ++cit) {
        cit->removeIf(pred);
        if (cit->isEmpty()) {
            emptied.append(cit.key());
        }
    }
    for (const QString& windowId : std::as_const(emptied)) {
        clearOverflow(windowId);
    }
}

QStringList OverflowManager::applyOverflow(const QString& screenId, const QStringList& windows, int tileCount,
                                           const PhosphorEngine::TilingStateKey& context)
{
    if (screenId.isEmpty()) {
        return {};
    }

    // VICTIM SELECTION is positional: everything past tileCount in the state's
    // own window order floats, which is the TAIL of that order.
    //
    // This is deliberate, and it is not always the window that caused the
    // overflow. Under the default End insert position the newcomer IS the tail,
    // so the two coincide. Under AsMaster or AfterFocused the newcomer is
    // placed earlier and an EXISTING window falls past the cap instead — which
    // is the correct reading of those settings: the user asked for new windows
    // to take the master slot, so honoring the placement and floating the
    // displaced tail is what they chose. Floating the newcomer would quietly
    // cancel the insert position it was just given.
    //
    // Positional also keeps recoverIfRoom an exact inverse: it unfloats by
    // ascending windowIndex, so a window evicted here is the first one back
    // when room frees up.
    //
    // Every window past the count tiles in this state, so every one floats,
    // also one with a mark from another context of the screen.
    QStringList newlyOverflowed;
    for (int i = tileCount; i < windows.size(); ++i) {
        const QString& wid = windows[i];
        // Log a new mark only: a retile that changes nothing passes the same windows again.
        bool isNew = false;
        if (context.screenId == screenId) {
            isNew = !isOverflowIn(wid, context);
            markOverflow(wid, context);
        } else {
            isNew = !m_overflow.value(screenId).contains(wid);
            markOverflow(wid, screenId);
        }
        newlyOverflowed.append(wid);
        if (isNew) {
            qCInfo(PhosphorTileEngine::lcTileEngine) << "Overflow: tracking window" << wid << "on screen" << screenId;
        }
    }
    return newlyOverflowed;
}

QStringList OverflowManager::recoverIfRoom(const QString& screenId, int tiledCount, int maxWindows,
                                           const std::function<bool(const QString&)>& isFloating,
                                           const std::function<bool(const QString&)>& containsWindow,
                                           const std::function<int(const QString&)>& orderIndex,
                                           const PhosphorEngine::TilingStateKey& context)
{
    if (m_overflow.isEmpty()) {
        return {};
    }

    int room = maxWindows - tiledCount;
    if (room <= 0) {
        return {};
    }

    auto sit = m_overflow.find(screenId);
    if (sit == m_overflow.end() || sit->isEmpty()) {
        return {};
    }

    // Collect candidates first (avoid mutating during iteration).
    // Also detect stale entries: overflow windows that are no longer floating
    // or no longer in the PhosphorTiles::TilingState should be purged to prevent them
    // from getting stuck in the overflow set permanently.
    //
    // With a context, only the marks of that context take part. A window that
    // overflowed in another context of the screen belongs to that context's
    // own retile, and a float here without a mark here is the user's.
    const bool hasContext = context.screenId == screenId;
    QStringList candidates;
    QStringList stale;
    for (const QString& wid : std::as_const(*sit)) {
        if (hasContext && !isOverflowIn(wid, context)) {
            continue;
        }
        if (!containsWindow(wid)) {
            // Window removed from this state, so the entry is stale here.
            stale.append(wid);
        } else if (isFloating(wid)) {
            candidates.append(wid);
        } else {
            // Window is in state but not floating — externally unfloated, purge
            stale.append(wid);
        }
    }

    // Purge stale entries. clearOverflowIn() can erase the screen's set, so
    // nothing below reads sit.
    for (const QString& wid : stale) {
        if (hasContext) {
            clearOverflowIn(wid, context);
        } else {
            clearOverflow(wid);
        }
        qCDebug(PhosphorTileEngine::lcTileEngine) << "Overflow: purged stale entry" << wid << "on screen" << screenId;
    }

    // Which candidates recover is user-visible, so it must be deterministic:
    // the m_overflow QSet iterates in hash order, and consuming it directly
    // recovered an arbitrary window when candidates outnumbered the room.
    if (orderIndex) {
        std::sort(candidates.begin(), candidates.end(), [&orderIndex](const QString& a, const QString& b) {
            return orderIndex(a) < orderIndex(b);
        });
    }

    // Return candidates up to available room — caller performs state mutations
    QStringList toRecover;
    for (const QString& wid : candidates) {
        if (room <= 0) {
            break;
        }
        // A window that is still an overflow float in another context of the
        // screen keeps its mark for that context, so it returns there too.
        if (hasContext) {
            clearOverflowIn(wid, context);
        } else {
            clearOverflow(wid);
        }
        toRecover.append(wid);
        qCInfo(PhosphorTileEngine::lcTileEngine) << "Overflow: recovering window" << wid << "on screen" << screenId;
        --room;
    }
    // clearOverflow() erased the screen's set when it emptied it.
    return toRecover;
}

QSet<QString> OverflowManager::takeForScreen(const QString& screenId)
{
    QSet<QString> result = m_overflow.take(screenId);
    for (const QString& wid : result) {
        m_windowToScreen.remove(wid);
        m_contexts.remove(wid);
    }
    return result;
}

void OverflowManager::migrateWindow(const QString& windowId)
{
    auto it = m_windowToScreen.find(windowId);
    if (it == m_windowToScreen.end()) {
        return; // Not an overflow window
    }

    // Use the reverse index to find the correct per-screen set (authoritative
    // for overflow tracking, even if the engine's m_windowToScreen diverged).
    const QString trackedScreen = it.value();
    auto sit = m_overflow.find(trackedScreen);
    if (sit != m_overflow.end()) {
        sit->remove(windowId);
        if (sit->isEmpty()) {
            m_overflow.erase(sit);
        }
    }

    // Remove from reverse index (migration clears overflow status)
    m_windowToScreen.erase(it);
    m_contexts.remove(windowId);
}

void OverflowManager::clearForRemovedScreens(const QSet<QString>& activeScreens)
{
    QStringList toRemove;
    for (auto it = m_windowToScreen.constBegin(); it != m_windowToScreen.constEnd(); ++it) {
        if (!activeScreens.contains(it.value())) {
            toRemove.append(it.key());
        }
    }
    for (const QString& wid : toRemove) {
        clearOverflow(wid);
    }
}

bool OverflowManager::isEmpty() const
{
    return m_windowToScreen.isEmpty();
}

} // namespace PhosphorTileEngine
