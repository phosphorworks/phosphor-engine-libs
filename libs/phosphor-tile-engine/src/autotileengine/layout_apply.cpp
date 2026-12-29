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
#include <PhosphorTiles/TilingStateStore.h>
#include <PhosphorTiles/SplitTree.h>
#include <PhosphorEngine/PerScreenKeys.h>
#include <PhosphorTiles/AutotileConstants.h>
#include <PhosphorTiles/SingleWindowAspect.h>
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
#include <QDataStream>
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
#include <cstdint>
#include <utility>

namespace PhosphorTileEngine {

namespace {

/// True when every zone is at least as large as its window's minimum size on
/// both axes. A window with no minimum on an axis still needs a tile there:
/// the min-size pass can squeeze its zone down to nothing to give room to the
/// others. So each zone also keeps the geometry floor
/// (PhosphorGeometry::GeometryDefaults::MinRectSizePx), or the size of the
/// algorithm's zone (@p algorithmZones) where that is smaller. Entries past
/// the shorter of the vectors are not checked.
bool zonesHoldMinSizes(const QVector<QRect>& zones, const QVector<QRect>& algorithmZones,
                       const QVector<QSize>& minSizes)
{
    const qsizetype n = std::min({zones.size(), algorithmZones.size(), minSizes.size()});
    constexpr int floor = PhosphorGeometry::GeometryDefaults::MinRectSizePx;
    for (qsizetype i = 0; i < n; ++i) {
        const int needW = std::max(minSizes[i].width(), std::min(floor, algorithmZones[i].width()));
        const int needH = std::max(minSizes[i].height(), std::min(floor, algorithmZones[i].height()));
        if (zones[i].width() < needW || zones[i].height() < needH) {
            return false;
        }
    }
    return true;
}

} // namespace

bool AutotileEngine::recalculateLayout(const QString& screenId)
{
    if (screenId.isEmpty()) {
        qCWarning(PhosphorTileEngine::lcTileEngine) << "AutotileEngine::recalculateLayout: empty screen name";
        return false;
    }

    PhosphorTiles::TilingState* state = tilingStateForScreen(screenId);
    if (!state) {
        return false;
    }

    PhosphorTiles::TilingAlgorithm* algo = effectiveAlgorithm(screenId);
    if (!algo) {
        qCWarning(PhosphorTileEngine::lcTileEngine) << "AutotileEngine::recalculateLayout: no algorithm set";
        return false;
    }

    const int tiledCount = state->tiledWindowCount();
    if (tiledCount == 0) {
        state->setCalculatedZones({}); // Clear zones when no windows
        // A window can come while the desktop is out of view.
        state->setLayoutSettings(layoutSettingsFor(screenId));
        return true; // Successfully computed (empty) layout
    }

    const QRect screen = screenGeometry(screenId);
    if (!screen.isValid()) {
        qCWarning(PhosphorTileEngine::lcTileEngine)
            << "AutotileEngine::recalculateLayout: invalid screen geometry for" << screenId;
        return false;
    }

    const PhosphorTiles::LayoutSettings settings = layoutSettingsFor(screenId);

    // Before the algorithm gets a chance to build a fresh tree: a toggle-off
    // rescued the old one, and prepareTilingState would otherwise replace the
    // user's manual splits with uniform defaults. Runs here rather than at state
    // creation because it needs the re-added windows to check against, and no-ops
    // unless the tree still matches them.
    const TilingStateKey key = currentKeyForScreen(screenId);
    restoreStashedSplitTree(key, state, algo);

    // Cap to user's max windows setting — excess windows are not tiled.
    // Also cap at MaxZones: every scripted-algorithm zone path caps its output
    // there, so the engine and algorithm must agree on that ceiling (relevant
    // under Unlimited overflow, where effectiveMaxWindows returns a huge
    // sentinel). Without it, >MaxZones tiled windows would fail the
    // zones.size() == windowCount check on every retile.
    // The minimum sizes can lower it further (the min-aware loop of calculateLayout).
    const int cappedCount = std::min({tiledCount, settings.maxWindows, PhosphorTiles::AutotileDefaults::MaxZones});
    const std::optional<int> windowCount =
        calculateLayout(*state, screen, settings, cappedCount, dragHeldWindow(screenId));
    if (!windowCount) {
        return false;
    }
    state->setLayoutSettings(settings);

    // Remember the count the minimums allow, so overflow recovery does not
    // return a window that cannot fit (see m_minFitCaps).
    // A recalc after the overflow tiles every window the state still holds
    // tiled, so it keeps the cap while the inputs stay the same.
    const auto capIt = m_minFitCaps.find(key);
    const MinFitSettings fit = minFitSettings(screen, settings);
    const bool overflowed = fit.enforcesMinSizes && *windowCount < cappedCount;
    if (overflowed || (capIt != m_minFitCaps.end() && fit.enforcesMinSizes)) {
        QByteArray inputs = minFitInputs(key, *state, fit);
        if (overflowed) {
            m_minFitCaps.insert(key, MinFitCap{*windowCount, std::move(inputs)});
        } else if (capIt->inputs != inputs) {
            m_minFitCaps.erase(capIt);
        }
    } else if (capIt != m_minFitCaps.end()) {
        // The min-size pass is off: nothing overflows for the minimums.
        m_minFitCaps.erase(capIt);
    }
    return true;
}

PhosphorTiles::LayoutSettings AutotileEngine::layoutSettingsFor(const QString& screenId) const
{
    PhosphorTiles::LayoutSettings settings;
    settings.algorithmId = effectiveAlgorithmId(screenId);
    // Resolve custom params for this algorithm from saved settings and rule
    // overrides, filtering out stale params that the algorithm no longer declares.
    settings.customParams = resolveAlgorithmCustomParams(screenId, settings.algorithmId, effectiveAlgorithm(screenId),
                                                         m_config.get(), m_configResolver.get());
    // One resolve for both keys: the two single-key accessors each run a full
    // LayoutRegistry::resolveContextGaps through the provider, so calling them
    // in sequence cost two per screen per retile.
    const PerScreenConfigResolver::EffectiveGaps gaps = m_configResolver->effectiveGaps(screenId);
    settings.innerGap = gaps.inner;
    settings.outerGaps = gaps.outer;
    settings.smartGaps = effectiveSmartGaps(screenId);
    settings.respectMinimumSize = effectiveRespectMinimumSize(screenId);
    settings.singleWindowAspect = effectiveSingleWindowAspect(screenId);
    settings.maxWindows = effectiveMaxWindows(screenId);
    return settings;
}

std::optional<int> AutotileEngine::calculateLayout(PhosphorTiles::TilingState& tilingState, const QRect& screen,
                                                   const PhosphorTiles::LayoutSettings& settings, int cappedCount,
                                                   const QString& held)
{
    auto* const registry = algorithmRegistry();
    PhosphorTiles::TilingAlgorithm* const algo = registry ? registry->algorithm(settings.algorithmId) : nullptr;
    if (!algo || cappedCount < 1) {
        return std::nullopt;
    }
    PhosphorTiles::TilingState* const state = &tilingState;
    const QString screenId = state->screenId();
    const int tiledCount = state->tiledWindowCount();
    int windowCount = cappedCount;

    qCDebug(PhosphorTileEngine::lcTileEngine)
        << "calculateLayout: screen=" << screenId << "geometry=" << screen << "windows=" << windowCount
        << "algo=" << settings.algorithmId << "splitRatio=" << state->splitRatio();

    // Canonical per-window minimum sizes (logical pixels — same units as zone/
    // screen geometry; do not divide by devicePixelRatio or we under-report).
    // Always populated regardless of effectiveRespectMinimumSize: KWin enforces
    // min sizes whether the user opted in or not, so the bounds clamp below
    // must run unconditionally. The flag only gates whether the *algorithm*
    // sees them (and therefore whether enforceMinSizes runs).
    //
    // A lambda, because the drag-held window can move in the order below,
    // and the minimums follow the order.
    const PhosphorTiles::TilingStateStore& store = state->store();
    const bool respectMin = settings.respectMinimumSize;
    QVector<QSize> windowMinSizes;
    QVector<QSize> minSizes;
    const auto collectMinSizes = [&]() {
        windowMinSizes = QVector<QSize>(cappedCount, QSize(0, 0));
        if (!m_windowMinSizes.isEmpty()) {
            int tiledIdx = 0;
            for (const uint32_t slot : store.orderSlots()) {
                if (store.isSlotFloating(slot)) {
                    continue;
                }
                if (tiledIdx >= cappedCount) {
                    break;
                }
                const auto it = m_windowMinSizes.constFind(store.slotWindowId(slot));
                if (it != m_windowMinSizes.constEnd()) {
                    windowMinSizes[tiledIdx] = *it;
                }
                ++tiledIdx;
            }
        }
        minSizes = respectMin ? windowMinSizes : QVector<QSize>{};
        if (respectMin && Q_UNLIKELY(PhosphorTileEngine::lcTileEngine().isDebugEnabled())) {
            int tiledIdx = 0;
            for (const uint32_t slot : store.orderSlots()) {
                if (store.isSlotFloating(slot)) {
                    continue;
                }
                if (tiledIdx >= cappedCount) {
                    break;
                }
                if (windowMinSizes[tiledIdx].width() > 0 || windowMinSizes[tiledIdx].height() > 0) {
                    qCDebug(PhosphorTileEngine::lcTileEngine)
                        << "  minSize[" << tiledIdx << "]:" << store.slotWindowId(slot) << "="
                        << windowMinSizes[tiledIdx];
                }
                ++tiledIdx;
            }
        }
    };
    collectMinSizes();

    // Build screen metadata for orientation-aware algorithms
    const PhosphorTiles::TilingScreenInfo screenInfo = buildTilingScreenInfo(screenId, m_screenManager);

    // The orientation the split tree takes its root axis from, and that
    // ctx.portrait and the hooks' HookState.portrait report. From the same
    // screen rect the layout fills, before any tree is built below.
    state->setScreenPortrait(screen.height() > screen.width());

    // Let memory-based algorithms prepare their state (e.g., lazily create a PhosphorTiles::SplitTree)
    // before calculateZones(). Virtual dispatch avoids concrete type casts here.
    algo->prepareTilingState(state);

    // Previous applied zones, exposed to scripts as ctx.currentGeometries.
    // Captured before the algorithm runs (state->calculatedZones() is not
    // overwritten until setCalculatedZones below), so it is the prior layout.
    const QVector<QRect> currentGeometries = state->calculatedZones();

    const bool debugEnabled = Q_UNLIKELY(PhosphorTileEngine::lcTileEngine().isDebugEnabled());
    const bool enforcesMinSizes = respectMin && algo->supportsMinSizes() && !algo->producesOverlappingZones();
    const PerScreenConfigResolver::EffectiveGaps resolvedGaps{settings.innerGap, settings.outerGaps};

    // One layout of the first @p count tiled windows: the algorithm's zones,
    // then the min-size pass. False when the algorithm returns a wrong zone
    // count. A @p probe is a smaller count that the min-aware loop tries, and
    // a probe that fails is expected for an algorithm that lays out a fixed
    // set of windows, so it logs no warning.
    // @p algorithmZones, when given, receives the algorithm's zones before
    // the min-size pass.
    const auto layoutWindows = [&](int count, QVector<QRect>& zones, bool probe,
                                   QVector<QRect>* algorithmZones = nullptr) -> bool {
        // Calculate zone geometries using the algorithm, with gap-aware zones.
        // Algorithms apply gaps directly using their topology knowledge, eliminating
        // the fragile post-processing step that previously guessed adjacency.
        // Per count: smart gaps drop the gaps of a lone window, which the
        // min-aware loop below can reach.
        const bool skipGaps = settings.smartGaps && count == 1;
        const auto gaps =
            skipGaps ? PerScreenConfigResolver::EffectiveGaps{0, ::PhosphorLayout::EdgeGaps::uniform(0)} : resolvedGaps;
        const int innerGap = gaps.inner;
        const ::PhosphorLayout::EdgeGaps outerGaps = gaps.outer;

        const QVector<QSize> countMinSizes = respectMin ? minSizes.mid(0, count) : QVector<QSize>{};

        // Build per-window metadata for algorithm context. Live class lookup
        // via currentAppIdFor so scripted algorithms see the CURRENT app class
        // rather than a first-seen string baked into the instance id.
        int focusedIndex = -1;
        QVector<PhosphorTiles::WindowInfo> windowInfos = PhosphorTiles::buildWindowInfos(
            state, count,
            [this](const QString& wid) {
                return currentAppIdFor(wid);
            },
            focusedIndex);

        // Pass minSizes to algorithm so it can incorporate them directly into zone
        // calculations using its topology knowledge (split tree, column structure, etc.)
        PhosphorTiles::TilingParams tilingParams;
        tilingParams.windowCount = count;
        tilingParams.screenGeometry = screen;
        tilingParams.state = state;
        tilingParams.innerGap = innerGap;
        tilingParams.outerGaps = outerGaps;
        tilingParams.minSizes = countMinSizes;
        tilingParams.windowInfos = windowInfos;
        tilingParams.focusedIndex = focusedIndex;
        tilingParams.screenInfo = screenInfo;
        tilingParams.customParams = settings.customParams;
        tilingParams.currentGeometries = currentGeometries;
        zones = algo->calculateZones(tilingParams);

        if (probe) {
            qCDebug(PhosphorTileEngine::lcTileEngine)
                << "recalculateLayout: screen=" << screenId << "probe windowCount=" << count << "zones=" << zones;
        } else {
            qCInfo(PhosphorTileEngine::lcTileEngine)
                << "recalculateLayout: screen=" << screenId << "tiledCount=" << tiledCount << "windowCount=" << count
                << "splitRatio=" << state->splitRatio() << "zones=" << zones;
        }

        // Validate algorithm returned correct number of zones
        if (zones.size() != count) {
            if (probe) {
                qCDebug(PhosphorTileEngine::lcTileEngine) << "recalculateLayout: algorithm returned" << zones.size()
                                                          << "zones for a probe of" << count << "windows";
            } else {
                qCWarning(PhosphorTileEngine::lcTileEngine) << "AutotileEngine::recalculateLayout: algorithm returned"
                                                            << zones.size() << "zones for" << count << "windows";
            }
            return false;
        }

        // A lone window the host laid out (the algorithm does not declare
        // supportsSingleWindow, so LuauTileAlgorithm returned the whole area) takes
        // the screen's single-window shape: at most 16:9 or 21:9 at full height,
        // centered, on an area wider than that. An algorithm that lays out its own
        // lone window keeps its rect. Ahead of the min-size pass, so a window whose
        // minimum is wider than the shape still grows to it.
        if (count == 1 && !algo->supportsSingleWindow()) {
            zones[0] = PhosphorTiles::fitSingleWindow(zones[0], settings.singleWindowAspect);
        }

        // Lightweight safety net: the algorithm handles min sizes directly, but
        // enforceMinSizes catches any residual deficits from rounding or
        // edge cases the algorithm couldn't fully solve (e.g., unsatisfiable
        // constraints).
        //
        // Two opt-outs, and both are the algorithm's own declaration:
        //   - producesOverlappingZones() (Monocle, Cascade, Stair, Deck, Paper,
        //     Spread, horizontal-deck and any future opt-in): zones intentionally
        //     overlap and the implicit removeRectOverlaps inside enforceMinSizes
        //     would destroy the intended layout. These take the grow-in-place
        //     else-branch below instead: no stealing, no overlap removal, just
        //     each zone grown to the min size KWin enforces anyway.
        //   - !supportsMinSizes(): the algorithm says min sizes are not a concept
        //     it works in. Running the pass anyway would apply the very treatment
        //     the flag opts out of, and would silently overrule a shipped script.
        //     Two bundled algorithms declare it: tatami and cluster (theater and
        //     floating-center used to, until their scripts grew min-size handling
        //     and rejoined this pass). Both resolve producesOverlappingZones to
        //     false, so before this gate they were min-size corrected despite
        //     opting out.
        //
        // countMinSizes is populated iff respectMin (see above). count is
        // tiledCount (>= 1 past the early return at the top) capped by
        // effectiveMaxWindows, by MaxZones and by the min-aware loop, which
        // never goes below 1. Every source feeding the effectiveMaxWindows cap
        // is clamped to MinMaxWindows or above (the settings-schema validator on
        // the global setting, perAlgoFromVariantMap on per-algorithm entries,
        // AutotileConfig::fromJson, the algorithms' defaultMaxWindows, the
        // qBound on the per-screen MaxWindows override in
        // PerScreenConfigResolver::effectiveMaxWindows, and the Unlimited
        // sentinel), and MaxZones is well above 1, so a zero count is not
        // reachable here. It is a pure backstop anyway: a zero count yields
        // empty zones, which pass the equality check above and leave this
        // block a no-op.
        if (enforcesMinSizes) {
            const int threshold =
                (skipGaps ? resolvedGaps.inner : innerGap) + PhosphorTiles::AutotileDefaults::GapEdgeThresholdPx;
            QVector<QRect> preEnforceZones;
            if (debugEnabled) {
                preEnforceZones = zones;
            }
            if (algorithmZones) {
                *algorithmZones = zones;
            }
            PhosphorGeometry::enforceMinSizes(zones, countMinSizes, threshold, innerGap);
            if (debugEnabled && zones != preEnforceZones) {
                qCDebug(PhosphorTileEngine::lcTileEngine) << "enforceMinSizes: zones adjusted"
                                                          << "before=" << preEnforceZones << "after=" << zones;
            }
        } else if (respectMin && algo->supportsMinSizes() && algo->producesOverlappingZones()) {
            // Overlap layouts skip enforceMinSizes (its removeRectOverlaps would
            // destroy the intended stack), but the compositor still forces every
            // window up to its declared min size. Grow each undersized zone in
            // place so the emitted rect matches what KWin will produce anyway —
            // otherwise the engine's model (centering targets, drag-insert hit
            // tests, lastManagedRect comparisons) disagrees with the real frame.
            // Position is untouched here; clampZonesToScreen below shifts a grown
            // zone back on-screen, which for edge-anchored peeks (deck cards
            // flush against the screen edge) is exactly "grow toward the
            // interior, keep the anchored edge".
            for (int i = 0; i < zones.size() && i < countMinSizes.size(); ++i) {
                if (countMinSizes[i].width() > zones[i].width()) {
                    zones[i].setWidth(countMinSizes[i].width());
                }
                if (countMinSizes[i].height() > zones[i].height()) {
                    zones[i].setHeight(countMinSizes[i].height());
                }
            }
        }
        return true;
    };

    // Min-aware split, then overflow. When the minimum sizes of the tiled
    // windows do not all fit, enforceMinSizes can only squeeze every zone
    // below its minimum, and the compositor then holds each window at its
    // minimum, so the tiles overlap. Instead, the layout takes one window
    // fewer until the minimums fit, and applyTiling's overflow pass floats the
    // windows past the count, as it does for maxWindows. The windows that
    // overflow are the tail of the window order, as for maxWindows, so a
    // wide window at the front can push out two windows that would fit
    // together. That keeps the insert position the user chose, and recovery
    // returns the windows in the same order (OverflowManager::applyOverflow).
    // Retiles return them when room opens (retileScreen's recovery step,
    // capped by m_minFitCaps). The tiles never spill past the screen edge: a
    // tile there is out of reach on a screen that does not scroll, and its
    // center can cross to an adjacent output, which moves the window off this
    // screen (see the bounds clamp below).
    //
    // Only where enforceMinSizes runs: overlap layouts and algorithms without
    // min-size support take no min-size reflow at all, and one window never
    // overflows (no smaller layout exists). An algorithm that cannot lay out
    // fewer windows than the state tiles (its zone count does not follow
    // windowCount) keeps the last layout it gave, squeezed as before.
    //
    // A count whose minimum areas add up to more than the screen cannot fit
    // in any layout, so the loop skips it without running the algorithm. The
    // sums of the widths or the heights alone prove nothing: a grid holds
    // more width than the screen has, row by row.
    //
    // A minimum larger than the area inside the outer gaps fits in no layout.
    // The fit check clamps each minimum to that area, so such a window takes
    // what the area gives (the compositor holds it at its minimum) and does
    // not push the windows behind it out.
    const qint64 screenArea = static_cast<qint64>(screen.width()) * screen.height();
    const QRect gappedArea = screen.adjusted(resolvedGaps.outer.left, resolvedGaps.outer.top, -resolvedGaps.outer.right,
                                             -resolvedGaps.outer.bottom);
    QVector<QSize> fitMinSizes;
    QVector<qint64> minAreaPrefix;
    QVector<QRect> zones;
    QVector<QRect> algorithmZones;
    const auto settle = [&]() -> bool {
        windowCount = cappedCount;
        if (!layoutWindows(windowCount, zones, /*probe=*/false, &algorithmZones)) {
            return false;
        }
        if (!enforcesMinSizes) {
            return true;
        }
        fitMinSizes = minSizes;
        for (QSize& min : fitMinSizes) {
            min = min.boundedTo(gappedArea.size().expandedTo(QSize(1, 1)));
        }
        minAreaPrefix.resize(fitMinSizes.size() + 1);
        minAreaPrefix[0] = 0;
        for (qsizetype i = 0; i < fitMinSizes.size(); ++i) {
            minAreaPrefix[i + 1] = minAreaPrefix[i]
                + static_cast<qint64>(fitMinSizes[i].width()) * static_cast<qint64>(fitMinSizes[i].height());
        }
        while (windowCount > 1 && !zonesHoldMinSizes(zones, algorithmZones, fitMinSizes)) {
            int next = windowCount - 1;
            while (next > 1 && next < minAreaPrefix.size() && minAreaPrefix[next] > screenArea) {
                --next;
            }
            QVector<QRect> fewerZones;
            QVector<QRect> fewerAlgorithmZones;
            if (!layoutWindows(next, fewerZones, /*probe=*/true, &fewerAlgorithmZones)) {
                break;
            }
            qCDebug(PhosphorTileEngine::lcTileEngine) << "recalculateLayout: minimum sizes of" << windowCount
                                                      << "windows do not fit on" << screenId << "- tiling" << next;
            windowCount = next;
            zones = std::move(fewerZones);
            algorithmZones = std::move(fewerAlgorithmZones);
        }
        return true;
    };
    if (!settle()) {
        return std::nullopt;
    }

    // The window in the user's hand never overflows: a drag-insert preview
    // that the minimums push past the count would float the dragged window,
    // and the drop would then tile a window that the state holds floating.
    // It moves to the last tiled slot, so the window ahead of it gives way,
    // as the preview's maxWindows eviction does. Each pass lowers the count
    // or ends the loop, so it stops by one window at the latest.
    if (!held.isEmpty() && enforcesMinSizes) {
        while (windowCount < cappedCount) {
            const int heldIndex = state->tiledWindowIndex(held);
            if (heldIndex < windowCount || heldIndex >= cappedCount
                || !state->moveToTiledPosition(held, windowCount - 1)) {
                break;
            }
            if (m_dragInsertPreview && m_dragInsertPreview->windowId == held) {
                m_dragInsertPreview->lastInsertIndex = windowCount - 1;
            }
            algo->prepareTilingState(state);
            collectMinSizes();
            if (!settle()) {
                return std::nullopt;
            }
        }
    }

    windowMinSizes.resize(windowCount);

    // Bounds clamp: shift zone position so the effective window rect (after
    // the compositor enforces declared min sizes) stays inside the screen.
    // Without this, a zone narrower/shorter than the window's minSize lets
    // KWin grow the window past the screen edge — and if an adjacent monitor
    // is butted up to that edge, the window's center crosses into it, KWin
    // reassigns its output, and the autotile engine ejects the window.
    //
    // Runs unconditionally — the user's "respect minimum size" preference
    // controls whether the algorithm reflows around min sizes, but it does
    // NOT change KWin's compositor-side enforcement, so we always need this
    // safety net. Position-only; never grows or shrinks zones (size changes
    // are owned by enforceMinSizes, which is unsafe for any algorithm
    // where producesOverlappingZones() is true).
    //
    // Post-clamp zones may overlap. For overlap stacks (any algo with
    // producesOverlappingZones() true — Cascade, Stair, etc.) this is
    // intentional and a shift just changes the visible offset slightly. For
    // non-overlapping algorithms it can also occur when a window's min-size
    // pressure shifts a zone leftward/upward into its neighbor; we
    // deliberately do NOT re-run removeRectOverlaps because it splits the
    // overlap at the midpoint, moving the shifted zone back toward the edge
    // it was just clamped away from — exactly re-introducing the overflow we
    // just fixed.
    //
    // Most downstream consumers (applyTiling, geometry batch builders) index
    // calculatedZones by window position, so they're insensitive to overlap.
    // The one spatial consumer is computeDragInsertIndexAtPoint, which does
    // zones[i].contains(cursorPos) and returns the first hit. In the rare
    // overlap region produced by clamp shift, the lower-indexed zone wins —
    // an acceptable tie-break given (a) overlap area is bounded by the
    // min-size deficit (typically a few hundred pixels at most), (b) the
    // alternative is window ejection to an adjacent monitor, and (c) the
    // cascade/stair algorithms already exercised first-match-wins for years.
    QVector<QRect> preClampZones;
    if (debugEnabled) {
        preClampZones = zones;
    }
    PhosphorGeometry::clampZonesToScreen(zones, windowMinSizes, screen);
    if (debugEnabled && zones != preClampZones) {
        qCDebug(PhosphorTileEngine::lcTileEngine) << "clampZonesToScreen: zones adjusted"
                                                  << "before=" << preClampZones << "after=" << zones;
    }

    // Clamp zones to minimum 1x1 — algorithms or the constraint solver can
    // produce non-positive dimensions when minimum sizes exceed available space.
    for (QRect& zone : zones) {
        if (zone.width() < 1) {
            zone.setWidth(1);
        }
        if (zone.height() < 1) {
            zone.setHeight(1);
        }
    }

    // Store calculated zones in the state for later application
    state->setCalculatedZones(zones);
    return windowCount;
}

AutotileEngine::MinFitSettings AutotileEngine::minFitSettings(const QString& screenId) const
{
    return minFitSettings(screenGeometry(screenId), layoutSettingsFor(screenId));
}

AutotileEngine::MinFitSettings AutotileEngine::minFitSettings(const QRect& screen,
                                                              const PhosphorTiles::LayoutSettings& layout) const
{
    auto* const registry = algorithmRegistry();
    const PhosphorTiles::TilingAlgorithm* const algo = registry ? registry->algorithm(layout.algorithmId) : nullptr;
    MinFitSettings settings;
    settings.screen = screen;
    settings.algorithmId = layout.algorithmId;
    settings.customParams = layout.customParams;
    settings.innerGap = layout.innerGap;
    settings.outerTop = layout.outerGaps.top;
    settings.outerBottom = layout.outerGaps.bottom;
    settings.outerLeft = layout.outerGaps.left;
    settings.outerRight = layout.outerGaps.right;
    settings.smartGaps = layout.smartGaps;
    settings.enforcesMinSizes =
        layout.respectMinimumSize && algo && algo->supportsMinSizes() && !algo->producesOverlappingZones();
    settings.maxWindows = layout.maxWindows;
    return settings;
}

QByteArray AutotileEngine::minFitInputs(const TilingStateKey& key, const PhosphorTiles::TilingState& state,
                                        const MinFitSettings& settings) const
{
    QByteArray bytes;
    QDataStream out(&bytes, QIODevice::WriteOnly);
    out << settings.screen << settings.algorithmId << settings.customParams << settings.innerGap << settings.outerTop
        << settings.outerBottom << settings.outerLeft << settings.outerRight << settings.smartGaps
        << settings.enforcesMinSizes << settings.maxWindows << state.masterCount();
    const PhosphorTiles::TilingStateStore& store = state.store();
    for (const uint32_t slot : store.orderSlots()) {
        const QString& wid = store.slotWindowId(slot);
        if (store.isSlotFloating(slot) && !m_overflow.isOverflowIn(wid, key)) {
            continue;
        }
        out << wid << m_windowMinSizes.value(wid);
    }
    return bytes;
}

QString AutotileEngine::dragHeldWindow(const QString& screenId) const
{
    if (m_dragInsertPreview
        && PhosphorIdentity::VirtualScreenId::samePhysical(m_dragInsertPreview->targetScreenId, screenId)) {
        return m_dragInsertPreview->windowId;
    }
    return QString();
}

void AutotileEngine::dropMinFitCapsForScreen(const QString& screenId)
{
    m_minFitCaps.removeIf([&screenId](const auto& entry) {
        return entry.key().screenId == screenId;
    });
}

// ═══════════════════════════════════════════════════════════════════════════
// Drag-insert preview
// ═══════════════════════════════════════════════════════════════════════════

void AutotileEngine::applyTiling(const QString& screenId, const QStringList& recovered, QStringList* refloated)
{
    PhosphorTiles::TilingState* state = tilingStateForScreen(screenId);
    if (!state) {
        return;
    }

    // Drag-insert preview: skip emitting geometry for the dragged window so
    // KWin's interactive move isn't fought. Other windows still animate to
    // their new tile positions, producing the OrderingPage-style shift.
    // Three sources for the same skip: a live preview on this screen, a
    // cancel that is retiling while the interactive move is still running
    // (m_dragCancelFilterWindowId, set only inside
    // cancelDragInsertPreview(dragStillActive = true)), and the daemon-set
    // interactive-drag mark (m_interactiveDragWindow), which covers every
    // OTHER retile that lands during a drag — a deferred geometry-retry, a
    // neighbor opening or closing, an engine-internal preview self-cancel.
    // Neither the cancel filter nor the mark is screen-scoped — the window
    // is mid-drag on exactly one screen and its id cannot collide elsewhere.
    const bool previewOnScreen = m_dragInsertPreview
        && PhosphorIdentity::VirtualScreenId::samePhysical(m_dragInsertPreview->targetScreenId, screenId);
    const QString filteredWindowId = previewOnScreen ? m_dragInsertPreview->windowId : m_dragCancelFilterWindowId;
    const bool filterForPreview = !filteredWindowId.isEmpty();

    const PhosphorTiles::TilingStateStore& store = state->store();
    const int initialTiledCount = store.tiledWindowCount();
    const QVector<QRect> zones = store.calculatedZones();

    // zones.size() may be less than windows.size() when maxWindows caps the layout.
    // Only the first zones.size() windows receive tiled geometries; the rest are untouched.
    //
    // The overflow pass runs BEFORE the bails below, and never above the cap,
    // because it is the only thing enforcing maxWindows: nothing refuses an
    // over-cap window at insert time (onWindowAdded says why). A recalc that
    // produced no zones — a screen with no algorithm yet, or one whose retile
    // ran off a previous zone layout after the recalc failed — would otherwise
    // leave the whole over-cap set tiled until some later retile happened to
    // succeed.
    //
    // tileCount is min(cap, zones) rather than the zone count outright. zones
    // is whatever recalculateLayout last succeeded with, and retileScreen calls
    // applyTiling even when a recalc FAILS, so a stale vector can describe more
    // zones than the current cap allows — a cap lowered by a SetMaxWindows rule
    // followed by a failed recalc would otherwise keep the over-cap windows
    // tiled against a count nothing re-derives.
    const int overflowCap = std::min(effectiveMaxWindows(screenId), PhosphorTiles::AutotileDefaults::MaxZones);
    const int tileCount = zones.isEmpty() ? overflowCap : std::min(overflowCap, static_cast<int>(zones.size()));

    // Auto-float overflow windows that exceed maxWindows cap.
    // Daemon's windowFloatingChanged handler restores their pre-autotile geometry.
    // Batch: mutate state first, then collect signals for deferred emission.
    QStringList newlyOverflowed;
    if (initialTiledCount > tileCount) {
        const TilingStateKey currentKey = currentKeyForScreen(screenId);
        newlyOverflowed = m_overflow.applyOverflow(screenId, state->tiledWindows(), tileCount, currentKey);
        for (const QString& wid : std::as_const(newlyOverflowed)) {
            state->setFloating(wid, true);
            dropWaitingSplitShare(currentKey, wid);
        }
        // A window the caller's recovery step unfloated in this same pass,
        // and that still does not fit (its minimum size, most often), ends
        // the pass floating as it began it. Announcing the float would pair
        // with the caller's unfloat announcement and make the compositor move
        // the window on every retile.
        if (!recovered.isEmpty()) {
            newlyOverflowed.removeIf([&](const QString& wid) {
                if (!recovered.contains(wid)) {
                    return false;
                }
                if (refloated) {
                    refloated->append(wid);
                }
                return true;
            });
        }
    }

    // Anything the pass just floated still has to reach subscribers, or the
    // effect never restores its pre-tile geometry and the daemon's float mirror
    // drifts from this state. Shared by BOTH early returns below: the overflow
    // pass runs above them, so either one can leave a float unannounced.
    const auto announceFloatOnlyBatch = [&]() {
        if (newlyOverflowed.isEmpty()) {
            return;
        }
        QJsonArray floatOnly;
        for (const QString& wid : std::as_const(newlyOverflowed)) {
            QJsonObject obj;
            obj[QLatin1String("windowId")] = wid;
            obj[QLatin1String("floating")] = true;
            obj[QLatin1String("screenId")] = screenId;
            floatOnly.append(obj);
        }
        Q_EMIT windowsTiled(QString::fromUtf8(QJsonDocument(floatOnly).toJson(QJsonDocument::Compact)));
        Q_EMIT windowsBatchFloated(newlyOverflowed, screenId);
    };

    if (zones.isEmpty()) {
        qCDebug(PhosphorTileEngine::lcTileEngine)
            << "AutotileEngine::applyTiling: no zones calculated for screen" << screenId;
        announceFloatOnlyBatch();
        // The pending focus is deliberately LEFT IN PLACE. Both bails here are
        // the transient-failure paths their comments describe (no algorithm
        // yet, or a stale zone vector after a failed recalc), and the drain is
        // per-screen — so the intended consumer is this same screen's next
        // SUCCESSFUL applyTiling, not some unrelated retile. Dropping it would
        // silently lose a focus request seeded just before an output change,
        // for a window that is still on this screen.
        return;
    }
    if (zones.size() > initialTiledCount) {
        qCWarning(PhosphorTileEngine::lcTileEngine) << "AutotileEngine::applyTiling: zone count exceeds window count"
                                                    << initialTiledCount << "vs" << zones.size();
        // Same obligation as the arm above, and reachable for the same reason:
        // retileScreen calls applyTiling unconditionally after a FAILED
        // recalculateLayout ("applying previous zone layout"), so a stale zone
        // vector can outnumber a shrunken tiled list — windows closing while
        // the screen geometry is invalid mid-output-change. Returning here
        // without announcing left the float this pass performed invisible.
        // Pending focus left in place for the same reason as the arm above.
        announceFloatOnlyBatch();
        return;
    }

    // Collect the first tileCount tiled window IDs into a stack-backed array.
    // This avoids a heap QStringList allocation and stays safe if a signal handler mutates state.
    QVarLengthArray<QString, 32> windows;
    if (tileCount > 0) {
        windows.reserve(tileCount);
        for (const uint32_t slot : store.orderSlots()) {
            if (static_cast<int>(windows.size()) >= tileCount) {
                break;
            }
            if (store.isSlotFloating(slot)) {
                continue;
            }
            windows.append(store.slotWindowId(slot));
        }
    }

    // Build batch JSON and emit once to avoid race when effect applies many geometries.
    // Flag monocle-style layouts where all zones share identical geometry,
    // so the KWin effect can set maximize state on stacked windows.
    // This catches both intentional monocle layouts and degenerate fillArea
    // fallbacks (tiny screens) — maximize is appropriate in both cases since
    // windows are stacked identically.
    // Requires >= 2 zones: a single window is just normal tiling, not monocle.
    // Bounded by tileCount, not zones.end(): tileCount can now be smaller than
    // the zone vector (a stale layout outliving a lowered cap), and only the
    // first tileCount zones are actually applied below — judging monocle on
    // zones nothing tiles would answer for a layout that is not on screen.
    const int applyCount = static_cast<int>(windows.size());
    const bool useMonocleMode = isMonocleLayout(zones, applyCount);

    // Maximize-to-edges (toggleMaximizeToEdges). Pruned here, the one pass
    // that sees every float and the layout's final shape: a floated window
    // (by the user, a rule or the overflow pass above) is no tile, so its
    // maximize ends, and a monocle stack already maximizes each of its
    // windows through the monocle flag, which must stay the bit's only owner.
    // A float sets the maximize aside rather than ending it, and the window's
    // return to the tiles takes it back, as a scrolling column's float
    // record carries its flag both ways.
    if (!m_maximizedToEdgesWindows.isEmpty() && store.floatingWindowCount() > 0) {
        for (const uint32_t slot : store.orderSlots()) {
            if (!store.isSlotFloating(slot)) {
                continue;
            }
            const QString& wid = store.slotWindowId(slot);
            if (m_maximizedToEdgesWindows.remove(wid)) {
                m_maximizedBeforeFloat.insert(wid);
            }
        }
    }
    if (!m_maximizedBeforeFloat.isEmpty()) {
        for (int i = 0; i < applyCount; ++i) {
            if (m_maximizedBeforeFloat.remove(windows[i]) && !useMonocleMode) {
                m_maximizedToEdgesWindows.insert(windows[i]);
            }
        }
    }
    if (!m_maximizedToEdgesWindows.isEmpty()) {
        if (useMonocleMode) {
            for (int i = 0; i < applyCount; ++i) {
                m_maximizedToEdgesWindows.remove(windows[i]);
            }
        }
    }
    // The available area with no gaps, the rect scrolling's maximize to edges
    // gives a column. Read once, and only when a window here needs it.
    QRect maximizeArea;
    if (!m_maximizedToEdgesWindows.isEmpty()) {
        maximizeArea = screenGeometry(screenId);
    }

    // Overlap layouts declare a deterministic z-order for the tiled stack
    // (every bundled overlap layout stacks the last tiled index on top;
    // custom scripts may declare the reverse).
    // Emit it per entry so the effect can restack after applying geometry;
    // the batch is already in tiling order, so the direction is all it needs.
    const PhosphorTiles::TilingAlgorithm* stackAlgo = effectiveAlgorithm(screenId);
    const QString stacking =
        (stackAlgo && stackAlgo->producesOverlappingZones()) ? stackAlgo->overlapStacking() : QString();

    // Not above: a layout that fails sends no batch, and the last place stays.
    m_heldTiles.remove(screenId);
    QJsonArray arr;
    for (int i = 0; i < applyCount; ++i) {
        if (!m_interactiveDragWindow.isEmpty() && windows[i] == m_interactiveDragWindow) {
            // A picture of the layout still shows this place, see heldTile().
            const bool isMaximized = maximizeArea.isValid() && m_maximizedToEdgesWindows.contains(windows[i]);
            m_heldTiles.insert(screenId,
                               {currentKeyForScreen(screenId),
                                HeldTile{.windowId = windows[i],
                                         .rect = isMaximized ? maximizeArea : zones[i],
                                         .index = i,
                                         .monocle = useMonocleMode,
                                         .maximizedToEdges = isMaximized}});
        }
        if (filterForPreview && windows[i] == filteredWindowId) {
            continue;
        }
        if (!m_interactiveDragWindow.isEmpty() && windows[i] == m_interactiveDragWindow) {
            // Under a compositor interactive move for the whole drag: KWin
            // owns the frame until drop, so never fight it (see
            // setInteractiveDragWindow). Skipped before the
            // m_lastAppliedTileRect insert like the preview skip above — a
            // rect never applied must not become the float-back comparand.
            continue;
        }
        // No inset: the KWin effect's border shader recolors each window's own
        // outermost band (inside the frame), so a tiled window fills its zone
        // exactly and the border never pushes past the slot into the neighbor
        // (mirrors the snap side, DaemonGeometryResolver::snapBorderInset == 0).
        // Tile spacing comes from the zone gap/padding settings, not the border.
        const bool maximizedToEdges = maximizeArea.isValid() && m_maximizedToEdgesWindows.contains(windows[i]);
        const QRect& geo = maximizedToEdges ? maximizeArea : zones[i];
        // Remember the emitted rect for lastManagedRect(): the float-toggle
        // capture path compares the live frame against it AFTER the tiled bit
        // has already cleared (see the header doc on m_lastAppliedTileRect).
        m_lastAppliedTileRect.insert(windows[i], geo);
        // Never maximized to edges beside monocle, because the prune above keeps the two sets apart.
        arr.append(tileEntry(windows[i], screenId, geo, useMonocleMode, maximizedToEdges, stacking));
        if (m_lastAppliedMaximizedToEdges.contains(windows[i]) != maximizedToEdges) {
            if (maximizedToEdges) {
                m_lastAppliedMaximizedToEdges.insert(windows[i]);
            } else {
                m_lastAppliedMaximizedToEdges.remove(windows[i]);
            }
            Q_EMIT windowMaximizedToEdgesChanged(windows[i], maximizedToEdges);
        }
    }
    // Include overflow windows in the batch with a "floating" flag, so the
    // effect learns about them in one pass instead of receiving individual
    // D-Bus windowFloatingChanged + applyGeometryRequested per window. The
    // entry carries no geometry — only windowId/floating/screenId — so it flags
    // the float and the effect resolves the pre-autotile rect from its own
    // store.
    for (const QString& wid : std::as_const(newlyOverflowed)) {
        QJsonObject obj;
        obj[QLatin1String("windowId")] = wid;
        obj[QLatin1String("floating")] = true;
        obj[QLatin1String("screenId")] = screenId;
        arr.append(obj);
    }

    if (Q_UNLIKELY(PhosphorTileEngine::lcTileEngine().isDebugEnabled())) {
        for (int i = 0; i < applyCount; ++i) {
            qCDebug(PhosphorTileEngine::lcTileEngine) << "  applyTiling:" << windows[i] << "zone=" << zones[i];
        }
    }

    Q_EMIT windowsTiled(QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact)));

    // Emit deferred focus AFTER windowsTiled so KWin processes tiles first
    // (including the onComplete raise loop), then focuses the new window on top.
    // Consumed per screen: only this screen's pending request may fire here.
    if (const QString pendingFocus = m_pendingFocusByScreen.take(screenId); !pendingFocus.isEmpty()) {
        Q_EMIT activateWindowRequested(pendingFocus);
    }

    // Batch-notify daemon of overflow float state (replaces per-window
    // windowFloatingChanged). The daemon handler updates WTS state without
    // emitting per-window D-Bus signals since the effect processes float entries
    // from the windowsTileRequested batch.
    if (!newlyOverflowed.isEmpty()) {
        Q_EMIT windowsBatchFloated(newlyOverflowed, screenId);
    }
}

