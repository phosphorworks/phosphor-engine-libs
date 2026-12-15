// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRules/ExclusionRules.h>

#include <PhosphorEngineRules/ActionTypes.h>

#include <PhosphorRules/MatchExpression.h>
#include <PhosphorRules/MatchTypes.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorRules/Rule.h>
#include <PhosphorRules/RuleSet.h>

#include <QSet>
#include <QStringView>

#include <utility>

namespace PhosphorEngineRules {

using namespace PhosphorRules;
namespace ExclusionRules {

namespace {

// True iff @p rule carries at least one action whose `type` matches
// @p actionType. File-local, with five call sites across the three helper
// predicates below (rulesWithAction, rulesWithEitherAction,
// isPlacementExclusion), which the public slicers and the pattern harvester
// reach transitively; it stays here because every caller is in this file
// and the predicate is meaningless without a concrete action-type
// vocabulary to apply it to.
bool ruleHasAction(const Rule& rule, QLatin1StringView actionType)
{
    for (const RuleAction& action : rule.actions) {
        // Compare via Qt6's `QString::operator==(QLatin1StringView)` overload
        // — wrapping in `QString(actionType)` would heap-allocate per rule
        // for a comparison the overload performs without allocation.
        if (action.type == actionType) {
            return true;
        }
    }
    return false;
}

// Walk @p source and return a derived `RuleSet` containing only
// the ENABLED rules whose action list includes @p actionType. Rule ids,
// priorities, and matches are copied verbatim — the derived set gets
// bound to a `RuleEvaluator` downstream and has to preserve the
// source rule's resolution semantics exactly. An empty source yields
// an empty set so callers keep a `!set.isEmpty()` fast path.
RuleSet rulesWithAction(const RuleSet& source, QLatin1StringView actionType)
{
    QList<Rule> kept;
    const QList<Rule>& rules = source.rules();
    for (qsizetype i = 0; i < rules.size(); ++i) {
        const Rule& rule = rules.at(i);
        if (rule.enabled && ruleHasAction(rule, actionType)) {
            if (kept.isEmpty()) {
                kept.reserve(rules.size() - i);
            }
            kept.append(rule);
        }
    }
    RuleSet derived;
    if (!kept.isEmpty()) {
        derived.setRules(kept);
    }
    return derived;
}

// Two-action variant for the decoration union slice (Exclude ∪
// ExcludeDecorations). Kept separate from rulesWithAction rather than
// generalized to a list parameter: one caller with exactly two types, and
// the flat second check keeps the per-rule cost at two non-allocating
// comparisons. (The placement union walks its own loop through
// isPlacementExclusion below, because its membership predicate is shared
// with the pattern harvester.)
RuleSet rulesWithEitherAction(const RuleSet& source, QLatin1StringView actionTypeA, QLatin1StringView actionTypeB)
{
    QList<Rule> kept;
    const QList<Rule>& rules = source.rules();
    for (qsizetype i = 0; i < rules.size(); ++i) {
        const Rule& rule = rules.at(i);
        if (rule.enabled && (ruleHasAction(rule, actionTypeA) || ruleHasAction(rule, actionTypeB))) {
            if (kept.isEmpty()) {
                kept.reserve(rules.size() - i);
            }
            kept.append(rule);
        }
    }
    RuleSet derived;
    if (!kept.isEmpty()) {
        derived.setRules(kept);
    }
    return derived;
}

// The ONE placement-exclusion membership predicate, shared by
// `excludePlacementRulesFrom` and `applicationExcludePatternsFrom` so the
// slice the engines bind and the AppId harvest the placement prune
// walks can never diverge — a third placement-exclusion action added to
// one and not the other would let the engines refuse windows whose stale
// placement records are never pruned.
bool isPlacementExclusion(const Rule& rule)
{
    return ruleHasAction(rule, ActionType::Exclude) || ruleHasAction(rule, ActionType::ExcludePlacement);
}

} // namespace

RuleSet excludeRulesFrom(const RuleSet& source)
{
    return rulesWithAction(source, ActionType::Exclude);
}

RuleSet excludePlacementRulesFrom(const RuleSet& source)
{
    // Membership must stay in lockstep with applicationExcludePatternsFrom's
    // harvest filter — both go through isPlacementExclusion.
    QList<Rule> kept;
    const QList<Rule>& rules = source.rules();
    for (qsizetype i = 0; i < rules.size(); ++i) {
        const Rule& rule = rules.at(i);
        if (rule.enabled && isPlacementExclusion(rule)) {
            if (kept.isEmpty()) {
                kept.reserve(rules.size() - i);
            }
            kept.append(rule);
        }
    }
    RuleSet derived;
    if (!kept.isEmpty()) {
        derived.setRules(kept);
    }
    return derived;
}

RuleSet excludeDecorationsRulesFrom(const RuleSet& source)
{
    return rulesWithEitherAction(source, ActionType::Exclude, ActionType::ExcludeDecorations);
}

RuleSet excludeAnimationsRulesFrom(const RuleSet& source)
{
    return rulesWithAction(source, ActionType::ExcludeAnimations);
}

QStringList applicationExcludePatternsFrom(const RuleSet& source)
{
    constexpr qsizetype kLinearDedupLimit = 32;
    QStringList patterns;
    QSet<QString> seenSet;
    for (const Rule& rule : source.rules()) {
        if (!rule.enabled || !isPlacementExclusion(rule)) {
            continue;
        }
        const MatchExpression& match = rule.match;
        if (match.kind() != MatchExpression::Kind::Leaf) {
            continue;
        }
        const MatchExpression::Predicate& leaf = match.predicate();
        if (leaf.field != Field::AppId || leaf.op != Operator::AppIdMatches) {
            continue;
        }
        const QString raw = leaf.value.toString();
        const QStringView trimmed = QStringView(raw).trimmed();
        if (trimmed.isEmpty()) {
            continue;
        }
        if (seenSet.isEmpty()) {
            bool duplicate = false;
            for (const QString& existing : std::as_const(patterns)) {
                if (QStringView(existing) == trimmed) {
                    duplicate = true;
                    break;
                }
            }
            if (duplicate) {
                continue;
            }
            QString pattern = (trimmed.size() == raw.size()) ? raw : trimmed.toString();
            if (patterns.size() == kLinearDedupLimit) {
                seenSet.reserve(patterns.size() * 2);
                for (const QString& existing : std::as_const(patterns)) {
                    seenSet.insert(existing);
                }
                seenSet.insert(pattern);
            }
            patterns.append(std::move(pattern));
        } else {
            QString pattern = (trimmed.size() == raw.size()) ? raw : trimmed.toString();
            if (seenSet.contains(pattern)) {
                continue;
            }
            seenSet.insert(pattern);
            patterns.append(std::move(pattern));
        }
    }
    return patterns;
}

} // namespace ExclusionRules
} // namespace PhosphorEngineRules
