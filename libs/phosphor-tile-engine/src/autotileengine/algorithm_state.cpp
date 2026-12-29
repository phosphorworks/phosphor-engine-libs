// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// Own header
#include <PhosphorTileEngine/AutotileEngine.h>

// Project headers
#include <PhosphorTiles/AlgorithmRegistry.h>
#include <PhosphorTiles/ITileAlgorithmRegistry.h>
#include <PhosphorGeometry/GeometryUtils.h>
#include <PhosphorTileEngine/AutotileConfig.h>
#include <PhosphorTileEngine/NavigationController.h>
#include <PhosphorTileEngine/PerScreenConfigResolver.h>
#include <PhosphorTiles/AlgorithmPreviewParams.h>
#include <PhosphorTiles/TilingAlgorithm.h>
// DwindleMemoryAlgorithm.h no longer needed — prepareTilingState() is virtual on PhosphorTiles::TilingAlgorithm
#include <PhosphorTiles/TilingState.h>
#include <PhosphorTiles/SplitTree.h>
#include <PhosphorEngine/PerScreenKeys.h>
#include <PhosphorTiles/AutotileConstants.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include "tileenginelogging.h"
#include <PhosphorIdentity/VirtualScreenId.h>
#include <PhosphorIdentity/WindowId.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorScreens/VirtualScreen.h>
#include <PhosphorZones/Zone.h>
#include <PhosphorScreens/ScreenIdentity.h>
#include "engine_internal.h"
#include "evacueepark_p.h"

// Qt and std
#include <QDebug>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPointer>
#include <QScopeGuard>
#include <QScreen>
#include <QTimer>
#include <QVarLengthArray>
#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>