bool AutotileEngine::shouldTileWindow(const QString& rawWindowId) const
{
    if (rawWindowId.isEmpty()) {
        return false;
    }
    const QString windowId = canonicalizeForLookup(rawWindowId);

    // Respect autotile-specific sticky window handling setting.
    // IgnoreAll: sticky windows are never autotiled.
    // RestoreOnly: sticky windows are not auto-managed (autotiling is active management).
    // TreatAsNormal: sticky windows are tiled like any other window.
    if (m_windowTracker && m_windowTracker->isWindowSticky(windowId)) {
        auto* s = autotileSettings();
        if (s) {
            const auto handling = s->autotileStickyWindowHandling();
            if (handling == PhosphorEngine::StickyWindowHandling::IgnoreAll
                || handling == PhosphorEngine::StickyWindowHandling::RestoreOnly) {
                qCDebug(PhosphorTileEngine::lcTileEngine)
                    << "Window" << windowId << "is sticky, handling=" << static_cast<int>(handling)
                    << ", skipping tile";
                return false;
            }
        }
    }

    // Check if window is floating in any screen's PhosphorTiles::TilingState
    // (floating windows are excluded from autotiling).
    // Only check states for the current desktop/activity.
    for (const QString& screen : m_autotileScreens) {
        const TilingStateKey key = currentKeyForScreen(screen);
        auto it = m_states.states().constFind(key);
        if (it != m_states.states().constEnd() && it.value() && it.value()->isFloating(windowId)) {
            qCDebug(PhosphorTileEngine::lcTileEngine) << "Window" << windowId << "is floating, skipping tile";
            return false;
        }
    }

    // Note: Other exclusions (special windows, dialogs, fullscreen, etc.)
    // are already handled by KWin effect's shouldHandleWindow() before
    // sending window events to daemon.

    return true;
}

