// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The desktop renumber: every structure this engine keys by desktop NUMBER
// follows a change of KWin's desktop list, a removal, an insert or a reorder,
// through the one old-to-new position map (PhosphorEngine::DesktopRemap,
// F763, F787). Moved out of context.cpp when the single-removal shift was
// generalized; the scroll engine's engine_desktopremap.cpp is the twin.

#include <PhosphorTileEngine/AutotileEngine.h>

#include <PhosphorEngine/DesktopRemap.h>
#include <PhosphorTiles/SplitTree.h>
#include <PhosphorTiles/TilingState.h>
#include "evacueepark_p.h"
#include "tileenginelogging.h"

#include <algorithm>
#include <iterator>
#include <utility>
#include <vector>

namespace PhosphorTileEngine {

using PhosphorEngine::DesktopRemap;
using PhosphorEngine::TilingStateKey;

void AutotileEngine::remapDesktops(const DesktopRemap& remap)
{
    if (remap.isIdentity()) {
        return;
    }
    // Every removed desktop's states go first, through the full teardown,
    // while every stored number is still in the OLD numbering the map is
    // written in.
    for (int oldDesktop = 1; oldDesktop <= remap.oldCount(); ++oldDesktop) {
        if (remap.map(oldDesktop) == 0) {
            pruneStatesForDesktop(oldDesktop);
        }
    }
    applyDesktopRemap(remap);
}

void AutotileEngine::renumberDesktopsAfterRemoval(int removedDesktop)
{
    if (removedDesktop < 1) {
        return;
    }
    // The caller ran pruneStatesForDesktop first. The removal map has to reach
    // every number held, or an entry above its old count would read as outside
    // the list and keep its number.
    int highest = std::max(removedDesktop, m_context.highestDesktop());
    const auto reach = [&highest](const TilingStateKey& key) {
        highest = std::max(highest, key.desktop);
    };
    for (auto it = m_states.states().cbegin(); it != m_states.states().cend(); ++it) {
        reach(it.key());
    }
    for (const auto& entry : m_scriptStateStash) {
        reach(entry.first);
    }
    std::for_each(m_userTunedSplitRatio.cbegin(), m_userTunedSplitRatio.cend(), reach);
    std::for_each(m_userTunedMasterCount.cbegin(), m_userTunedMasterCount.cend(), reach);
    std::for_each(m_dirtyBackgroundContexts.cbegin(), m_dirtyBackgroundContexts.cend(), reach);
    if (m_evacueePark) {
        for (const auto& contexts : std::as_const(m_evacueePark->byOutput)) {
            for (const ParkedTileContext& ctx : contexts) {
                reach(ctx.key);
            }
        }
        for (auto it = m_evacueePark->grants.cbegin(); it != m_evacueePark->grants.cend(); ++it) {
            reach(it.key());
        }
        for (auto it = m_evacueePark->waitingShares.cbegin(); it != m_evacueePark->waitingShares.cend(); ++it) {
            reach(it.key());
        }
        for (auto it = m_evacueePark->appliedDepths.cbegin(); it != m_evacueePark->appliedDepths.cend(); ++it) {
            reach(it.key());
        }
        for (auto it = m_evacueePark->stashedShares.cbegin(); it != m_evacueePark->stashedShares.cend(); ++it) {
            reach(it.key());
        }
        for (auto it = m_evacueePark->memoryResetEpoch.cbegin(); it != m_evacueePark->memoryResetEpoch.cend(); ++it) {
            reach(it.key());
        }
    }
    for (auto it = m_stashedOrders.cbegin(); it != m_stashedOrders.cend(); ++it) {
        reach(it.key());
    }
    for (const PendingOverflowMove& pending : std::as_const(m_pendingOverflowMoves)) {
        highest = std::max(highest, pending.targetDesktop);
        highest = std::max(highest, pending.sourceDesktop);
    }
    for (const int desktop : m_states.userFloatDesktops()) {
        highest = std::max(highest, desktop);
    }
    applyDesktopRemap(DesktopRemap::removal(removedDesktop, highest));
}

void AutotileEngine::applyDesktopRemap(const DesktopRemap& remap)
{
    const auto moves = [&remap](const TilingStateKey& key) {
        const int to = remap.map(key.desktop);
        return to > 0 && to != key.desktop;
    };
    const auto mapped = [&remap](const TilingStateKey& key) {
        return TilingStateKey{key.screenId, remap.map(key.desktop), key.activity};
    };
    m_states.rekeyUserFloats([&](const TilingStateKey& key) {
        return remap.map(key.desktop) > 0 ? std::optional(mapped(key)) : std::nullopt;
    });
    // A scratch key no live desktop can name, unique per old desktop.
    const auto scratch = [](const TilingStateKey& key) {
        return TilingStateKey{key.screenId, -key.desktop, key.activity};
    };

    // An own-workspace hold names the context its window left by desktop
    // number, so it follows the renumber. A hold whose desktop went has no
    // place left to give back.
    for (auto it = m_ownWorkspaceHolds.begin(); it != m_ownWorkspaceHolds.end();) {
        if (it->origin.desktop > 0 && remap.map(it->origin.desktop) <= 0) {
            it = m_ownWorkspaceHolds.erase(it);
            continue;
        }
        if (moves(it->origin)) {
            it->origin = mapped(it->origin);
        }
        ++it;
    }

    // The script-state stash is context-keyed and OUTLIVES its state: it is
    // written as the state dies, so a stash with no live state is the normal
    // condition rather than an edge case. migrateStateKey moves a stash only
    // when a live state sits at the same key, so the leftovers are TAKEN OUT
    // here, before any state moves, and re-filed afterwards under their new
    // number. Left in place, migrateStateKey would overwrite or erase the one
    // at a moving state's target, which is right for the entry of a state it
    // replaces and wrong for a leftover itself queued to move; held locally,
    // the re-file cannot pick up a bag the state moves put there either. The
    // user-tuned flags without a live state go the same way. std::vector, not
    // QList: StashedScriptState owns a unique_ptr split tree and is move-only.
    std::vector<std::pair<TilingStateKey, StashedScriptState>> statelessStashes;
    for (auto it = m_scriptStateStash.begin(); it != m_scriptStateStash.end();) {
        if (moves(it->first) && !m_states.containsKey(it->first)) {
            statelessStashes.emplace_back(mapped(it->first), std::move(it->second));
            it = m_scriptStateStash.erase(it);
        } else {
            ++it;
        }
    }
    const auto takeStateless = [&](QSet<TilingStateKey>& flags) {
        QList<TilingStateKey> taken;
        for (auto it = flags.begin(); it != flags.end();) {
            if (moves(*it) && !m_states.containsKey(*it)) {
                taken.append(mapped(*it));
                it = flags.erase(it);
            } else {
                ++it;
            }
        }
        return taken;
    };
    // An overflow cap with no live state has nothing to describe, so one
    // that moves or whose desktop went is dropped, not re-filed.
    m_minFitCaps.removeIf([&](const auto& entry) {
        const TilingStateKey& key = entry.key();
        return remap.map(key.desktop) <= 0 || (moves(key) && !m_states.containsKey(key));
    });
    // The overflow marks of a removed desktop go. The marks of a moving
    // state move with it (migrateStateKey).
    m_overflow.dropContexts([&](const TilingStateKey& key) {
        return remap.map(key.desktop) <= 0 || (moves(key) && !m_states.containsKey(key));
    });
    const QList<TilingStateKey> tunedSplit = takeStateless(m_userTunedSplitRatio);
    const QList<TilingStateKey> tunedMaster = takeStateless(m_userTunedMasterCount);
    std::vector<std::pair<TilingStateKey, QHash<QString, ParkedSplitShare>>> statelessWaitingShares;
    std::vector<std::pair<TilingStateKey, QHash<QString, AppliedSplitDepth>>> statelessAppliedDepths;
    std::vector<std::pair<TilingStateKey, StashedSplitShares>> statelessStashedShares;
    std::vector<std::pair<TilingStateKey, quint64>> statelessMemoryEpochs;
    if (m_evacueePark) {
        const auto extractStateless = [&]<typename T>(QHash<TilingStateKey, T>& map,
                                                      std::vector<std::pair<TilingStateKey, T>>& out) {
            for (auto it = map.begin(); it != map.end();) {
                const TilingStateKey& key = it.key();
                if (remap.map(key.desktop) <= 0) {
                    it = map.erase(it);
                } else if (moves(key) && !m_states.containsKey(key)) {
                    out.emplace_back(mapped(key), std::move(it.value()));
                    it = map.erase(it);
                } else {
                    ++it;
                }
            }
        };
        extractStateless(m_evacueePark->waitingShares, statelessWaitingShares);
        extractStateless(m_evacueePark->appliedDepths, statelessAppliedDepths);
        extractStateless(m_evacueePark->stashedShares, statelessStashedShares);
        extractStateless(m_evacueePark->memoryResetEpoch, statelessMemoryEpochs);
    }

    // The states, in two steps: every moving key to a scratch key first, then
    // each to its new number. A reorder is a cycle (2 -> 3 and 3 -> 2), and a
    // move straight to the new number would land on a state not yet moved;
    // the old single-removal shift avoided that only by walking ascending.
    // migrateStateKey carries each state's own bag and tuned flags with it.
    // Snapshot first, since a move mutates the map it iterates.
    QList<TilingStateKey> moving;
    for (auto it = m_states.states().cbegin(); it != m_states.states().cend(); ++it) {
        if (moves(it.key())) {
            moving.append(it.key());
        }
    }
    QSet<QString> touchedScreens;
    for (const TilingStateKey& oldKey : std::as_const(moving)) {
        migrateStateKey(oldKey, scratch(oldKey));
    }
    for (const TilingStateKey& oldKey : std::as_const(moving)) {
        if (migrateStateKey(scratch(oldKey), mapped(oldKey))) {
            touchedScreens.insert(oldKey.screenId);
        }
    }

    // NOW re-file what was taken out, at the new keys. A destination can only
    // be blocked by an entry still in the map, and none of these are; two of
    // them cannot collide either, since the map sends distinct desktops to
    // distinct ones. What a destination CAN hold is a live state's bag or flag
    // the moves put there, which outranks a leftover, so the leftover is
    // dropped rather than clobbering it.
    for (auto& [newKey, bag] : statelessStashes) {
        if (!m_scriptStateStash.contains(newKey)) {
            m_scriptStateStash.insert_or_assign(newKey, std::move(bag));
        }
    }
    for (const TilingStateKey& key : tunedSplit) {
        if (!m_states.containsKey(key)) {
            m_userTunedSplitRatio.insert(key);
        }
    }
    for (const TilingStateKey& key : tunedMaster) {
        if (!m_states.containsKey(key)) {
            m_userTunedMasterCount.insert(key);
        }
    }
    if (m_evacueePark) {
        const auto refileStateless = [&]<typename T>(QHash<TilingStateKey, T>& map,
                                                     std::vector<std::pair<TilingStateKey, T>>& taken) {
            for (auto& [newKey, value] : taken) {
                if (!map.contains(newKey) && !m_states.containsKey(newKey)) {
                    map.insert(newKey, std::move(value));
                }
            }
        };
        refileStateless(m_evacueePark->waitingShares, statelessWaitingShares);
        refileStateless(m_evacueePark->appliedDepths, statelessAppliedDepths);
        refileStateless(m_evacueePark->stashedShares, statelessStashedShares);
        refileStateless(m_evacueePark->memoryResetEpoch, statelessMemoryEpochs);
    }

    // The pins and the per-output desktop map index the same numbering, so they
    // move with the states or they name a position whose content moved.
    m_context.remapDesktops(remap);
    remapPendingOverflowMoves(remap);
    // The dirty-background memo indexes it too.
    for (QSet<TilingStateKey>* const contexts : {&m_dirtyBackgroundContexts, &m_queuedHiddenLayouts}) {
        QSet<TilingStateKey> remapped;
        for (const TilingStateKey& key : std::as_const(*contexts)) {
            if (const int to = remap.map(key.desktop); to > 0) {
                remapped.insert(TilingStateKey{key.screenId, to, key.activity});
            }
        }
        *contexts = std::move(remapped);
    }
    // So does a parked output's every context, and the key a parked window
    // was granted its place on. One on a removed desktop has nothing left to
    // re-seat.
    if (m_evacueePark) {
        for (auto outIt = m_evacueePark->byOutput.begin(); outIt != m_evacueePark->byOutput.end();) {
            QVector<ParkedTileContext>& contexts = outIt.value();
            for (ParkedTileContext& ctx : contexts) {
                ctx.key.desktop = remap.map(ctx.key.desktop);
            }
            contexts.erase(std::remove_if(contexts.begin(), contexts.end(),
                                          [](const ParkedTileContext& ctx) {
                                              return ctx.key.desktop == 0;
                                          }),
                           contexts.end());
            outIt = contexts.isEmpty() ? m_evacueePark->byOutput.erase(outIt) : std::next(outIt);
        }
        QHash<TilingStateKey, GrantedTileContext> remappedGrants;
        for (auto it = m_evacueePark->grants.begin(); it != m_evacueePark->grants.end(); ++it) {
            if (const int to = remap.map(it.key().desktop); to > 0) {
                remappedGrants.insert(TilingStateKey{it.key().screenId, to, it.key().activity}, std::move(it.value()));
            }
        }
        m_evacueePark->grants = std::move(remappedGrants);
    }
    if (!m_stashedOrders.isEmpty()) {
        QHash<TilingStateKey, QStringList> remappedOrders;
        for (auto it = m_stashedOrders.cbegin(); it != m_stashedOrders.cend(); ++it) {
            if (const int to = remap.map(it.key().desktop); to > 0) {
                remappedOrders.insert(TilingStateKey{it.key().screenId, to, it.key().activity}, it.value());
            }
        }
        m_stashedOrders = std::move(remappedOrders);
    }

    if (!touchedScreens.isEmpty()) {
        qCInfo(PhosphorTileEngine::lcTileEngine) << "applyDesktopRemap: re-keyed states for a desktop list change on"
                                                 << touchedScreens.size() << "screen(s)";
        // Whichever of these screens now shows a re-keyed state has a layout
        // the compositor has never been told about under this numbering, and
        // the emit-on-change gate would swallow it. Retile the ones whose
        // CURRENT context is one of the states that moved.
        for (const QString& screenId : std::as_const(touchedScreens)) {
            if (m_autotileScreens.contains(screenId) && m_states.stateForKey(currentKeyForScreen(screenId))) {
                scheduleRetileForScreen(screenId);
            }
        }
    }
}

} // namespace PhosphorTileEngine
