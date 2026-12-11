// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorRules/FieldRegistry.h>
#include <PhosphorRules/MatchTypes.h>

#include <QLatin1StringView>

#include "phosphorenginerules_export.h"

/**
 * @file MatchFields.h
 * @brief The match fields of the placement engines.
 *
 * phosphor-rules has only the window and context fields that every window
 * manager has. The fields below are terms of the placement engines: the
 * placement mode of a window or a context, the snap zone, the tiling state and
 * the layout of a screen. A process registers them at its composition root,
 * with registerPlacementFields(), before any rule loads. The wire strings are
 * the ones that `rules.json` holds, so a change here that is not an addition
 * breaks the rule files of users.
 *
 * A producer stamps a value on a query through WindowQuery::registeredValues:
 *
 * @code
 * query.registeredValues.insert(MatchField::Mode, QString(ModeToken::Tiling));
 * @endcode
 */

namespace PhosphorEngineRules {

/// The ids of the placement match fields. Each is a registered field id (see
/// PhosphorRules::FirstRegisteredField). The ids are not written to a file:
/// only the wire strings are.
namespace MatchField {
/// "isFloating": the window is floated out of any placement engine. Window
/// field, bool.
inline constexpr PhosphorRules::Field IsFloating{PhosphorRules::FirstRegisteredField};
/// "isSnapped": the window occupies a snap zone. Window field, bool.
inline constexpr PhosphorRules::Field IsSnapped{PhosphorRules::FirstRegisteredField + 1};
/// "zone": the UUID of the snap zone that the window occupies. Window field,
/// string.
inline constexpr PhosphorRules::Field Zone{PhosphorRules::FirstRegisteredField + 2};
/// "isTiled": the window is managed by a tiling-family engine, autotile or
/// scrolling (distinct from IsSnapped). Window field, bool.
inline constexpr PhosphorRules::Field IsTiled{PhosphorRules::FirstRegisteredField + 3};
/// "mode": the placement mode of the window or of the context, one of the
/// @ref ModeToken values. Context field, string. Present on every query: a
/// query with no mode (a floating window, or a context whose mode the resolver
/// does not stamp) reads an empty string, which no token is.
inline constexpr PhosphorRules::Field Mode{PhosphorRules::FirstRegisteredField + 4};
/// "tiledWindowCount": the number of tiled windows on the screen and desktop
/// being resolved. Context field, int. Absent while the count is unknown (the
/// screen is not tiling), because 0 is a real count.
inline constexpr PhosphorRules::Field TiledWindowCount{PhosphorRules::FirstRegisteredField + 5};
/// "activeLayout": the layout id resolved for the screen (a snap layout UUID,
/// "autotile:<algorithm>", or the bare "scrolling:" sentinel). Context field,
/// string. Present on every query, empty where a resolver does not stamp it.
inline constexpr PhosphorRules::Field ActiveLayout{PhosphorRules::FirstRegisteredField + 6};
/// "windowTag": the tag that the app gives the window (xdg-toplevel-tag-v1),
/// for example "region-editor". Window field, string. Absent when the
/// compositor reports no tags, and empty when the app gives none.
inline constexpr PhosphorRules::Field WindowTag{PhosphorRules::FirstRegisteredField + 7};
} // namespace MatchField

/// The closed wire vocabulary of MatchField::Mode — the placement mode a
/// window is in, or that a context resolves to. Every producer stamps the
/// query through these constants, so a rename here is one edit: a literal
/// repeated by hand that drifts gives a leaf that silently never matches.
///
/// DELIBERATELY DISTINCT from the engine-mode ACTION vocabulary that
/// `SetEngineMode` / `DisableEngine` carry, which spells the middle value
/// **"autotile"**. The action names the ENGINE; this field names the placement
/// mode a window is IN. The two must not be unified or cross-referenced: a
/// `Mode` match leaf authored with "autotile" silently never matches, and that
/// is the trap keeping them as two independent vocabularies avoids.
///
/// A `Mode` leaf is still validated as a free string at load (the match
/// language has no per-field vocabulary check), so these constants are the
/// spelling contract, not an enforcement point.
namespace ModeToken {
inline constexpr QLatin1StringView Snapping{"snapping"};
inline constexpr QLatin1StringView Tiling{"tiling"}; ///< autotile OR scrolling-engine tiling
inline constexpr QLatin1StringView Scrolling{"scrolling"};
} // namespace ModeToken

/// The complete MatchField::Mode vocabulary, for callers that validate or
/// enumerate it (a settings picker, a boundary check on a hand-edited value).
/// An empty mode is NOT in this set and is not a token: it means the window has
/// no placement mode (it is floating), which no leaf here can express.
inline constexpr QLatin1StringView kModeTokens[] = {
    ModeToken::Snapping,
    ModeToken::Tiling,
    ModeToken::Scrolling,
};

/// The editor kinds (PhosphorRules::FieldDefinition::kind) of the placement
/// fields that need a picker of their own.
namespace MatchFieldKind {
inline constexpr QLatin1StringView Mode{"mode"}; ///< a choice of @ref kModeTokens
inline constexpr QLatin1StringView Zone{"zone"}; ///< a snap zone of a layout
inline constexpr QLatin1StringView Layout{"layout"}; ///< a layout id
} // namespace MatchFieldKind

/// The definitions of the placement match fields, in id order. The one
/// definition: registerPlacementFields() registers these.
PHOSPHORENGINERULES_EXPORT QList<PhosphorRules::FieldDefinition> placementFieldDefinitions();

/// Register the placement match fields in @p registry. Registering twice is
/// harmless: a definition of the same id replaces the earlier one.
PHOSPHORENGINERULES_EXPORT void registerPlacementFields(PhosphorRules::FieldRegistry& registry);

} // namespace PhosphorEngineRules