QString AutotileEngine::screenForWindow(const QString& rawWindowId) const
{
    const QString windowId = canonicalizeForLookup(rawWindowId);
    // Check if already tracked. A window on several desktops is on the same
    // screen in each, so the primary's screen answers for all of them.
    if (const auto key = m_states.windowKey(windowId)) {
        return key->screenId;
    }

    // R6 fix: Warn when falling back to primary screen — this may indicate a
    // missing screen name in windowOpened() or a stale m_states entry.
    if (m_screenManager) {
        const PhosphorScreens::PhysicalScreen primary = m_screenManager->primaryScreen();
        if (primary.isValid()) {
            qCWarning(PhosphorTileEngine::lcTileEngine)
                << "screenForWindow: window" << windowId << "not in m_states, falling back to primary screen";
            // If the primary monitor is subdivided into virtual screens, return
            // the first virtual screen ID instead of the physical ID.
            const QString physId = primary.identifier;
            const QStringList vsIds = m_screenManager->virtualScreenIdsFor(physId);
            return vsIds.isEmpty() ? physId : vsIds.first();
        }
    }

    qCWarning(PhosphorTileEngine::lcTileEngine) << "screenForWindow: no screen found for window" << windowId;
    return QString();
}

QRect AutotileEngine::screenGeometry(const QString& screenId) const
{
    if (!m_screenManager) {
        return QRect();
    }

    // Virtual screens: use PhosphorScreens::ScreenManager's virtual-aware geometry
    if (PhosphorIdentity::VirtualScreenId::isVirtual(screenId)) {
        return m_screenManager->screenAvailableGeometry(screenId);
    }

    // Physical screens: resolve through the manager's cache-backed string
    // overload, which reads the tracked-screen snapshot (from the screen
    // provider) rather than a live QScreen. This is behaviorally identical to
    // the old findByIdOrName + actualAvailableGeometry(QScreen*) path on a real
    // system (both feed the same available-geometry/strut cache) AND resolves
    // synthetic, QScreen-less screens from a test provider — without it,
    // directional cross-output navigation cannot be exercised headlessly.
    const QRect geom = m_screenManager->screenAvailableGeometry(screenId);
    if (geom.isValid()) {
        return geom;
    }

    // Last resort: a live QScreen the manager has not tracked yet (a hotplug
    // race). The QScreen* overload resolves the connector and falls back to
    // QScreen::availableGeometry().
    QScreen* screen = PhosphorScreens::ScreenIdentity::findByIdOrName(screenId);
    if (!screen) {
        return QRect();
    }
    return m_screenManager->actualAvailableGeometry(screen);
}

