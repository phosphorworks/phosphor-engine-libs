// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "rulechange.h"

#include <PhosphorRules/MatchExpression.h>
#include <PhosphorRules/RuleAction.h>

#include <QJsonArray>
#include <QJsonValue>
#include <QLatin1StringView>
#include <QList>
#include <QString>
#include <QUuid>

#include <algorithm>
#include <initializer_list>
#include <optional>

namespace PhosphorPlacementIpc {

using PhosphorRules::ActionRegistry;
using PhosphorRules::MatchExpression;
using PhosphorRules::Rule;
using PhosphorRules::RuleAction;

namespace {

constexpr QLatin1StringView kRuleId("id");
constexpr QLatin1StringView kRuleName("name");
constexpr QLatin1StringView kRuleEnabled("enabled");
constexpr QLatin1StringView kRulePriority("priority");
constexpr QLatin1StringView kRuleManaged("managed");
constexpr QLatin1StringView kRuleMatch("match");
constexpr QLatin1StringView kRuleActions("actions");
constexpr QLatin1StringView kRuleType("type");
constexpr QLatin1StringView kMatchAll("all");
constexpr QLatin1StringView kMatchAny("any");
constexpr QLatin1StringView kMatchNone("none");
constexpr QLatin1StringView kMatchField("field");
constexpr QLatin1StringView kMatchOperator("op");
constexpr QLatin1StringView kMatchValue("value");

std::unexpected<RuleFault> ruleFault(const QString& path, const QString& message)
{
    return std::unexpected(RuleFault{.message = message, .path = path});
}

/// The parts of a match that the engine does not know. It cannot check them.
void collectOpaque(const MatchExpression& match, QList<QJsonObject>& leaves)
{
    if (match.isOpaque()) {
        leaves.append(match.opaqueJson());
    } else if (match.hasOpaqueLeaf()) {
        const QList<MatchExpression> children = match.children();
        for (const MatchExpression& child : children) {
            collectOpaque(child, leaves);
        }
    }
}

/// Checks the part with the place @p path and the parts in it. The fault has the
/// innermost place. An unknown part must be in @p known, which then has one less.
std::expected<void, RuleFault> checkPart(const QJsonObject& part, const QString& path, QList<QJsonObject>& known)
{
    for (const QLatin1StringView group : {kMatchAll, kMatchAny, kMatchNone}) {
        const QJsonValue children = part.value(group);
        if (!children.isArray()) {
            continue;
        }
        for (auto it = part.begin(); it != part.end(); ++it) {
            if (it.key() != group) {
                return ruleFault(path + QLatin1Char('.') + it.key(),
                                 QStringLiteral("'%1' cannot be beside '%2'").arg(it.key(), group));
            }
        }
        const QJsonArray parts = children.toArray();
        for (qsizetype i = 0; i < parts.size(); ++i) {
            const QString place = QStringLiteral("%1.%2[%3]").arg(path, group).arg(i);
            if (!parts.at(i).isObject()) {
                return ruleFault(place, QStringLiteral("a part of a match is an object"));
            }
            if (auto checked = checkPart(parts.at(i).toObject(), place, known); !checked) {
                return checked;
            }
        }
        return {};
    }
    const std::optional<MatchExpression> leaf = MatchExpression::fromJson(part);
    if (!leaf) {
        return ruleFault(path, QStringLiteral("this is not a match"));
    }
    if (leaf->isOpaque()) {
        return known.removeOne(part) ? std::expected<void, RuleFault>()
                                     : ruleFault(path, QStringLiteral("no such field"));
    }
    for (auto it = part.begin(); it != part.end(); ++it) {
        if (it.key() != kMatchField && it.key() != kMatchOperator && it.key() != kMatchValue) {
            return ruleFault(path + QLatin1Char('.') + it.key(),
                             QStringLiteral("a match has no member '%1'").arg(it.key()));
        }
    }
    return {};
}

std::expected<void, RuleFault> checkMatch(const QJsonValue& value, const Rule* before)
{
    const QString path{kRuleMatch};
    if (!value.isObject()) {
        return ruleFault(path, QStringLiteral("'match' is not an object"));
    }
    QList<QJsonObject> known;
    if (before) {
        collectOpaque(before->match, known);
    }
    if (auto checked = checkPart(value.toObject(), path, known); !checked) {
        return checked;
    }
    // Too many levels
    if (!MatchExpression::fromJson(value.toObject())) {
        return ruleFault(path, QStringLiteral("this is not a match"));
    }
    return {};
}

std::expected<void, RuleFault> checkActions(const QJsonValue& value, const Rule* before)
{
    const QJsonArray actions = value.toArray();
    if (actions.isEmpty()) {
        return ruleFault(QString(kRuleActions), QStringLiteral("'actions' is not a list with an action"));
    }
    // Each unknown action of the old rule counts one time.
    QList<RuleAction> known = before ? before->actions : QList<RuleAction>();
    for (qsizetype i = 0; i < actions.size(); ++i) {
        const QString path = QStringLiteral("%1[%2]").arg(kRuleActions).arg(i);
        const QJsonObject action = actions.at(i).toObject();
        const QString type = action.value(kRuleType).toString();
        if (type.isEmpty()) {
            return ruleFault(path, QStringLiteral("an action is an object with a 'type'"));
        }
        if (ActionRegistry::instance().isRegistered(type)) {
            if (!RuleAction::fromJson(action)) {
                return ruleFault(path, QStringLiteral("the parameters of the action '%1' are wrong").arg(type));
            }
            continue;
        }
        QJsonObject params = action;
        params.remove(kRuleType);
        const auto it = std::find_if(known.begin(), known.end(), [&](const RuleAction& candidate) {
            return candidate.type == type && candidate.params == params;
        });
        if (it == known.end()) {
            return ruleFault(path, QStringLiteral("no action '%1'").arg(type));
        }
        known.erase(it);
    }
    return {};
}

} // namespace

std::expected<Rule, RuleFault> readRule(const QJsonObject& object, const Rule* before)
{
    const std::initializer_list<QLatin1StringView> members{kRuleId,      kRuleName,  kRuleEnabled, kRulePriority,
                                                           kRuleManaged, kRuleMatch, kRuleActions};
    for (auto it = object.begin(); it != object.end(); ++it) {
        if (std::find(members.begin(), members.end(), it.key()) == members.end()) {
            return ruleFault(it.key(), QStringLiteral("a rule has no member '%1'").arg(it.key()));
        }
    }
    const QJsonValue name = object.value(kRuleName);
    if (!name.isUndefined() && !name.isString()) {
        return ruleFault(QString(kRuleName), QStringLiteral("'name' is not a text"));
    }
    const QJsonValue enabled = object.value(kRuleEnabled);
    if (!enabled.isUndefined() && !enabled.isBool()) {
        return ruleFault(QString(kRuleEnabled), QStringLiteral("'enabled' is not a bool"));
    }
    const QJsonValue priority = object.value(kRulePriority);
    // Two defaults, because toInt() gives its default for a number with a fraction.
    if (!priority.isUndefined() && priority.toInt(0) != priority.toInt(1)) {
        return ruleFault(QString(kRulePriority), QStringLiteral("'priority' is not a whole number"));
    }
    const QJsonValue managed = object.value(kRuleManaged);
    if (!managed.isUndefined() && managed != QJsonValue(before && before->managed)) {
        return ruleFault(QString(kRuleManaged), QStringLiteral("a client cannot change 'managed'"));
    }
    if (const auto checked = checkMatch(object.value(kRuleMatch), before); !checked) {
        return std::unexpected(checked.error());
    }
    if (const auto checked = checkActions(object.value(kRuleActions), before); !checked) {
        return std::unexpected(checked.error());
    }
    QJsonObject complete = object;
    if (!before) {
        complete.insert(kRuleId, QUuid::createUuid().toString());
    }
    std::optional<Rule> rule = Rule::fromJson(complete);
    if (!rule || !rule->isValid()) {
        return ruleFault(QString(), QStringLiteral("this is not a rule"));
    }
    rule->managed = before && before->managed;
    return *std::move(rule);
}

} // namespace PhosphorPlacementIpc
