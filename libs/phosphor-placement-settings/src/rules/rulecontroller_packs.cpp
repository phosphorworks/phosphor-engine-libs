// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The rules that name a shader pack, for the delete of a pack. All methods are
// members of RuleController. Same class as rulecontroller.cpp, separate
// translation unit.

#include "rulecontroller.h"

#include <PhosphorEngineRules/ActionParams.h>
#include <PhosphorEngineRules/ActionTypes.h>
#include <PhosphorRules/Rule.h>
#include <PhosphorRules/RuleAction.h>

#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>

namespace PhosphorPlacementSettings {

namespace {

namespace ActionParam = PhosphorEngineRules::ActionParam;
namespace ActionType = PhosphorEngineRules::ActionType;

QLatin1StringView actionTypeOf(PackFamily family)
{
    switch (family) {
    case PackFamily::Animation:
        return ActionType::OverrideAnimationShader;
    case PackFamily::Decoration:
        return ActionType::OverrideDecorationChain;
    case PackFamily::Overlay:
        return ActionType::OverrideOverlayShader;
    }
    Q_UNREACHABLE_RETURN({});
}

/// @p action without the pack @p id, or nothing when it does not name it.
std::optional<PhosphorRules::RuleAction> withoutPack(const PhosphorRules::RuleAction& action, PackFamily family,
                                                     const QString& id)
{
    if (action.type != actionTypeOf(family)) {
        return std::nullopt;
    }
    PhosphorRules::RuleAction next = action;
    if (family != PackFamily::Decoration) {
        if (action.params.value(ActionParam::EffectId).toString() != id) {
            return std::nullopt;
        }
        next.params.insert(ActionParam::EffectId, QString());
        next.params.remove(ActionParam::Params);
        next.params.remove(ActionParam::PresetId);
        return next;
    }
    const QJsonArray chain = action.params.value(ActionParam::Chain).toArray();
    QJsonArray rest;
    for (const QJsonValue& entry : chain) {
        if (entry.toString() != id) {
            rest.append(entry);
        }
    }
    if (rest.size() == chain.size()) {
        return std::nullopt;
    }
    next.params.insert(ActionParam::Chain, rest);
    for (const QLatin1StringView key : {ActionParam::Params, ActionParam::PresetIds}) {
        if (!next.params.contains(key)) {
            continue;
        }
        QJsonObject values = next.params.value(key).toObject();
        values.remove(id);
        if (values.isEmpty()) {
            next.params.remove(key);
        } else {
            next.params.insert(key, values);
        }
    }
    return next;
}

} // namespace

QList<PackUse> RuleController::packUses(PackFamily family, const QString& id) const
{
    QList<PackUse> uses;
    for (const PhosphorRules::Rule& rule : m_model.rules()) {
        if (rule.managed) {
            continue;
        }
        bool isUsed = false;
        bool hasOthers = true;
        for (const PhosphorRules::RuleAction& action : rule.actions) {
            if (const auto next = withoutPack(action, family, id)) {
                isUsed = true;
                hasOthers = hasOthers && !next->params.value(ActionParam::Chain).toArray().isEmpty();
            }
        }
        if (isUsed) {
            uses.append(PackUse{.label = m_model.titleFor(rule), .hasOthers = hasOthers});
        }
    }
    return uses;
}

void RuleController::dropPack(PackFamily family, const QString& id)
{
    QList<PhosphorRules::Rule> rules;
    bool isChanged = false;
    for (PhosphorRules::Rule rule : m_model.rules()) {
        if (rule.managed) {
            continue;
        }
        for (PhosphorRules::RuleAction& action : rule.actions) {
            if (const auto next = withoutPack(action, family, id)) {
                action = *next;
                isChanged = true;
            }
        }
        rules.append(rule);
    }
    if (isChanged) {
        stageUserRules(rules);
    }
}

} // namespace PhosphorPlacementSettings