bool AutotileEngine::isKnownScreen(const QString& screenId) const
{
    if (!m_screenManager) {
        // Without PhosphorScreens::ScreenManager, skip validation (test environments)
        return true;
    }
    if (PhosphorIdentity::VirtualScreenId::isVirtual(screenId)) {
        return m_screenManager->screenGeometry(screenId).isValid();
    }
    // Physical screens: resolve via the manager's tracked-screen snapshot
    // (the screen provider), which is equivalent to a live-QScreen lookup on a
    // real system but also recognizes synthetic, QScreen-less screens from a
    // test provider — keeping this consistent with screenGeometry() above.
    // Fall back to findByIdOrName for a not-yet-tracked hotplug race.
    if (m_screenManager->screenGeometry(screenId).isValid()) {
        return true;
    }
    return PhosphorScreens::ScreenIdentity::findByIdOrName(screenId) != nullptr;
}

void AutotileEngine::giveSplitRatio(const QString& algorithmId, qreal ratio, bool keepsTuned)
{
    const auto takes = [&algorithmId](const PhosphorTiles::TuningSource& source) {
        return source.algorithmId == algorithmId && !source.splitRatioOverride;
    };
    for (const auto& [key, state] : m_states.states().asKeyValueRange()) {
        if (state && takes(state->tuningSource()) && !(keepsTuned && m_userTunedSplitRatio.contains(key))) {
            m_userTunedSplitRatio.remove(key);
            state->setSplitRatio(ratio);
        }
    }
    if (keepsTuned) {
        return;
    }
    forEachKeptTuning([&takes](KeptTuning& tuning) {
        if (takes(tuning.source)) {
            tuning.splitRatio.reset();
        }
    });
}

