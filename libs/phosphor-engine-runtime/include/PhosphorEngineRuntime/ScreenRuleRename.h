// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorEngine/OwnWorkspaceHoldLookup.h>
#include <PhosphorEngineRules/ActionParams.h>
#include <PhosphorEngineRules/ActionTypes.h>
#include <PhosphorEngineRules/ContextRuleBridge.h>
#include <PhosphorRules/Rule.h>

#include <QList>
#include <QSet>
#include <QString>
#include <QUuid>

#include <algorithm>
#include <optional>

namespace PhosphorEngineRuntime {

namespace detail {

/// @p match with every `ScreenId Equals` leaf, at any depth, that names the
/// screen @p oldId or one of its virtual screens moved to @p newId.
inline PhosphorRules::MatchExpression renameScreenLeaves(const PhosphorRules::MatchExpression& match,
                                                         const QString& oldId, const QString& newId)
{
    using PhosphorRules::Field;
    using PhosphorRules::MatchExpression;
    using PhosphorRules::Operator;
    if (match.isLeaf()) {
        if (!PhosphorEngineRules::ContextRuleBridge::isContextEqualsLeaf(match, Field::ScreenId)) {
            return match;
        }
        const QString renamed = PhosphorEngine::screenIdAfterRename(match.predicate().value.toString(), oldId, newId);
        return renamed.isEmpty() ? match : MatchExpression::makeLeaf(Field::ScreenId, Operator::Equals, renamed);
    }
    QList<MatchExpression> children;
    children.reserve(match.children().size());
    bool changed = false;
    for (const MatchExpression& child : match.children()) {
        children.append(renameScreenLeaves(child, oldId, newId));
        changed = changed || children.constLast() != child;
    }
    if (!changed) {
        return match;
    }
    switch (match.kind()) {
    case MatchExpression::Kind::Any:
        return MatchExpression::makeAny(children);
    case MatchExpression::Kind::None:
        return MatchExpression::makeNone(children);
    default:
        return MatchExpression::makeAll(children);
    }
}

} // namespace detail

/// @p rules after the screen @p oldId was renamed @p newId, or std::nullopt
/// when no rule changed. The identifier of an output flips between its bare
/// and its connector-qualified spelling when a monitor of the same model
/// connects or leaves. Its virtual screen configuration follows the flip, and
/// so do the rules that name the output or one of its virtual screens. These
/// are its modes, layouts, algorithms, templates, gaps and disable switches,
/// the window rules that match it and the rules that route windows to it.
///
/// A context setting that the bridge minted gets the id and the generated
/// name of the new tuple. Every other rule keeps its id and its name. An
/// assignment or a disable switch already under the new tuple, of the same
/// kind (the assignment, or the disable switch of the same mode), is from a
/// time when the output had the new id before. The moved one replaces it,
/// because the moved one is what the output used until now. Any other rule
/// is replaced only by a moved rule with its id.
///
/// A `ScreenId Equals` leaf matches without case, but this rename compares
/// with case, as every screen id in the daemon does. A leaf that a user wrote
/// in another case does not follow.
inline std::optional<QList<PhosphorRules::Rule>> renameScreenRules(const QList<PhosphorRules::Rule>& rules,
                                                                   const QString& oldId, const QString& newId)
{
    namespace Bridge = PhosphorEngineRules::ContextRuleBridge;
    namespace Type = PhosphorEngineRules::ActionType;
    if (oldId.isEmpty() || newId.isEmpty() || oldId == newId) {
        return std::nullopt;
    }
    // The context tuple of a context setting. Its kind is the disable mode
    // for a disable switch and empty for an assignment. Other context
    // settings (gaps, indicators and others) can sit beside those on one
    // tuple, so they have no kind and only their id can replace them.
    struct Slot
    {
        QString screenId;
        int desktop = 0;
        QString activity;
        std::optional<QString> kind;
        bool operator==(const Slot&) const = default;
    };
    const auto slotOf = [](const PhosphorRules::Rule& rule) -> std::optional<Slot> {
        Slot slot;
        if (!rule.match.isContextOnly() || Bridge::pinsNonDimensionContextField(rule.match)
            || !Bridge::contextDimsOf(rule.match, slot.screenId, slot.desktop, slot.activity)
            || !Bridge::detail::isContextSetting(rule, slot.screenId, slot.desktop, slot.activity)) {
            return std::nullopt;
        }
        if (const auto mode = Bridge::disableRuleMode(rule)) {
            slot.kind = *mode;
        } else if (std::any_of(rule.actions.cbegin(), rule.actions.cend(), [](const auto& action) {
                       return action.type == Type::SetEngineMode || action.type == Type::SetSnappingLayout
                           || action.type == Type::SetTilingAlgorithm || action.type == Type::SetScrollingTemplate;
                   })) {
            slot.kind = QString();
        }
        return slot;
    };
    // The target of a rule that routes windows to the output.
    const auto renameRouteTargets = [&oldId, &newId](PhosphorRules::Rule& rule) {
        bool changed = false;
        for (PhosphorRules::RuleAction& action : rule.actions) {
            if (action.type != Type::RouteToScreen) {
                continue;
            }
            const QString target = PhosphorEngine::screenIdAfterRename(
                action.params.value(PhosphorEngineRules::ActionParam::TargetScreenId).toString(), oldId, newId);
            if (!target.isEmpty()) {
                action.params.insert(PhosphorEngineRules::ActionParam::TargetScreenId, target);
                changed = true;
            }
        }
        return changed;
    };
    QList<PhosphorRules::Rule> renamed;
    renamed.reserve(rules.size());
    QList<bool> moved;
    moved.reserve(rules.size());
    QSet<QUuid> movedIds;
    QList<Slot> movedSlots;
    for (const PhosphorRules::Rule& rule : rules) {
        PhosphorRules::Rule copy = rule;
        copy.match = detail::renameScreenLeaves(rule.match, oldId, newId);
        const bool matchMoved = copy.match != rule.match;
        const bool routeMoved = renameRouteTargets(copy);
        if (!matchMoved && !routeMoved) {
            renamed.append(rule);
            moved.append(false);
            continue;
        }
        if (const auto slot = matchMoved ? slotOf(rule) : std::nullopt) {
            const QString newScreen = PhosphorEngine::screenIdAfterRename(slot->screenId, oldId, newId);
            if (!newScreen.isEmpty()) {
                Bridge::detail::remintContextRule(rule, copy, slot->screenId, slot->desktop, slot->activity, newScreen,
                                                  slot->desktop);
                if (slot->kind) {
                    movedSlots.append(Slot{newScreen, slot->desktop, slot->activity, slot->kind});
                }
            }
        }
        movedIds.insert(copy.id);
        renamed.append(copy);
        moved.append(true);
    }
    if (movedIds.isEmpty()) {
        return std::nullopt;
    }
    QList<PhosphorRules::Rule> deduped;
    deduped.reserve(renamed.size());
    for (qsizetype i = 0; i < renamed.size(); ++i) {
        const PhosphorRules::Rule& rule = renamed.at(i);
        if (!moved.at(i)) {
            if (movedIds.contains(rule.id)) {
                continue;
            }
            if (const auto slot = slotOf(rule); slot && slot->kind && movedSlots.contains(*slot)) {
                continue;
            }
        }
        deduped.append(rule);
    }
    return deduped;
}

} // namespace PhosphorEngineRuntime
