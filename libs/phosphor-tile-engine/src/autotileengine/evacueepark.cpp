// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The autotile engine's evacuee park (see IPlacementEngine's evacuee park
// section). Each tiling context of an output that disconnects is parked with
// its window order, float bits, the user's tuning and split tree before the prune tears
// it down; an untouched window KWin brings back re-enters its old place.

#include <PhosphorTileEngine/AutotileEngine.h>

#include <PhosphorTileEngine/PerScreenConfigResolver.h>
#include <PhosphorTiles/AutotileConstants.h>
#include <PhosphorTiles/ITileAlgorithmRegistry.h>
#include <PhosphorTiles/SplitTree.h>
#include <PhosphorTiles/TilingAlgorithm.h>
#include <PhosphorTiles/TilingState.h>
#include <PhosphorIdentity/VirtualScreenId.h>
#include <PhosphorScreens/Manager.h>
#include "evacueepark_p.h"
#include "tileenginelogging.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <functional>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <utility>

namespace PhosphorTileEngine {

using PhosphorEngine::TilingStateKey;
namespace VirtualScreenId = PhosphorIdentity::VirtualScreenId;

namespace {

/// @p screenId carried onto @p returnedPhysical, on the bare output when the
/// returned output no longer has that virtual screen.
QString translateOntoOutput(const QString& screenId, const QString& returnedPhysical,
                            PhosphorScreens::ScreenManager* mgr)
{
    const QString screen = VirtualScreenId::onOutput(screenId, returnedPhysical);
    return screen == returnedPhysical || !mgr || mgr->screenGeometry(screen).isValid() ? screen : returnedPhysical;
}

/// How many of @p windowId's predecessors in @p order are in
/// @p state now: the raw window-order index it re-enters at.
int parkedInsertIndex(const QStringList& order, const QString& windowId, const PhosphorTiles::TilingState* state)
{
    int insertAt = 0;
    for (const QString& earlier : order) {
        if (earlier == windowId) {
            break;
        }
        if (state->containsWindow(earlier)) {
            ++insertAt;
        }
    }
    return insertAt;
}

/// The position of a window whose record has none. It comes last.
constexpr int kNoPosition = std::numeric_limits<int>::max();

/// The position of @p windowId among the windows of @p ctx when the output went away.
int parkedPosition(const ParkedTileContext& ctx, const QString& windowId)
{
    const auto saved = ctx.savedPositions.constFind(windowId);
    return saved != ctx.savedPositions.cend() ? *saved : static_cast<int>(ctx.order.indexOf(windowId));
}

/// Captures each leaf window's share of its parent split node in @p tree.
QHash<QString, ParkedSplitShare> captureSplitShares(const PhosphorTiles::SplitTree& tree, quint64 epoch)
{
    QHash<QString, ParkedSplitShare> shares;
    const PhosphorTiles::SplitNodeHandle root = tree.rootHandle();
    if (!root.isValid() || tree.isLeaf(root)) {
        return shares;
    }
    struct Frame
    {
        PhosphorTiles::SplitNodeHandle handle;
        int depth;
    };
    constexpr int kMaxStack = PhosphorTiles::AutotileDefaults::MaxRuntimeTreeDepth + 4;
    std::array<Frame, kMaxStack> stack;
    int top = 0;
    stack[top++] = Frame{root, 0};
    while (top > 0) {
        const Frame cur = stack[--top];
        if (!cur.handle.isValid() || cur.depth > PhosphorTiles::AutotileDefaults::MaxRuntimeTreeDepth) {
            continue;
        }
        if (tree.isLeaf(cur.handle)) {
            continue;
        }
        const qreal ratio = tree.splitRatio(cur.handle);
        const PhosphorTiles::SplitNodeHandle first = tree.firstChild(cur.handle);
        const PhosphorTiles::SplitNodeHandle second = tree.secondChild(cur.handle);
        if (second.isValid()) {
            if (tree.isLeaf(second)) {
                const QString wid = tree.windowId(second);
                if (!wid.isEmpty()) {
                    shares.insert(wid, ParkedSplitShare{ratio, cur.depth, false, epoch});
                }
            } else if (top < kMaxStack) {
                stack[top++] = Frame{second, cur.depth + 1};
            }
        }
        if (first.isValid()) {
            if (tree.isLeaf(first)) {
                const QString wid = tree.windowId(first);
                if (!wid.isEmpty()) {
                    shares.insert(wid, ParkedSplitShare{ratio, cur.depth, true, epoch});
                }
            } else if (top < kMaxStack) {
                stack[top++] = Frame{first, cur.depth + 1};
            }
        }
    }
    return shares;
}

quint64 effectiveMemoryResetEpoch(const TileEvacueePark& park, const TilingStateKey& key, bool ownAlgorithm)
{
    const quint64 keyEpoch = park.memoryResetEpoch.value(key, 0);
    return ownAlgorithm ? keyEpoch : std::max(keyEpoch, park.globalMemoryResetEpoch);
}

void pruneExpiredShares(QHash<QString, ParkedSplitShare>& shares, quint64 minEpoch)
{
    if (minEpoch == 0) {
        return;
    }
    shares.removeIf([minEpoch](const auto& entry) {
        return entry.value().epoch < minEpoch;
    });
}

void stashSingleParkedSplitShare(TileEvacueePark& park, const KeptTuning& tuning,
                                 QHash<QString, ParkedSplitShare>& splitShares, const QString& windowId,
                                 const TilingStateKey& key,
                                 const std::function<bool(const QString&, const QString&)>& canShare)
{
    const auto shareIt = splitShares.find(windowId);
    if (shareIt == splitShares.end()) {
        return;
    }
    const ParkedSplitShare share = shareIt.value();
    splitShares.erase(shareIt);
    if (share.epoch < effectiveMemoryResetEpoch(park, key, tuning.source.ownAlgorithm)) {
        return;
    }
    auto it = park.stashedShares.find(key);
    if (it == park.stashedShares.end()) {
        StashedSplitShares fresh;
        fresh.algorithmId = tuning.source.algorithmId;
        fresh.ownAlgorithm = tuning.source.ownAlgorithm;
        fresh.shares.insert(windowId, share);
        park.stashedShares.insert(key, std::move(fresh));
    } else {
        const bool compatible = it->algorithmId.isEmpty() || tuning.source.algorithmId.isEmpty()
            || (canShare && canShare(tuning.source.algorithmId, it->algorithmId));
        if (compatible) {
            if (it->algorithmId.isEmpty() && !tuning.source.algorithmId.isEmpty()) {
                it->algorithmId = tuning.source.algorithmId;
                it->ownAlgorithm = tuning.source.ownAlgorithm;
            }
            if (!it->shares.contains(windowId)) {
                it->shares.insert(windowId, share);
            }
        }
    }
}

void stashParkedSplitShares(TileEvacueePark& park, const KeptTuning& tuning,
                            QHash<QString, ParkedSplitShare>& splitShares, const TilingStateKey& key,
                            const std::function<bool(const QString&, const QString&)>& canShare)
{
    if (splitShares.isEmpty()) {
        return;
    }
    pruneExpiredShares(splitShares, effectiveMemoryResetEpoch(park, key, tuning.source.ownAlgorithm));
    if (splitShares.isEmpty()) {
        return;
    }
    auto it = park.stashedShares.find(key);
    if (it == park.stashedShares.end()) {
        StashedSplitShares fresh;
        fresh.algorithmId = tuning.source.algorithmId;
        fresh.ownAlgorithm = tuning.source.ownAlgorithm;
        fresh.shares = std::move(splitShares);
        park.stashedShares.insert(key, std::move(fresh));
    } else {
        const bool compatible = it->algorithmId.isEmpty() || tuning.source.algorithmId.isEmpty()
            || (canShare && canShare(tuning.source.algorithmId, it->algorithmId));
        if (compatible) {
            if (it->algorithmId.isEmpty() && !tuning.source.algorithmId.isEmpty()) {
                it->algorithmId = tuning.source.algorithmId;
                it->ownAlgorithm = tuning.source.ownAlgorithm;
            }
            for (auto shareIt = splitShares.cbegin(); shareIt != splitShares.cend(); ++shareIt) {
                if (!it->shares.contains(shareIt.key())) {
                    it->shares.insert(shareIt.key(), shareIt.value());
                }
            }
        }
        splitShares.clear();
    }
}

/// Copies tuning and script state from @p src into @p dst where @p dst
/// carries none of its own and the algorithms are compatible.
void mergeTuning(KeptTuning& dstTuning, QJsonObject& dstScriptState, const KeptTuning& srcTuning,
                 const QJsonObject& srcScriptState)
{
    const bool bothNamed = !dstTuning.source.algorithmId.isEmpty() && !srcTuning.source.algorithmId.isEmpty();
    const bool sameAlgo = !bothNamed || dstTuning.source.algorithmId == srcTuning.source.algorithmId;
    if (!sameAlgo) {
        return;
    }
    if (dstTuning.source.algorithmId.isEmpty() && !srcTuning.source.algorithmId.isEmpty()) {
        dstTuning.source = srcTuning.source;
    }
    if (!dstTuning.splitRatio && srcTuning.splitRatio
        && (!bothNamed || dstTuning.source.splitRatioOverride == srcTuning.source.splitRatioOverride)) {
        dstTuning.splitRatio = srcTuning.splitRatio;
    }
    if (!dstTuning.masterCount && srcTuning.masterCount
        && (!bothNamed || dstTuning.source.masterCountOverride == srcTuning.source.masterCountOverride)) {
        dstTuning.masterCount = srcTuning.masterCount;
    }
    if (dstScriptState.isEmpty() && !srcScriptState.isEmpty()) {
        dstScriptState = srcScriptState;
    }
}

/// Merges @p older into @p contexts (searching the first @p matchCount entries).
/// A window already present in @p contexts keeps its newer place. Missing tuning
/// and per-window split shares for still-waiting windows are preserved from @p older.
void mergeWaitingContext(QVector<ParkedTileContext>& contexts, ParkedTileContext older, quint64 parkNumber,
                         qsizetype matchCount, const std::function<bool(const QString&, const QString&)>& canShare = {},
                         const TileEvacueePark* park = nullptr)
{
    const quint64 minEpoch = park ? effectiveMemoryResetEpoch(*park, older.key, older.tuning.source.ownAlgorithm) : 0;
    const auto end = contexts.begin() + matchCount;
    const auto now = std::find_if(contexts.begin(), end, [&older](const ParkedTileContext& ctx) {
        return ctx.key == older.key;
    });
    if (now == end) {
        older.parkNumber = parkNumber;
        pruneExpiredShares(older.splitShares, minEpoch);
        contexts.append(std::move(older));
        return;
    }
    mergeTuning(now->tuning, now->scriptState, older.tuning, older.scriptState);
    const bool sharesCompatible = now->tuning.source.algorithmId.isEmpty() || older.tuning.source.algorithmId.isEmpty()
        || (canShare && canShare(older.tuning.source.algorithmId, now->tuning.source.algorithmId));
    const auto copyWaitingShare = [&](const QString& windowId) {
        if (!sharesCompatible) {
            return;
        }
        if (const auto share = older.splitShares.constFind(windowId);
            share != older.splitShares.cend() && share->epoch >= minEpoch) {
            now->splitShares.insert(windowId, *share);
        }
    };
    // From the last one, so that each window goes before its next neighbor.
    for (qsizetype i = older.order.size() - 1; i >= 0; --i) {
        const QString& windowId = older.order.at(i);
        if (now->pending.contains(windowId) || !older.pending.contains(windowId)) {
            continue;
        }
        if (!now->order.contains(windowId)) {
            const auto next =
                std::find_if(older.order.cbegin() + i + 1, older.order.cend(), [&now](const QString& later) {
                    return now->order.contains(later);
                });
            now->order.insert(next == older.order.cend() ? now->order.size() : now->order.indexOf(*next), windowId);
        }
        if (const auto pos = older.savedPositions.constFind(windowId); pos != older.savedPositions.cend()) {
            now->savedPositions.insert(windowId, *pos);
        }
        now->pending.insert(windowId);
        if (older.floating.contains(windowId)) {
            now->floating.insert(windowId);
        }
        if (older.engineFloats.contains(windowId)) {
            now->engineFloats.insert(windowId);
        }
        if (const auto min = older.minSizes.constFind(windowId); min != older.minSizes.cend()) {
            now->minSizes.insert(windowId, *min);
        }
        copyWaitingShare(windowId);
    }
    // Any pending window that was absent from older.order still gets preserved.
    for (const QString& windowId : std::as_const(older.pending)) {
        if (now->pending.contains(windowId)) {
            continue;
        }
        if (!now->order.contains(windowId)) {
            now->order.append(windowId);
        }
        if (const auto pos = older.savedPositions.constFind(windowId); pos != older.savedPositions.cend()) {
            now->savedPositions.insert(windowId, *pos);
        }
        now->pending.insert(windowId);
        if (older.floating.contains(windowId)) {
            now->floating.insert(windowId);
        }
        if (older.engineFloats.contains(windowId)) {
            now->engineFloats.insert(windowId);
        }
        if (const auto min = older.minSizes.constFind(windowId); min != older.minSizes.cend()) {
            now->minSizes.insert(windowId, *min);
        }
        copyWaitingShare(windowId);
    }
}

/// Puts the places of @p before that still wait into @p contexts, the park of the same output now. A window that @p
/// contexts has in the same context keeps the newer place.
void keepWaitingPlaces(QVector<ParkedTileContext>& contexts, const QVector<ParkedTileContext>& before,
                       quint64 parkNumber, const std::function<bool(const QString&, const QString&)>& canShare = {},
                       const TileEvacueePark* park = nullptr)
{
    const qsizetype count = contexts.size();
    for (const ParkedTileContext& old : before) {
        mergeWaitingContext(contexts, old, parkNumber, count, canShare, park);
    }
}

void dropEmptyContexts(QHash<QString, QVector<ParkedTileContext>>& byOutput)
{
    for (auto outIt = byOutput.begin(); outIt != byOutput.end();) {
        QVector<ParkedTileContext>& contexts = outIt.value();
        contexts.erase(std::remove_if(contexts.begin(), contexts.end(),
                                      [](const ParkedTileContext& ctx) {
                                          return ctx.pending.isEmpty();
                                      }),
                       contexts.end());
        outIt = contexts.isEmpty() ? byOutput.erase(outIt) : std::next(outIt);
    }
}

} // namespace

void AutotileEngine::restoreParkedTuning(KeptTuning& tuning, QJsonObject& scriptState, const TilingStateKey& key,
                                         PhosphorTiles::TilingState& state)
{
    if (!scriptState.isEmpty() && state.scriptState().isEmpty()
        && tuning.source.algorithmId == state.tuningSource().algorithmId) {
        state.setScriptState(scriptState);
    }
    restoreTuning(tuning, key, state);
    scriptState = QJsonObject();
    tuning.splitRatio.reset();
    tuning.masterCount.reset();
}

void AutotileEngine::stashParkedOrderAndTuning(const QStringList& order, const QSet<QString>& floating,
                                               KeptTuning& tuning, QJsonObject& scriptState, const TilingStateKey& key)
{
    if (!order.isEmpty() && !m_stashedOrders.contains(key)) {
        QStringList tiledOrder;
        tiledOrder.reserve(order.size());
        for (const QString& id : order) {
            if (!floating.contains(id)) {
                tiledOrder.append(id);
            }
        }
        if (!tiledOrder.isEmpty()) {
            m_stashedOrders.insert(key, std::move(tiledOrder));
        }
    }
    if (scriptState.isEmpty() && !tuning.splitRatio && !tuning.masterCount) {
        return;
    }
    const auto it = m_scriptStateStash.find(key);
    if (it == m_scriptStateStash.end()) {
        StashedScriptState fresh;
        fresh.tuning.source = tuning.source;
        fresh.tuning.splitRatio = tuning.splitRatio;
        fresh.tuning.masterCount = tuning.masterCount;
        fresh.scriptState = scriptState;
        m_scriptStateStash.emplace(key, std::move(fresh));
    } else {
        StashedScriptState& stashed = it->second;
        const bool existingHasAlgo = !stashed.tuning.source.algorithmId.isEmpty();
        const bool sameAlgo = !existingHasAlgo || stashed.tuning.source.algorithmId == tuning.source.algorithmId;
        if (sameAlgo) {
            if (!existingHasAlgo && !tuning.source.algorithmId.isEmpty()) {
                stashed.tuning.source = tuning.source;
            }
            if (!stashed.tuning.splitRatio && tuning.splitRatio
                && stashed.tuning.source.splitRatioOverride == tuning.source.splitRatioOverride) {
                stashed.tuning.splitRatio = tuning.splitRatio;
            }
            if (!stashed.tuning.masterCount && tuning.masterCount
                && stashed.tuning.source.masterCountOverride == tuning.source.masterCountOverride) {
                stashed.tuning.masterCount = tuning.masterCount;
            }
            if (stashed.scriptState.isEmpty() && !scriptState.isEmpty()) {
                stashed.scriptState = scriptState;
            }
        }
    }
    scriptState = QJsonObject();
    tuning.splitRatio.reset();
    tuning.masterCount.reset();
}

void AutotileEngine::noteSplitMemoryCleared(const TilingStateKey& key)
{
    if (!m_evacueePark) {
        return;
    }
    const quint64 epoch = ++m_evacueePark->splitMemoryEpoch;
    m_evacueePark->memoryResetEpoch.insert(key, epoch);
    m_evacueePark->waitingShares.remove(key);
    m_evacueePark->appliedDepths.remove(key);
    m_evacueePark->stashedShares.remove(key);
    if (auto grantIt = m_evacueePark->grants.find(key); grantIt != m_evacueePark->grants.end()) {
        grantIt->splitShares.clear();
    }
    for (QVector<ParkedTileContext>& contexts : m_evacueePark->byOutput) {
        for (ParkedTileContext& ctx : contexts) {
            if (ctx.key == key) {
                ctx.splitShares.clear();
            }
        }
    }
}

void AutotileEngine::noteGlobalSplitMemoryCleared()
{
    if (!m_evacueePark) {
        return;
    }
    const quint64 epoch = ++m_evacueePark->splitMemoryEpoch;
    m_evacueePark->globalMemoryResetEpoch = epoch;
    for (QVector<ParkedTileContext>& contexts : m_evacueePark->byOutput) {
        for (ParkedTileContext& ctx : contexts) {
            if (!ctx.tuning.source.ownAlgorithm) {
                ctx.splitShares.clear();
            }
        }
    }
    for (auto it = m_evacueePark->grants.begin(); it != m_evacueePark->grants.end(); ++it) {
        if (!it->tuning.source.ownAlgorithm) {
            it->splitShares.clear();
            m_evacueePark->memoryResetEpoch.insert(it.key(), epoch);
        }
    }
    for (auto it = m_evacueePark->waitingShares.begin(); it != m_evacueePark->waitingShares.end();) {
        const PhosphorTiles::TilingState* const state = m_states.stateForKey(it.key());
        const PhosphorTiles::TuningSource* const kept = state ? &state->tuningSource() : keptTuningSource(it.key());
        if (!kept || !kept->ownAlgorithm) {
            m_evacueePark->memoryResetEpoch.insert(it.key(), epoch);
            it = m_evacueePark->waitingShares.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = m_evacueePark->appliedDepths.begin(); it != m_evacueePark->appliedDepths.end();) {
        const PhosphorTiles::TilingState* const state = m_states.stateForKey(it.key());
        const PhosphorTiles::TuningSource* const kept = state ? &state->tuningSource() : keptTuningSource(it.key());
        if (!kept || !kept->ownAlgorithm) {
            it = m_evacueePark->appliedDepths.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = m_evacueePark->stashedShares.begin(); it != m_evacueePark->stashedShares.end();) {
        if (!it->ownAlgorithm) {
            m_evacueePark->memoryResetEpoch.insert(it.key(), epoch);
            it = m_evacueePark->stashedShares.erase(it);
        } else {
            ++it;
        }
    }
}

void AutotileEngine::dropWaitingSplitShare(const TilingStateKey& key, const QString& windowId)
{
    if (!m_evacueePark || windowId.isEmpty()) {
        return;
    }
    if (auto it = m_evacueePark->waitingShares.find(key); it != m_evacueePark->waitingShares.end()) {
        it->remove(windowId);
        if (it->isEmpty()) {
            m_evacueePark->waitingShares.erase(it);
        }
    }
    if (auto it = m_evacueePark->appliedDepths.find(key); it != m_evacueePark->appliedDepths.end()) {
        it->remove(windowId);
        if (it->isEmpty()) {
            m_evacueePark->appliedDepths.erase(it);
        }
    }
}

void AutotileEngine::clearWaitingSplitShares(const TilingStateKey& key, bool clearAppliedDepths)
{
    if (!m_evacueePark) {
        return;
    }
    m_evacueePark->waitingShares.remove(key);
    if (clearAppliedDepths) {
        m_evacueePark->appliedDepths.remove(key);
    }
}

void AutotileEngine::dropWaitingSplitSharesForWindow(const QString& windowId)
{
    if (!m_evacueePark || windowId.isEmpty()) {
        return;
    }
    for (auto it = m_evacueePark->waitingShares.begin(); it != m_evacueePark->waitingShares.end();) {
        it->remove(windowId);
        it = it->isEmpty() ? m_evacueePark->waitingShares.erase(it) : std::next(it);
    }
    for (auto it = m_evacueePark->appliedDepths.begin(); it != m_evacueePark->appliedDepths.end();) {
        it->remove(windowId);
        it = it->isEmpty() ? m_evacueePark->appliedDepths.erase(it) : std::next(it);
    }
}

void AutotileEngine::stageStashedSplitShare(const TilingStateKey& key, const QString& windowId,
                                            const PhosphorTiles::TilingState& state)
{
    if (!m_evacueePark || windowId.isEmpty()) {
        return;
    }
    const auto stashedIt = m_evacueePark->stashedShares.find(key);
    if (stashedIt == m_evacueePark->stashedShares.end()) {
        return;
    }
    const auto shareIt = stashedIt->shares.find(windowId);
    if (shareIt == stashedIt->shares.end()) {
        return;
    }
    const ParkedSplitShare share = *shareIt;
    const QString sourceAlgo = stashedIt->algorithmId;
    stashedIt->shares.erase(shareIt);
    if (stashedIt->shares.isEmpty()) {
        m_evacueePark->stashedShares.erase(stashedIt);
    }
    const QString targetAlgo = state.tuningSource().algorithmId;
    const quint64 minEpoch = effectiveMemoryResetEpoch(*m_evacueePark, key, state.tuningSource().ownAlgorithm);
    if (share.epoch >= minEpoch && algorithmSupportsMemory(targetAlgo)
        && (sourceAlgo.isEmpty() || canShareSplitTree(sourceAlgo, targetAlgo))) {
        m_evacueePark->waitingShares[key].insert(windowId, share);
    }
}

void AutotileEngine::applySplitShareOnInsert(const TilingStateKey& key, PhosphorTiles::TilingState* state,
                                             const QString& windowId)
{
    if (!m_evacueePark || !state || windowId.isEmpty() || state->isFloating(windowId)) {
        return;
    }
    const auto waitingIt = m_evacueePark->waitingShares.find(key);
    if (waitingIt == m_evacueePark->waitingShares.end() || waitingIt->isEmpty()) {
        return;
    }

    auto& shares = waitingIt.value();
    const auto eraseIfEmpty = [&]() {
        if (shares.isEmpty()) {
            m_evacueePark->waitingShares.erase(waitingIt);
        }
    };

    if (!algorithmSupportsMemory(state->tuningSource().algorithmId)) {
        shares.remove(windowId);
        eraseIfEmpty();
        return;
    }

    const quint64 minEpoch = effectiveMemoryResetEpoch(*m_evacueePark, key, state->tuningSource().ownAlgorithm);
    if (const auto wIt = shares.find(windowId); wIt != shares.end() && wIt->epoch < minEpoch) {
        shares.erase(wIt);
    }

    PhosphorTiles::SplitTree* const tree = state->splitTree();
    if (!tree || tree->leafCount() < 2) {
        eraseIfEmpty();
        return;
    }

    const PhosphorTiles::SplitNodeHandle leaf = tree->leafHandleForWindow(windowId);
    if (!leaf.isValid()) {
        eraseIfEmpty();
        return;
    }
    const PhosphorTiles::SplitNodeHandle parent = tree->parent(leaf);
    if (!parent.isValid()) {
        eraseIfEmpty();
        return;
    }

    const auto depthOf = [tree](PhosphorTiles::SplitNodeHandle node) {
        int depth = 0;
        for (auto cur = tree->parent(node); cur.isValid(); cur = tree->parent(cur)) {
            ++depth;
        }
        return depth;
    };
    const int parentDepth = depthOf(parent);

    const auto originalDepthOf = [&](const QString& wid) -> std::optional<int> {
        if (wid.isEmpty()) {
            return std::nullopt;
        }
        if (const auto sIt = shares.constFind(wid); sIt != shares.cend() && sIt->epoch >= minEpoch) {
            return sIt->depth;
        }
        if (const auto appliedIt = m_evacueePark->appliedDepths.constFind(key);
            appliedIt != m_evacueePark->appliedDepths.cend()) {
            if (const auto dIt = appliedIt->constFind(wid); dIt != appliedIt->cend() && dIt->epoch >= minEpoch) {
                return dIt->depth;
            }
        }
        return std::nullopt;
    };

    const auto allOtherLeavesDeeperThan = [&](PhosphorTiles::SplitNodeHandle subtree,
                                              PhosphorTiles::SplitNodeHandle excludeLeaf, int targetDepth) -> bool {
        bool foundOther = false;
        struct Frame
        {
            PhosphorTiles::SplitNodeHandle handle;
            int depth;
        };
        constexpr int kMaxStack = PhosphorTiles::AutotileDefaults::MaxRuntimeTreeDepth + 4;
        std::array<Frame, kMaxStack> stack;
        int top = 0;
        stack[top++] = Frame{subtree, 0};
        while (top > 0) {
            const Frame cur = stack[--top];
            if (!cur.handle.isValid() || cur.depth > PhosphorTiles::AutotileDefaults::MaxRuntimeTreeDepth) {
                return false;
            }
            if (tree->isLeaf(cur.handle)) {
                if (cur.handle == excludeLeaf) {
                    continue;
                }
                const std::optional<int> origDepth = originalDepthOf(tree->windowId(cur.handle));
                if (!origDepth || *origDepth <= targetDepth) {
                    return false;
                }
                foundOther = true;
                continue;
            }
            if (top + 2 > kMaxStack) {
                return false;
            }
            const auto second = tree->secondChild(cur.handle);
            const auto first = tree->firstChild(cur.handle);
            if (second.isValid()) {
                stack[top++] = Frame{second, cur.depth + 1};
            }
            if (first.isValid()) {
                stack[top++] = Frame{first, cur.depth + 1};
            }
        }
        return foundOther;
    };

    // Lift a returning window along its spine when it wraps a deeper subtree.
    // This restores its saved split ratio above that subtree instead of splitting one leaf.
    if (const auto wIt = shares.find(windowId); wIt != shares.end()
        && ((wIt->first && tree->firstChild(parent) == leaf) || (!wIt->first && tree->secondChild(parent) == leaf))
        && tree->treeHeight() < PhosphorTiles::AutotileDefaults::MaxRuntimeTreeDepth) {
        const bool climbFirst = wIt->first;
        bool canLift = false;
        auto cur = parent;
        int curDepth = parentDepth;
        while (curDepth > 0) {
            const auto gp = tree->parent(cur);
            if (!gp.isValid()) {
                break;
            }
            const bool matchesSpine = climbFirst ? (tree->firstChild(gp) == cur) : (tree->secondChild(gp) == cur);
            if (!matchesSpine) {
                break;
            }
            if (wIt->depth < curDepth || allOtherLeavesDeeperThan(gp, leaf, wIt->depth)) {
                cur = gp;
                --curDepth;
                canLift = true;
            } else {
                break;
            }
        }
        if (canLift) {
            const int tiledPos = state->tiledWindowIndex(windowId);
            if (tiledPos >= 0) {
                const ParkedSplitShare share = *wIt;
                tree->remove(windowId);
                tree->insertAtPositionAndDepth(windowId, tiledPos, curDepth, share.ratio, climbFirst);
                m_evacueePark->appliedDepths[key].insert(windowId, AppliedSplitDepth{share.depth, share.epoch});
                shares.erase(wIt);
                eraseIfEmpty();
                return;
            }
        }
    }

    const PhosphorTiles::SplitNodeHandle firstH = tree->firstChild(parent);
    const PhosphorTiles::SplitNodeHandle secondH = tree->secondChild(parent);
    const QString firstWin = tree->windowId(firstH);
    const QString secondWin = tree->windowId(secondH);

    const auto findValid = [&](const QString& wid, bool expectedFirst) -> std::optional<ParkedSplitShare> {
        if (wid.isEmpty()) {
            return std::nullopt;
        }
        const auto it = shares.find(wid);
        if (it == shares.end()) {
            return std::nullopt;
        }
        if (it->epoch < minEpoch) {
            shares.erase(it);
            return std::nullopt;
        }
        if (it->first != expectedFirst) {
            return std::nullopt;
        }
        return *it;
    };

    const std::optional<ParkedSplitShare> firstShare = findValid(firstWin, /*expectedFirst=*/true);
    const std::optional<ParkedSplitShare> secondShare = findValid(secondWin, /*expectedFirst=*/false);

    if (firstShare && secondShare) {
        const auto score = [parentDepth](const ParkedSplitShare& s) {
            return std::pair<int, int>{std::abs(s.depth - parentDepth), s.depth};
        };
        const bool pickFirst = score(*firstShare) <= score(*secondShare);
        const ParkedSplitShare& chosen = pickFirst ? *firstShare : *secondShare;
        tree->resizeSplitHandle(parent, chosen.ratio);
        if (pickFirst) {
            m_evacueePark->appliedDepths[key].insert(firstWin, AppliedSplitDepth{firstShare->depth, firstShare->epoch});
            shares.remove(firstWin);
            if (secondShare->depth <= chosen.depth) {
                m_evacueePark->appliedDepths[key].insert(secondWin,
                                                         AppliedSplitDepth{secondShare->depth, secondShare->epoch});
                shares.remove(secondWin);
            }
        } else {
            m_evacueePark->appliedDepths[key].insert(secondWin,
                                                     AppliedSplitDepth{secondShare->depth, secondShare->epoch});
            shares.remove(secondWin);
            if (firstShare->depth <= chosen.depth) {
                m_evacueePark->appliedDepths[key].insert(firstWin,
                                                         AppliedSplitDepth{firstShare->depth, firstShare->epoch});
                shares.remove(firstWin);
            }
        }
    } else if (firstShare) {
        tree->resizeSplitHandle(parent, firstShare->ratio);
        m_evacueePark->appliedDepths[key].insert(firstWin, AppliedSplitDepth{firstShare->depth, firstShare->epoch});
        shares.remove(firstWin);
    } else if (secondShare) {
        tree->resizeSplitHandle(parent, secondShare->ratio);
        m_evacueePark->appliedDepths[key].insert(secondWin, AppliedSplitDepth{secondShare->depth, secondShare->epoch});
        shares.remove(secondWin);
    }

    // Drop windowId's unapplied share when it is no deeper than this split and on its expected side.
    // A share on the opposite side stays because a later arrival can split it onto its side.
    if (const auto wIt = shares.find(windowId); wIt != shares.end()) {
        const bool onExpectedSide = wIt->first ? (firstH == leaf) : (secondH == leaf);
        if (wIt->depth <= parentDepth && onExpectedSide) {
            m_evacueePark->appliedDepths[key].insert(windowId, AppliedSplitDepth{wIt->depth, wIt->epoch});
            shares.erase(wIt);
        }
    }
    eraseIfEmpty();
}

QStringList AutotileEngine::parkOutput(const QString& physicalScreenId)
{
    if (physicalScreenId.isEmpty()) {
        return {};
    }
    if (!m_evacueePark) {
        m_evacueePark = std::make_unique<TileEvacueePark>();
    }
    QVector<ParkedTileContext> contexts;
    const quint64 parkNumber = ++m_evacueePark->lastParkNumber;
    QStringList windows;
    const auto& allStates = m_states.states();
    for (auto it = allStates.constBegin(); it != allStates.constEnd(); ++it) {
        PhosphorTiles::TilingState* const state = it.value();
        if (!state || it.key().screenId.isEmpty() || !VirtualScreenId::samePhysical(it.key().screenId, physicalScreenId)
            || state->windowOrder().isEmpty()) {
            continue;
        }
        ParkedTileContext ctx;
        ctx.key = it.key();
        ctx.parkNumber = parkNumber;
        ctx.order = state->windowOrder();
        // Only the user's floats. An overflow float re-enters tiled and the
        // cap floats again whatever does not fit; parked as floating it would
        // come back a user float the overflow recovery never returns (F1029).
        // The marks are still live here: the prune that drains them runs after.
        const QStringList floats = state->floatingWindows();
        for (const QString& windowId : floats) {
            if (!m_overflow.isOverflowIn(windowId, it.key())) {
                ctx.floating.insert(windowId);
                if (state->isEngineFloat(windowId)) {
                    ctx.engineFloats.insert(windowId);
                }
            }
        }
        ctx.pending = QSet<QString>(ctx.order.begin(), ctx.order.end());
        ctx.tuning = keptTuning(it.key(), *state);
        ctx.scriptState = state->scriptState();
        if (algorithmSupportsMemory(state->tuningSource().algorithmId)) {
            const quint64 epoch = m_evacueePark->splitMemoryEpoch;
            const quint64 minEpoch =
                effectiveMemoryResetEpoch(*m_evacueePark, it.key(), state->tuningSource().ownAlgorithm);
            if (state->splitTree() && !state->splitTree()->isEmpty()) {
                ctx.splitShares = captureSplitShares(*state->splitTree(), epoch);
            }
            if (const auto waitIt = m_evacueePark->waitingShares.constFind(it.key());
                waitIt != m_evacueePark->waitingShares.cend()) {
                for (const QString& tiledId : state->tiledWindows()) {
                    const auto share = waitIt->constFind(tiledId);
                    if (share == waitIt->cend() || share->epoch < minEpoch) {
                        continue;
                    }
                    const auto captured = ctx.splitShares.constFind(tiledId);
                    if (captured == ctx.splitShares.cend() || share->depth > captured->depth) {
                        ctx.splitShares.insert(tiledId, *share);
                    }
                }
            }
            if (const auto appliedIt = m_evacueePark->appliedDepths.constFind(it.key());
                appliedIt != m_evacueePark->appliedDepths.cend()) {
                for (auto shareIt = ctx.splitShares.begin(); shareIt != ctx.splitShares.end(); ++shareIt) {
                    if (const auto depthIt = appliedIt->constFind(shareIt.key());
                        depthIt != appliedIt->cend() && depthIt->epoch >= minEpoch && depthIt->depth > shareIt->depth) {
                        shareIt->depth = depthIt->depth;
                    }
                }
            }
        }
        for (const QString& windowId : std::as_const(ctx.order)) {
            if (!windows.contains(windowId)) {
                windows.append(windowId);
            }
            if (const auto min = m_windowMinSizes.constFind(windowId); min != m_windowMinSizes.cend()) {
                ctx.minSizes.insert(windowId, *min);
            }
        }
        contexts.append(std::move(ctx));
    }
    const auto canShare = [this](const QString& from, const QString& to) {
        return canShareSplitTree(from, to);
    };
    // A place that was granted and not taken waits for the output again. The caller hears of its window like of the
    // others, so that the window has an entry for the next return and any frozen snap zone travels along.
    for (auto it = m_evacueePark->grants.begin(); it != m_evacueePark->grants.end();) {
        if (!VirtualScreenId::samePhysical(it.key().screenId, physicalScreenId)) {
            ++it;
            continue;
        }
        GrantedTileContext& grant = it.value();
        if (!grant.windows.isEmpty()) {
            ParkedTileContext fromGrant;
            fromGrant.key = it.key();
            fromGrant.parkNumber = parkNumber;
            fromGrant.order = std::move(grant.order);
            fromGrant.savedPositions = std::move(grant.savedPositions);
            fromGrant.floating = std::move(grant.floating);
            fromGrant.engineFloats = std::move(grant.engineFloats);
            fromGrant.pending = std::move(grant.windows);
            fromGrant.tuning = std::move(grant.tuning);
            fromGrant.scriptState = std::move(grant.scriptState);
            fromGrant.splitShares = std::move(grant.splitShares);
            fromGrant.minSizes = std::move(grant.minSizes);
            for (const QString& windowId : std::as_const(fromGrant.order)) {
                if (fromGrant.pending.contains(windowId) && !windows.contains(windowId)) {
                    windows.append(windowId);
                }
            }
            for (const QString& windowId : std::as_const(fromGrant.pending)) {
                if (!windows.contains(windowId)) {
                    windows.append(windowId);
                }
            }
            mergeWaitingContext(contexts, std::move(fromGrant), parkNumber, contexts.size(), canShare,
                                m_evacueePark.get());
        }
        it = m_evacueePark->grants.erase(it);
    }
    // The daemon's retire can run twice for one removal. Once the prune has run there is nothing left to park, and the
    // first park stays as it is.
    if (!contexts.isEmpty()) {
        if (const auto prior = m_evacueePark->byOutput.constFind(physicalScreenId);
            prior != m_evacueePark->byOutput.cend()) {
            keepWaitingPlaces(contexts, *prior, parkNumber, canShare, m_evacueePark.get());
        }
        m_evacueePark->byOutput.insert(physicalScreenId, std::move(contexts));
        qCInfo(PhosphorTileEngine::lcTileEngine)
            << "AutotileEngine::parkOutput:" << physicalScreenId << "parked" << windows.size() << "window(s)";
    }
    return windows;
}

bool AutotileEngine::readoptParked(const QString& windowId, const QString& parkedPhysicalId,
                                   const QString& returnedPhysicalId)
{
    if (!m_evacueePark || windowId.isEmpty() || returnedPhysicalId.isEmpty()) {
        return false;
    }
    const auto outIt = m_evacueePark->byOutput.constFind(parkedPhysicalId);
    if (outIt == m_evacueePark->byOutput.cend()) {
        return false;
    }
    const QString canonical = canonicalizeWindowId(windowId);
    // A re-seat sends signals, and their slots can park the output again or drop parked windows. So no reference to a
    // context lives across one: each context is looked up again, and only in the park that this call started with. A
    // newer park of the output knows the places better, and it waits for its own re-adopt.
    QList<TilingStateKey> parkedKeys;
    quint64 parkNumber = 0;
    for (const ParkedTileContext& ctx : outIt.value()) {
        parkNumber = ctx.parkNumber;
        if (ctx.pending.contains(canonical)) {
            parkedKeys.append(ctx.key);
        }
    }
    const auto pendingContext = [&](const TilingStateKey& parkedKey) -> ParkedTileContext* {
        const auto it = m_evacueePark->byOutput.find(parkedPhysicalId);
        if (it == m_evacueePark->byOutput.end()) {
            return nullptr;
        }
        const auto ctx = std::ranges::find_if(it.value(), [&](const ParkedTileContext& candidate) {
            return candidate.parkNumber == parkNumber && candidate.key == parkedKey
                && candidate.pending.contains(canonical);
        });
        return ctx == it.value().end() ? nullptr : &*ctx;
    };
    bool seated = false;
    // Out-of-view contexts on a screen this engine tiles, by their parked key,
    // seated once the walk is done.
    QList<std::pair<TilingStateKey, TilingStateKey>> outOfView;
    const auto canShare = [this](const QString& from, const QString& to) {
        return canShareSplitTree(from, to);
    };
    const auto stageParkedShare = [this](const QHash<QString, ParkedSplitShare>& splitShares,
                                         const QString& sourceAlgoId, const QString& targetWindowId,
                                         const TilingStateKey& destKey, const PhosphorTiles::TilingState& state) {
        const auto shareIt = splitShares.constFind(targetWindowId);
        if (shareIt == splitShares.cend()) {
            return;
        }
        const QString targetAlgoId = state.tuningSource().algorithmId;
        const quint64 minEpoch = effectiveMemoryResetEpoch(*m_evacueePark, destKey, state.tuningSource().ownAlgorithm);
        if (shareIt->epoch < minEpoch || !algorithmSupportsMemory(targetAlgoId)
            || (!sourceAlgoId.isEmpty() && !canShareSplitTree(sourceAlgoId, targetAlgoId))) {
            return;
        }
        m_evacueePark->waitingShares[destKey].insert(targetWindowId, *shareIt);
    };
    for (const TilingStateKey& parkedKey : std::as_const(parkedKeys)) {
        ParkedTileContext* const parked = pendingContext(parkedKey);
        if (!parked) {
            continue;
        }
        ParkedTileContext& ctx = *parked;
        const QString screen = translateOntoOutput(ctx.key.screenId, returnedPhysicalId, m_screenManager);
        const TilingStateKey key{screen, ctx.key.desktop, ctx.key.activity};
        if (key != currentKeyForScreen(screen)) {
            // A context given another mode while the output was away gets
            // nothing back, like one in view below. isAutotileScreen speaks
            // only for the context in view, so the context's own running
            // mode decides (F1102): the daemon's answer, which an assignment
            // with tiling off, disabled or opted out there fails (F1137), else
            // the raw assignment. Order and tuning are stashed so switching
            // back to autotile later keeps them.
            if (!contextRunsAutotile(key)) {
                stashParkedOrderAndTuning(ctx.order, ctx.floating, ctx.tuning, ctx.scriptState, key);
                stashSingleParkedSplitShare(*m_evacueePark, ctx.tuning, ctx.splitShares, canonical, key, canShare);
                ctx.pending.remove(canonical);
                continue;
            }
            if (isAutotileScreen(screen)) {
                // Seated straight into that context after the walk. Nothing
                // announces the window when its desktop is shown (the effect
                // tracked it at the re-adopt without an announce), and the
                // desktop switch's reconcile walks only windows this engine
                // tracks, so a place left to that arrival was never taken
                // (F1099).
                // It stays pending until then, so that nothing drops the context.
                outOfView.append({parkedKey, key});
                continue;
            }
            ctx.pending.remove(canonical);
            // The screen is not tiling yet: the place is granted under the
            // returned key, and taken when the window arrives in that context
            // (insertWindow). It does arrive: the screen's return to autotile
            // drops the effect's tracking of every window on it and announces
            // those in view, and the switch to an out-of-view context announces
            // the rest. Kept separate from byOutput so the old monitor id's
            // park retires cleanly and cannot collide with another monitor
            // reusing that id.
            GrantedTileContext& grant = m_evacueePark->grants[key];
            if (grant.order.isEmpty()) {
                grant.order = ctx.order;
                grant.savedPositions = ctx.savedPositions;
            } else if (!grant.order.contains(canonical)) {
                const qsizetype idx = ctx.order.indexOf(canonical);
                const auto next = idx >= 0 ? std::find_if(ctx.order.cbegin() + idx + 1, ctx.order.cend(),
                                                          [&grant](const QString& later) {
                                                              return grant.order.contains(later);
                                                          })
                                           : ctx.order.cend();
                grant.order.insert(next == ctx.order.cend() ? grant.order.size() : grant.order.indexOf(*next),
                                   canonical);
                if (const auto pos = ctx.savedPositions.constFind(canonical); pos != ctx.savedPositions.cend()) {
                    grant.savedPositions.insert(canonical, *pos);
                }
            }
            grant.windows.insert(canonical);
            if (ctx.floating.contains(canonical)) {
                grant.floating.insert(canonical);
            } else {
                grant.floating.remove(canonical);
            }
            if (ctx.engineFloats.contains(canonical)) {
                grant.engineFloats.insert(canonical);
            } else {
                grant.engineFloats.remove(canonical);
            }
            if (const auto min = ctx.minSizes.constFind(canonical); min != ctx.minSizes.cend()) {
                grant.minSizes.insert(canonical, *min);
            }
            mergeTuning(grant.tuning, grant.scriptState, ctx.tuning, ctx.scriptState);
            if (const auto shareIt = ctx.splitShares.constFind(canonical);
                shareIt != ctx.splitShares.cend() && !ctx.floating.contains(canonical)) {
                const quint64 minEpoch =
                    effectiveMemoryResetEpoch(*m_evacueePark, key, grant.tuning.source.ownAlgorithm);
                const bool algoMatches = grant.tuning.source.algorithmId.isEmpty()
                    || ctx.tuning.source.algorithmId.isEmpty()
                    || canShareSplitTree(ctx.tuning.source.algorithmId, grant.tuning.source.algorithmId);
                if (shareIt->epoch >= minEpoch && algoMatches) {
                    grant.splitShares.insert(canonical, *shareIt);
                }
            }
            seated = true;
            continue;
        }
        ctx.pending.remove(canonical);
        // The context must still be autotile; one that changed mode while the
        // output was away gets nothing back, but stashes its order and tuning.
        if (!isAutotileScreen(screen)) {
            stashParkedOrderAndTuning(ctx.order, ctx.floating, ctx.tuning, ctx.scriptState, key);
            stashSingleParkedSplitShare(*m_evacueePark, ctx.tuning, ctx.splitShares, canonical, key, canShare);
            continue;
        }
        PhosphorTiles::TilingState* state = tilingStateForScreen(screen);
        if (!state) {
            continue;
        }
        // Into the live state, not the stash: a stashed bag is read only when
        // a state is made or its screen joins the set, and setAutotileScreens
        // has usually done both for the returning output already (F1032).
        // Before the add, so handoffReceive's retile lays the window out with it.
        restoreParkedTuning(ctx.tuning, ctx.scriptState, key, *state);
        if (!ctx.floating.contains(canonical) && !state->containsWindow(canonical)) {
            stageParkedShare(ctx.splitShares, ctx.tuning.source.algorithmId, canonical, key, *state);
        }
        HandoffContext handoff;
        handoff.windowId = canonical;
        handoff.toScreenId = screen;
        handoff.wasFloating = ctx.floating.contains(canonical);
        handoff.insertIndex = parkedInsertIndex(ctx.order, canonical, state);
        handoff.minSize = ctx.minSizes.value(canonical);
        handoff.isEngineFloat = ctx.engineFloats.contains(canonical);
        handoffReceive(handoff);
        state = m_states.stateForKey(key);
        if (!state || !state->containsWindow(canonical)) {
            continue;
        }
        seated = true;
    }
    // After the walk, so the in-view re-seat (whose handoffReceive makes its
    // context the window's primary) has run first. A background context: no
    // retile and no focus. The memo retiles it when it comes into view, and a
    // later announce there finds the window held and inserts nothing.
    std::optional<QSize> parkedMin;
    for (const auto& [parkedKey, key] : std::as_const(outOfView)) {
        ParkedTileContext* const parked = pendingContext(parkedKey);
        if (!parked) {
            continue;
        }
        ParkedTileContext& ctx = *parked;
        ctx.pending.remove(canonical);
        PhosphorTiles::TilingState* state = tilingStateForKey(key);
        if (!state) {
            continue;
        }
        if (state->windowOrder().isEmpty() && !m_userTunedSplitRatio.contains(key)
            && !m_userTunedMasterCount.contains(key)) {
            // The context runs what it ran before. A state that is empty so far has only a guess from the overrides
            // in memory, which are those of another context. What changed while the output was away comes when this
            // context comes into view.
            // A context from a record does not tell what it ran.
            if (!ctx.tuning.source.algorithmId.isEmpty()) {
                m_configResolver->seedState(*state, ctx.tuning.source);
            }
        }
        if (!state->containsWindow(canonical)) {
            restoreParkedTuning(ctx.tuning, ctx.scriptState, key, *state);
            if (!state->addWindow(canonical, parkedInsertIndex(ctx.order, canonical, state))) {
                continue;
            }
            // A window seated in view took its minimum with the handoff.
            const bool isPrimary = !m_states.hasWindow(canonical);
            if (isPrimary) {
                parkedMin = ctx.minSizes.value(canonical);
            }
            // Before the signal, so that a slot which drops the state drops the membership too.
            m_states.addMembership(canonical, key);
            if (ctx.floating.contains(canonical)) {
                state->setFloating(canonical, true);
                if (ctx.engineFloats.contains(canonical)) {
                    state->markEngineFloat(canonical);
                }
                // The daemon keeps one float bit per window, the one its
                // primary context holds (isWindowFloatingInAutotile). Only the
                // first context of a window held nowhere yet announces, as it
                // becomes the primary: a window this walk seated in view as a
                // tile stays a tile there, and a later background context is
                // never the primary (F1121, F1145).
                if (isPrimary) {
                    Q_EMIT windowFloatingStateSynced(canonical, true, key.screenId);
                    state = m_states.stateForKey(key);
                    if (!state || !state->containsWindow(canonical)) {
                        parkedMin.reset();
                        continue;
                    }
                }
            } else {
                stageParkedShare(ctx.splitShares, ctx.tuning.source.algorithmId, canonical, key, *state);
                applySplitShareOnInsert(key, state, canonical);
                notifyAlgorithmWindowAdded(state, key.screenId, canonical);
            }
            noteBackgroundChange(key);
        }
        m_states.addMembership(canonical, key);
        // After the membership, so the minimum is capped to the screen.
        if (parkedMin) {
            storeWindowMinSize(canonical, parkedMin->width(), parkedMin->height());
            parkedMin.reset();
        }
        seated = true;
    }
    dropEmptyContexts(m_evacueePark->byOutput);
    if (seated) {
        qCInfo(PhosphorTileEngine::lcTileEngine) << "AutotileEngine::readoptParked:" << canonical << "re-seated from"
                                                 << parkedPhysicalId << "on" << returnedPhysicalId;
    }
    return seated;
}

std::optional<GrantedPlace> AutotileEngine::takeGrantedParkedPlace(const QString& windowId, const TilingStateKey& key,
                                                                   PhosphorTiles::TilingState* state)
{
    if (!m_evacueePark || !state) {
        return std::nullopt;
    }
    const auto it = m_evacueePark->grants.find(key);
    if (it == m_evacueePark->grants.end() || !it->windows.contains(windowId)) {
        return std::nullopt;
    }
    GrantedTileContext& grant = it.value();
    // The tuning comes back with the place, as on the in-view re-seat.
    // Left in grant, it went with the context once its last grant was
    // taken (F1030).
    restoreParkedTuning(grant.tuning, grant.scriptState, key, *state);
    const GrantedPlace place{.index = parkedInsertIndex(grant.order, windowId, state),
                             .isFloating = grant.floating.contains(windowId),
                             .isEngineFloat = grant.engineFloats.contains(windowId)};
    if (!place.isFloating) {
        if (const auto shareIt = grant.splitShares.constFind(windowId); shareIt != grant.splitShares.cend()) {
            const QString targetAlgo = state->tuningSource().algorithmId;
            const quint64 minEpoch = effectiveMemoryResetEpoch(*m_evacueePark, key, state->tuningSource().ownAlgorithm);
            if (shareIt->epoch >= minEpoch && algorithmSupportsMemory(targetAlgo)
                && (grant.tuning.source.algorithmId.isEmpty()
                    || canShareSplitTree(grant.tuning.source.algorithmId, targetAlgo))) {
                m_evacueePark->waitingShares[key].insert(windowId, *shareIt);
            }
        }
    }
    grant.windows.remove(windowId);
    grant.floating.remove(windowId);
    grant.engineFloats.remove(windowId);
    grant.splitShares.remove(windowId);
    grant.minSizes.remove(windowId);
    if (grant.windows.isEmpty()) {
        m_evacueePark->grants.erase(it);
    }
    return place;
}

void AutotileEngine::dropParked(const QString& windowId, const QString& physicalScreenId, int desktop,
                                const QString& activity)
{
    if (!m_evacueePark || windowId.isEmpty()) {
        return;
    }
    const QString canonical = canonicalizeForLookup(windowId);
    for (auto outIt = m_evacueePark->byOutput.begin(); outIt != m_evacueePark->byOutput.end(); ++outIt) {
        if (!physicalScreenId.isEmpty() && outIt.key() != physicalScreenId) {
            continue;
        }
        for (ParkedTileContext& ctx : outIt.value()) {
            if ((desktop == 0 || ctx.key.desktop == desktop) && (activity.isEmpty() || ctx.key.activity == activity)) {
                ctx.pending.remove(canonical);
                ctx.splitShares.remove(canonical);
            }
        }
    }
    dropEmptyContexts(m_evacueePark->byOutput);
    for (auto it = m_evacueePark->grants.begin(); it != m_evacueePark->grants.end();) {
        const TilingStateKey& key = it.key();
        if ((physicalScreenId.isEmpty() || VirtualScreenId::samePhysical(key.screenId, physicalScreenId))
            && (desktop == 0 || key.desktop == desktop) && (activity.isEmpty() || key.activity == activity)) {
            it->windows.remove(canonical);
            it->floating.remove(canonical);
            it->engineFloats.remove(canonical);
            it->splitShares.remove(canonical);
            it->minSizes.remove(canonical);
            it->order.removeAll(canonical);
            it->savedPositions.remove(canonical);
        }
        it = it->windows.isEmpty() ? m_evacueePark->grants.erase(it) : std::next(it);
    }
    for (auto it = m_evacueePark->waitingShares.begin(); it != m_evacueePark->waitingShares.end();) {
        const TilingStateKey& key = it.key();
        if ((physicalScreenId.isEmpty() || VirtualScreenId::samePhysical(key.screenId, physicalScreenId))
            && (desktop == 0 || key.desktop == desktop) && (activity.isEmpty() || key.activity == activity)) {
            it->remove(canonical);
        }
        it = it->isEmpty() ? m_evacueePark->waitingShares.erase(it) : std::next(it);
    }
    for (auto it = m_evacueePark->appliedDepths.begin(); it != m_evacueePark->appliedDepths.end();) {
        const TilingStateKey& key = it.key();
        if ((physicalScreenId.isEmpty() || VirtualScreenId::samePhysical(key.screenId, physicalScreenId))
            && (desktop == 0 || key.desktop == desktop) && (activity.isEmpty() || key.activity == activity)) {
            it->remove(canonical);
        }
        it = it->isEmpty() ? m_evacueePark->appliedDepths.erase(it) : std::next(it);
    }
    for (auto it = m_evacueePark->stashedShares.begin(); it != m_evacueePark->stashedShares.end();) {
        const TilingStateKey& key = it.key();
        if ((physicalScreenId.isEmpty() || VirtualScreenId::samePhysical(key.screenId, physicalScreenId))
            && (desktop == 0 || key.desktop == desktop) && (activity.isEmpty() || key.activity == activity)) {
            it->shares.remove(canonical);
        }
        it = it->shares.isEmpty() ? m_evacueePark->stashedShares.erase(it) : std::next(it);
    }
}

void AutotileEngine::dropGrantsOutsideMode()
{
    if (!m_evacueePark || m_evacueePark->grants.isEmpty()) {
        return;
    }
    const auto canShare = [this](const QString& from, const QString& to) {
        return canShareSplitTree(from, to);
    };
    for (auto it = m_evacueePark->grants.begin(); it != m_evacueePark->grants.end();) {
        const TilingStateKey& key = it.key();
        if (contextRunsAutotile(key)) {
            ++it;
            continue;
        }
        if (key == currentKeyForScreen(key.screenId)) {
            QStringList grantedOrder;
            grantedOrder.reserve(it->order.size());
            for (const QString& id : std::as_const(it->order)) {
                if (it->windows.contains(id)) {
                    grantedOrder.append(id);
                }
            }
            stashParkedOrderAndTuning(grantedOrder, it->floating, it->tuning, it->scriptState, key);
            stashParkedSplitShares(*m_evacueePark, it->tuning, it->splitShares, key, canShare);
            it = m_evacueePark->grants.erase(it);
            continue;
        }
        // Hidden non-autotile context: drop floating grants so a stale tiling float cannot
        // leak into snapping, while keeping tile grants so order survives a round trip back.
        GrantedTileContext& grant = it.value();
        for (const QString& floated : std::as_const(grant.floating)) {
            grant.windows.remove(floated);
            grant.splitShares.remove(floated);
            grant.minSizes.remove(floated);
            grant.order.removeAll(floated);
            grant.savedPositions.remove(floated);
        }
        grant.floating.clear();
        grant.engineFloats.clear();
        if (grant.windows.isEmpty()) {
            stashParkedOrderAndTuning({}, {}, grant.tuning, grant.scriptState, key);
            stashParkedSplitShares(*m_evacueePark, grant.tuning, grant.splitShares, key, canShare);
            it = m_evacueePark->grants.erase(it);
        } else {
            ++it;
        }
    }
}

void AutotileEngine::updateParkedMinSize(const QString& windowId, const QSize& minSize)
{
    if (!m_evacueePark) {
        return;
    }
    for (QVector<ParkedTileContext>& contexts : m_evacueePark->byOutput) {
        for (ParkedTileContext& ctx : contexts) {
            if (ctx.pending.contains(windowId)) {
                ctx.minSizes.insert(windowId, minSize);
            }
        }
    }
    for (GrantedTileContext& grant : m_evacueePark->grants) {
        if (grant.windows.contains(windowId)) {
            grant.minSizes.insert(windowId, minSize);
        }
    }
}

bool AutotileEngine::hasParked(const QString& windowId, const QString& physicalScreenId) const
{
    if (!m_evacueePark || windowId.isEmpty()) {
        return false;
    }
    const QString canonical = canonicalizeForLookup(windowId);
    for (auto outIt = m_evacueePark->byOutput.cbegin(); outIt != m_evacueePark->byOutput.cend(); ++outIt) {
        if (!physicalScreenId.isEmpty() && outIt.key() != physicalScreenId) {
            continue;
        }
        for (const ParkedTileContext& ctx : outIt.value()) {
            if (ctx.pending.contains(canonical)) {
                return true;
            }
        }
    }
    return false;
}

QList<PhosphorEngine::WaitingPlace> AutotileEngine::parkedPlaces(const QString& windowId,
                                                                 const QString& physicalScreenId) const
{
    QList<PhosphorEngine::WaitingPlace> places;
    if (!m_evacueePark) {
        return places;
    }
    const auto outIt = m_evacueePark->byOutput.constFind(physicalScreenId);
    if (outIt == m_evacueePark->byOutput.cend()) {
        return places;
    }
    const QString canonical = canonicalizeForLookup(windowId);
    for (const ParkedTileContext& ctx : outIt.value()) {
        if (ctx.key.desktop >= 1 && ctx.pending.contains(canonical)) {
            const int position = parkedPosition(ctx, canonical);
            places.append({.screenId = ctx.key.screenId,
                           .context = {ctx.key.desktop, ctx.key.activity},
                           .place = {ctx.floating.contains(canonical), {}, ctx.engineFloats.contains(canonical)},
                           .order = position == kNoPosition ? -1 : position});
        }
    }
    return places;
}

void AutotileEngine::restoreParked(const QString& windowId, const QString& physicalScreenId,
                                   const QList<PhosphorEngine::WaitingPlace>& places)
{
    if (windowId.isEmpty() || physicalScreenId.isEmpty() || places.isEmpty()) {
        return;
    }
    if (!m_evacueePark) {
        m_evacueePark = std::make_unique<TileEvacueePark>();
    }
    const QString canonical = canonicalizeForLookup(windowId);
    QVector<ParkedTileContext>& contexts = m_evacueePark->byOutput[physicalScreenId];
    const quint64 parkNumber = contexts.isEmpty() ? ++m_evacueePark->lastParkNumber : contexts.constFirst().parkNumber;
    for (const PhosphorEngine::WaitingPlace& waiting : places) {
        const TilingStateKey key{waiting.screenId, waiting.context.desktop, waiting.context.activity};
        auto ctx = std::ranges::find(contexts, key, &ParkedTileContext::key);
        if (ctx == contexts.end()) {
            ParkedTileContext fresh;
            fresh.key = key;
            fresh.parkNumber = parkNumber;
            contexts.append(std::move(fresh));
            ctx = std::prev(contexts.end());
        }
        if (ctx->order.contains(canonical)) {
            continue;
        }
        const int position = waiting.order >= 0 ? waiting.order : kNoPosition;
        const auto next = std::ranges::find_if(ctx->order, [&](const QString& other) {
            return parkedPosition(*ctx, other) > position;
        });
        ctx->order.insert(next, canonical);
        ctx->savedPositions.insert(canonical, position);
        ctx->pending.insert(canonical);
        if (waiting.place.isFloat) {
            ctx->floating.insert(canonical);
            if (waiting.place.isUnchosen) {
                ctx->engineFloats.insert(canonical);
            }
        }
    }
}

} // namespace PhosphorTileEngine
