// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The screen rename: every structure this engine keys by screen id follows
// the id flip of an output that stays connected. The scroll engine's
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

void renameScreen(AutotileEngine& engine, const QString& oldPhysicalId, const QString& newPhysicalId)
{
    if (oldPhysicalId.isEmpty() || newPhysicalId.isEmpty() || oldPhysicalId == newPhysicalId) {
        return;
    }
    const auto renamedScreen = [&](const QString& screenId) {
        return PhosphorEngine::screenIdAfterRename(screenId, oldPhysicalId, newPhysicalId);
    };

    // The overflow buckets are keyed by screen. Each screen of the output that
    // the engine knows is taken out and marked again under its new id.
    QSet<QString> knownScreens = engine.m_autotileScreens;
    for (auto it = engine.m_states.states().cbegin(); it != engine.m_states.states().cend(); ++it) {
        knownScreens.insert(it.key().screenId);
    }
    for (const QString& screenId : std::as_const(knownScreens)) {
        const QString renamed = renamedScreen(screenId);
        if (renamed.isEmpty()) {
            continue;
        }
        for (const QString& windowId : engine.m_overflow.takeForScreen(screenId)) {
            engine.m_overflow.markOverflow(windowId, renamed);
        }
    }

    // Every tiling state of the output, on every desktop and activity, moves
    // with its windows, order, tuning and script state. migrateStateKey moves
    // the memberships, the tuned flags and a stashed bag of the state, and
    // releases a stale state that already sits at the new key.
    QList<TilingStateKey> moving;
    for (auto it = engine.m_states.states().cbegin(); it != engine.m_states.states().cend(); ++it) {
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
        PhosphorTiles::TilingState* const state = engine.m_states.stateForKey(oldKey);
        const qsizetype displacedBefore = displacedWindows.size();
        const bool migrated = migrateTilingStateKey(engine, oldKey, newKey, &displacedWindows);
        if (displacedWindows.size() > displacedBefore) {
            displacedScreens.insert(newKey.screenId);
        }
        if (migrated && state) {
            PhosphorTiles::setScreenId(*state, newKey.screenId);
        }
    }
    // What has no state: tuned flags, stashed bags and dirty marks of
    // contexts that are not built at the moment.
    PhosphorEngine::renameScreenKeys(engine.m_userTunedSplitRatio, oldPhysicalId, newPhysicalId);
    PhosphorEngine::renameScreenKeys(engine.m_userTunedMasterCount, oldPhysicalId, newPhysicalId);
    PhosphorEngine::renameScreenKeysStd(engine.m_scriptStateStash, oldPhysicalId, newPhysicalId);
    PhosphorEngine::renameScreenKeys(engine.m_dirtyBackgroundContexts, oldPhysicalId, newPhysicalId);

    // The per-screen bookkeeping.
    const bool screenSetChanged =
        PhosphorEngine::renameScreenKeys(engine.m_autotileScreens, oldPhysicalId, newPhysicalId) > 0;
    PhosphorEngine::renameScreenIdValue(engine.m_activeScreen, oldPhysicalId, newPhysicalId);
    PhosphorEngine::renameScreen(engine.m_context, oldPhysicalId, newPhysicalId);
    renameScreen(*engine.m_configResolver, oldPhysicalId, newPhysicalId);
    PhosphorEngine::renameScreenKeys(engine.m_pendingInitialOrders, oldPhysicalId, newPhysicalId);
    // The timeout armed for a pending order names the old id and now finds no
    // generation there. A timeout under the new id reaps the order instead. A
    // fresh generation keeps one timer per generation: a flip back before the
    // first timer fires would otherwise wake that timer again. Only the moved
    // orders get one. An order already under the new id that no moved order
    // replaces keeps its timer.
    QStringList movedOrders;
    for (auto it = engine.m_pendingOrderGeneration.cbegin(); it != engine.m_pendingOrderGeneration.cend(); ++it) {
        const QString to = PhosphorEngine::screenIdAfterRename(it.key(), oldPhysicalId, newPhysicalId);
        if (!to.isEmpty()) {
            movedOrders.append(to);
        }
    }
    PhosphorEngine::renameScreenKeys(engine.m_pendingOrderGeneration, oldPhysicalId, newPhysicalId);
    for (const QString& screenId : std::as_const(movedOrders)) {
        const uint64_t generation = ++engine.m_pendingOrderSerial;
        engine.m_pendingOrderGeneration[screenId] = generation;
        engine.schedulePendingOrderTimeout(screenId, generation);
    }
    PhosphorEngine::renameScreenKeys(engine.m_strictInitialOrderScreens, oldPhysicalId, newPhysicalId);
    PhosphorEngine::renameScreenKeys(engine.m_pendingRetileScreens, oldPhysicalId, newPhysicalId);
    PhosphorEngine::renameScreenKeys(engine.m_retileRetryScreens, oldPhysicalId, newPhysicalId);
    PhosphorEngine::renameScreenKeys(engine.m_retileRetryCount, oldPhysicalId, newPhysicalId);
    PhosphorEngine::renameScreenKeys(engine.m_pendingFocusByScreen, oldPhysicalId, newPhysicalId);

    // A window on its own workspace goes back to the output under its new id.
    PhosphorEngine::renameOwnWorkspaceHoldScreen(engine.m_ownWorkspaceHolds, oldPhysicalId, newPhysicalId);

    // A live drag-insert preview keeps its target and its prior context.
    if (engine.m_dragInsertPreview) {
        PhosphorEngine::renameScreenIdValue(engine.m_dragInsertPreview->targetScreenId, oldPhysicalId, newPhysicalId);
        PhosphorEngine::renamePlacementKeyValue(engine.m_dragInsertPreview->targetKey, oldPhysicalId, newPhysicalId);
        PhosphorEngine::renamePlacementKeyValue(engine.m_dragInsertPreview->priorKey, oldPhysicalId, newPhysicalId);
    }

    // A grant names a context of the output that a parked window returns to,
    // so it follows the output. The parked contexts themselves belong to a
    // disconnected output and keep its id: that id is not this output's,
    // even when it is spelled the same.
    if (engine.m_evacueePark) {
        for (QVector<ParkedTileContext>& contexts : engine.m_evacueePark->byOutput) {
            for (ParkedTileContext& ctx : contexts) {
                for (TilingStateKey& granted : ctx.granted) {
                    PhosphorEngine::renamePlacementKeyValue(granted, oldPhysicalId, newPhysicalId);
                }
            }
        }
    }

    if (!displacedWindows.isEmpty()) {
        Q_EMIT engine.windowsReleased(displacedWindows, displacedScreens);
    }

    if (moving.isEmpty() && !screenSetChanged) {
        return;
    }
    qCInfo(PhosphorTileEngine::lcTileEngine) << "renameScreen:" << moving.size() << "tiling state(s) re-filed from"
                                             << oldPhysicalId << "to" << newPhysicalId;
    if (screenSetChanged) {
        // The managed set now names the new id. The announce is what tells the
        // compositor side, which compares it with the set it had.
        Q_EMIT engine.autotileScreensChanged(
            QStringList(engine.m_autotileScreens.begin(), engine.m_autotileScreens.end()), false);
        for (const QString& screenId : std::as_const(engine.m_autotileScreens)) {
            if (PhosphorIdentity::VirtualScreenId::samePhysical(screenId, newPhysicalId)) {
                engine.scheduleRetileForScreen(screenId);
            }
        }
    }
}

} // namespace PhosphorTileEngine
