// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The screen rename: every structure this engine keys by screen id follows
// the identifier flip of an output that stays connected. The autotile
// engine's screenrename.cpp is the twin.

#include <PhosphorScrollEngine/ScrollEngine.h>

#include <PhosphorEngine/ScreenRename.h>
#include "evacueepark_p.h"
#include "scrollenginelogging.h"
#include "stripstashmove_p.h"

#include <algorithm>

namespace PhosphorScrollEngine {

using PhosphorEngine::PlacementStateKey;

namespace {

/// Moves each entry of @p hash whose key is on the renamed output to the new
/// key. An entry already under the new key is replaced: the moved entry
/// belongs to the output in use. @p keep exempts an entry that must stay
/// where it is.
template<typename V, typename Keep>
void moveContextEntries(QHash<PlacementStateKey, V>& hash, const QString& oldId, const QString& newId, const Keep& keep)
{
    QList<PlacementStateKey> keys;
    for (auto it = hash.cbegin(); it != hash.cend(); ++it) {
        if (!keep(it.key()) && PhosphorEngine::placementKeyAfterRename(it.key(), oldId, newId)) {
            keys.append(it.key());
        }
    }
    for (const PlacementStateKey& oldKey : std::as_const(keys)) {
        const PlacementStateKey newKey = *PhosphorEngine::placementKeyAfterRename(oldKey, oldId, newId);
        if (keep(newKey) && hash.contains(newKey)) {
            continue;
        }
        hash.insert(newKey, hash.take(oldKey));
    }
}

} // namespace

void ScrollEngine::renameScreen(const QString& oldPhysicalId, const QString& newPhysicalId)
{
    if (oldPhysicalId.isEmpty() || newPhysicalId.isEmpty() || oldPhysicalId == newPhysicalId) {
        return;
    }
    const auto renamedScreen = [&](const QString& screenId) {
        return PhosphorEngine::screenIdAfterRename(screenId, oldPhysicalId, newPhysicalId);
    };

    // A live drag-insert preview keeps its target and its prior context. Renamed
    // first, so that the state moves below do not unwind it.
    if (m_dragInsertPreview) {
        PhosphorEngine::renameScreenIdValue(m_dragInsertPreview->targetScreenId, oldPhysicalId, newPhysicalId);
        PhosphorEngine::renamePlacementKeyValue(m_dragInsertPreview->targetKey, oldPhysicalId, newPhysicalId);
        PhosphorEngine::renamePlacementKeyValue(m_dragInsertPreview->priorKey, oldPhysicalId, newPhysicalId);
    }

    // A parked context of a disconnected output keeps its id. That id is not
    // this output's, even when it is spelled the same, so every move below
    // leaves it where it is. A context that the output took back when it
    // returned (readoptParked) waits there for a granted tile. It is on this
    // output, so it moves with its grant and its stash.
    if (m_evacueePark) {
        for (auto& contexts : m_evacueePark->byOutput) {
            QList<PlacementStateKey> returned;
            for (auto it = contexts.cbegin(); it != contexts.cend(); ++it) {
                if (m_evacueePark->hasTileGrant(it.key())
                    && PhosphorEngine::placementKeyAfterRename(it.key(), oldPhysicalId, newPhysicalId)) {
                    returned.append(it.key());
                }
            }
            for (const PlacementStateKey& oldKey : std::as_const(returned)) {
                const PlacementStateKey newKey =
                    *PhosphorEngine::placementKeyAfterRename(oldKey, oldPhysicalId, newPhysicalId);
                const ScrollEvacueePark::Context owed = contexts.take(oldKey);
                contexts[newKey].insert(owed);
            }
        }
        PhosphorEngine::renameScreenKeys(m_evacueePark->grants, oldPhysicalId, newPhysicalId);
    }
    const auto parkedContext = [this](const PlacementStateKey& key) {
        if (!m_evacueePark || m_evacueePark->hasTileGrant(key)) {
            return false;
        }
        return std::any_of(m_evacueePark->byOutput.cbegin(), m_evacueePark->byOutput.cend(),
                           [&key](const auto& contexts) {
                               return contexts.contains(key);
                           });
    };

    // The rect memory and the parked edge of each context first. Moved by
    // migrateStateKey below, a stale entry under the new key would win.
    moveContextEntries(m_contextRectMemory, oldPhysicalId, newPhysicalId, parkedContext);
    moveContextEntries(m_contextParkedEdge, oldPhysicalId, newPhysicalId, parkedContext);
    // A pending background-focus emit of a strip goes with it. migrateStateKey
    // drops the one under the old key, so it moves first. A parked context
    // keeps its emit, as it keeps its other entries.
    {
        QList<PlacementStateKey> moved;
        for (auto it = m_pendingFocusEmitContexts.begin(); it != m_pendingFocusEmitContexts.end();) {
            const auto to = PhosphorEngine::placementKeyAfterRename(*it, oldPhysicalId, newPhysicalId);
            if (!to || parkedContext(*it)) {
                ++it;
                continue;
            }
            moved.append(*to);
            it = m_pendingFocusEmitContexts.erase(it);
        }
        for (const PlacementStateKey& key : std::as_const(moved)) {
            m_pendingFocusEmitContexts.insert(key);
        }
    }

    // Every strip of the output, on every desktop and activity, moves whole.
    // migrateStateKey moves the memberships and the context-keyed entries of
    // the state (rect memory, parked edges, strip stash, burst marker, rule
    // overrides), and releases a stale state that already sits at the new key.
    QList<PlacementStateKey> moving;
    for (auto it = m_states.states().cbegin(); it != m_states.states().cend(); ++it) {
        if (!parkedContext(it.key()) && !renamedScreen(it.key().screenId).isEmpty()) {
            moving.append(it.key());
        }
    }
    QStringList displacedWindows;
    QSet<QString> displacedScreens;
    for (const PlacementStateKey& oldKey : std::as_const(moving)) {
        const PlacementStateKey newKey{renamedScreen(oldKey.screenId), oldKey.desktop, oldKey.activity};
        ScrollState* const state = m_states.stateForKey(oldKey);
        if (migrateStateKey(oldKey, newKey, displacedWindows, displacedScreens) && state) {
            state->setScreenId(newKey.screenId);
        }
    }

    // The same entries of contexts that have no state at the moment. The
    // stash of a mode round trip is the structure that a later return to
    // scrolling rebuilds the strip from.
    QList<PlacementStateKey> stashKeys;
    for (auto it = m_stripStash.cbegin(); it != m_stripStash.cend(); ++it) {
        if (!parkedContext(it.key())
            && PhosphorEngine::placementKeyAfterRename(it.key(), oldPhysicalId, newPhysicalId)) {
            stashKeys.append(it.key());
        }
    }
    // A stash already under the new key is from a time when the output had
    // that id before. The moved one replaces it.
    for (const PlacementStateKey& oldKey : std::as_const(stashKeys)) {
        const PlacementStateKey newKey = *PhosphorEngine::placementKeyAfterRename(oldKey, oldPhysicalId, newPhysicalId);
        if (!stashKeys.contains(newKey) && !parkedContext(newKey)) {
            m_stripStash.remove(newKey);
            m_stripStashConsumed.remove(newKey);
        }
        moveStripStashIfVacant(m_stripStash, m_stripStashConsumed, oldKey, newKey);
    }
    moveContextEntries(m_burstPendingApplies, oldPhysicalId, newPhysicalId, parkedContext);
    moveContextEntries(m_perScreenOverrides, oldPhysicalId, newPhysicalId, parkedContext);
    m_states.rekeyUserFloats([&](const PlacementStateKey& key) {
        return PhosphorEngine::placementKeyAfterRename(key, oldPhysicalId, newPhysicalId).value_or(key);
    });

    // The per-screen bookkeeping.
    const bool screenSetChanged =
        PhosphorEngine::renameScreenKeys(m_scrollingScreens, oldPhysicalId, newPhysicalId) > 0;
    PhosphorEngine::renameScreenIdValue(m_activeScreen, oldPhysicalId, newPhysicalId);
    m_context.renameScreen(oldPhysicalId, newPhysicalId);
    PhosphorEngine::renameScreenKeys(m_pendingInitialOrder, oldPhysicalId, newPhysicalId);
    PhosphorEngine::renameScreenKeys(m_consumedInitialOrder, oldPhysicalId, newPhysicalId);
    PhosphorEngine::renameScreenKeys(m_pendingInitialFocus, oldPhysicalId, newPhysicalId);
    PhosphorEngine::renameScreenKeys(m_pendingRetiles, oldPhysicalId, newPhysicalId);
    PhosphorEngine::renameScreenKeys(m_forceEmitScreens, oldPhysicalId, newPhysicalId);

    // A window on its own workspace goes back to the output under its new id.
    PhosphorEngine::renameOwnWorkspaceHoldScreen(m_ownWorkspaceHolds, oldPhysicalId, newPhysicalId);

    // What the compositor side was told under the old id: the tab strips are
    // cleared there, and the strip identity is announced again under the new
    // id below.
    const QSet<QString> tabStripScreens = m_screensWithTabStrips;
    for (const QString& screenId : tabStripScreens) {
        if (!renamedScreen(screenId).isEmpty()) {
            clearTabStripsForScreen(screenId);
        }
    }
    m_lastTabStripPayload.removeIf([&renamedScreen](const auto& entry) {
        return !renamedScreen(entry.key()).isEmpty();
    });
    const QSet<QString> groupScreens = m_screensWithColumnGroups;
    for (const QString& screenId : groupScreens) {
        if (!renamedScreen(screenId).isEmpty()) {
            clearColumnGroupsForScreen(screenId);
        }
    }
    m_lastColumnGroupPayload.removeIf([&renamedScreen](const auto& entry) {
        return !renamedScreen(entry.key()).isEmpty();
    });
    m_announcedStripEpoch.removeIf([&renamedScreen](const auto& entry) {
        return !renamedScreen(entry.key()).isEmpty();
    });

    finishDisplacedRelease(displacedWindows, displacedScreens);

    if (moving.isEmpty() && !screenSetChanged) {
        return;
    }
    qCInfo(lcScrollEngine) << "renameScreen:" << moving.size() << "strip(s) re-filed from" << oldPhysicalId << "to"
                           << newPhysicalId;
    if (screenSetChanged) {
        QStringList sorted(m_scrollingScreens.cbegin(), m_scrollingScreens.cend());
        sorted.sort();
        for (const QString& screenId : std::as_const(sorted)) {
            if (!PhosphorIdentity::VirtualScreenId::samePhysical(screenId, newPhysicalId)) {
                continue;
            }
            if (announceStripContextIfChanged(screenId)) {
                m_forceEmitScreens.insert(screenId);
            }
            scheduleRetileForScreen(screenId);
        }
        // The managed set now names the new id. The announce is what tells the
        // compositor side, which compares it with the set it had.
        Q_EMIT scrollingScreensChanged(sorted, false);
    }
}

} // namespace PhosphorScrollEngine
