// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The autotile engine's evacuee park (see IPlacementEngine's evacuee park
// section). Each tiling context of an output that disconnects is parked with
// its window order, float bits, the user's tuning and split tree before the prune tears
// it down; an untouched window KWin brings back re-enters its old place.

#include <PhosphorTileEngine/AutotileEngine.h>

#include <PhosphorTileEngine/PerScreenConfigResolver.h>
#include <PhosphorTiles/SplitTree.h>
#include <PhosphorTiles/TilingState.h>
#include <PhosphorIdentity/VirtualScreenId.h>
#include <PhosphorScreens/Manager.h>
#include "evacueepark_p.h"
#include "tileenginelogging.h"

#include <algorithm>
#include <limits>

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

/// How many of @p windowId's predecessors in @p ctx's parked order are in
/// @p state now: the raw window-order index it re-enters at.
int parkedInsertIndex(const ParkedTileContext& ctx, const QString& windowId, const PhosphorTiles::TilingState* state)
{
    int insertAt = 0;
    for (const QString& earlier : ctx.order) {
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

/// Puts the places of @p before that still wait into @p contexts, the park of the same output now. A window that @p
/// contexts has in the same context keeps the newer place.
void keepWaitingPlaces(QVector<ParkedTileContext>& contexts, const QVector<ParkedTileContext>& before,
                       quint64 parkNumber)
{
    const qsizetype count = contexts.size();
    for (const ParkedTileContext& old : before) {
        const auto end = contexts.begin() + count;
        const auto now = std::find_if(contexts.begin(), end, [&old](const ParkedTileContext& ctx) {
            return ctx.key == old.key;
        });
        if (now == end) {
            contexts.append(old);
            contexts.last().parkNumber = parkNumber;
            continue;
        }
        // From the last one, so that each window goes before its next neighbor.
        for (qsizetype i = old.order.size() - 1; i >= 0; --i) {
            const QString& windowId = old.order.at(i);
            if (now->order.contains(windowId) || !(old.pending.contains(windowId) || old.granted.contains(windowId))) {
                continue;
            }
            const auto next = std::find_if(old.order.cbegin() + i + 1, old.order.cend(), [&now](const QString& later) {
                return now->order.contains(later);
            });
            now->order.insert(next == old.order.cend() ? now->order.size() : now->order.indexOf(*next), windowId);
            now->pending.insert(windowId);
            if (old.floating.contains(windowId)) {
                now->floating.insert(windowId);
            }
            if (old.engineFloats.contains(windowId)) {
                now->engineFloats.insert(windowId);
            }
            if (const auto min = old.minSizes.constFind(windowId); min != old.minSizes.cend()) {
                now->minSizes.insert(windowId, *min);
            }
        }
    }
}

void dropEmptyContexts(QHash<QString, QVector<ParkedTileContext>>& byOutput)
{
    for (auto outIt = byOutput.begin(); outIt != byOutput.end();) {
        QVector<ParkedTileContext>& contexts = outIt.value();
        contexts.erase(std::remove_if(contexts.begin(), contexts.end(),
                                      [](const ParkedTileContext& ctx) {
                                          return ctx.pending.isEmpty() && ctx.granted.isEmpty();
                                      }),
                       contexts.end());
        outIt = contexts.isEmpty() ? byOutput.erase(outIt) : std::next(outIt);
    }
}

} // namespace

void AutotileEngine::restoreParkedTuning(ParkedTileContext& ctx, const TilingStateKey& key,
                                         PhosphorTiles::TilingState& state)
{
    if (!ctx.scriptState.isEmpty() && state.scriptState().isEmpty()
        && ctx.tuning.source.algorithmId == state.tuningSource().algorithmId) {
        state.setScriptState(ctx.scriptState);
    }
    restoreTuning(ctx.tuning, key, state);
    if (ctx.splitTree && canShareSplitTree(ctx.tuning.source.algorithmId, state.tuningSource().algorithmId)) {
        // The windows come back one at a time. The tree waits in the stash until all of them are there.
        StashedScriptState& stashed = m_scriptStateStash[key];
        stashed.tuning.source = state.tuningSource();
        stashed.splitTree = std::make_unique<PhosphorTiles::SplitTree>(std::move(*ctx.splitTree));
    }
    ctx.splitTree.reset();
    ctx.scriptState = QJsonObject();
    ctx.tuning.splitRatio.reset();
    ctx.tuning.masterCount.reset();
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
        if (state->splitTree() && !state->splitTree()->isEmpty()) {
            ctx.splitTree = state->takeSplitTree();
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
    // The daemon's retire can run twice for one removal. Once the prune has run there is nothing left to park, and the
    // first park stays as it is.
    if (!contexts.isEmpty()) {
        keepWaitingPlaces(contexts, m_evacueePark->byOutput.value(physicalScreenId), parkNumber);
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
            // the raw assignment.
            if (!contextRunsAutotile(key)) {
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
            // The screen is not tiling yet: the place is granted, and taken
            // when the window arrives in that context (insertWindow). It does
            // arrive: the screen's return to autotile drops the effect's
            // tracking of every window on it and announces those in view, and
            // the switch to an out-of-view context announces the rest.
            ctx.granted.insert(canonical, key);
            seated = true;
            continue;
        }
        ctx.pending.remove(canonical);
        // The context must still be autotile; one that changed mode while the
        // output was away gets nothing back.
        if (!isAutotileScreen(screen)) {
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
        restoreParkedTuning(ctx, key, *state);
        HandoffContext handoff;
        handoff.windowId = canonical;
        handoff.toScreenId = screen;
        handoff.wasFloating = ctx.floating.contains(canonical);
        handoff.insertIndex = parkedInsertIndex(ctx, canonical, state);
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
            restoreParkedTuning(ctx, key, *state);
            if (!state->addWindow(canonical, parkedInsertIndex(ctx, canonical, state))) {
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
    for (QVector<ParkedTileContext>& contexts : m_evacueePark->byOutput) {
        for (ParkedTileContext& ctx : contexts) {
            const auto it = ctx.granted.constFind(windowId);
            if (it == ctx.granted.constEnd() || it.value() != key) {
                continue;
            }
            // The tuning comes back with the place, as on the in-view re-seat;
            // left in ctx it went with the context once its last grant was
            // taken (F1030).
            restoreParkedTuning(ctx, key, *state);
            const GrantedPlace place{.index = parkedInsertIndex(ctx, windowId, state),
                                     .isFloating = ctx.floating.contains(windowId),
                                     .isEngineFloat = ctx.engineFloats.contains(windowId)};
            ctx.granted.erase(it);
            dropEmptyContexts(m_evacueePark->byOutput);
            return place;
        }
    }
    return std::nullopt;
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
                ctx.granted.remove(canonical);
            }
        }
    }
    dropEmptyContexts(m_evacueePark->byOutput);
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
            if (ctx.pending.contains(canonical) || ctx.granted.contains(canonical)) {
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
    const QString canonical = canonicalizeForLookup(windowId);
    const QVector<ParkedTileContext> contexts = m_evacueePark->byOutput.value(physicalScreenId);
    for (const ParkedTileContext& ctx : contexts) {
        if (ctx.key.desktop >= 1 && (ctx.pending.contains(canonical) || ctx.granted.contains(canonical))) {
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