void AutotileEngine::giveMasterCount(const QString& algorithmId, int count)
{
    const auto takes = [&algorithmId](const PhosphorTiles::TuningSource& source) {
        return source.algorithmId == algorithmId && !source.masterCountOverride;
    };
    for (const auto& [key, state] : m_states.states().asKeyValueRange()) {
        if (state && takes(state->tuningSource())) {
            m_userTunedMasterCount.remove(key);
            state->setMasterCount(count);
        }
    }
    forEachKeptTuning([&takes](KeptTuning& tuning) {
        if (takes(tuning.source)) {
            tuning.masterCount.reset();
        }
    });
}

void AutotileEngine::backfillWindows()
{
    // Algorithm lifecycle ADD hooks are deliberately not fired here (nor by
    // the strict pending-order eager-consume in setAutotileScreens or the
    // drag-insert-preview reorders): backfill runs on algorithm SWITCHES,
    // where the incoming algorithm builds its bookkeeping from the full
    // tiledWindows() list on its first retile rather than incrementally;
    // per-window add hooks before that retile would double-count. The
    // incremental hooks cover steady-state add/remove/migrate only.
    // The same reconciliation covers the drag-insert preview's PRIOR-state
    // mutations too: beginDragInsertPreview's cross-screen adoption
    // (priorState->removeWindow) and cancelDragInsertPreview's restore skip
    // the REMOVE/ADD hooks, and the scheduled retile on the prior screen
    // reconciles that algorithm's bookkeeping against the state's full
    // window list via prepareTilingState().
    // From a copy, as in retile(): the float sync below emits a signal at once.
    const QSet<QString> screens = m_autotileScreens;
    for (const QString& screenId : screens) {
        if (!isAutotileScreen(screenId)) {
            continue;
        }
        // Overflow recovery is NOT done here — it is handled by retileScreen()
        // which defers signal emission until after the full retile cycle.
        // Doing it here would emit windowFloatingChanged synchronously before
        // the deferred retile fires, creating a feedback loop where the KWin
        // effect processes float state changes mid-transition.

        PhosphorTiles::TilingState* state = tilingStateForScreen(screenId);
        if (!state) {
            continue;
        }
        // Clamped to MaxZones like the engine's two other cap computations
        // (recalculateLayout and applyTiling's overflowCap). Under Unlimited
        // effectiveMaxWindows returns a huge sentinel, so an unclamped gate let
        // this loop backfill past MaxZones — and applyTiling's overflow pass,
        // which does clamp, then floated the excess straight back out, an
        // insert-then-float churn with the batch signals to match.
        const int maxWin = std::min(effectiveMaxWindows(screenId), PhosphorTiles::AutotileDefaults::MaxZones);
        if (state->tiledWindowCount() >= maxWin) {
            continue;
        }
        // Collect candidates to avoid modifying m_states during iteration
        // (insertWindow mutates m_states, which is unsafe during const iteration)
        QStringList candidates;
        // Per MEMBERSHIP: a window present on several desktops is a candidate
        // for this screen's current context on the strength of the membership
        // that names it, not of whichever one happens to be primary.
        m_states.forEachMembership([&](const QString& trackedId, const PhosphorEngine::PlacementStateKey& key) {
            if (key.screenId == screenId && key.desktop == currentKeyForScreen(key.screenId).desktop
                && key.activity == m_context.currentActivity() && !state->containsWindow(trackedId)
                && shouldTileWindow(trackedId) && !candidates.contains(trackedId)) {
                candidates.append(trackedId);
            }
        });
        for (const QString& windowId : candidates) {
            const bool inserted = insertWindow(windowId, screenId);
            // Same passive float-state sync onWindowAdded does: a window that
            // insertWindow floats here (matched Float rule / restored saved float)
            // would otherwise desync from the daemon until its next add.
            // emitInsertFloatStateSync uses windowFloatingStateSynced (NOT
            // windowFloatingChanged), so it applies no geometry and cannot drive
            // the mid-transition feedback loop the overflow-recovery note warns of.
            if (inserted) {
                emitInsertFloatStateSync(windowId, screenId);
            }
            // A slot of that signal can take the screen away, and its state
            // goes with it.
            if (!isAutotileScreen(screenId) || m_states.stateForKey(currentKeyForScreen(screenId)) != state) {
                break;
            }
            if (state->tiledWindowCount() >= maxWin) {
                break;
            }
        }
    }
}

} // namespace PhosphorTileEngine
