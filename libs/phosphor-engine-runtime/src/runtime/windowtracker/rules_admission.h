// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

// Admission tests shared by the WindowTracker rule resolvers (rules.cpp:
// the restore predicates, the open-float gate, the tab-color / drop-indicator /
// scrolling-open param builders; rules_placement.cpp: placement-zone
// resolution and screen/desktop open-routing). Every resolveCachedFiltered
// caller in both TUs must pass an EQUIVALENT admission for the same stamping
// shape, because the evaluator memo is keyed on (windowId, revision) only and
// the first resolver to touch a window seeds the verdict the others reuse. Keeping
// the tests in one header is what keeps that precondition checkable.

#include <PhosphorEngineRules/MatchFields.h>
#include <PhosphorRules/MatchExpression.h>
#include <PhosphorRules/Rule.h>
#include <PhosphorRules/WindowQuery.h>

#include <QSet>

#include <array>
#include <cstdint>
#include <functional>
#include <type_traits>
#include <utility>

namespace PhosphorEngineRuntime::RuleAdmission {

/// Structural admission tests for the open-path resolvers, one per stamping
/// shape. Every one of them is the same guard the zones-layer context resolvers
/// apply (layoutregistry_contextresolve.cpp), for the same reason.
///
/// An UNSTAMPED context field is not merely inert. WindowQuery::valueForField
/// returns an ENGAGED empty string for the string-valued context fields, so a
/// POSITIVE leaf (`Mode Equals scrolling`) correctly never matches — but a
/// NEGATED one (`None{Mode Equals scrolling}`) matches precisely BECAUSE the
/// inner leaf failed, and the rule then fires for EVERY window. Excluding rules
/// that reference an unstamped field closes both polarities instead of relying
/// on the empty value to coincide with a non-match.
///
/// TiledWindowCount is stamped by NO resolver on this path (it is a
/// context-cascade field), so it is excluded everywhere here. ActiveLayout and
/// ScreenOrientation used to sit beside it, but stampScreenContext now stamps
/// the six screen-derived fields whenever a screen is stamped, so they are
/// excluded only where the screen itself is unstamped (see
/// screenDerivedContextFields / admitNothingStamped). The four shape fields
/// can still be unknown on a stamped screen, which admitWith guards.
inline const QSet<PhosphorRules::Field>& neverStampedFields()
{
    static const QSet<PhosphorRules::Field> fields = {
        PhosphorEngineRules::MatchField::TiledWindowCount,
    };
    return fields;
}

/// The context fields stampScreenContext derives FROM the screen. With no
/// screen stamped none of them can be answered, so a resolver that stamped no
/// screen must exclude rules referencing any of them (both polarities — the
/// negated-leaf inversion documented above). With a screen stamped, ScreenId
/// and ActiveLayout are always answered, but the four shape fields only once
/// the screen's shape is known: the size, and the aspect ratio derived from
/// it, need the compositor's report or the last session's record of it, and
/// the orientation needs that or the screen's geometry. unknownScreenShapeFields
/// names the ones a given query leaves unanswered.
inline const QSet<PhosphorRules::Field>& screenDerivedContextFields()
{
    static const QSet<PhosphorRules::Field> fields = {
        PhosphorRules::Field::ScreenId,          PhosphorEngineRules::MatchField::ActiveLayout,
        PhosphorRules::Field::ScreenOrientation, PhosphorRules::Field::ScreenWidth,
        PhosphorRules::Field::ScreenHeight,      PhosphorRules::Field::ScreenAspectRatio,
    };
    return fields;
}

/// The WINDOW-sourced fields buildRuleQueryForWindow cannot answer, so a
/// negated leaf on one of them would invert and fire for every window.
///
/// Deliberately NOT PhosphorRules::windowSourcedFields(): unlike the windowless
/// context resolvers, this query DOES engage most window fields (appId, title,
/// role, type, pid, the state / geometry / accessory flags, captionNormal), and
/// excluding a rule that merely negates one of those would drop legitimate
/// user rules. Only these five are unanswerable here — WindowClass is not
/// tracked daemon-side at all (the compositor reports appId), and the four
/// placement fields describe a placement that does not exist yet on the open
/// path, which is exactly what the buildRuleQueryForWindow doc calls "inert".
/// Inert holds for a POSITIVE leaf only; this closes the negated half.
inline const QSet<PhosphorRules::Field>& unanswerableWindowFields()
{
    static const QSet<PhosphorRules::Field> fields = {
        PhosphorRules::Field::WindowClass,          PhosphorEngineRules::MatchField::IsFloating,
        PhosphorEngineRules::MatchField::IsSnapped, PhosphorEngineRules::MatchField::Zone,
        PhosphorEngineRules::MatchField::IsTiled,
    };
    return fields;
}

/// Admission test for a resolver that stamps ScreenId but NOT Mode: every
/// caller that shares the evaluator's per-window memo (resolveCachedFiltered),
/// which must all pass this same test so the memo stays coherent (see
/// resolveCachedFiltered's precondition). Those are the open-routing channels
/// (applyOpenDesktopRouting, applyOpenScreenRouting,
/// applyOpenRoutingForTiling), the SnapToZone directive when it seeds the memo
/// (placementZonesByRule), and the RestorePosition and RestoreToZoneOnLogin
/// predicates (shouldRestoreFloatedPosition, shouldRestoreToZoneOnLogin).
///
/// CONSEQUENCE FOR RULE AUTHORS: a rule whose match references PhosphorEngineRules::MatchField::Mode
/// never applies any action those callers read: RouteToWorkspace,
/// RouteToScreen, RouteToDesktop, SnapToZone at open, RestorePosition and
/// RestoreToZoneOnLogin. The exclusion is not a local oversight: every cached
/// caller must pass an EQUIVALENT admit or the memo they share stops being
/// coherent, so lifting it for some of them is not a valid change. Making
/// Mode-scoped rules apply there means stamping Mode on every cached caller
/// (they do not all have the desktop and activity a mode lookup needs) or
/// splitting the memo, a rules-library change, not a call-site one.
inline const QSet<PhosphorRules::Field>& modeFieldSet()
{
    static const QSet<PhosphorRules::Field> fields = {
        PhosphorEngineRules::MatchField::Mode,
    };
    return fields;
}

inline const QSet<PhosphorRules::Field>& colorSchemeFieldSet()
{
    static const QSet<PhosphorRules::Field> fields = {
        PhosphorRules::Field::ColorScheme,
    };
    return fields;
}

inline bool admitScreenStamped(const PhosphorRules::Rule& rule)
{
    return !rule.match.referencesAnyField(neverStampedFields()) && !rule.match.referencesAnyField(modeFieldSet())
        && !rule.match.negatesAnyField(unanswerableWindowFields());
}

/// Admission test for a resolver that stamps BOTH ScreenId and Mode: the
/// uncached resolvers that know the window's desktop and activity (the float
/// verdict, the unfloat's zone fallback, the restore-size-on-unsnap verdict
/// and the scroll open params), reached directly or through
/// admissionForStamped. Mode stays admitted; only the never-stamped context
/// fields are excluded, plus the negated-only guard on the window fields this
/// query cannot answer.
inline bool admitScreenAndModeStamped(const PhosphorRules::Rule& rule)
{
    return !rule.match.referencesAnyField(neverStampedFields())
        && !rule.match.negatesAnyField(unanswerableWindowFields());
}

/// Admission test for a query that stamps NO context field at all (the
/// tab-color and drop-indicator paths, and any stamper whose inputs came
/// up empty): the screen-derived fields (ScreenId, ActiveLayout and the four
/// shape fields) join the exclusions, because valueForField answers an
/// ENGAGED empty for the string-valued ones and an absent value for the
/// sizes, and a `None{ScreenId Equals …}` group would then match for every
/// window — the same inversion documented above. The unanswerable-window-field
/// negation guard rides in from admitScreenStamped.
///
/// The name is about the CONTEXT stamps only: the window fields
/// buildRuleQueryForWindow does engage (appId, title, type, the state flags)
/// are answerable on all of these paths and stay admitted. VirtualDesktop,
/// Activity and ColorScheme are stamped by the builder itself, so they are
/// admitted here too — the fields this test additionally excludes over
/// admitScreenStamped are the screen-derived fields and (via that test) Mode.
inline bool admitNothingStamped(const PhosphorRules::Rule& rule)
{
    return admitScreenStamped(rule) && !rule.match.referencesAnyField(screenDerivedContextFields());
}

/// The admission test matching what the stampers actually LEFT on @p query,
/// rather than what the caller intended to stamp: an empty screen id returns
/// without stamping anything (stampScreenContext / stampScreenAndMode), and a
/// caller that stamped the screen but not Mode (stampScreenContext alone)
/// leaves Mode empty — admitting rules that reference an unstamped field
/// re-opens the negated-leaf inversion for that field. The layout registry is a
/// fatal-guarded constructor dependency, so "registry missing" is not a case
/// this has to cover.
inline auto admissionForStamped(const PhosphorRules::WindowQuery& query)
{
    if (query.screenId.isEmpty()) {
        return &admitNothingStamped;
    }
    return query.registeredValues.value(PhosphorEngineRules::MatchField::Mode).toString().isEmpty()
        ? &admitScreenStamped
        : &admitScreenAndModeStamped;
}

/// The screen-shape fields @p query leaves unanswered: ScreenOrientation and
/// ScreenAspectRatio while their token is empty, ScreenWidth and ScreenHeight
/// while disengaged. Mirrors PhosphorZones::RuleHelpers::unknownScreenShapeFields
/// (layoutregistry_rulehelpers_p.h, private to phosphor-zones, so it cannot be
/// called from here), which every context resolver there applies, so a window
/// rule and a context rule refuse the same shape leaves on the same screen.
inline std::uint8_t unknownScreenShapeMask(const PhosphorRules::WindowQuery& query) noexcept
{
    std::uint8_t mask = 0;
    if (query.screenOrientation.isEmpty()) {
        mask |= 0x01U;
    }
    if (!query.screenWidth) {
        mask |= 0x02U;
    }
    if (!query.screenHeight) {
        mask |= 0x04U;
    }
    if (query.screenAspectRatio.isEmpty()) {
        mask |= 0x08U;
    }
    return mask;
}

inline const QSet<PhosphorRules::Field>& unknownScreenShapeFieldSet(std::uint8_t mask)
{
    static const std::array<QSet<PhosphorRules::Field>, 16> table = []() {
        std::array<QSet<PhosphorRules::Field>, 16> sets;
        for (std::uint8_t m = 1; m < 16; ++m) {
            if ((m & 0x01U) != 0) {
                sets[m].insert(PhosphorRules::Field::ScreenOrientation);
            }
            if ((m & 0x02U) != 0) {
                sets[m].insert(PhosphorRules::Field::ScreenWidth);
            }
            if ((m & 0x04U) != 0) {
                sets[m].insert(PhosphorRules::Field::ScreenHeight);
            }
            if ((m & 0x08U) != 0) {
                sets[m].insert(PhosphorRules::Field::ScreenAspectRatio);
            }
        }
        return sets;
    }();
    return table[mask & 0x0FU];
}

struct QueryAdmitPredicate
{
    bool (*base)(const PhosphorRules::Rule&) = nullptr;
    std::uint8_t flags = 0;