namespace PhosphorTileEngine {

QString AutotileEngine::algorithm() const noexcept
{
    return m_algorithmId;
}

void AutotileEngine::setAlgorithm(const QString& algorithmId)
{
    // Validate algorithm exists. Headless unit tests deliberately pass
    // nullptr for the registry (per the constructor contract), so guard
    // here rather than crashing — the engine simply records the requested
    // id without validation, mirroring the no-op return in
    // currentAlgorithm()/setWindowRegistry below.
    auto* registry = m_algorithmRegistry;
    QString newId = algorithmId;
    if (!registry) {
        if (m_algorithmId == newId) {
            return;
        }
        m_algorithmEverSet = true;
        m_algorithmId = newId;
        m_config->algorithmId = newId;
        Q_EMIT algorithmChanged(m_algorithmId);
        return;
    }

    if (!registry->hasAlgorithm(newId)) {
        // Through the registry's OWN default resolution, not the static id:
        // defaultAlgorithm() already models the case where the configured
        // default is absent (a Luau script that failed to load) and falls back
        // to the first registered algorithm. Assigning the static id blindly
        // could leave m_algorithmId naming nothing, and then currentAlgorithm()
        // and every effectiveAlgorithm() answer null — autotiling silently does
        // nothing on every screen, with no user-visible error.
        PhosphorTiles::TilingAlgorithm* fallback = registry->defaultAlgorithm();
        if (!fallback) {
            qCWarning(PhosphorTileEngine::lcTileEngine) << "AutotileEngine: unknown algorithm" << newId
                                                        << "and the registry has no default — keeping" << m_algorithmId;
            return;
        }
        qCWarning(PhosphorTileEngine::lcTileEngine)
            << "AutotileEngine: unknown algorithm" << newId << "- using" << fallback->registryId();
        newId = fallback->registryId();
    }

    if (m_algorithmId == newId) {
        // Set HERE, on the equality path only — not before it. The ctor
        // pre-seeds m_algorithmId with the static default, so for a user whose
        // configured default is that same algorithm every setAlgorithm() call
        // early-returned and the flag stayed false all session, and the first
        // genuine switch away then skipped the save block below and lost that
        // algorithm's live tuning. That is the case this set fixes.
        //
        // Setting it unconditionally ABOVE the return went too far: it made
        // the `m_algorithmEverSet &&` term in the save block permanently true,
        // killing the ctor-defaults protection the comment there describes. A
        // genuine FIRST switch would then stamp a slot from never-initialized
        // struct defaults (maxWindows 5 against the pre-seeded algorithm's 6)
        // and writeBackTuning would persist it. The tail of this function sets
        // the flag for every real switch, so those are covered anyway.
        m_algorithmEverSet = true;
        return;
    }

    PhosphorTiles::TilingAlgorithm* oldAlgo = registry->algorithm(m_algorithmId);
    PhosphorTiles::TilingAlgorithm* newAlgo = registry->algorithm(newId);
    const int oldMaxWindows = m_config->maxWindows;

    // Save current algorithm's ratio + master count before switching.
    // Only save after the first setAlgorithm() call has completed, to avoid
    // persisting uninitialized struct defaults from the constructor.
    //
    // Skipped on the settings-refresh path: there the saved map was just
    // reloaded from disk and is newer than the live scalars, so this stamp would
    // replace the freshly-saved slot with older values (discussion #853). The
    // cost is bounded: live shortcut tunings not yet written back are dropped
    // for the outgoing algorithm on a settings-driven switch, in favor of the
    // values the user explicitly saved.
    if (m_algorithmEverSet && oldAlgo && !m_refreshingFromSettings) {
        // Only stamp a slot when the live values actually DIFFER from the
        // outgoing algorithm's own defaults. operator[] created one
        // unconditionally, and a slot that merely echoes the defaults is
        // persisted by writeBackTuning() and then shows up in the config
        // profile diff as a change the user never made — exactly what the
        // no-slot fallback in restorePerAlgoSettings below exists to avoid.
        // The offset form: qFuzzyCompare is documented as not working when
        // either operand is 0.0, and an algorithm may legitimately default
        // splitRatio to 0.0. Matches AutotileConfig::operator== and
        // persistablePerAlgoSettings, which both use `1.0 + x`.
        const bool differsFromDefaults = !qFuzzyCompare(1.0 + m_config->splitRatio, 1.0 + oldAlgo->defaultSplitRatio())
            || m_config->masterCount != PhosphorTiles::AutotileDefaults::DefaultMasterCount
            || m_config->maxWindows != maxWindowsWithoutEntry(*oldAlgo);
        // Create-OR-update, not write-only. The gate exists to avoid MINTING a
        // slot that merely echoes the defaults, but an existing slot must
        // still be refreshed: a user who tunes splitRatio, switches away and
        // back, then resets it to the algorithm's default would otherwise
        // leave the stale tuned value in the slot, and restorePerAlgoSettings
        // hands it back on the next switch — the reset silently reverts. This
        // is the shape of the Max Windows silent no-op.
        if (differsFromDefaults || m_config->savedAlgorithmSettings.contains(m_algorithmId)) {
            auto& entry = m_config->savedAlgorithmSettings[m_algorithmId];
            entry.splitRatio = m_config->splitRatio;
            entry.masterCount = m_config->masterCount;
            entry.maxWindows = m_config->maxWindows;
            // customParams are not touched here — only splitRatio/masterCount/maxWindows are engine-managed
        }
        // Deliberately NO else-branch. Not stamping a defaults-echoing slot is
        // the whole point of the gate; REMOVING an existing one would take
        // customParams with it, which this function does not own and the engine
        // reads back on every layout apply. A user who tuned only a custom
        // param would lose it by switching algorithms. persistablePerAlgoSettings
        // already drops genuinely-empty slots at persist time, and does so
        // correctly (it requires customParams.isEmpty() first, and baselines
        // maxWindows against the global override rather than the algorithm
        // default — the discrepancy behind the Max Windows silent no-op).
    }

    // Look up saved settings AFTER the save above — insertion may rehash the
    // QHash, invalidating any iterator obtained before the insert.
    auto savedIt = m_config->savedAlgorithmSettings.constFind(newId);

    // Restore per-algorithm split ratio, master count, and max windows from
    // saved settings, falling back to the algorithm's defaults when no saved
    // entry exists. Each algorithm keeps its own tuning across switches.
    auto restorePerAlgoSettings = [this](PhosphorTiles::TilingAlgorithm* algo,
                                         QHash<QString, AlgorithmSettings>::const_iterator it) {
        if (it != m_config->savedAlgorithmSettings.constEnd()) {
            m_config->splitRatio = it->splitRatio;
            m_config->masterCount = it->masterCount;
            m_config->maxWindows = it->maxWindows;
            return;
        }
        // No saved slot: fall back to the algorithm's own defaults, but do NOT
        // create a slot for them. A slot that merely echoes the defaults would be
        // persisted by writeBackTuning() and then show up in the config profile
        // diff as a change the user never made. The no-slot fallback is instead
        // reapplied on demand — here on switch, and in refreshConfigFromSettings
        // for the algorithm-unchanged path.
        m_config->splitRatio = algo->defaultSplitRatio();
        m_config->masterCount = PhosphorTiles::AutotileDefaults::DefaultMasterCount;
        // A global limit that the user set counts here too, or the next refresh would change the limit.
        m_config->maxWindows = maxWindowsWithoutEntry(*algo);
    };

    if (newAlgo) {
        // Restore the new algorithm's saved tuning, or its defaults when it has
        // no saved entry. Identical whether switching from another algorithm or
        // initializing on the first-ever call (oldAlgo null): the save block
        // above already persisted the outgoing algorithm's values when present.
        restorePerAlgoSettings(newAlgo, savedIt);
    }

    // Commit the new algorithm id BEFORE the write-back block so that any
    // observer that reads m_algorithmId during write-back (e.g. a slot
    // that survives the QSignalBlocker via a Qt::DirectConnection from
    // outside engineSettings()) sees the new value, not the stale one.
    // The guard timer + signal blocker still prevent the normal
    // syncFromSettings re-entry path; this reorder just removes a latent
    // observable window where m_algorithmId disagreed with the value
    // being persisted.
    m_algorithmEverSet = true;
    m_algorithmId = newId;
    m_config->algorithmId = newId;

    // Persist the saved settings of each algorithm (split ratio, master
    // count, maxWindows, custom parameters), and set the global ratio and
    // master count back to their defaults, so the next session restores the
    // user's tuning for whatever algorithm they end up on. Signal-blocked write prevents recursive corruption (daemon
    // settingsChanged → syncFromSettings → setAlgorithm with stale KCM
    // algo).
    //
    // NOTE: we deliberately do NOT call `setDefaultAutotileAlgorithm(newId)`
    // here. The global default algorithm is a user-owned setting modified
    // ONLY through the settings app's library pages and their context menus.
    // Per-screen / per-context applies that route through this method —
    // e.g. UnifiedLayoutController applying an autotile entry on the
    // current screen, or AutotileAdaptor::setAlgorithm from a script —
    // must not silently overwrite that global preference. Per-screen
    // assignments already carry the algorithm in the (screen, desktop,
    // activity) entry; the engine's m_algorithmId tracks the runtime
    // ambient algorithm and resyncs from defaultAutotileAlgorithm on the
    // next session start, which is the intended behavior.
    //
    // maxWindows is deliberately NOT written back to the global
    // Tiling.Algorithm/MaxWindows key here. It is per-algorithm data, carried by
    // savedAlgorithmSettings and persisted by writeBackTuning. Writing the
    // incoming algorithm's defaultMaxWindows to the global key made a plain
    // algorithm switch look like a user edit of a setting the user never touched,
    // which then showed up as a spurious profile diff row.
    {
        m_writeBackGuardTimer.start();
        const QSignalBlocker blocker(engineSettings());
        writeBackTuning();
    }

    // The states that followed the old global algorithm get the ratio and the master count of the new one, and lose
    // what the old one or the user left there. A state that runs an algorithm of its own keeps all of it. This comes
    // before algorithmChanged, so that a listener sees consistent state.
    m_configResolver->applyGlobalAlgorithmChange();
    if (newAlgo && !newAlgo->supportsMemory()) {
        noteGlobalSplitMemoryCleared();
    }

    Q_EMIT algorithmChanged(m_algorithmId);

    // Backfill windows when the new algorithm's maxWindows is higher.
    // Guard with maxWindows-increased check to avoid wasted iteration when the
    // new algorithm has a lower or equal limit.
    if (isEnabled()) {
        if (m_config->maxWindows > oldMaxWindows) {
            backfillWindows();
        }
        // Defer retile instead of running immediately. When setAlgorithm is called
        // from applyEntry() or connectToSettings(), the per-screen overrides haven't
        // been updated yet (updateEngineScreens runs after). An immediate retile
        // would use effectiveAlgorithm() with the stale per-screen override (OLD algo),
        // producing wrong geometries and emitting a bad windowsTiled signal to KWin.
        // Deferring to the next event loop pass ensures per-screen overrides are current.
        //
        // Only retile screens that actually use the global algorithm (no per-screen
        // override). Screens with per-screen algorithm overrides are unaffected by
        // this global change and are handled by updateEngineScreens() when the
        // layoutAssigned signal fires from applyEntry().
        //
        // A raised cap is the EXCEPTION to that filter. Overflow recovery now
        // runs in retileScreen (OverflowManager::recoverIfRoom) rather than in
        // backfillWindows — backfill used to re-adopt those windows only
        // because they were phantoms, absent from the state while keyed to the
        // screen, and they are genuine floating members now. So a screen whose
        // algorithm did not change still needs a retile to unfloat what the old
        // cap pushed out, and the algorithm filter would skip exactly that.
        const bool capRaised = m_config->maxWindows > oldMaxWindows;
        for (const QString& screen : m_autotileScreens) {
            if (capRaised || effectiveAlgorithmId(screen) == newId) {
                scheduleRetileForScreen(screen);
            }
        }
    }
}

PhosphorTiles::TilingAlgorithm* AutotileEngine::currentAlgorithm() const
{
    // Null-tolerant per the ctor contract — headless unit tests construct
    // an engine without a registry. Returning nullptr is the documented
    // signal for "no algorithm available"; every caller already guards.
    return m_algorithmRegistry ? m_algorithmRegistry->algorithm(m_algorithmId) : nullptr;
}

// ═══════════════════════════════════════════════════════════════════════════════
// Tiling state access
// ═══════════════════════════════════════════════════════════════════════════════

PhosphorTiles::TilingState* AutotileEngine::tilingStateForScreen(const QString& screenId)
{
    // Validate screenId - don't create state for empty name
    if (screenId.isEmpty()) {
        qCWarning(PhosphorTileEngine::lcTileEngine) << "AutotileEngine::tilingStateForScreen: empty screen name";
        return nullptr;
    }

    return tilingStateForKey(currentKeyForScreen(screenId));
}

PhosphorTiles::TilingState* AutotileEngine::tilingStateForKey(const TilingStateKey& key)
{
    // Check for existing state before validating screen existence — existing
    // states are valid even if the screen is temporarily disconnected (e.g.,
    // monitor power-off during a desktop switch). Only gate NEW state creation
    // (the factory is invoked by forKey only on a miss).
    return m_states.forKey(key, [&]() -> PhosphorTiles::TilingState* {
        // Reject unknown screens to prevent unbounded state creation from bogus
        // D-Bus callers. Session bus only (same user), but still good hygiene.
        if (!isKnownScreen(key.screenId)) {
            qCWarning(PhosphorTileEngine::lcTileEngine)
                << "AutotileEngine::tilingStateForKey: unknown screen" << key.screenId;
            return nullptr;
        }

        // Create new state for this screen+desktop+activity with parent ownership
        auto* state = new PhosphorTiles::TilingState(key.screenId, this);

        // The baseline of the SCREEN and not the global one. The overrides in memory are those of the context in
        // view. Another context starts from what the engine kept of it, else from a guess that settleCurrentState
        // corrects when the context comes into view.
        const PhosphorTiles::TuningSource* const kept =
            key != currentKeyForScreen(key.screenId) ? keptTuningSource(key) : nullptr;
        m_configResolver->seedState(*state, kept ? *kept : m_configResolver->tuningSource(key.screenId));
        restoreStashedScriptState(key, state);
        return state;
    });
}

void AutotileEngine::stashScriptState(const TilingStateKey& key, PhosphorTiles::TilingState* state)
{
    if (!state) {
        return;
    }
    const QJsonObject bag = state->scriptState();
    // Moves the tree out of the dying state rather than copying it: nothing else
    // will use it, and SplitTree is move-only by design.
    std::unique_ptr<PhosphorTiles::SplitTree> tree =
        state->splitTree() && !state->splitTree()->isEmpty() ? state->takeSplitTree() : nullptr;
    KeptTuning tuning = keptTuning(key, *state);
    if (bag.isEmpty() && !tree && !tuning.hasValues()) {
        // The state IS the truth for this key, so having nothing erases any entry
        // stashed earlier rather than leaving it to shadow the emptiness. That is
        // what stops a wiped bag coming back: an algorithm switch clears the live
        // state, and without this erase a stale entry from a previous teardown
        // would still be sitting there, tagged with the algorithm the user has now
        // switched back to, ready to be handed to the next state.
        m_scriptStateStash.erase(key);
        return;
    }
    m_scriptStateStash.insert_or_assign(key, StashedScriptState{bag, std::move(tree), std::move(tuning)});
}

KeptTuning AutotileEngine::keptTuning(const TilingStateKey& key, const PhosphorTiles::TilingState& state) const
{
    KeptTuning tuning{.source = state.tuningSource(), .splitRatio = std::nullopt, .masterCount = std::nullopt};
    if (m_userTunedSplitRatio.contains(key)) {
        tuning.splitRatio = state.splitRatio();
    }
    if (m_userTunedMasterCount.contains(key)) {
        tuning.masterCount = state.masterCount();
    }
    return tuning;
}

void AutotileEngine::restoreTuning(const KeptTuning& tuning, const TilingStateKey& key,
                                   PhosphorTiles::TilingState& state)
{
    const PhosphorTiles::TuningSource& now = state.tuningSource();
    if (tuning.source.algorithmId != now.algorithmId) {
        return;
    }
    if (tuning.splitRatio && tuning.source.splitRatioOverride == now.splitRatioOverride
        && !m_userTunedSplitRatio.contains(key)) {
        state.setSplitRatio(*tuning.splitRatio);
        m_userTunedSplitRatio.insert(key);
        if (state.calculatedZones().isEmpty()) {
            // Windows that came before made the split tree with the ratio of the algorithm. The user resized nothing.
            state.clearSplitTree();
        }
    }
    if (tuning.masterCount && tuning.source.masterCountOverride == now.masterCountOverride
        && !m_userTunedMasterCount.contains(key)) {
        state.setMasterCount(*tuning.masterCount);
        m_userTunedMasterCount.insert(key);
    }
}

const PhosphorTiles::TuningSource* AutotileEngine::keptTuningSource(const TilingStateKey& key) const
{
    if (const auto it = m_scriptStateStash.find(key); it != m_scriptStateStash.end()) {
        return &it->second.tuning.source;
    }
    if (m_evacueePark) {
        if (const auto grant = m_evacueePark->grants.constFind(key);
            grant != m_evacueePark->grants.cend() && !grant->tuning.source.algorithmId.isEmpty()) {
            return &grant->tuning.source;
        }
        for (const QVector<ParkedTileContext>& contexts : std::as_const(m_evacueePark->byOutput)) {
            for (const ParkedTileContext& context : contexts) {
                // A context from a record has no source.
                if (context.key == key && !context.tuning.source.algorithmId.isEmpty()) {
                    return &context.tuning.source;
                }
            }
        }
    }
    return nullptr;
}

void AutotileEngine::forEachKeptTuning(const std::function<void(KeptTuning&)>& change)
{
    for (auto& [key, entry] : m_scriptStateStash) {
        change(entry.tuning);
    }
    if (m_evacueePark) {
        for (GrantedTileContext& grant : m_evacueePark->grants) {
            change(grant.tuning);
        }
        for (QVector<ParkedTileContext>& contexts : m_evacueePark->byOutput) {
            for (ParkedTileContext& context : contexts) {
                change(context.tuning);
            }
        }
    }
}

void AutotileEngine::restoreStashedScriptState(const TilingStateKey& key, PhosphorTiles::TilingState* state)
{
    if (!state) {
        return;
    }
    const auto it = m_scriptStateStash.find(key);
    if (it == m_scriptStateStash.end()) {
        return;
    }
    const QString effectiveId = state->tuningSource().algorithmId;
    if (it->second.tuning.source.algorithmId != effectiveId) {
        // Refuse, but do NOT erase. This is the only thing enforcing "bags never
        // cross algorithms" for stashed state, and it has to stay purely
        // read-only, because a mismatch here does not prove the bag is dead — it
        // may only mean the resolver is not authoritative yet.
        //
        // Concretely: this runs from a find-or-CREATE factory with many callers,
        // and a toggle-off drops the per-screen overrides until the next
        // applyPerScreenConfig. In that window a screen pinned to its own algorithm resolves to the
        // GLOBAL one, so the tag mismatches for a bag that is about to become
        // valid again a few statements later. Erasing on that reading destroyed
        // the rescued bag on exactly the screens the stash exists for.
        //
        // Nothing accumulates as a result: a genuinely dead entry is cleared by
        // the next teardown of its key, whose harvest sees the state's empty bag
        // and erases (see stashScriptState).
        qCDebug(PhosphorTileEngine::lcTileEngine)
            << "Not restoring stashed script state for" << key.screenId << "desktop" << key.desktop << "activity"
            << key.activity << "- stashed under" << it->second.tuning.source.algorithmId
            << "but screen currently resolves to" << effectiveId;
        return;
    }
    restoreTuning(it->second.tuning, key, *state);
    // ONLY into an empty bag. A state that was never torn down can hold
    // adjustments made AFTER the entry was written, when the toggle-off happened
    // on another desktop. An entry can also hold a tree or a tuning and no bag.
    if (it->second.scriptState.isEmpty() || !state->scriptState().isEmpty()) {
        return;
    }
    // Left in the stash on a match too, so a transient lookup that materializes a
    // state and then discards it (updateStickyScreenPins takes and deletes
    // exactly such a state) cannot consume the bag with the state nobody kept.
    state->setScriptState(it->second.scriptState);
}

void AutotileEngine::restoreStashedSplitTree(const TilingStateKey& key, PhosphorTiles::TilingState* state,
                                             const PhosphorTiles::TilingAlgorithm* algo)
{
    // Only memory algorithms own a tree at all, so there is nothing to hand back
    // to any other kind. Note this deliberately does NOT skip a state that
    // already holds a tree — see the replace-rather-than-fill note below, which
    // is why the bag's "a live one is always newer" rule does not apply here.
    if (!state || !algo || !algo->supportsMemory()) {
        return;
    }
    const auto it = m_scriptStateStash.find(key);
    if (it == m_scriptStateStash.end() || !it->second.splitTree) {
        return;
    }
    const PhosphorTiles::SplitTree* const tree = it->second.splitTree.get();
    // The stashed tree must match this state's tiled windows and their order.
    // Any mismatch means the layout changed while the state was gone.
    // Restoring a mismatched tree would route resizes to the wrong split.
    const QStringList leaves = tree->leafOrder();
    const QStringList tiled = state->tiledWindows();
    if (leaves != tiled) {
        qCDebug(PhosphorTileEngine::lcTileEngine)
            << "Not restoring stashed split tree for" << key.screenId << "desktop" << key.desktop
            << "- stashed leaf order (" << leaves.size() << "windows) does not match live tiled order (" << tiled.size()
            << "windows)";
        // Clear the stashed tree once the live layout diverges from a strict prefix/subsequence of leaves,
        // so a stale tree cannot fire after later edits.
        bool isStrictInOrderSubsequence = tiled.size() < leaves.size();
        if (isStrictInOrderSubsequence) {
            qsizetype leafIdx = 0;
            for (const QString& wid : tiled) {
                while (leafIdx < leaves.size() && leaves.at(leafIdx) != wid) {
                    ++leafIdx;
                }
                if (leafIdx == leaves.size()) {
                    isStrictInOrderSubsequence = false;
                    break;
                }
                ++leafIdx;
            }
        }
        if (!isStrictInOrderSubsequence) {
            it->second.splitTree.reset();
            if (it->second.scriptState.isEmpty() && !it->second.tuning.hasValues()) {
                m_scriptStateStash.erase(it);
            }
        }
        return;
    }
    // Replaces rather than fills a gap. TilingState::addWindow lazily creates a
    // tree as each window is re-added, so by now the state always holds a
    // freshly-built one carrying uniform default ratios — that regenerated tree
    // IS the layout reset this restore exists to undo.
    state->setSplitTree(std::move(it->second.splitTree));
    // One-shot, unlike the bag, and structurally so: the move above leaves the
    // entry's pointer null, so a later retile takes the early return. That
    // matters because this runs on EVERY retile — a tree left readable would be
    // re-applied over the user's next resize and pin the layout to the rescued
    // one. The bag's restore is deliberately non-consuming instead, because a
    // mismatched tag there may only mean the resolver is not authoritative yet;
    // there is no such ambiguity for a tree.
    //
    // The erase below is housekeeping, not the one-shot: it drops an entry that
    // now holds nothing else.
    if (it->second.scriptState.isEmpty() && !it->second.tuning.hasValues()) {
        m_scriptStateStash.erase(it);
    }
}

bool AutotileEngine::algorithmSupportsMemory(const QString& algorithmId) const
{
    if (algorithmId.isEmpty()) {
        return false;
    }
    auto* const registry = algorithmRegistry();
    const PhosphorTiles::TilingAlgorithm* const algorithm = registry ? registry->algorithm(algorithmId) : nullptr;
    return algorithm && algorithm->supportsMemory();
}

bool AutotileEngine::canShareSplitTree(const QString& from, const QString& to) const
{
    auto* const registry = algorithmRegistry();
    const auto hasNoMemory = [registry](const QString& algorithmId) {
        const PhosphorTiles::TilingAlgorithm* const algorithm = registry ? registry->algorithm(algorithmId) : nullptr;
        return algorithm && !algorithm->supportsMemory();
    };
    return from == to || !(hasNoMemory(from) || hasNoMemory(to));
}

void AutotileEngine::settleStash(const TilingStateKey& key, const PhosphorTiles::TuningSource& now)
{
    if (auto* const registry = algorithmRegistry(); registry) {
        if (const auto* const nowAlgo = registry->algorithm(now.algorithmId); nowAlgo && !nowAlgo->supportsMemory()) {
            noteSplitMemoryCleared(key);
        }
    }
    const auto it = m_scriptStateStash.find(key);
    if (it == m_scriptStateStash.end()) {
        return;
    }
    KeptTuning& tuning = it->second.tuning;
    const bool switched = tuning.source.algorithmId != now.algorithmId;
    // A new override ends what the user tuned before it, as in a live state.
    if (switched || tuning.source.splitRatioOverride != now.splitRatioOverride) {
        tuning.splitRatio.reset();
    }
    if (switched || tuning.source.masterCountOverride != now.masterCountOverride) {
        tuning.masterCount.reset();
    }
    if (!switched) {
        tuning.source = now;
        return;
    }
    // Mirrors what the live wipe does to a state on the same change: the bag
    // always goes, the tree only when the two algorithms cannot share it.
    if (!it->second.splitTree || !canShareSplitTree(tuning.source.algorithmId, now.algorithmId)) {
        if (!canShareSplitTree(tuning.source.algorithmId, now.algorithmId)) {
            noteSplitMemoryCleared(key);
        }
        m_scriptStateStash.erase(it);
        return;
    }
    // The tree now belongs to the incoming algorithm.
    it->second.scriptState = QJsonObject{};
    tuning.source = now;
}

// Replaces an older screenStates() accessor that returned a const-ref to a
// QHash<TilingStateKey, PhosphorTiles::TilingState*> — that accessor leaked
// mutable PhosphorTiles::TilingState pointers via the const-reference loophole
// (const on the hash doesn't propagate to the pointed-to values), for a single
// caller that only needed desktop numbers. Callers that need the raw state map
// should add a purpose-built query method rather than iterating private state.
// The m_states map stays private (no public map accessor exists); per-screen
// lookup is available through tilingStateForScreen(screenId), which returns a
// (non-const) PhosphorTiles::TilingState* for the read/mutate sites that
// explicitly key off one screen. That accessor is public, so the restraint on
// mutating through it is convention only (not enforced by access level or
// friend): the intended writers are the engine's own call paths and the
// per-screen config resolver, while tests use it for read-only access.
QSet<int> AutotileEngine::desktopsWithActiveState() const
{
    QSet<int> out;
    out.reserve(m_states.stateCount());
    for (auto it = m_states.states().constBegin(); it != m_states.states().constEnd(); ++it) {
        out.insert(it.key().desktop);
    }
    // A parked context sits where the prune of the output took the state, and
    // the daemon's count prune reaches only the desktops listed here (F1100).
    // Its grants name its own desktop.
    if (m_evacueePark) {
        for (const auto& contexts : std::as_const(m_evacueePark->byOutput)) {
            for (const ParkedTileContext& ctx : contexts) {
                out.insert(ctx.key.desktop);
            }
        }
        for (auto it = m_evacueePark->grants.cbegin(); it != m_evacueePark->grants.cend(); ++it) {
            out.insert(it.key().desktop);
        }
        for (auto it = m_evacueePark->waitingShares.cbegin(); it != m_evacueePark->waitingShares.cend(); ++it) {
            out.insert(it.key().desktop);
        }
        for (auto it = m_evacueePark->appliedDepths.cbegin(); it != m_evacueePark->appliedDepths.cend(); ++it) {
            out.insert(it.key().desktop);
        }
        for (auto it = m_evacueePark->stashedShares.cbegin(); it != m_evacueePark->stashedShares.cend(); ++it) {
            out.insert(it.key().desktop);
        }
        for (auto it = m_evacueePark->memoryResetEpoch.cbegin(); it != m_evacueePark->memoryResetEpoch.cend(); ++it) {
            out.insert(it.key().desktop);
        }
    }
    for (auto it = m_stashedOrders.cbegin(); it != m_stashedOrders.cend(); ++it) {
        out.insert(it.key().desktop);
    }
    // So do the per-context entries no state need hold, which
    // pruneStatesForDesktop drops as well: a tuned flag, a stashed bag or a
    // dirty memo left on an unlisted desktop goes to the desktop that takes
    // its number next (F1126).
    for (const QSet<TilingStateKey>* keys :
         {&m_userTunedSplitRatio, &m_userTunedMasterCount, &m_dirtyBackgroundContexts}) {
        for (const TilingStateKey& key : *keys) {
            out.insert(key.desktop);
        }
    }
    for (const auto& entry : m_scriptStateStash) {
        out.insert(entry.first.desktop);
    }
    for (auto it = m_minFitCaps.cbegin(); it != m_minFitCaps.cend(); ++it) {
        out.insert(it.key().desktop);
    }
    out.unite(m_states.userFloatDesktops());
    for (const PendingOverflowMove& pending : std::as_const(m_pendingOverflowMoves)) {
        if (pending.targetDesktop >= 1) {
            out.insert(pending.targetDesktop);
        }
        if (pending.sourceDesktop >= 1) {
            out.insert(pending.sourceDesktop);
        }
    }
    return out;
}

void AutotileEngine::pruneStatesForDesktop(int removedDesktop)
{
    const auto onRemovedDesktop = [removedDesktop](const TilingStateKey& key) {
        return key.desktop == removedDesktop;
    };
    // The dirty-background memo for the desktop goes with its states: the
    // count-shrink path prunes without renumbering, so nothing else would
    // drop an entry a re-created desktop number could inherit.
    m_dirtyBackgroundContexts.removeIf(onRemovedDesktop);
    // So do the user-tuned flags, whether or not a state holds the key: a
    // stateless one left behind would hand a stale "tuned" flag to the desktop
    // that takes the number next, since the remap moves only the flags of
    // desktops that survive (F1033).
    m_userTunedSplitRatio.removeIf(onRemovedDesktop);
    m_userTunedMasterCount.removeIf(onRemovedDesktop);
    m_minFitCaps.removeIf([&onRemovedDesktop](const auto& entry) {
        return onRemovedDesktop(entry.key());
    });
    int pruned = 0;
    QStringList releasedWindows;
    QSet<QString> releasedScreens;
    m_states.removeStatesIf(
        [&](const TilingStateKey& key, PhosphorTiles::TilingState*) {
            return onRemovedDesktop(key);
        },
        [&](const TilingStateKey& key, PhosphorTiles::TilingState* state) {
            // Through the FULL teardown, not a bare deleteLater. A deleted
            // desktop's windows are ALIVE (KWin relocates them), so skipping it
            // lost each one's autotile slot snapshot into the unified record,
            // leaked its m_windowMinSizes entry for the session, and emitted no
            // windowsReleased — leaving the daemon's WTS and the effect's float
            // cache holding entries for windows this engine no longer manages.
            //
            // The scope flag is false: the SCREEN survives this prune, only one
            // of its desktop contexts is going away. Clearing the screen-keyed
            // seed maps would destroy an in-flight strict order for the current
            // desktop.
            releaseScreenStateForTeardown(key, state, releasedWindows,
                                          /*clearScreenOrderMaps=*/false);
            releasedScreens.insert(key.screenId);
            ++pruned;
        });
    // After the captures, which tell a float past the limit by its mark.
    m_overflow.dropContexts(onRemovedDesktop);
    // Clean up reverse-map entries that reference the pruned desktop BEFORE
    // emitting. Stale entries would pollute backfillWindows() and could
    // incorrectly match if desktop numbers are reused — and the daemon's
    // windowsReleased handler resolves each released window's screen and zone,
    // so emitting first would let it see phantom candidates keyed to the
    // desktop that just went away. Same ordering as pruneStatesForRemovedScreen.
    m_states.removeWindowsIf([&](const QString&, const TilingStateKey& key) {
        return key.desktop == removedDesktop;
    });
    if (!releasedWindows.isEmpty()) {
        Q_EMIT windowsReleased(releasedWindows, releasedScreens);
    }
    // Stashed bags for the dead desktop go with it. Desktop NUMBERS are reused
    // after a renumber, so leaving them would hand a recreated key someone
    // else's layout.
    std::erase_if(m_scriptStateStash, [&](const auto& entry) {
        return entry.first.desktop == removedDesktop;
    });
    // A context parked for an output's return on the desktop, and the places
    // it granted there, have nowhere left to land. The renumber drops them too,
    // but the prune of a shrunk desktop count runs without one (F1100).
    if (m_evacueePark) {
        for (auto outIt = m_evacueePark->byOutput.begin(); outIt != m_evacueePark->byOutput.end();) {
            QVector<ParkedTileContext>& contexts = outIt.value();
            contexts.removeIf([removedDesktop](const ParkedTileContext& ctx) {
                return ctx.key.desktop == removedDesktop;
            });
            outIt = contexts.isEmpty() ? m_evacueePark->byOutput.erase(outIt) : std::next(outIt);
        }
        m_evacueePark->grants.removeIf([removedDesktop](const auto& entry) {
            return entry.key().desktop == removedDesktop;
        });
        m_evacueePark->waitingShares.removeIf([removedDesktop](const auto& entry) {
            return entry.key().desktop == removedDesktop;
        });
        m_evacueePark->appliedDepths.removeIf([removedDesktop](const auto& entry) {
            return entry.key().desktop == removedDesktop;
        });
        m_evacueePark->stashedShares.removeIf([removedDesktop](const auto& entry) {
            return entry.key().desktop == removedDesktop;
        });
        m_evacueePark->memoryResetEpoch.removeIf([removedDesktop](const auto& entry) {
            return entry.key().desktop == removedDesktop;
        });
    }
    m_stashedOrders.removeIf([removedDesktop](const auto& entry) {
        return entry.key().desktop == removedDesktop;
    });
    // Clear the sticky-pin override and the per-output virtual-desktop map (#648)
    // for entries referencing the removed desktop — a screen pinned to a
    // now-deleted desktop number must drop the entry; the effect re-reports the
    // screen's true (renumbered) desktop shortly after.
    m_context.pruneDesktop(removedDesktop);
    cancelPendingOverflowMovesForDesktop(removedDesktop);
    if (pruned > 0) {
        qCInfo(PhosphorTileEngine::lcTileEngine)
            << "Pruned" << pruned << "TilingStates for removed desktop" << removedDesktop;
    }
}

void AutotileEngine::releaseHiddenContext(const TilingStateKey& key)
{
    if (!m_states.stateForKey(key) || key == currentKeyForScreen(key.screenId)) {
        return;
    }
    const auto isReleased = [&key](const TilingStateKey& other) {
        return other == key;
    };
    QStringList released;
    const auto userFloats = userFloatsOfContext(key);
    m_states.removeStatesIf(
        [&isReleased](const TilingStateKey& other, PhosphorTiles::TilingState*) {
            return isReleased(other);
        },
        [this, &released](const TilingStateKey& other, PhosphorTiles::TilingState* state) {
            // As when the desktop in view leaves tiling: tiling that comes
            // back finds the adjustments of the user.
            stashScriptState(other, state);
            // The other desktops of the screen keep their overflow marks and
            // the order that waits for the desktop in view.
            releaseScreenStateForTeardown(other, state, released,
                                          /*clearScreenOrderMaps=*/false);
        });
    m_states.removeWindowsIf([&isReleased](const QString&, const TilingStateKey& other) {
        return isReleased(other);
    });
    for (auto it = userFloats.constBegin(); it != userFloats.constEnd(); ++it) {
        m_states.keepUserFloat(it.key(), key, it.value());
    }
    m_dirtyBackgroundContexts.remove(key);
    m_userTunedSplitRatio.remove(key);
    m_userTunedMasterCount.remove(key);
    m_minFitCaps.remove(key);
    m_overflow.dropContexts(isReleased);
    if (m_evacueePark) {
        m_evacueePark->waitingShares.remove(key);
        m_evacueePark->appliedDepths.remove(key);
    }
    // No release tells of a window that another desktop holds, so its float marker ends here with its last float.
    const QStringList floats = allFloatingWindows();
    released.removeIf([&](const QString& windowId) {
        const bool isHeld = m_states.hasWindow(windowId);
        if (isHeld && !floats.contains(windowId)) {
            clearModeSpecificFloatMarker(windowId);
        }
        return isHeld;
    });
    if (!released.isEmpty()) {
        Q_EMIT windowsReleased(released, {key.screenId});
    }
    Q_EMIT placementChanged(key.screenId);
}

void AutotileEngine::liftFloatInHiddenContext(const QString& rawWindowId, const TilingStateKey& key)
{
    const QString windowId = canonicalizeForLookup(rawWindowId);
    PhosphorTiles::TilingState* const state = m_states.stateForKey(key);
    if (!state || key == currentKeyForScreen(key.screenId) || !state->isFloating(windowId)
        || userFloatsIn(key).contains(windowId)) {
        return;
    }
    state->setFloating(windowId, false);
    m_overflow.clearOverflowIn(windowId, key);
    dropMinSizeOnReturnToTiles(windowId);
    // The marker is that of the window, which can also float on another desktop.
    const bool floatsElsewhere =
        std::ranges::any_of(m_states.membershipsForWindow(windowId), [&](const TilingStateKey& other) {
            const PhosphorTiles::TilingState* const held = m_states.stateForKey(other);
            return held && held->isFloating(windowId);
        });
    if (!floatsElsewhere) {
        clearModeSpecificFloatMarker(windowId);
    }
    noteBackgroundChange(key);
}

void AutotileEngine::pruneStatesForRemovedScreen(const QString& physicalScreenId)
{
    // The dirty-background memo for a departed output goes with its states:
    // a replugged connector reusing the id must not inherit a stale retile.
    if (physicalScreenId.isEmpty()) {
        return;
    }
    m_dirtyBackgroundContexts.removeIf([&physicalScreenId](const TilingStateKey& key) {
        return !key.screenId.isEmpty()
            && PhosphorIdentity::VirtualScreenId::samePhysical(key.screenId, physicalScreenId);
    });
    // Match the physical id and every virtual sub-screen of it (samePhysical
    // strips the "/vs:N" suffix). All desktops/activities: this is the
    // whole-output reap that updateEngineScreens' current-context sweep
    // cannot perform.
    const auto matches = [&physicalScreenId](const QString& screenId) {
        return !screenId.isEmpty() && PhosphorIdentity::VirtualScreenId::samePhysical(screenId, physicalScreenId);
    };
    int pruned = 0;
    QStringList releasedWindows;
    QSet<QString> releasedScreens;
    m_states.removeStatesIf(
        [&](const TilingStateKey& key, PhosphorTiles::TilingState*) {
            return matches(key.screenId);
        },
        [&](const TilingStateKey& key, PhosphorTiles::TilingState* state) {
            // Through the FULL teardown body, not a bare deleteLater: the
            // capture snapshots each window's autotile slot into the
            // unified record (the unplug used to get this via the
            // screens-set sweep), and the per-screen order maps are cleared
            // so a replug within PendingOrderTimeoutMs cannot seed
            // pre-unplug ghost ids. Several contexts can share a screenId, so
            // overflow drains once per screen below, after all captures (same
            // shape as the orphaned-VS loop).
            releaseScreenStateForTeardown(key, state, releasedWindows);
            releasedScreens.insert(key.screenId);
            m_userTunedSplitRatio.remove(key);
            m_userTunedMasterCount.remove(key);
            ++pruned;
        });
    for (const QString& screenId : std::as_const(releasedScreens)) {
        m_overflow.takeForScreen(screenId);
    }
    // One key-matching sweep only: it is a superset of a released-window
    // sweep for every window keyed to the removed screen, and a window
    // whose reverse key points at a SURVIVING screen must keep its entry
    // (dropping it while the surviving state still holds the window would
    // manufacture an untracked ghost).
    m_states.removeWindowsIf([&](const QString&, const TilingStateKey& key) {
        return matches(key.screenId);
    });
    // Stashed bags go too: a stale stash must not replay someone else's
    // layout if the connector id ever returns (same policy as the desktop
    // prune above; a replug is a fresh start).
    std::erase_if(m_scriptStateStash, [&](const auto& entry) {
        return matches(entry.first.screenId);
    });
    if (m_evacueePark) {
        m_evacueePark->grants.removeIf([&matches](const auto& entry) {
            return matches(entry.key().screenId);
        });
        m_evacueePark->waitingShares.removeIf([&matches](const auto& entry) {
            return matches(entry.key().screenId);
        });
        m_evacueePark->appliedDepths.removeIf([&matches](const auto& entry) {
            return matches(entry.key().screenId);
        });
        m_evacueePark->stashedShares.removeIf([&matches](const auto& entry) {
            return matches(entry.key().screenId);
        });
    }
    m_stashedOrders.removeIf([&matches](const auto& entry) {
        return matches(entry.key().screenId);
    });
    // Whole-screen reap: FORGET the resolver state for the physical id and
    // every virtual sub-screen (its overrides, the same treatment as the
    // orphaned-VS teardown). The
    // persisted per-screen settings survive, matching the toggle-off
    // contract. Per-id, because the resolver maps key on the EFFECTIVE
    // (possibly "/vs:N") id, not the physical one.
    // removeOverridesMatching alone: samePhysical(physicalScreenId,
    // physicalScreenId) is true, so the predicate sweep already covers the
    // bare physical id along with every virtual sub-screen.
    m_configResolver->removeOverridesMatching(matches);
    // Order maps for STATELESS sub-screens (seed pushed before any window
    // arrived) — the teardown body above only cleared the stateful ones.
    for (auto it = m_pendingInitialOrders.begin(); it != m_pendingInitialOrders.end();) {
        if (matches(it.key())) {
            m_pendingOrderGeneration.remove(it.key());
            m_strictInitialOrderScreens.remove(it.key());
            it = m_pendingInitialOrders.erase(it);
        } else {
            ++it;
        }
    }
    // The four per-screen retile/focus maps the sibling teardown in
    // setAutotileScreens sweeps for removed screens — a replugged connector
    // must not consume a stale focus entry or retry a dead retile.
    m_pendingInitialFocus.removeIf([&matches](const auto& entry) {
        return matches(entry.key());
    });
    m_pendingFocusByScreen.removeIf([&matches](const auto& entry) {
        return matches(entry.key());
    });
    m_pendingRetileScreens.removeIf([&matches](const QString& screenId) {
        return matches(screenId);
    });
    m_changedBackgroundScreens.removeIf([&matches](const QString& screenId) {
        return matches(screenId);
    });
    m_retileRetryScreens.removeIf([&matches](const QString& screenId) {
        return matches(screenId);
    });
    m_retileRetryCount.removeIf([&matches](const auto& entry) {
        return matches(entry.key());
    });
    if (matches(m_activeScreen)) {
        // A dead screen id must not keep feeding hint-less shortcut paths.
        m_activeScreen.clear();
    }
    m_context.removeScreensIf(matches);
    cancelPendingOverflowMovesForRemovedScreens(QSet<QString>{physicalScreenId});
    if (!releasedWindows.isEmpty()) {
        Q_EMIT windowsReleased(releasedWindows, releasedScreens);
    }
    if (pruned > 0) {
        qCInfo(PhosphorTileEngine::lcTileEngine)
            << "Pruned" << pruned << "TilingStates for removed screen" << physicalScreenId;
    }
}

void AutotileEngine::pruneStatesForActivities(const QStringList& validActivities)
{
    // An empty list is the activity service going away, not every activity
    // being removed: pruning against it would drop every activity's tiling
    // state for good (F423).
    if (validActivities.isEmpty()) {
        return;
    }
    const QSet<QString> valid(validActivities.begin(), validActivities.end());
    m_dirtyBackgroundContexts.removeIf([&valid](const TilingStateKey& key) {
        return !key.activity.isEmpty() && !valid.contains(key.activity);
    });
    m_minFitCaps.removeIf([&valid](const auto& entry) {
        return !entry.key().activity.isEmpty() && !valid.contains(entry.key().activity);
    });
    int pruned = 0;
    QStringList releasedWindows;
    QSet<QString> releasedScreens;
    m_states.removeStatesIf(
        [&](const TilingStateKey& key, PhosphorTiles::TilingState*) {
            return !key.activity.isEmpty() && !valid.contains(key.activity);
        },
        [&](const TilingStateKey& key, PhosphorTiles::TilingState* state) {
            m_userTunedSplitRatio.remove(key);
            m_userTunedMasterCount.remove(key);
            // Full teardown, for the same reasons as the desktop prune above:
            // record snapshot, min-size cleanup and a windowsReleased so the
            // daemon and effect stop tracking windows this engine has dropped.
            // The scope flag is false for the same reason too — the screen
            // survives, only this activity's contexts are going away.
            releaseScreenStateForTeardown(key, state, releasedWindows,
                                          /*clearScreenOrderMaps=*/false);
            releasedScreens.insert(key.screenId);
            ++pruned;
        });
    // After the captures, as in the desktop prune.
    m_overflow.dropContexts([&valid](const TilingStateKey& key) {
        return !key.activity.isEmpty() && !valid.contains(key.activity);
    });
    // Reverse-map cleanup BEFORE the emit, same reason as the desktop prune
    // above: the daemon's windowsReleased handler resolves each window's
    // screen and zone, and a stale mapping to the pruned activity would hand
    // it a phantom candidate.
    m_states.removeWindowsIf([&](const QString&, const TilingStateKey& key) {
        return !key.activity.isEmpty() && !valid.contains(key.activity);
    });
    if (!releasedWindows.isEmpty()) {
        Q_EMIT windowsReleased(releasedWindows, releasedScreens);
    }
    std::erase_if(m_scriptStateStash, [&](const auto& entry) {
        return !entry.first.activity.isEmpty() && !valid.contains(entry.first.activity);
    });
    // A parked context of a removed activity never comes back into view, so
    // its windows would read as parked for good and a grant on it would never
    // be taken. A grant names its own context's activity, so it goes with it
    // (F1024).
    if (m_evacueePark) {
        for (auto outIt = m_evacueePark->byOutput.begin(); outIt != m_evacueePark->byOutput.end();) {
            QVector<ParkedTileContext>& contexts = outIt.value();
            contexts.removeIf([&valid](const ParkedTileContext& ctx) {
                return !ctx.key.activity.isEmpty() && !valid.contains(ctx.key.activity);
            });
            outIt = contexts.isEmpty() ? m_evacueePark->byOutput.erase(outIt) : std::next(outIt);
        }
        m_evacueePark->grants.removeIf([&valid](const auto& entry) {
            return !entry.key().activity.isEmpty() && !valid.contains(entry.key().activity);
        });
        m_evacueePark->waitingShares.removeIf([&valid](const auto& entry) {
            return !entry.key().activity.isEmpty() && !valid.contains(entry.key().activity);
        });
        m_evacueePark->appliedDepths.removeIf([&valid](const auto& entry) {
            return !entry.key().activity.isEmpty() && !valid.contains(entry.key().activity);
        });
        m_evacueePark->stashedShares.removeIf([&valid](const auto& entry) {
            return !entry.key().activity.isEmpty() && !valid.contains(entry.key().activity);
        });
        m_evacueePark->memoryResetEpoch.removeIf([&valid](const auto& entry) {
            return !entry.key().activity.isEmpty() && !valid.contains(entry.key().activity);
        });
    }
    m_stashedOrders.removeIf([&valid](const auto& entry) {
        return !entry.key().activity.isEmpty() && !valid.contains(entry.key().activity);
    });
    if (pruned > 0) {
        qCInfo(PhosphorTileEngine::lcTileEngine) << "Pruned" << pruned << "TilingStates for removed activities";
    }
}

} // namespace PhosphorTileEngine
