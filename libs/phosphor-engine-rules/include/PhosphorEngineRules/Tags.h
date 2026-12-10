// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QLatin1StringView>

// The tags of the engine actions: structural metadata for consumer-side
// filtering. A tag is a plain string that the registrant defines; the rule
// library knows none. Consumers use `ActionRegistry::hasTag()` /
// `typesWithTag()` instead of maintaining parallel type-list helpers, and an
// EvaluatorScope selects the actions it resolves by tag. Tags compose via
// intersection: e.g. the animation-override actions (the 3 Override* actions,
// NOT ExcludeAnimations) are exactly Tag::Animation ∩ Tag::Effect.
//
// Tag::Border, Tag::Gap, Tag::LayoutEngine and Tag::Overlay are the
// documented classification of the action set, kept for consumers that
// filter by them.

namespace PhosphorEngineRules::Tag {

/// Actions consumed by the compositor's appearance rule set (shader manager,
/// border appearance, window stacking layer). ExcludeAnimations deliberately
/// omits this tag.
///
/// This tag admits a rule into the compositor's APPEARANCE rule set, whose
/// evaluator honors `ExcludeAnimations` in its terminal-action scope and
/// whose any-match gate force-animates the matched window. A
/// compositor-consumed action that is neither an appearance override nor
/// something a user's "no animations" rule should cancel therefore belongs on
/// @ref EffectVerdict, not here.
inline constexpr QLatin1StringView Effect{"effect"};
/// Compositor-consumed one-shot verdicts that are NOT appearance overrides and
/// must not be canceled by ExcludeAnimations.
///
/// The actions carrying it (OpenFullscreen, ScrollFactor, KeepPlacement) are
/// delivered to the compositor exactly like an @ref Effect action, but through
/// a separate evaluator whose terminal-action scope admits only the blanket
/// `Exclude`. Riding @ref Effect would put them behind the animation
/// evaluator, where any matching `ExcludeAnimations` rule breaks the walk
/// before their slots fill — so "no animations for this window" would
/// silently cancel the verdict — and would additionally feed the animation
/// set's "any match force-animates" opt-in gate with a rule that says nothing
/// about animation.
inline constexpr QLatin1StringView EffectVerdict{"effectVerdict"};
inline constexpr QLatin1StringView Border{"border"};
inline constexpr QLatin1StringView Animation{"animation"};
inline constexpr QLatin1StringView LayoutEngine{"layoutEngine"};
inline constexpr QLatin1StringView Gap{"gap"};
/// Context-domain overlay-property overrides (overlay shader / style).
/// Consumed by the zone overlay via `LayoutRegistry::resolveContextOverlay`,
/// NOT by the compositor, so these actions deliberately omit `Tag::Effect`.
inline constexpr QLatin1StringView Overlay{"overlay"};

} // namespace PhosphorEngineRules::Tag
