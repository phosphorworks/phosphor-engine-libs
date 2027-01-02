// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorEngine/AutotileContractTypes.h>
#include <PhosphorLayoutApi/GapKeys.h>
#include <QLatin1String>
#include <QMetaType>
#include <limits>

/**
 * @file AutotileConstants.h
 * @brief Algorithm-layer constants for the autotile/tile primitives.
 *
 * This header owns the JSON keys and numeric defaults that the tiling
 * algorithm primitives need to be self-contained.  It intentionally has
 * NO dependency on the Phosphor config or core layers, so it stays buildable
 * without dragging cross-layer headers along.
 *
 * Non-algorithm consumers reach these symbols by including this header, either
 * directly or through one in-tree base of the same class (which is how
 * ConfigDefaults sees them). There is no transitive re-export from
 * `core/types/constants.h` — that backward-source compatibility chain was removed so
 * unrelated layers no longer resolve the PhosphorTiles include path.
 */
namespace PhosphorTiles {

/**
 * @brief Auto-tiling algorithm defaults
 *
 * Min/max constraints used by the tiling algorithms themselves.  These are
 * algorithm-layer concerns — independent of any user-facing default values
 * the application config layer may surface.
 */
namespace AutotileDefaults {
// Contract defaults re-exported from PhosphorEngine/AutotileContractTypes.h so
// algorithm and config layers share one source of truth.
using PhosphorEngine::AutotileDefaults::DefaultAlgorithmId;
using PhosphorEngine::AutotileDefaults::DefaultInnerGap;
using PhosphorEngine::AutotileDefaults::DefaultMasterCount;
using PhosphorEngine::AutotileDefaults::DefaultMaxWindows;
using PhosphorEngine::AutotileDefaults::DefaultOuterGap;
using PhosphorEngine::AutotileDefaults::DefaultSplitRatio;
using PhosphorEngine::AutotileDefaults::DefaultSplitRatioStep;
using PhosphorEngine::AutotileDefaults::isNumericMetaType;
using PhosphorEngine::AutotileDefaults::MaxGap;
using PhosphorEngine::AutotileDefaults::MaxInsertPosition;
using PhosphorEngine::AutotileDefaults::MaxMasterCount;
using PhosphorEngine::AutotileDefaults::MaxMaxWindows;
using PhosphorEngine::AutotileDefaults::MaxOverflowBehavior;
using PhosphorEngine::AutotileDefaults::MaxSplitRatio;
using PhosphorEngine::AutotileDefaults::MaxSplitRatioStep;
using PhosphorEngine::AutotileDefaults::MinGap;
using PhosphorEngine::AutotileDefaults::MinInsertPosition;
using PhosphorEngine::AutotileDefaults::MinMasterCount;
using PhosphorEngine::AutotileDefaults::MinMaxWindows;
using PhosphorEngine::AutotileDefaults::MinOverflowBehavior;
using PhosphorEngine::AutotileDefaults::MinSplitRatio;
using PhosphorEngine::AutotileDefaults::MinSplitRatioStep;
using PhosphorEngine::AutotileDefaults::UnlimitedMaxWindowsSentinel;

/// Window cap for a scripted algorithm whose metadata omits `defaultMaxWindows`.
/// Scripted layouts carry more windows comfortably than the built-in default of
/// 5, so they resolve to this instead. Shared with the settings app's blank
/// scaffold, which writes this value into every algorithm it generates.
constexpr int ScriptedDefaultMaxWindows = 6;
/// Smallest rect the tiling primitives will emit on either axis.
/// DUPLICATED, not shared: `PhosphorGeometry::GeometryDefaults::MinRectSizePx`
/// backs the daemon's enforceMinSizes and `MIN_ZONE_SIZE` in
/// libs/phosphor-tiles/src/pluau/pluau.luau backs the Luau-side guard. All
/// three must move together — phosphor-tiles does not link phosphor-geometry,
/// and the Luau copy is a literal by design (locale-safe float parsing).
constexpr int MinRectSizePx = 50;
constexpr int GapEdgeThresholdPx = 5;
/// Minimum pixel movement of a window edge during an interactive resize before
/// it is treated as an intentional resize (vs. fractional-scale rounding residue
/// or sub-pixel jitter). A separate constant from GapEdgeThresholdPx (currently
/// the same value) so it can be tuned for 1.5×/1.75× fractional scaling later
/// without perturbing gap snapping.
constexpr int ResizeEdgeMoveThresholdPx = 5;
/// Ceiling on zones in one LAYOUT. Distinct from, and larger than, the overlay
/// shader's `PhosphorRendering::MaxZones` (64), which bounds a UBO array rather
/// than the layout; the zone shader item clamps to that one independently and
/// warns once when a layout overruns it. Reachable only in Unlimited overflow
/// mode, since MaxMaxWindows is far smaller.
constexpr int MaxZones = 256;
constexpr int MaxRuntimeTreeDepth = 50; ///< Maximum recursion depth for split tree operations
// Bounds for the opaque per-algorithm script-state bag (TilingState::scriptState).
// Enforced by TilingState::sanitizeScriptState at every script write-back, so a
// buggy or hostile algorithm can't bloat the bag or stall the code that walks it.
// A whole bag exceeding the byte cap is dropped (reset to empty). The bag is
// within-session only — nothing writes it to disk — so this is the sole boundary.
constexpr int ScriptStateMaxBytes = 64 * 1024; ///< Max compact-JSON size of the bag
constexpr int ScriptStateMaxDepth = 16; ///< Max object/array nesting depth
constexpr int ScriptStateMaxKeys = 4096; ///< Max total object keys across the bag
constexpr int MinMetadataWindows = 1;
constexpr int MaxMetadataWindows = 100;
/// Largest algorithm script the engine will load. LuauTileAlgorithm refuses
/// anything bigger, so a writer that lands a larger file on disk leaves the
/// user an algorithm that never appears. Shared so the settings app's import
/// can reject it up front instead.
constexpr qint64 MaxScriptSizeBytes = 1024 * 1024;
/// Prefix of the id a scripted algorithm gets when its metadata declares none:
/// this plus the file's base name. Shared because the loader builds that id for
/// the registry while LuauTileAlgorithm builds its own and strips this back off
/// for the display-name fallback, and the two must agree on the spelling.
inline constexpr QLatin1String ScriptIdPrefix{"script:"};
/// Watchdog deadline for a single Luau call (tile / lifecycle hook) issued via
/// LuauEngine::callModule. Generous enough for ARM / slow systems where
/// first-call warmup can take tens of milliseconds. Exposed here so operators
/// tuning for their target hardware don't need to recompile the binding TU.
constexpr int ScriptWatchdogTimeoutMs = 100;
} // namespace AutotileDefaults

/**
 * @brief JSON keys for autotile CONFIG serialization.
 *
 * Re-exported from PhosphorEngine/AutotileContractTypes.h.
 */
namespace AutotileJsonKeys {
using PhosphorEngine::AutotileJsonKeys::AlgorithmId;
using PhosphorEngine::AutotileJsonKeys::CustomParams;
using PhosphorEngine::AutotileJsonKeys::FocusFollowsMouse;
using PhosphorEngine::AutotileJsonKeys::FocusNewWindows;
using PhosphorEngine::AutotileJsonKeys::InnerGap;
using PhosphorEngine::AutotileJsonKeys::InsertPosition;
using PhosphorEngine::AutotileJsonKeys::MasterCount;
using PhosphorEngine::AutotileJsonKeys::MaxWindows;
using PhosphorEngine::AutotileJsonKeys::OuterGap;
using PhosphorEngine::AutotileJsonKeys::OuterGapBottom;
using PhosphorEngine::AutotileJsonKeys::OuterGapLeft;
using PhosphorEngine::AutotileJsonKeys::OuterGapRight;
using PhosphorEngine::AutotileJsonKeys::OuterGapTop;
using PhosphorEngine::AutotileJsonKeys::OverflowBehavior;
using PhosphorEngine::AutotileJsonKeys::PerAlgorithmSettings;
using PhosphorEngine::AutotileJsonKeys::RespectMinimumSize;
using PhosphorEngine::AutotileJsonKeys::SingleWindowAspect;
using PhosphorEngine::AutotileJsonKeys::SmartGaps;
using PhosphorEngine::AutotileJsonKeys::SplitRatio;
using PhosphorEngine::AutotileJsonKeys::SplitRatioStep;
using PhosphorEngine::AutotileJsonKeys::UsePerSideOuterGap;
} // namespace AutotileJsonKeys

/**
 * @brief JSON value strings (enum-ish discriminants) paired with the keys above.
 *
 * Re-exported from PhosphorEngine/AutotileContractTypes.h.
 */
namespace AutotileJsonValues {
using PhosphorEngine::AutotileJsonValues::InsertAfterFocused;
using PhosphorEngine::AutotileJsonValues::InsertAsMaster;
using PhosphorEngine::AutotileJsonValues::InsertEnd;
using PhosphorEngine::AutotileJsonValues::OverflowFloat;
using PhosphorEngine::AutotileJsonValues::OverflowNextDesktop;
using PhosphorEngine::AutotileJsonValues::OverflowNextScreen;
using PhosphorEngine::AutotileJsonValues::OverflowNextScreenThenDesktop;
using PhosphorEngine::AutotileJsonValues::OverflowUnlimited;
} // namespace AutotileJsonValues

using PhosphorEngine::AutotileDragBehavior;
using PhosphorEngine::AutotileInsertPosition;
using PhosphorEngine::AutotileOverflowBehavior;

} // namespace PhosphorTiles
