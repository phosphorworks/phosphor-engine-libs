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
#include <PhosphorZones/AssignmentEntry.h> // NoTilingAlgorithm — the reserved opt-out word
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include "tileenginelogging.h"
#include <PhosphorIdentity/WindowId.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorScreens/VirtualScreen.h>
#include <PhosphorZones/Zone.h>
#include <PhosphorScreens/ScreenIdentity.h>
#include "engine_internal.h"

// Qt and std
#include <QDebug>
#include <QTimer>
#include <algorithm>

namespace PhosphorTileEngine {

namespace {
// Safety timeout for pending initial window orders that never arrive via
// D-Bus (e.g. an app crash during startup). NOT an unconditional reaper: an
// order holding a LIVE minimized placeholder is deliberately retained past
// the timeout (the re-arm in schedulePendingOrderTimeout) and is cleaned up
// by the window's own open/close instead.
constexpr int PendingOrderTimeoutMs = 10000;

// Filter a per-algorithm settings map down to the entries worth persisting:
// those that deviate from what an algorithm without a slot starts with. That is
// its default ratio, the default master count, and its default cap, which must
// also be the cap that the no-slot READ fallback in refreshConfigFromSettings
// reconstructs, so the round trip is lossless for the global algorithm. A slot
// that merely echoes the reconstruction carries no user intent, so writing it would surface as a
// spurious "you changed this" row in the config profile diff.
// Entries whose algorithm is unknown to the registry (e.g. an uninstalled
// scripted algorithm) are kept verbatim — they cannot be compared, and
// dropping them would lose the user's tuning.
// The ambient-vs-override rule, in one place. A global still sitting at its
// schema default is AMBIENT — it expresses no choice, so the algorithm's own
// default applies. A global that has been moved is an explicit override and
// wins. For the cap, both the write filter below and the on-demand read fallback
// in refreshConfigFromSettings decide with it, and their agreement is what makes
// a default-valued slot safe to drop from disk: whichever one drifts, a slot
// the writer considered redundant reconstructs as something else on read (the
// silent "max windows reverts to its default" class of bug).
bool isAmbientMaxWindows(int globalMaxWindows)
{
    return globalMaxWindows == PhosphorTiles::AutotileDefaults::DefaultMaxWindows;
}

bool isAmbientSplitRatio(qreal globalSplitRatio)
{
    return qFuzzyCompare(1.0 + globalSplitRatio, 1.0 + PhosphorTiles::AutotileDefaults::DefaultSplitRatio);
}

int reconstructedMaxWindows(int globalMaxWindows, const PhosphorTiles::TilingAlgorithm* algo)
{
    return (algo && isAmbientMaxWindows(globalMaxWindows)) ? algo->defaultMaxWindows() : globalMaxWindows;
}

bool sameTuning(qreal a, qreal b)
{
    return qFuzzyCompare(1.0 + a, 1.0 + b);
}

bool sameTuning(int a, int b)
{
    return a == b;
}

bool sameTuning(const QVariantMap& a, const QVariantMap& b)
{
    return a == b;
}

qreal reconstructedSplitRatio(qreal globalSplitRatio, const PhosphorTiles::TilingAlgorithm* algo)
{
    return (algo && isAmbientSplitRatio(globalSplitRatio)) ? algo->defaultSplitRatio() : globalSplitRatio;
}

QHash<QString, AlgorithmSettings> persistablePerAlgoSettings(const QHash<QString, AlgorithmSettings>& saved,
                                                             PhosphorTiles::ITileAlgorithmRegistry* registry,
                                                             int globalMaxWindows)
{
    QHash<QString, AlgorithmSettings> result;
    for (auto it = saved.constBegin(); it != saved.constEnd(); ++it) {
        auto* algo = registry ? registry->algorithm(it.key()) : nullptr;
        const bool matchesReconstruction = algo && sameTuning(it->splitRatio, algo->defaultSplitRatio())
            && it->masterCount == PhosphorTiles::AutotileDefaults::DefaultMasterCount
            && it->maxWindows == algo->defaultMaxWindows()
            && it->maxWindows == reconstructedMaxWindows(globalMaxWindows, algo) && it->customParams.isEmpty();
        if (!matchesReconstruction) {
            result.insert(it.key(), it.value());
        }
    }
    return result;
}

TuningSettings readTuningSettings(const PhosphorEngine::IAutotileSettings& settings,
                                  const PhosphorTiles::ITileAlgorithmRegistry* registry)
{
    QHash<QString, qreal> defaultRatios;
    if (registry) {
        for (const QString& id : registry->availableAlgorithms()) {
            if (const auto* const algorithm = registry->algorithm(id)) {
                defaultRatios.insert(id, algorithm->defaultSplitRatio());
            }
        }
    }
    return {.splitRatio = settings.autotileSplitRatio(),
            .masterCount = settings.autotileMasterCount(),
            .maxWindows = settings.autotileMaxWindows(),
            .perAlgorithm = AutotileConfig::perAlgoFromVariantMap(settings.autotilePerAlgorithmSettings()),
            .defaultRatios = std::move(defaultRatios),
            .defaultAlgorithm = settings.defaultAutotileAlgorithm()};
}

/// The ratio that is saved for @p algorithmId, else the default of the algorithm.
qreal savedRatio(const TuningSettings& settings, const QString& algorithmId)
{
    const auto saved = settings.perAlgorithm.constFind(algorithmId);
    return saved != settings.perAlgorithm.constEnd() ? saved->splitRatio : settings.defaultRatios.value(algorithmId);
}

int savedMasterCount(const TuningSettings& settings, const QString& algorithmId)
{
    const auto saved = settings.perAlgorithm.constFind(algorithmId);
    return saved != settings.perAlgorithm.constEnd() ? saved->masterCount
                                                     : PhosphorTiles::AutotileDefaults::DefaultMasterCount;
}

/// Whether a user could tell @p a from @p b.
bool sameSettings(const TuningSettings& a, const TuningSettings& b)
{
    return sameTuning(a.splitRatio, b.splitRatio) && a.masterCount == b.masterCount && a.maxWindows == b.maxWindows
        && a.perAlgorithm == b.perAlgorithm;
}

/// A reload before the last write of the engine is on disk brings the values of before that write back. Put what the
/// engine wrote, @p written, into @p now again. A value that is not the one of @p before comes from the user. Returns
/// whether something was lost.
bool keepUnsavedTuning(TuningSettings& now, const TuningSettings& written, const TuningSettings& before)
{
    bool wasLost = false;
    const auto keep = [&wasLost](auto& value, const auto& writtenValue, const auto& valueBefore) {
        if (sameTuning(value, valueBefore) && !sameTuning(value, writtenValue)) {
            value = writtenValue;
            wasLost = true;
        }
    };
    keep(now.splitRatio, written.splitRatio, before.splitRatio);
    keep(now.masterCount, written.masterCount, before.masterCount);
    const auto entryIn = [](const TuningSettings& settings, const QString& id) {
        const auto entry = settings.perAlgorithm.constFind(id);
        return entry != settings.perAlgorithm.constEnd() ? std::optional(*entry) : std::nullopt;
    };
    QSet<QString> ids(written.perAlgorithm.keyBegin(), written.perAlgorithm.keyEnd());
    ids.unite(QSet<QString>(now.perAlgorithm.keyBegin(), now.perAlgorithm.keyEnd()));
    for (const QString& id : std::as_const(ids)) {
        auto entry = entryIn(now, id);
        const auto writtenEntry = entryIn(written, id);
        const auto entryBefore = entryIn(before, id);
        if (entry && writtenEntry && entryBefore) {
            // The user can change one value of an algorithm while the write waits. The others stay as written.
            keep(entry->splitRatio, writtenEntry->splitRatio, entryBefore->splitRatio);
            keep(entry->masterCount, writtenEntry->masterCount, entryBefore->masterCount);
            keep(entry->maxWindows, writtenEntry->maxWindows, entryBefore->maxWindows);
            keep(entry->customParams, writtenEntry->customParams, entryBefore->customParams);
            now.perAlgorithm.insert(id, *entry);
            continue;
        }
        if (entry != entryBefore || entry == writtenEntry) {
            continue;
        }
        wasLost = true;
        if (writtenEntry) {
            now.perAlgorithm.insert(id, *writtenEntry);
        } else {
            now.perAlgorithm.remove(id);
        }
    }
    return wasLost;
}

/// Put the values of @p now that differ from @p seen into @p before, and leave the others.
void takeChangedTuning(TuningSettings& before, const TuningSettings& now, const TuningSettings& seen)
{
    const auto take = [](auto& value, const auto& newValue, const auto& seenValue) {
        if (!sameTuning(newValue, seenValue)) {
            value = newValue;
        }
    };
    take(before.splitRatio, now.splitRatio, seen.splitRatio);
    take(before.masterCount, now.masterCount, seen.masterCount);
    QSet<QString> ids(now.perAlgorithm.keyBegin(), now.perAlgorithm.keyEnd());
    ids.unite(QSet<QString>(seen.perAlgorithm.keyBegin(), seen.perAlgorithm.keyEnd()));
    for (const QString& id : std::as_const(ids)) {
        const auto entry = now.perAlgorithm.constFind(id);
        const auto seenEntry = seen.perAlgorithm.constFind(id);
        const auto entryBefore = before.perAlgorithm.find(id);
        if (entry == now.perAlgorithm.constEnd()) {
            before.perAlgorithm.remove(id);
        } else if (seenEntry != seen.perAlgorithm.constEnd() && entryBefore != before.perAlgorithm.end()) {
            take(entryBefore->splitRatio, entry->splitRatio, seenEntry->splitRatio);
            take(entryBefore->masterCount, entry->masterCount, seenEntry->masterCount);
            take(entryBefore->maxWindows, entry->maxWindows, seenEntry->maxWindows);
            take(entryBefore->customParams, entry->customParams, seenEntry->customParams);
        } else if (seenEntry == seen.perAlgorithm.constEnd() || !(*entry == *seenEntry)) {
            before.perAlgorithm.insert(id, *entry);
        }
    }
}
} // namespace

AutotileConfig* AutotileEngine::config() const noexcept
{
    return m_config.get();
}

// ═══════════════════════════════════════════════════════════════════════════════
// PhosphorZones::Zone-ordered window transitions
// ═══════════════════════════════════════════════════════════════════════════════

void AutotileEngine::setInitialWindowOrder(const QString& screenId, const QStringList& rawWindowIds)
{
    if (rawWindowIds.isEmpty()) {
        return;
    }
    // Canonicalize every id up front so the pending order is consistent with
    // the keys used by PhosphorTiles::TilingState when windowOpened() arrives next.
    QStringList windowIds;
    windowIds.reserve(rawWindowIds.size());
    for (const QString& raw : rawWindowIds) {
        windowIds.append(canonicalizeWindowId(raw));
    }
    // Only take effect when the screen's PhosphorTiles::TilingState is empty (no prior windows —
    // including floating — from session restore). Uses windowCount() instead of
    // tiledWindows() to also detect floating-only states. NON-CREATING lookup:
    // this is a read-only emptiness probe, and the creating
    // tilingStateForScreen would leave a persistent empty TilingState behind
    // for a screen whose windows never arrive.
    PhosphorTiles::TilingState* state = m_states.stateForKey(currentKeyForScreen(screenId));
    if (state && state->windowCount() > 0) {
        qCDebug(PhosphorTileEngine::lcTileEngine) << "setInitialWindowOrder: screen" << screenId << "already has"
                                                  << state->windowCount() << "windows, ignoring pre-seeded order";
        return;
    }
    // The explicit mode-toggle path seeds before the assignment flips and
    // updateAutotileScreens repeats the same seed after it flips. Keep that
    // two-phase safety without warning, replacing generations, or scheduling
    // another timeout when the effective order is unchanged.
    if (m_pendingInitialOrders.value(screenId) == windowIds) {
        return;
    }
    // Warn (but allow) if overwriting a genuinely different pending order.
    if (m_pendingInitialOrders.contains(screenId)) {
        qCWarning(PhosphorTileEngine::lcTileEngine)
            << "setInitialWindowOrder: overwriting existing pending order for" << screenId;
    }
    m_stashedOrders.remove(currentKeyForScreen(screenId));
    m_pendingInitialOrders[screenId] = windowIds;
    // Mode-transition seeding is strict: the daemon explicitly computed an
    // order it wants preserved (zone order from the previous mode). Even if
    // windows arrive in a different sequence, the saved positions win.
    m_strictInitialOrderScreens.insert(screenId);
    const uint64_t gen = m_pendingOrderGeneration[screenId] = ++m_pendingOrderSerial;
    qCInfo(PhosphorTileEngine::lcTileEngine)
        << "Pre-seeded window order for screen=" << screenId << "windows=" << windowIds;

    schedulePendingOrderTimeout(screenId, gen);
}

void AutotileEngine::setInitialFocusedWindow(const QString& screenId, const QString& windowId)
{
    // Empty clears: this change found no focus, and an earlier seed is stale.
    if (windowId.isEmpty()) {
        m_pendingInitialFocus.remove(screenId);
    } else {
        const QString canonicalId = canonicalizeWindowId(windowId);
        m_pendingInitialFocus.insert(screenId, canonicalId);
        // A focus report for this screen that no state took is from before
        // this change. Its replay would put the focus back.
        const bool otherScreen = !m_pendingFocusReseed.screenId.isEmpty() && m_pendingFocusReseed.screenId != screenId;
        if (m_pendingFocusReseed.windowId != canonicalId && !otherScreen) {
            m_pendingFocusReseed = {};
        }
    }
}

bool AutotileEngine::applyInitialFocus(PhosphorTiles::TilingState* state, const QString& screenId,
                                       const QString& windowId)
{
    const auto it = m_pendingInitialFocus.constFind(screenId);
    if (it == m_pendingInitialFocus.constEnd() || it.value() != windowId) {
        return false;
    }
    m_pendingInitialFocus.erase(it);
    // Not m_activeScreen: several screens can change their mode in one pass,
    // and only one of them has the compositor's focus.
    const bool changed = state->focusedWindow() != windowId;
    state->setFocusedWindow(windowId);
    return changed;
}

void AutotileEngine::schedulePendingOrderTimeout(const QString& screenId, uint64_t generation)
{
    // Use a generation counter so stale timers from overwritten calls become no-ops.
    QTimer::singleShot(PendingOrderTimeoutMs, this, [this, screenId, generation]() {
        if (m_pendingOrderGeneration.value(screenId) != generation) {
            return;
        }
        if (m_windowRegistry) {
            const QStringList pending = m_pendingInitialOrders.value(screenId);
            for (const QString& windowId : pending) {
                // Engaged-true ONLY, unlike the strict seed's conservative
                // value_or(true): the seed runs at the transition instant when
                // the registry may not have caught up, but by timeout time the
                // effect's daemon-ready metadata push has long landed, so a
                // window the registry cannot vouch for here is dead (missed
                // close) and its placeholder is exactly what this reaper
                // exists to collect — deferring on unknown kept the order (and
                // this chain) alive forever.
                if (m_windowRegistry->minimizedState(windowId).value_or(false)) {
                    // A minimized live window can remain hidden indefinitely. Keep
                    // its positional placeholder, but re-arm cleanup so a later
                    // metadata change or missed close cannot leak the order
                    // forever. The chain is bounded: one outstanding timer per
                    // generation, and superseded generations die at their first
                    // fire (serials are monotonic and never reused).
                    schedulePendingOrderTimeout(screenId, generation);
                    return;
                }
            }
        }
        if (m_pendingInitialOrders.remove(screenId)) {
            m_pendingOrderGeneration.remove(screenId);
            m_strictInitialOrderScreens.remove(screenId);
            qCWarning(PhosphorTileEngine::lcTileEngine)
                << "Pending initial order for screen" << screenId << "timed out after" << PendingOrderTimeoutMs
                << "ms - cleaning up stale entry";
        }
    });
}

QStringList AutotileEngine::tiledWindowOrder(const QString& screenId) const
{
    const TilingStateKey key = currentKeyForScreen(screenId);
    PhosphorTiles::TilingState* state = m_states.stateForKey(key);
    if (!state) {
        return {};
    }
    return state->tiledWindows();
}

QStringList AutotileEngine::capturedWindowOrder(const QString& screenId) const
{
    // Same empty-id guard as its focus twin and as stateForScreen.
    if (screenId.isEmpty()) {
        return {};
    }
    return managedWindowOrder(currentKeyForScreen(screenId));
}

QStringList AutotileEngine::managedWindowOrder(const TilingStateKey& key) const
{
    const PhosphorTiles::TilingState* const state = m_states.stateForKey(key);
    if (!state) {
        return {};
    }
    // Full order minus GENUINE floats: a floating window whose registry
    // state says minimized is a suspension float and keeps its position in
    // the captured order (see managedWindowOrder's doc).
    QStringList order;
    const QStringList full = state->windowOrder();
    order.reserve(full.size());
    for (const QString& windowId : full) {
        if (state->isFloating(windowId)) {
            const bool minimized = m_windowRegistry && m_windowRegistry->minimizedState(windowId).value_or(false);
            if (!minimized) {
                continue;
            }
        }
        order.append(windowId);
    }
    return order;
}

QString AutotileEngine::managedFocusedWindow(const QString& screenId) const
{
    // Empty-id guard, matching the sibling non-creating accessor stateForScreen,
    // which opens with the same check on the same body. No caller reaches it
    // with an empty id today; the guard is here so the two accessors cannot
    // drift apart on what they accept.
    if (screenId.isEmpty()) {
        return QString();
    }
    // Same non-creating, CURRENT-context lookup capturedWindowOrder uses, so
    // the order and the focus a mode transition captures are read from one
    // state. They share a KEY, not a membership: capturedWindowOrder omits
    // genuine (non-minimized) floats, while this slot is shared by tiles and
    // floats alike, so a screen whose focus sits on a floated window reports a
    // focus that is not in the order shipped beside it. The receiving engine
    // drops a seed naming a window its strip does not contain, so the effect is
    // "no focus restored" rather than a wrong one — which is the safe direction,
    // and the reason this is left as-is rather than falling back to the order's
    // first entry: a float is not where the view belongs.
    //
    // stateForKey (not tilingStateForScreen) because the capture must never
    // lazily materialize a state for a screen that has none.
    //
    // Reads the state's OWN focus tracker on purpose, and NavigationController's
    // warning about that tracker being stale does not apply here. Navigation
    // asks "which window is the user acting on right now" — one global answer,
    // which is why those overrides take a daemon-supplied id. This asks "which
    // window was active in THIS screen's state", which is per-screen and
    // historical, and a state not currently holding compositor focus keeping the
    // last focus it saw is exactly the answer wanted. Substituting the daemon's
    // globally-focused window would seed every screen in a multi-screen flip
    // with one id and lose the per-screen answer.
    PhosphorTiles::TilingState* state = m_states.stateForKey(currentKeyForScreen(screenId));
    return state ? state->focusedWindow() : QString();
}

// ═══════════════════════════════════════════════════════════════════════════════
// Settings synchronization
// ═══════════════════════════════════════════════════════════════════════════════

PhosphorEngine::IAutotileSettings* AutotileEngine::autotileSettings() const
{
    return qobject_cast<PhosphorEngine::IAutotileSettings*>(engineSettings());
}

int AutotileEngine::maxWindowsWithoutEntry(const PhosphorTiles::TilingAlgorithm& algorithm) const
{
    if (m_seenTuning) {
        // The next refresh takes a limit that is newer than this one.
        return reconstructedMaxWindows(m_seenTuning->maxWindows, &algorithm);
    }
    const auto* const settings = autotileSettings();
    return settings ? reconstructedMaxWindows(settings->autotileMaxWindows(), &algorithm)
                    : algorithm.defaultMaxWindows();
}

void AutotileEngine::writeBackTuning()
{
    writeBackTuning(PhosphorTiles::AutotileDefaults::DefaultSplitRatio,
                    PhosphorTiles::AutotileDefaults::DefaultMasterCount);
}

void AutotileEngine::writeBackTuning(qreal globalSplitRatio, int globalMasterCount)
{
    auto* settings = engineSettings();
    if (!settings) {
        return;
    }
    const QSignalBlocker blocker(settings);
    if (auto* s = autotileSettings()) {
        const TuningSettings current = readTuningSettings(*s, m_algorithmRegistry);
        if (!m_tuningBeforeWrite) {
            m_tuningBeforeWrite = std::make_unique<TuningSettings>(current);
        }
        const QVariantMap perAlgorithm = AutotileConfig::perAlgoToVariantMap(
            persistablePerAlgoSettings(m_config->savedAlgorithmSettings, m_algorithmRegistry, current.maxWindows));
        if (currentAlgorithm()) {
            // A global value that is not the saved one of the global algorithm is from before, and could go to another
            // algorithm in the next session.
            const auto saved = m_config->savedAlgorithmSettings.constFind(m_algorithmId);
            const bool isSaved = perAlgorithm.contains(m_algorithmId);
            if (!isSaved || !sameTuning(saved->splitRatio, globalSplitRatio)) {
                globalSplitRatio = PhosphorTiles::AutotileDefaults::DefaultSplitRatio;
            }
            if (!isSaved || saved->masterCount != globalMasterCount) {
                globalMasterCount = PhosphorTiles::AutotileDefaults::DefaultMasterCount;
            }
        }
        s->setAutotileSplitRatio(globalSplitRatio);
        s->setAutotileMasterCount(globalMasterCount);
        s->setAutotilePerAlgorithmSettings(perAlgorithm);
        // Do not read this back. A setter can also bring in what another process wrote to the file, and the next
        // refresh must see that as new. The same is true for the other values that changed by now.
        auto tuning = std::make_unique<TuningSettings>(current);
        if (m_seenTuning) {
            tuning->maxWindows = m_seenTuning->maxWindows;
            tuning->defaultRatios.insert(m_seenTuning->defaultRatios);
            tuning->defaultAlgorithm = m_seenTuning->defaultAlgorithm;
        }
        tuning->splitRatio = globalSplitRatio;
        tuning->masterCount = globalMasterCount;
        tuning->perAlgorithm = AutotileConfig::perAlgoFromVariantMap(perAlgorithm);
        m_seenTuning = std::move(tuning);
        m_writeBackGuardTimer.start();
    }
}

void AutotileEngine::refreshConfigFromSettings()
{
    auto* s = autotileSettings();
    if (!s) {
        return;
    }

    bool configChanged = false;
    const int oldMaxWindows = m_config->maxWindows;
    const auto oldOverflow = m_config->overflowBehavior;
#define SYNC_FIELD(field, getter)                                                                                      \
    do {                                                                                                               \
        auto newVal = s->getter();                                                                                     \
        if (m_config->field != newVal) {                                                                               \
            m_config->field = newVal;                                                                                  \
            configChanged = true;                                                                                      \
        }                                                                                                              \
    } while (0)

    // Before the switch below, which writes the tuning settings.
    const TuningSettings tuningRead = readTuningSettings(*s, m_algorithmRegistry);
    TuningSettings tuningNow = tuningRead;
    const auto tuningSeen = std::exchange(m_seenTuning, std::make_unique<TuningSettings>(tuningRead));
    const bool lostWrite =
        tuningSeen && m_tuningBeforeWrite && keepUnsavedTuning(tuningNow, *tuningSeen, *m_tuningBeforeWrite);
    if (tuningSeen && m_tuningBeforeWrite && !sameSettings(tuningNow, *tuningSeen)) {
        // The user changed a value after the write. A later reload brings this one back, and not the older one.
        takeChangedTuning(*m_tuningBeforeWrite, tuningNow, *tuningSeen);
    }
    SYNC_FIELD(innerGap, autotileInnerGap);
    SYNC_FIELD(outerGap, autotileOuterGap);
    SYNC_FIELD(usePerSideOuterGap, autotileUsePerSideOuterGap);
    SYNC_FIELD(outerGapTop, autotileOuterGapTop);
    SYNC_FIELD(outerGapBottom, autotileOuterGapBottom);
    SYNC_FIELD(outerGapLeft, autotileOuterGapLeft);
    SYNC_FIELD(outerGapRight, autotileOuterGapRight);
    SYNC_FIELD(focusNewWindows, autotileFocusNewWindows);
    SYNC_FIELD(smartGaps, autotileSmartGaps);
    SYNC_FIELD(focusFollowsMouse, autotileFocusFollowsMouse);
    SYNC_FIELD(respectMinimumSize, autotileRespectMinimumSize);

    {
        const qreal newStep = s->autotileSplitRatioStep();
        if (!qFuzzyCompare(1.0 + m_config->splitRatioStep, 1.0 + newStep)) {
            m_config->splitRatioStep = newStep;
        }
    }

    {
        const auto newInsert = static_cast<AutotileConfig::InsertPosition>(s->autotileInsertPosition());
        if (m_config->insertPosition != newInsert) {
            m_config->insertPosition = newInsert;
            configChanged = true;
        }
    }

    SYNC_FIELD(singleWindowAspect, autotileSingleWindowAspect);

    {
        const auto newOverflow = s->autotileOverflowBehavior();
        if (m_config->overflowBehavior != newOverflow) {
            m_config->overflowBehavior = newOverflow;
            configChanged = true;
        }
    }

    {
        if (m_config->savedAlgorithmSettings != tuningNow.perAlgorithm) {
            m_config->savedAlgorithmSettings = tuningNow.perAlgorithm;
            configChanged = true;
        }
    }

#undef SYNC_FIELD

    const QString oldAlgorithmId = m_algorithmId;
    // Flag the switch as settings-driven for the duration of the call:
    // savedAlgorithmSettings was reloaded from disk just above, so the outgoing
    // algorithm's slot in it is newer than the engine's live scalars. Without
    // the flag, setAlgorithm() stamped those scalars over the fresh
    // slot and writeBackTuning() persisted the corruption — the "max windows
    // reverts to its default" data loss of discussion #853.
    m_refreshingFromSettings = true;
    // The reserved no-algorithm word never reaches setAlgorithm: it would be
    // coerced to the registry default (logging "unknown algorithm"), which
    // both defeats the opt-out AND — because the id actually changes — drops
    // m_userTunedSplitRatio / m_userTunedMasterCount for every screen without
    // an Algorithm override on every settings refresh. Screens governed by a
    // "none" default are excluded from the engine set upstream
    // (updateEngineScreens), so the engine's live global id is simply left
    // untouched here.
    if (const QString defaultAlgo = s->defaultAutotileAlgorithm(); defaultAlgo != PhosphorZones::NoTilingAlgorithm) {
        setAlgorithm(defaultAlgo);
    }
    m_refreshingFromSettings = false;
    if (m_algorithmId != oldAlgorithmId) {
        configChanged = true;
    }

    if (m_algorithmId == oldAlgorithmId) {
        const auto savedIt = m_config->savedAlgorithmSettings.constFind(m_algorithmId);
        const auto* const algorithm = currentAlgorithm();
        // An algorithm without a saved entry gets the same limit as on a switch to it. A global limit at its default
        // is no choice of the user, so it does not clamp an algorithm with a higher default.
        const int maxWindows = savedIt != m_config->savedAlgorithmSettings.constEnd() ? savedIt->maxWindows
            : algorithm ? maxWindowsWithoutEntry(*algorithm)
                        : tuningNow.maxWindows;
        if (m_config->maxWindows != maxWindows) {
            m_config->maxWindows = maxWindows;
            configChanged = true;
        }
    }
    const NewTuning newTuning = takeNewTuning(tuningNow, tuningSeen.get(), m_algorithmId != oldAlgorithmId);
    if (newTuning != NewTuning::None) {
        configChanged = true;
    }
    // The switch above wrote what was lost, and the global values of the other algorithm do not come back.
    if (newTuning == NewTuning::Saved || (lostWrite && m_algorithmId == oldAlgorithmId)) {
        writeBackTuning(tuningNow.splitRatio, tuningNow.masterCount);
    } else if (currentAlgorithm()) {
        // The user changed the saved values of the algorithm, or set its defaults. A global value from before must not
        // come back later.
        const auto saved = m_config->savedAlgorithmSettings.constFind(m_algorithmId);
        const bool isSaved = saved != m_config->savedAlgorithmSettings.constEnd();
        const qreal ratio = s->autotileSplitRatio();
        const int count = s->autotileMasterCount();
        if ((!isAmbientSplitRatio(ratio) && !(isSaved && sameTuning(saved->splitRatio, ratio)))
            || (count != PhosphorTiles::AutotileDefaults::DefaultMasterCount
                && !(isSaved && saved->masterCount == count))) {
            writeBackTuning(ratio, count);
        }
    }

    // Any cap-enforcing behavior -> Unlimited: backfill previously-overflowed floating windows.
    const bool overflowBackfilled = oldOverflow != PhosphorTiles::AutotileOverflowBehavior::Unlimited
        && m_config->overflowBehavior == PhosphorTiles::AutotileOverflowBehavior::Unlimited;
    if (overflowBackfilled) {
        backfillWindows();
    }

    if (m_config->maxWindows > oldMaxWindows && !overflowBackfilled) {
        backfillWindows();
    }

    // Update preview params so algorithm previews in the KCM reflect current values
    PhosphorTiles::AlgorithmPreviewParams previewParams;
    previewParams.algorithmId = m_algorithmId;
    previewParams.maxWindows = m_config->maxWindows;
    previewParams.masterCount = m_config->masterCount;
    previewParams.splitRatio = m_config->splitRatio;
    // Reuse the canonical serializer so the per-algorithm preview entries can't
    // drift from the on-disk form (every saved field, incl. maxWindows, in one
    // place).
    const QVariantMap serialized = AutotileConfig::perAlgoToVariantMap(m_config->savedAlgorithmSettings);
    for (auto it = serialized.constBegin(); it != serialized.constEnd(); ++it) {
        previewParams.savedAlgorithmSettings.insert(it.key(), it.value().toMap());
    }
    if (auto* reg = algorithmRegistry()) {
        reg->setPreviewParams(previewParams);
    }

    if (configChanged && isEnabled()) {
        m_settingsRetileTimer.start();
    }

    qCInfo(PhosphorTileEngine::lcTileEngine)
        << "Settings: synced, algorithm=" << m_algorithmId << "autotileScreens=" << m_autotileScreens.size();
}

void AutotileEngine::applyPerScreenConfig(const QString& screenId, const QVariantMap& overrides)
{
    m_configResolver->applyPerScreenConfig(screenId, overrides);
}

void AutotileEngine::clearPerScreenConfig(const QString& screenId)
{
    m_configResolver->clearPerScreenConfig(screenId);
}

void AutotileEngine::setContextGapProvider(std::function<QVariantMap(const QString& screenId)> provider)
{
    m_configResolver->setContextGapProvider(std::move(provider));
}

QVariantMap AutotileEngine::perScreenOverrides(const QString& screenId) const
{
    return m_configResolver->perScreenOverrides(screenId);
}

bool AutotileEngine::hasPerScreenOverride(const QString& screenId, const QString& key) const
{
    return m_configResolver->hasPerScreenOverride(screenId, key);
}

void AutotileEngine::updatePerScreenOverride(const QString& screenId, const QString& key, const QVariant& value)
{
    m_configResolver->updatePerScreenOverride(screenId, key, value);
}

void AutotileEngine::dropAllTunedSplitRatios()
{
    m_userTunedSplitRatio.removeIf([this](const TilingStateKey& key) {
        const PhosphorTiles::TilingState* const state = m_states.stateForKey(key);
        return !state || !state->tuningSource().splitRatioOverride;
    });
    forEachKeptTuning([](KeptTuning& tuning) {
        if (!tuning.source.splitRatioOverride) {
            tuning.splitRatio.reset();
        }
    });
}

void AutotileEngine::dropAllTunedMasterCounts()
{
    m_userTunedMasterCount.removeIf([this](const TilingStateKey& key) {
        const PhosphorTiles::TilingState* const state = m_states.stateForKey(key);
        return !state || !state->tuningSource().masterCountOverride;
    });
    forEachKeptTuning([](KeptTuning& tuning) {
        if (!tuning.source.masterCountOverride) {
            tuning.masterCount.reset();
        }
    });
}

void AutotileEngine::noteSplitRatioUserTuned(const QString& screenId)
{
    m_userTunedSplitRatio.insert(currentKeyForScreen(screenId));
}

void AutotileEngine::noteMasterCountUserTuned(const QString& screenId)
{
    m_userTunedMasterCount.insert(currentKeyForScreen(screenId));
}

int AutotileEngine::effectiveInnerGap(const QString& screenId) const
{
    return m_configResolver->effectiveInnerGap(screenId);
}

::PhosphorLayout::EdgeGaps AutotileEngine::effectiveOuterGaps(const QString& screenId) const
{
    return m_configResolver->effectiveOuterGaps(screenId);
}

bool AutotileEngine::effectiveSmartGaps(const QString& screenId) const
{
    return m_configResolver->effectiveSmartGaps(screenId);
}

PhosphorTiles::AutotileSingleWindowAspect AutotileEngine::effectiveSingleWindowAspect(const QString& screenId) const
{
    return m_configResolver->effectiveSingleWindowAspect(screenId);
}

bool AutotileEngine::effectiveRespectMinimumSize(const QString& screenId) const
{
    return m_configResolver->effectiveRespectMinimumSize(screenId);
}

int AutotileEngine::effectiveMaxWindows(const QString& screenId) const
{
    return m_configResolver->effectiveMaxWindows(screenId);
}

PhosphorTiles::AutotileInsertPosition AutotileEngine::effectiveInsertPosition(const QString& screenId) const
{
    return m_configResolver->effectiveInsertPosition(screenId);
}

qreal AutotileEngine::effectiveSplitRatioStep(const QString& screenId) const
{
    return m_configResolver->effectiveSplitRatioStep(screenId);
}

int AutotileEngine::runtimeMaxWindows() const
{
    return m_config->maxWindows;
}

std::optional<int> AutotileEngine::savedMaxWindowsForAlgorithm(const QString& algorithmId) const
{
    const auto it = m_config->savedAlgorithmSettings.constFind(algorithmId);
    if (it == m_config->savedAlgorithmSettings.constEnd()) {
        return std::nullopt;
    }
    return it->maxWindows;
}

AutotileEngine::NewTuning AutotileEngine::takeNewTuning(const TuningSettings& now, const TuningSettings* seen,
                                                        bool switched)
{
    QSet<QString> algorithms;
    if (seen) {
        algorithms.insert(m_algorithmId);
        for (const PhosphorTiles::TilingState* const state : m_states.states()) {
            if (state) {
                algorithms.insert(state->tuningSource().algorithmId);
            }
        }
        forEachKeptTuning([&algorithms](KeptTuning& tuning) {
            algorithms.insert(tuning.source.algorithmId);
        });
    }
    auto result = NewTuning::None;
    for (const QString& id : std::as_const(algorithms)) {
        const bool isSaved = now.perAlgorithm.contains(id);
        const bool wasSaved = seen->perAlgorithm.contains(id);
        // An algorithm that comes or goes with its script brings no new value.
        if (!(isSaved || now.defaultRatios.contains(id)) || !(wasSaved || seen->defaultRatios.contains(id))) {
            continue;
        }
        const qreal ratio = savedRatio(now, id);
        const int count = savedMasterCount(now, id);
        const bool isNewRatio = !sameTuning(ratio, savedRatio(*seen, id));
        const bool isNewCount = count != savedMasterCount(*seen, id);
        if (isNewRatio) {
            // Another default of an edited script is no choice of the user, so it ends no tuning.
            giveSplitRatio(id, ratio, /*keepsTuned=*/!isSaved && !wasSaved);
        }
        if (isNewCount) {
            giveMasterCount(id, count);
        }
        if (id == m_algorithmId) {
            m_config->splitRatio = isNewRatio ? ratio : m_config->splitRatio;
            m_config->masterCount = isNewCount ? count : m_config->masterCount;
        }
        if (isNewRatio || isNewCount) {
            result = NewTuning::Taken;
        }
    }

    // A new global value is for the global algorithm.
    const auto* const algorithm = currentAlgorithm();
    if (!algorithm) {
        return result;
    }
    const auto saved = now.perAlgorithm.constFind(m_algorithmId);
    const bool isSaved = saved != now.perAlgorithm.constEnd();
    const qreal ratio = reconstructedSplitRatio(now.splitRatio, algorithm);
    const int maxWindows = reconstructedMaxWindows(now.maxWindows, algorithm);
    bool takesRatio = false;
    bool takesCount = false;
    bool takesMaxWindows = false;
    if (seen) {
        // A value that is saved for the algorithm wins when it is new too, and when the user chose the algorithm now.
        // A switch back from an algorithm that ran in place of the default one is no such choice.
        const bool savedWins = isSaved && now.defaultAlgorithm != seen->defaultAlgorithm
            && now.defaultAlgorithm != PhosphorZones::NoTilingAlgorithm;
        takesRatio = !sameTuning(now.splitRatio, seen->splitRatio) && !savedWins
            && !(isSaved && !sameTuning(saved->splitRatio, savedRatio(*seen, m_algorithmId)));
        takesCount = now.masterCount != seen->masterCount && !savedWins
            && !(isSaved && saved->masterCount != savedMasterCount(*seen, m_algorithmId));
        const auto before = seen->perAlgorithm.constFind(m_algorithmId);
        takesMaxWindows = now.maxWindows != seen->maxWindows && !savedWins
            && !(isSaved
                 && saved->maxWindows
                     != (before != seen->perAlgorithm.constEnd() ? before->maxWindows
                                                                 : algorithm->defaultMaxWindows()));
    } else if (isSaved) {
        // The first refresh has nothing to compare with, except for the live values.
        if (!sameTuning(saved->splitRatio, m_config->splitRatio)) {
            m_config->splitRatio = saved->splitRatio;
            giveSplitRatio(m_algorithmId, saved->splitRatio);
            result = NewTuning::Taken;
        }
        if (saved->masterCount != m_config->masterCount) {
            m_config->masterCount = saved->masterCount;
            giveMasterCount(m_algorithmId, saved->masterCount);
            result = NewTuning::Taken;
        }
    } else {
        // Before the engine saved each algorithm, the values of the global one were only here. But they can also be
        // from an algorithm that ran last in place of the default one. An older engine wrote its default ratio too.
        const auto isSavedForAnother = [&now, this](const auto& hasValue) {
            for (auto it = now.perAlgorithm.constBegin(); it != now.perAlgorithm.constEnd(); ++it) {
                if (it.key() != m_algorithmId && hasValue(*it)) {
                    return true;
                }
            }
            return false;
        };
        const bool isDefaultOfAnother =
            switched && std::any_of(now.defaultRatios.cbegin(), now.defaultRatios.cend(), [ratio](qreal other) {
                return sameTuning(other, ratio);
            });
        takesRatio = !sameTuning(ratio, algorithm->defaultSplitRatio()) && !isDefaultOfAnother
            && !isSavedForAnother([ratio](const AlgorithmSettings& other) {
                   return sameTuning(other.splitRatio, ratio);
               });
        takesCount = now.masterCount != PhosphorTiles::AutotileDefaults::DefaultMasterCount
            && !isSavedForAnother([&now](const AlgorithmSettings& other) {
                         return other.masterCount == now.masterCount;
                     });
        if (!takesRatio && !sameTuning(m_config->splitRatio, algorithm->defaultSplitRatio())) {
            // The engine starts with an algorithm, but not with its default ratio.
            m_config->splitRatio = algorithm->defaultSplitRatio();
            giveSplitRatio(m_algorithmId, m_config->splitRatio);
            result = NewTuning::Taken;
        }
    }
    if (takesMaxWindows) {
        m_config->maxWindows = maxWindows;
        result = NewTuning::Taken;
    }
    if (!(takesRatio || takesCount || (takesMaxWindows && isSaved))) {
        return result;
    }
    AlgorithmSettings entry = isSaved
        ? *saved
        : AlgorithmSettings{.splitRatio = algorithm->defaultSplitRatio(), .maxWindows = maxWindows, .customParams = {}};
    if (takesRatio) {
        entry.splitRatio = m_config->splitRatio = ratio;
        giveSplitRatio(m_algorithmId, ratio);
    }
    if (takesCount) {
        entry.masterCount = m_config->masterCount = now.masterCount;
        giveMasterCount(m_algorithmId, now.masterCount);
    }
    if (takesMaxWindows) {
        entry.maxWindows = maxWindows;
    }
    // Only a saved value stays when another algorithm becomes the global one, and only this one shows on the page of
    // the algorithm.
    m_config->savedAlgorithmSettings.insert(m_algorithmId, entry);
    return NewTuning::Saved;
}

AutotileEngine::AlgorithmTuning AutotileEngine::tuningOfAlgorithm(const QString& algorithmId) const
{
    if (algorithmId != m_algorithmId) {
        if (const auto saved = m_config->savedAlgorithmSettings.constFind(algorithmId);
            saved != m_config->savedAlgorithmSettings.constEnd()) {
            return {saved->splitRatio, saved->masterCount};
        }
        if (const auto* const algorithm = m_algorithmRegistry ? m_algorithmRegistry->algorithm(algorithmId) : nullptr) {
            return {algorithm->defaultSplitRatio(), PhosphorTiles::AutotileDefaults::DefaultMasterCount};
        }
    }
    return {m_config->splitRatio, m_config->masterCount};
}

QString AutotileEngine::effectiveAlgorithmId(const QString& screenId) const
{
    return m_configResolver->effectiveAlgorithmId(screenId);
}

PhosphorTiles::TilingAlgorithm* AutotileEngine::effectiveAlgorithm(const QString& screenId) const
{
    return m_configResolver->effectiveAlgorithm(screenId);
}

} // namespace PhosphorTileEngine
