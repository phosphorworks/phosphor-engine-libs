// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The screen rename: every structure this engine keys by screen id follows
// the identifier flip of an output that stays connected. The scroll engine's
// engine_screenrename.cpp is the twin.

#include <PhosphorTileEngine/AutotileEngine.h>

#include <PhosphorEngine/ScreenRename.h>
#include <PhosphorTileEngine/PerScreenConfigResolver.h>
#include <PhosphorTiles/SplitTree.h>
#include <PhosphorTiles/TilingState.h>
#include "evacueepark_p.h"
#include "tileenginelogging.h"

namespace PhosphorTileEngine {

using PhosphorEngine::TilingStateKey;

void AutotileEngine::renameScreen(const QString& oldPhysicalId, const QString& newPhysicalId)
{
    if (oldPhysicalId.isEmpty() || newPhysicalId.isEmpty() || oldPhysicalId == newPhysicalId) {
        return;
    }
    const auto renamedScreen = [&](const QString& screenId) {
        return PhosphorEngine::screenIdAfterRename(screenId, oldPhysicalId, newPhysicalId);
    };

    // The overflow buckets are keyed by screen. Each screen of the output that
    // the engine knows is renamed in the marks and their contexts.
    QSet<QString> knownScreens = m_autotileScreens;
    for (auto it = m_states.states().cbegin(); it != m_states.states().cend(); ++it) {
        knownScreens.insert(it.key().screenId);
    }
    for (const QString& screenId : std::as_const(knownScreens)) {
        const QString renamed = renamedScreen(screenId);
        if (renamed.isEmpty()) {
            continue;
        }
        m_overflow.renameScreen(screenId, renamed);
        // The inputs of a cap name the old screen's rect and settings, so the
        // next recalc under the new id decides again.
        dropMinFitCapsForScreen(screenId);
    }

    // Every tiling state of the output, on every desktop and activity, moves
    // with its windows, order, tuning and script state. migrateStateKey moves
    // the memberships, the tuned flags and a stashed bag of the state, and
    // releases a stale state that already sits at the new key.
    QList<TilingStateKey> moving;
    for (auto it = m_states.states().cbegin(); it != m_states.states().cend(); ++it) {
        if (!renamedScreen(it.key().screenId).isEmpty()) {
            moving.append(it.key());
        }
    }
    // A stale state with windows at a new key releases them. They are
    // reported at the end, when the engine names the new id throughout.
    QStringList displacedWindows;
    QSet<QString> displacedScreens;
    for (const TilingStateKey& oldKey : std::as_const(moving)) {
        const TilingStateKey newKey{renamedScreen(oldKey.screenId), oldKey.desktop, oldKey.activity};
        PhosphorTiles::TilingState* const state = m_states.stateForKey(oldKey);
        const qsizetype displacedBefore = displacedWindows.size();
        const bool migrated = migrateStateKey(oldKey, newKey, &displacedWindows);
        if (displacedWindows.size() > displacedBefore) {
            displacedScreens.insert(newKey.screenId);
        }
        if (migrated && state) {
            state->setScreenId(newKey.screenId);
        }
    }
    m_states.rekeyUserFloats([&](const TilingStateKey& key) {
        return PhosphorEngine::placementKeyAfterRename(key, oldPhysicalId, newPhysicalId).value_or(key);
    });
    // What has no state: tuned flags, stashed bags and dirty marks of
    // contexts that are not built at the moment.
    PhosphorEngine::renameScreenKeys(m_userTunedSplitRatio, oldPhysicalId, newPhysicalId);
    PhosphorEngine::renameScreenKeys(m_userTunedMasterCount, oldPhysicalId, newPhysicalId);
    PhosphorEngine::renameScreenKeysStd(m_scriptStateStash, oldPhysicalId, newPhysicalId);
    PhosphorEngine::renameScreenKeys(m_dirtyBackgroundContexts, oldPhysicalId, newPhysicalId);
    PhosphorEngine::renameScreenKeys(m_queuedHiddenLayouts, oldPhysicalId, newPhysicalId);

    // The per-screen bookkeeping.
    const bool screenSetChanged = PhosphorEngine::renameScreenKeys(m_autotileScreens, oldPhysicalId, newPhysicalId) > 0;
    PhosphorEngine::renameScreenIdValue(m_activeScreen, oldPhysicalId, newPhysicalId);
    for (PendingOverflowMove& pending : m_pendingOverflowMoves) {
        PhosphorEngine::renameScreenIdValue(pending.sourceScreenId, oldPhysicalId, newPhysicalId);
        PhosphorEngine::renameScreenIdValue(pending.targetScreenId, oldPhysicalId, newPhysicalId);
    }
    m_context.renameScreen(oldPhysicalId, newPhysicalId);
    m_configResolver->renameScreen(oldPhysicalId, newPhysicalId);
    PhosphorEngine::renameScreenKeys(m_pendingInitialFocus, oldPhysicalId, newPhysicalId);
    PhosphorEngine::renameScreenIdValue(m_pendingFocusReseed.screenId, oldPhysicalId, newPhysicalId);
    PhosphorEngine::renameScreenKeys(m_pendingInitialOrders, oldPhysicalId, newPhysicalId);
    // The timeout armed for a pending order names the old id and now finds no
    // generation there. A timeout under the new id reaps the order instead. A
    // fresh generation keeps one timer per generation: a flip back before the
    // first timer fires would otherwise wake that timer again. Only the moved
    // orders get one. An order already under the new id that no moved order
    // replaces keeps its timer.
    QStringList movedOrders;
    for (auto it = m_pendingOrderGeneration.cbegin(); it != m_pendingOrderGeneration.cend(); ++it) {
        const QString to = PhosphorEngine::screenIdAfterRename(it.key(), oldPhysicalId, newPhysicalId);
        if (!to.isEmpty()) {
            movedOrders.append(to);
        }
    }
    PhosphorEngine::renameScreenKeys(m_pendingOrderGeneration, oldPhysicalId, newPhysicalId);
    for (const QString& screenId : std::as_const(movedOrders)) {
        const uint64_t generation = ++m_pendingOrderSerial;
        m_pendingOrderGeneration[screenId] = generation;
        schedulePendingOrderTimeout(screenId, generation);
    }
    PhosphorEngine::renameScreenKeys(m_strictInitialOrderScreens, oldPhysicalId, newPhysicalId);
    PhosphorEngine::renameScreenKeys(m_pendingRetileScreens, oldPhysicalId, newPhysicalId);
    PhosphorEngine::renameScreenKeys(m_changedBackgroundScreens, oldPhysicalId, newPhysicalId);
    PhosphorEngine::renameScreenKeys(m_retileRetryScreens, oldPhysicalId, newPhysicalId);
    PhosphorEngine::renameScreenKeys(m_retileRetryCount, oldPhysicalId, newPhysicalId);
    PhosphorEngine::renameScreenKeys(m_pendingFocusByScreen, oldPhysicalId, newPhysicalId);

    // A window on its own workspace goes back to the output under its new id.
    PhosphorEngine::renameOwnWorkspaceHoldScreen(m_ownWorkspaceHolds, oldPhysicalId, newPhysicalId);

    // A live drag-insert preview keeps its target and its prior context.
    if (m_dragInsertPreview) {
        PhosphorEngine::renameScreenIdValue(m_dragInsertPreview->targetScreenId, oldPhysicalId, newPhysicalId);
        PhosphorEngine::renamePlacementKeyValue(m_dragInsertPreview->targetKey, oldPhysicalId, newPhysicalId);
        PhosphorEngine::renamePlacementKeyValue(m_dragInsertPreview->priorKey, oldPhysicalId, newPhysicalId);
    }

    // A grant names a context of the output that a parked window returns to,
    // so it follows the output. The parked contexts themselves belong to a
    // disconnected output and keep its id: that id is not this output's,
    // even when it is spelled the same.
    if (m_evacueePark) {
        PhosphorEngine::renameScreenKeys(m_evacueePark->grants, oldPhysicalId, newPhysicalId);
        PhosphorEngine::renameScreenKeys(m_evacueePark->waitingShares, oldPhysicalId, newPhysicalId);
        PhosphorEngine::renameScreenKeys(m_evacueePark->appliedDepths, oldPhysicalId, newPhysicalId);
        PhosphorEngine::renameScreenKeys(m_evacueePark->stashedShares, oldPhysicalId, newPhysicalId);
        PhosphorEngine::renameScreenKeys(m_evacueePark->memoryResetEpoch, oldPhysicalId, newPhysicalId);
    }
    PhosphorEngine::renameScreenKeys(m_stashedOrders, oldPhysicalId, newPhysicalId);

    if (!displacedWindows.isEmpty()) {
        Q_EMIT windowsReleased(displacedWindows, displacedScreens);
    }

    if (moving.isEmpty() && !screenSetChanged) {
        return;
    }
    qCInfo(PhosphorTileEngine::lcTileEngine) << "renameScreen:" << moving.size() << "tiling state(s) re-filed from"
                                             << oldPhysicalId << "to" << newPhysicalId;
    if (screenSetChanged) {
        // The managed set now names the new id. The announce is what tells the
        // compositor side, which compares it with the set it had.
        Q_EMIT autotileScreensChanged(QStringList(m_autotileScreens.begin(), m_autotileScreens.end()), false);
        for (const QString& screenId : std::as_const(m_autotileScreens)) {
            if (PhosphorIdentity::VirtualScreenId::samePhysical(screenId, newPhysicalId)) {
                scheduleRetileForScreen(screenId);
            }
        }
    }
}

} // namespace PhosphorTileEngine