    bool operator()(const PhosphorRules::Rule& rule) const
    {
        if (!base(rule)) {
            return false;
        }
        if ((flags & 0x10U) != 0 && rule.match.negatesAnyField(colorSchemeFieldSet())) {
            return false;
        }
        const std::uint8_t shapeMask = static_cast<std::uint8_t>(flags & 0x0FU);
        return shapeMask == 0 || !rule.match.negatesAnyField(unknownScreenShapeFieldSet(shapeMask));
    }
};
static_assert(sizeof(QueryAdmitPredicate) <= 16, "QueryAdmitPredicate must fit in std::function SBO");
static_assert(std::is_trivially_copyable_v<QueryAdmitPredicate>, "QueryAdmitPredicate must be trivially copyable");

/// Bind @p base to the per-query ColorScheme and screen-shape guards without heap allocation.
inline std::function<bool(const PhosphorRules::Rule&)> admitWith(bool (*base)(const PhosphorRules::Rule&),
                                                                 const PhosphorRules::WindowQuery& query)
{
    std::uint8_t flags = unknownScreenShapeMask(query);
    if (query.colorScheme.isEmpty()) {
        flags |= 0x10U;
    }
    if (flags == 0) {
        return base;
    }
    return QueryAdmitPredicate{base, flags};
}

} // namespace PhosphorEngineRuntime::RuleAdmission
