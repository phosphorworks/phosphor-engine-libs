// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorTileEngine/PerScreenConfigResolver.h>
#include <PhosphorTileEngine/AutotileEngine.h>
#include <PhosphorTiles/AlgorithmRegistry.h>
#include <PhosphorTiles/ITileAlgorithmRegistry.h>
#include <PhosphorTileEngine/AutotileConfig.h>
#include <PhosphorTiles/TilingAlgorithm.h>
#include <PhosphorTiles/TilingState.h>
#include <PhosphorEngine/GapResolution.h>
#include <PhosphorEngine/PerScreenKeys.h>
#include <PhosphorEngine/ScreenRename.h>
#include <PhosphorTiles/AutotileConstants.h>
#include "tileenginelogging.h"

namespace PhosphorTileEngine {

namespace PerScreenKeys = PhosphorEngine::PerScreenKeys;

namespace {
// Cached QString forms of the QLatin1String key constants: the effective*()
// lookups run per screen per retile, and building a fresh QString from the
// latin-1 constant on every call was pure allocation churn (six per
// effectiveOuterGaps alone).
const QString& kAlgorithm()
{
    static const QString k = QString(PerScreenKeys::Algorithm);
    return k;
}
std::optional<qreal> splitRatioFromMap(const QVariantMap& overrides)
{
    const auto it = overrides.constFind(QString(PerScreenKeys::SplitRatio));
    return it == overrides.constEnd()
        ? std::nullopt
        : std::optional<qreal>(std::clamp<qreal>(it->toDouble(), PhosphorTiles::AutotileDefaults::MinSplitRatio,
                                                 PhosphorTiles::AutotileDefaults::MaxSplitRatio));
}
std::optional<int> masterCountFromMap(const QVariantMap& overrides)
{
    const auto it = overrides.constFind(QString(PerScreenKeys::MasterCount));
    return it == overrides.constEnd()
        ? std::nullopt
        : std::optional(std::clamp(it->toInt(), PhosphorTiles::AutotileDefaults::MinMasterCount,
                                   PhosphorTiles::AutotileDefaults::MaxMasterCount));
}
const QString& kCustomParams()
{
    static const QString k = QString(PerScreenKeys::CustomParams);
    return k;
}
const QString& kInnerGap()
{
    static const QString k = QString(PerScreenKeys::InnerGap);
    return k;
}
const QString& kInsertPosition()
{
    static const QString k = QString(PerScreenKeys::InsertPosition);
    return k;
}
const QString& kMaxWindows()
{
    static const QString k = QString(PerScreenKeys::MaxWindows);
    return k;
}
const QString& kOuterGap()
{
    static const QString k = QString(PerScreenKeys::OuterGap);
    return k;
}
const QString& kOuterGapBottom()
{
    static const QString k = QString(PerScreenKeys::OuterGapBottom);
    return k;
}
const QString& kOuterGapLeft()
{
    static const QString k = QString(PerScreenKeys::OuterGapLeft);
    return k;
}
const QString& kOuterGapRight()
{
    static const QString k = QString(PerScreenKeys::OuterGapRight);
    return k;
}
const QString& kOuterGapTop()
{
    static const QString k = QString(PerScreenKeys::OuterGapTop);
    return k;
}
const QString& kOverflowBehavior()
{
    static const QString k = QString(PerScreenKeys::OverflowBehavior);
    return k;
}
const QString& kRespectMinimumSize()
{
    static const QString k = QString(PerScreenKeys::RespectMinimumSize);
    return k;
}
const QString& kSmartGaps()
{
    static const QString k = QString(PerScreenKeys::SmartGaps);
    return k;
}
const QString& kSingleWindowAspect()
{
    static const QString k = QString(PerScreenKeys::SingleWindowAspect);
    return k;
}
const QString& kSplitRatioStep()
{
    static const QString k = QString(PerScreenKeys::SplitRatioStep);
    return k;
}
} // namespace

PerScreenConfigResolver::PerScreenConfigResolver(AutotileEngine* engine)
    : m_engine(engine)
{
}

// ═══════════════════════════════════════════════════════════════════════════════
// Per-screen override storage
// ═══════════════════════════════════════════════════════════════════════════════

void PerScreenConfigResolver::applyPerScreenConfig(const QString& screenId, const QVariantMap& overrides)
{
    if (screenId.isEmpty()) {
        return;
    }

    if (overrides.isEmpty()) {
        clearPerScreenConfig(screenId);
        return;
    }

    // Store overrides so effective*() helpers and connectToSettings handlers
    // can resolve per-screen values and skip screens with overrides.
    m_perScreenOverrides[screenId] = overrides;
    overridesChanged(screenId);

    // The remaining overrides are NOT written to the state here — they are
    // resolved at retile time via effective*() helpers in recalculateLayout():
    // gaps (InnerGap, OuterGap, SmartGaps), SingleWindowAspect,
    // RespectMinimumSize, MaxWindows, InsertPosition, OverflowBehavior, and
    // CustomParams. Only SplitRatio and
    // MasterCount are stateful (handled above), which is why only those two need
    // an explicit revert-on-removal.

    // Schedule a deferred retile so the new config takes effect. Deferred (not
    // immediate) to coalesce with other pending retiles — e.g., when applyEntry()
    // triggers both updateEngineScreens() → applyPerScreenConfig() and
    // setAlgorithm() → scheduleRetileForScreen(), a single retile fires with
    // all state consistent, avoiding the double-D-Bus-signal problem that caused
    // stagger generation conflicts and window overlap during algorithm switches.
    if (m_engine->isAutotileScreen(screenId)) {
        m_engine->scheduleRetileForScreen(screenId);
    }

    qCDebug(PhosphorTileEngine::lcTileEngine)
        << "Applied per-screen config for" << screenId << "keys:" << overrides.keys();
}

void PerScreenConfigResolver::clearPerScreenConfig(const QString& screenId)
{
    if (!m_perScreenOverrides.remove(screenId)) {
        // The overrides can be gone since a toggle-off, with the state of another desktop still in memory.
        settleCurrentState(screenId);
        return;
    }
    overridesChanged(screenId);

    // Schedule deferred retile (same rationale as applyPerScreenConfig)
    if (m_engine->isAutotileScreen(screenId)) {
        m_engine->scheduleRetileForScreen(screenId);
    }

    qCDebug(PhosphorTileEngine::lcTileEngine) << "Cleared per-screen config for" << screenId;
}

QVariantMap PerScreenConfigResolver::perScreenOverrides(const QString& screenId) const
{
    return m_perScreenOverrides.value(screenId);
}

bool PerScreenConfigResolver::hasPerScreenOverride(const QString& screenId, const QString& key) const
{
    auto it = m_perScreenOverrides.constFind(screenId);
    return it != m_perScreenOverrides.constEnd() && it->contains(key);
}

void PerScreenConfigResolver::updatePerScreenOverride(const QString& screenId, const QString& key,
                                                      const QVariant& value)
{
    auto it = m_perScreenOverrides.find(screenId);
    if (it == m_perScreenOverrides.end()) {
        qCWarning(PhosphorTileEngine::lcTileEngine)
            << "updatePerScreenOverride: no override map for screen" << screenId << "- cannot update key" << key;
        return;
    }
    (*it)[key] = value;
    if (key == kAlgorithm()) {
        overridesChanged(screenId);
    }
}

void PerScreenConfigResolver::removeOverridesForScreen(const QString& screenId)
{
    m_perScreenOverrides.remove(screenId);
}

void PerScreenConfigResolver::removeOverridesMatching(const std::function<bool(const QString&)>& pred)
{
    m_perScreenOverrides.removeIf([&pred](const auto& entry) {
        return pred(entry.key());
    });
}

void PerScreenConfigResolver::renameScreen(const QString& oldId, const QString& newId)
{
    PhosphorEngine::renameScreenKeys(m_perScreenOverrides, oldId, newId);
}

QString PerScreenConfigResolver::algorithmIdFromMap(const QVariantMap& map, const QString& fallback)
{
    const QString id = map.value(kAlgorithm()).toString();
    return id.isEmpty() ? fallback : id;
}

PhosphorTiles::TuningSource PerScreenConfigResolver::tuningSource(const QString& screenId) const
{
    const QVariantMap overrides = m_perScreenOverrides.value(screenId);
    return {.algorithmId = algorithmIdFromMap(overrides, m_engine->m_algorithmId),
            .ownAlgorithm = !overrides.value(kAlgorithm()).toString().isEmpty(),
            .splitRatioOverride = splitRatioFromMap(overrides),
            .masterCountOverride = masterCountFromMap(overrides)};
}

void PerScreenConfigResolver::settleCurrentState(const QString& screenId)
{
    const PhosphorEngine::TilingStateKey key = m_engine->currentKeyForScreen(screenId);
    if (PhosphorTiles::TilingState* const state = m_engine->m_states.stateForKey(key)) {
        settleState(key, *state, tuningSource(screenId));
    }
}

void PerScreenConfigResolver::overridesChanged(const QString& screenId)
{
    settleCurrentState(screenId);
    // A screen that is toggled off has no state here, only what the toggle-off kept of it. That ends with the
    // algorithm that wrote it, also when the screen gets this algorithm back later.
    const PhosphorEngine::TilingStateKey key = m_engine->currentKeyForScreen(screenId);
    if (!m_engine->m_states.stateForKey(key)) {
        m_engine->settleStash(key, tuningSource(screenId));
    }
}

void PerScreenConfigResolver::seedState(PhosphorTiles::TilingState& state,
                                        const PhosphorTiles::TuningSource& source) const
{
    const AutotileEngine::AlgorithmTuning tuning = m_engine->tuningOfAlgorithm(source.algorithmId);
    state.setSplitRatio(source.splitRatioOverride.value_or(tuning.splitRatio));
    state.setMasterCount(source.masterCountOverride.value_or(tuning.masterCount));
    state.setTuningSource(source);
}

void PerScreenConfigResolver::settleState(const PhosphorEngine::TilingStateKey& key, PhosphorTiles::TilingState& state,
                                          const PhosphorTiles::TuningSource& now)
{
    const PhosphorTiles::TuningSource old = state.tuningSource();
    if (old == now) {
        return;
    }
    const bool switched = old.algorithmId != now.algorithmId;
    const AutotileEngine::AlgorithmTuning tuning = m_engine->tuningOfAlgorithm(now.algorithmId);
    const bool newRatio = switched || old.splitRatioOverride != now.splitRatioOverride;
    // An override that is gone leaves the value of the algorithm. The flag of the old value goes with it.
    if (newRatio) {
        state.setSplitRatio(now.splitRatioOverride.value_or(tuning.splitRatio));
        m_engine->m_userTunedSplitRatio.remove(key);
    }
    if (switched || old.masterCountOverride != now.masterCountOverride) {
        state.setMasterCount(now.masterCountOverride.value_or(tuning.masterCount));
        m_engine->m_userTunedMasterCount.remove(key);
    }
    state.setTuningSource(now);
    m_engine->settleStash(key, now);
    // A state that was never laid out has a split tree from windows that came out of view, with the old ratio. The user
    // resized nothing in it. A tree of a layout keeps what the user did there.
    const bool isStaleTree = newRatio && state.calculatedZones().isEmpty();
    const bool losesMemory = !m_engine->canShareSplitTree(old.algorithmId, now.algorithmId);
    if (losesMemory) {
        m_engine->noteSplitMemoryCleared(key);
    }
    if (isStaleTree || losesMemory) {
        state.clearSplitTree();
    }
    // The script state is private to the algorithm that wrote it. The retile that follows reads it.
    if (switched) {
        state.setScriptState({});
    }
}

void PerScreenConfigResolver::applyGlobalAlgorithmChange()
{
    for (const auto& [key, state] : m_engine->m_states.states().asKeyValueRange()) {
        if (state && !state->tuningSource().ownAlgorithm) {
            PhosphorTiles::TuningSource now = state->tuningSource();
            now.algorithmId = m_engine->m_algorithmId;
            settleState(key, *state, now);
        }
    }
}

// ═══════════════════════════════════════════════════════════════════════════════
// Effective per-screen values
// ═══════════════════════════════════════════════════════════════════════════════

std::optional<QVariant> PerScreenConfigResolver::perScreenOverride(const QString& screenId, const QString& key) const
{
    auto it = m_perScreenOverrides.constFind(screenId);
    if (it != m_perScreenOverrides.constEnd()) {
        auto git = it->constFind(key);
        if (git != it->constEnd()) {
            return *git;
        }
    }
    return std::nullopt;
}

namespace {
// Clamp a raw gap value to [MinGap, MaxGap]. The ceiling is tied to the
// snapping side by a static_assert in the daemon; the floor is a fixed 0 on
// both sides (snapping has no MinGap constant to tie against).
int clampGap(int v)
{
    return qBound(PhosphorTiles::AutotileDefaults::MinGap, v, PhosphorTiles::AutotileDefaults::MaxGap);
}
} // namespace

QVariantMap PerScreenConfigResolver::contextGapMap(const QString& screenId) const
{
    if (!m_contextGapProvider) {
        return {};
    }
    return m_contextGapProvider(screenId);
}

std::optional<int> PerScreenConfigResolver::contextGapFromMap(const QVariantMap& ctx, QLatin1String key)
{
    return PhosphorEngine::GapResolution::gapFromOverrideMap(ctx, key, clampGap);
}

std::optional<::PhosphorLayout::EdgeGaps> PerScreenConfigResolver::contextOuterGapsFromMap(const QVariantMap& ctx) const
{
    // Resolve the per-context (window-rule) outer-gap override as ONE atomic
    // layer via the shared PhosphorEngine::GapResolution (the snapping
    // pipeline's resolveOuterGapsFromMap in src/core/geometryutils.cpp calls
    // the same helper): per-side values are honored only when the rule set
    // UsePerSideOuterGap, and if the layer yields any outer gap it wins
    // wholesale — no per-key blending with the static per-screen layer below.
    // Autotile clamps every map-sourced value; missing sides fall back to the
    // layer's own uniform OuterGap, else the global config.
    return PhosphorEngine::GapResolution::outerGapsFromOverrideMap(ctx, m_engine->config()->outerGap, clampGap);
}

int PerScreenConfigResolver::innerGapFromMap(const QString& screenId, const QVariantMap& ctx) const
{
    if (auto c = contextGapFromMap(ctx, PerScreenKeys::InnerGap))
        return *c;
    if (auto v = perScreenOverride(screenId, kInnerGap()))
        return clampGap(v->toInt());
    return m_engine->config()->innerGap;
}

int PerScreenConfigResolver::effectiveInnerGap(const QString& screenId) const
{
    return innerGapFromMap(screenId, contextGapMap(screenId));
}

PerScreenConfigResolver::EffectiveGaps PerScreenConfigResolver::effectiveGaps(const QString& screenId) const
{
    // ONE context resolve for both keys. The two public entry points each ran
    // their own, so recalculateLayout — which needs both — drove the daemon's
    // LayoutRegistry::resolveContextGaps twice per screen per retile, exactly
    // what this header's own note tells callers of more than one key to avoid.
    const QVariantMap ctx = contextGapMap(screenId);
    return EffectiveGaps{innerGapFromMap(screenId, ctx), outerGapsFromMap(screenId, ctx)};
}

int PerScreenConfigResolver::outerGapBase(const QString& screenId, const QVariantMap& ctx) const
{
    if (auto c = contextGapFromMap(ctx, PerScreenKeys::OuterGap))
        return *c;
    if (auto v = perScreenOverride(screenId, kOuterGap()))
        return clampGap(v->toInt());
    return m_engine->config()->outerGap;
}

::PhosphorLayout::EdgeGaps PerScreenConfigResolver::effectiveOuterGaps(const QString& screenId) const
{
    // Resolve the context layer ONCE: the provider runs a full
    // LayoutRegistry::resolveContextGaps on every call, and both the atomic
    // context layer and the per-side base below consult it. Callers needing
    // the inner gap too should use effectiveGaps(), which shares one resolve.
    return outerGapsFromMap(screenId, contextGapMap(screenId));
}

::PhosphorLayout::EdgeGaps PerScreenConfigResolver::outerGapsFromMap(const QString& screenId,
                                                                     const QVariantMap& ctx) const
{
    // Highest precedence: the per-context override, resolved as one atomic layer.
    if (auto ctxGaps = contextOuterGapsFromMap(ctx))
        return *ctxGaps;

    // Per-screen per-side overrides next.
    auto topOv = perScreenOverride(screenId, kOuterGapTop());
    auto bottomOv = perScreenOverride(screenId, kOuterGapBottom());
    auto leftOv = perScreenOverride(screenId, kOuterGapLeft());
    auto rightOv = perScreenOverride(screenId, kOuterGapRight());

    // If any per-screen per-side override exists, build from those
    if (topOv || bottomOv || leftOv || rightOv) {
        // Use the uniform gap as base, then per-side overrides on top
        const int base = outerGapBase(screenId, ctx);
        return ::PhosphorLayout::EdgeGaps{
            topOv ? clampGap(topOv->toInt()) : base, bottomOv ? clampGap(bottomOv->toInt()) : base,
            leftOv ? clampGap(leftOv->toInt()) : base, rightOv ? clampGap(rightOv->toInt()) : base};
    }

    // Check per-screen uniform outer gap
    if (auto v = perScreenOverride(screenId, kOuterGap())) {
        return ::PhosphorLayout::EdgeGaps::uniform(clampGap(v->toInt()));
    }

    // Fall back to global config
    const AutotileConfig* cfg = m_engine->config();
    if (cfg->usePerSideOuterGap) {
        return ::PhosphorLayout::EdgeGaps{cfg->outerGapTop, cfg->outerGapBottom, cfg->outerGapLeft, cfg->outerGapRight};
    }
    return ::PhosphorLayout::EdgeGaps::uniform(cfg->outerGap);
}

bool PerScreenConfigResolver::effectiveSmartGaps(const QString& screenId) const
{
    if (auto v = perScreenOverride(screenId, kSmartGaps()))
        return v->toBool();
    return m_engine->config()->smartGaps;
}

PhosphorTiles::AutotileSingleWindowAspect
PerScreenConfigResolver::effectiveSingleWindowAspect(const QString& screenId) const
{
    // Per-screen override → global config, clamped like the other enum keys.
    if (auto v = perScreenOverride(screenId, kSingleWindowAspect())) {
        const int clamped =
            qBound(PhosphorTiles::MinSingleWindowAspect, v->toInt(), PhosphorTiles::MaxSingleWindowAspect);
        return static_cast<PhosphorTiles::AutotileSingleWindowAspect>(clamped);
    }
    return m_engine->config()->singleWindowAspect;
}

QVariantMap PerScreenConfigResolver::effectiveCustomParamsOverride(const QString& screenId) const
{
    if (auto v = perScreenOverride(screenId, kCustomParams())) {
        return v->toMap();
    }
    return {};
}

PhosphorTiles::AutotileOverflowBehavior
PerScreenConfigResolver::effectiveOverflowBehavior(const QString& screenId) const
{
    // Per-screen override (config store OR a folded-in context rule) → global config.
    if (auto v = perScreenOverride(screenId, kOverflowBehavior())) {
        const int raw = v->toInt();
        if (raw >= PhosphorTiles::AutotileDefaults::MinOverflowBehavior
            && raw <= PhosphorTiles::AutotileDefaults::MaxOverflowBehavior) {
            return static_cast<PhosphorTiles::AutotileOverflowBehavior>(raw);
        }
        return PhosphorTiles::AutotileOverflowBehavior::Float;
    }
    return m_engine->config()->overflowBehavior;
}

PhosphorTiles::AutotileInsertPosition PerScreenConfigResolver::effectiveInsertPosition(const QString& screenId) const
{
    // Per-screen override (config store OR a folded-in tiling rule) → global config.
    // The stored value is the enum's underlying int, clamped to the valid range.
    if (auto v = perScreenOverride(screenId, kInsertPosition())) {
        const int clamped = qBound(PhosphorTiles::AutotileDefaults::MinInsertPosition, v->toInt(),
                                   PhosphorTiles::AutotileDefaults::MaxInsertPosition);
        return static_cast<PhosphorTiles::AutotileInsertPosition>(clamped);
    }
    return m_engine->config()->insertPosition;
}

bool PerScreenConfigResolver::effectiveRespectMinimumSize(const QString& screenId) const
{
    if (auto v = perScreenOverride(screenId, kRespectMinimumSize()))
        return v->toBool();
    return m_engine->config()->respectMinimumSize;
}

int PerScreenConfigResolver::effectiveMaxWindows(const QString& screenId) const
{
    // 1. Explicit per-screen MaxWindows override — highest priority. Wins even
    //    over global Unlimited mode so users can clamp individual screens
    //    (e.g. keep a secondary monitor at maxWindows=3 while the primary
    //    runs unlimited).
    if (auto v = perScreenOverride(screenId, kMaxWindows()))
        return qBound(PhosphorTiles::AutotileDefaults::MinMaxWindows, v->toInt(),
                      PhosphorTiles::AutotileDefaults::MaxMaxWindows);

    // 2. Unlimited: Krohnkite-style "no cap". Per-screen (a context
    //    SetOverflowBehavior rule or per-screen config override else global). The
    //    sentinel (PhosphorTiles::AutotileDefaults::UnlimitedMaxWindowsSentinel) is
    //    passed to std::min in recalculateLayout, making the clamp idempotent. Also
    //    opens onWindowAdded's gate (tiledWindowCount >= maxWin is never true).
    if (effectiveOverflowBehavior(screenId) == PhosphorTiles::AutotileOverflowBehavior::Unlimited) {
        return PhosphorTiles::AutotileDefaults::UnlimitedMaxWindowsSentinel;
    }

    // 3. When the per-screen algorithm differs from the global algorithm,
    //    the global m_config->maxWindows may be for the WRONG algorithm.
    //    E.g. global=master-stack(maxWindows=4) but per-screen=bsp(default=5).
    //    Use the per-screen algorithm's default — but only if the user hasn't
    //    explicitly customized global maxWindows away from the global algo's default.
    const QString screenAlgo = effectiveAlgorithmId(screenId);
    if (screenAlgo != m_engine->m_algorithmId) {
        // The user's saved per-algorithm tuning is the most specific answer for
        // a screen pinned to its own algorithm — more specific than either the
        // global maxWindows (which belongs to the global algorithm) or the
        // screen algorithm's built-in default. Without this, a screen whose
        // layout algorithm differed from the global one was silently capped at
        // the built-in default no matter what the user saved for it.
        if (const auto saved = m_engine->savedMaxWindowsForAlgorithm(screenAlgo)) {
            return qBound(PhosphorTiles::AutotileDefaults::MinMaxWindows, *saved,
                          PhosphorTiles::AutotileDefaults::MaxMaxWindows);
        }
        // Registry guarded locally (AutotileEngine's ctor asserts nothing). With
        // no registry both lookups yield null, so this falls to the warning below
        // and returns the global maxWindows — the same outcome as an unknown id.
        auto* registry = m_engine->algorithmRegistry();
        auto* screenAlgoPtr = registry ? registry->algorithm(screenAlgo) : nullptr;
        auto* globalAlgoPtr = registry ? registry->algorithm(m_engine->m_algorithmId) : nullptr;
        if (screenAlgoPtr) {
            // Only override with per-screen default if global is still at its algo's default
            if (!globalAlgoPtr || m_engine->config()->maxWindows == globalAlgoPtr->defaultMaxWindows()) {
                return screenAlgoPtr->defaultMaxWindows();
            }
            // User explicitly customized global maxWindows — honor it
            return m_engine->config()->maxWindows;
        }
        qCWarning(PhosphorTileEngine::lcTileEngine)
            << "effectiveMaxWindows: unknown per-screen algorithm" << screenAlgo << "for screen" << screenId
            << "- falling back to global maxWindows";
    }

    // 4. Same algorithm globally and per-screen — use the global setting
    return m_engine->config()->maxWindows;
}

qreal PerScreenConfigResolver::effectiveSplitRatioStep(const QString& screenId) const
{
    if (auto v = perScreenOverride(screenId, kSplitRatioStep()))
        return qBound(PhosphorTiles::AutotileDefaults::MinSplitRatioStep, v->toDouble(),
                      PhosphorTiles::AutotileDefaults::MaxSplitRatioStep);
    return m_engine->config()->splitRatioStep;
}

QString PerScreenConfigResolver::effectiveAlgorithmId(const QString& screenId) const
{
    // An override storing an empty id names no algorithm — treat it as absent
    // rather than returning "", which reads as "differs from the global id" and
    // sends effectiveMaxWindows down its unknown-algorithm warning arm on every
    // call for the same global fallback it would reach anyway. Shared with the
    // wipe's own resolution via algorithmIdFromMap so the two cannot disagree:
    // when they did, an empty stored id made the wipe clear a live bag on a
    // change no other reader could see, while the stash tag saw none and handed
    // its bag straight back.
    return algorithmIdFromMap(m_perScreenOverrides.value(screenId), m_engine->m_algorithmId);
}

PhosphorTiles::TilingAlgorithm* PerScreenConfigResolver::effectiveAlgorithm(const QString& screenId) const
{
    // Registry guarded locally (AutotileEngine's ctor asserts nothing); null
    // registry resolves to no algorithm, same as an unknown id.
    auto* registry = m_engine->algorithmRegistry();
    return registry ? registry->algorithm(effectiveAlgorithmId(screenId)) : nullptr;
}

} // namespace PhosphorTileEngine
