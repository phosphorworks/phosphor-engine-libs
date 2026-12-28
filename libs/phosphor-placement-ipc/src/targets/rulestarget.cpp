// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "rulestarget.h"

#include "rulechange.h"

#include <PhosphorPlacementIpc/Names.h>

#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/RuleService.h>
#include <PhosphorIpc/IpcProtocol.h>
#include <PhosphorRules/Rule.h>
#include <PhosphorWorkspaces/VirtualDesktopManager.h>

#include <QHash>
#include <QJsonDocument>
#include <QUuid>

#include <algorithm>
#include <utility>

namespace PhosphorPlacementIpc {

using PhosphorEngineRuntime::RuleService;
using PhosphorWorkspaces::VirtualDesktopManager;

namespace {

QHash<QString, QJsonObject> byId(const QJsonArray& rules)
{
    QHash<QString, QJsonObject> result;
    result.reserve(rules.size());
    for (const QJsonValue& rule : rules) {
        result.insert(rule.toObject().value(QLatin1StringView("id")).toString(), rule.toObject());
    }
    return result;
}

/// The end of the list without one.
QList<PhosphorRules::Rule>::iterator findRule(QList<PhosphorRules::Rule>& rules, const QString& id)
{
    const QUuid uuid = QUuid::fromString(id);
    return std::find_if(rules.begin(), rules.end(), [&uuid](const PhosphorRules::Rule& rule) {
        return rule.id == uuid;
    });
}

} // namespace

RulesTarget::RulesTarget(PhosphorEngineRuntime::EngineRuntime* runtime)
    : EngineTarget(runtime)
    , m_known(rules())
    , m_isHeldOnRenumber(engine()->ruleService()->windowRulesHeldOnRenumber())
{
    watch(engine()->ruleService(), &RuleService::rulesChanged, [this](bool isPersisted) {
        m_isPersisted = isPersisted;
        startTimer();
    });
    // The runtime decides there whether it holds the rules for windows.
    if (VirtualDesktopManager* const desktops = engine()->virtualDesktopManager()) {
        watch(desktops, &VirtualDesktopManager::desktopsRenumbered);
    }
}

QJsonArray RulesTarget::rules() const
{
    return QJsonDocument::fromJson(engine()->ruleService()->getAllRules().toUtf8())
        .object()
        .value(QLatin1StringView("rules"))
        .toArray();
}

QJsonObject RulesTarget::status()
{
    refresh();
    return {{QStringLiteral("revision"), m_revision},
            {QStringLiteral("count"), m_known.size()},
            {QStringLiteral("persisted"), m_isPersisted},
            {QStringLiteral("windowRulesHeldOnRenumber"), m_isHeldOnRenumber}};
}

QJsonArray RulesTarget::list()
{
    refresh();
    return m_known;
}

QJsonObject RulesTarget::get(const QString& id)
{
    refresh();
    const QUuid uuid = QUuid::fromString(id);
    const QHash<QString, QJsonObject> all = byId(m_known);
    const auto it = all.constFind(uuid.isNull() ? id : uuid.toString());
    if (it == all.cend()) {
        return failNoRule(id);
    }
    return *it;
}

QJsonObject RulesTarget::failNoRule(const QString& id)
{
    return fail(Error::NoRule.data(), QStringLiteral("no rule '%1'").arg(id));
}

QJsonObject RulesTarget::failWrite()
{
    return fail(PhosphorIpc::ErrorCode::WriteFailed,
                notWritten(engine()->ruleService()->fileInUse(), QStringLiteral("the rules were not written")));
}

QJsonObject RulesTarget::save(const QJsonObject& rule)
{
    const QString argument = QStringLiteral("rule");
    const QJsonValue id = rule.value(QLatin1StringView("id"));
    QList<PhosphorRules::Rule> rules = engine()->ruleService()->rulesForEdit();
    const auto it = id.isUndefined() ? rules.end() : findRule(rules, id.toString());
    if (!id.isUndefined() && it == rules.end()) {
        return failArgument(argument, QStringLiteral("no rule '%1'").arg(id.toString()), -1, QStringLiteral("id"));
    }
    const auto read = readRule(rule, it == rules.end() ? nullptr : &*it);
    if (!read) {
        return failArgument(argument, read.error().message, -1, read.error().path);
    }
    if (it == rules.end()) {
        rules.append(*read);
    } else {
        *it = *read;
    }
    return engine()->ruleService()->commitRules(rules) ? get(read->id.toString()) : failWrite();
}

QJsonObject RulesTarget::setEnabled(const QString& id, bool enabled)
{
    QList<PhosphorRules::Rule> rules = engine()->ruleService()->rulesForEdit();
    const auto it = findRule(rules, id);
    if (it == rules.end()) {
        return failNoRule(id);
    }
    it->enabled = enabled;
    return engine()->ruleService()->commitRules(rules) ? get(id) : failWrite();
}

QJsonObject RulesTarget::remove(const QString& id)
{
    QList<PhosphorRules::Rule> rules = engine()->ruleService()->rulesForEdit();
    const auto it = findRule(rules, id);
    if (it == rules.end()) {
        return failNoRule(id);
    }
    rules.erase(it);
    return engine()->ruleService()->commitRules(rules) ? QJsonObject() : failWrite();
}

void RulesTarget::refresh()
{
    stopTimer();
    if (!engine()) {
        return;
    }
    logRead("rules");
    const QJsonArray now = rules();
    const bool isHeld = engine()->ruleService()->windowRulesHeldOnRenumber();
    if (now == m_known && m_isPersisted == m_knownPersisted && isHeld == m_isHeldOnRenumber) {
        return;
    }
    const QHash<QString, QJsonObject> before = byId(std::exchange(m_known, now));
    const QHash<QString, QJsonObject> after = byId(now);
    QStringList changedIds;
    QStringList removedIds;
    for (auto it = after.cbegin(); it != after.cend(); ++it) {
        if (!before.contains(it.key()) || before.value(it.key()) != it.value()) {
            changedIds.append(it.key());
        }
    }
    for (auto it = before.cbegin(); it != before.cend(); ++it) {
        if (!after.contains(it.key())) {
            removedIds.append(it.key());
        }
    }
    changedIds.sort();
    removedIds.sort();
    m_knownPersisted = m_isPersisted;
    m_isHeldOnRenumber = isHeld;
    Q_EMIT changed({{QStringLiteral("revision"), ++m_revision},
                    {QStringLiteral("changed"), QJsonArray::fromStringList(changedIds)},
                    {QStringLiteral("removed"), QJsonArray::fromStringList(removedIds)},
                    {QStringLiteral("persisted"), m_isPersisted}});
}

QList<PhosphorIpc::IpcFunctionInfo> RulesTarget::functionInfo()
{
    using namespace PhosphorIpc;
    const QList<IpcResultField> fields{
        {.name = QStringLiteral("id"),
         .description = QStringLiteral("The ID of the rule."),
         .type = QStringLiteral("string")},
        {.name = QStringLiteral("name"),
         .description = QStringLiteral("The name for the user."),
         .type = QStringLiteral("string")},
        {.name = QStringLiteral("enabled"),
         .description = QStringLiteral("Whether it is on."),
         .type = QStringLiteral("boolean")},
        {.name = QStringLiteral("priority"),
         .description = QStringLiteral("The highest one wins."),
         .type = QStringLiteral("integer")},
        {.name = QStringLiteral("match"),
         .description = QStringLiteral("What it is for."),
         .type = QStringLiteral("object")},
        {.name = QStringLiteral("actions"),
         .description = QStringLiteral("What it does."),
         .type = QStringLiteral("array")},
        {.name = QStringLiteral("managed"),
         .description = QStringLiteral("True for a rule of the program, and missing for each other one. A client "
                                       "cannot change it."),
         .type = QStringLiteral("boolean")},
    };
    const IpcErrorInfo noRule{QString(Error::NoRule), QStringLiteral("There is no such rule.")};
    const IpcErrorInfo writeFailed{QString::fromLatin1(PhosphorIpc::ErrorCode::WriteFailed),
                                   QStringLiteral("The file was not written. No change was made.")};
    const IpcArgumentInfo idArgument{.name = QStringLiteral("id"), .description = QStringLiteral("The ID.")};
    return {
        {.name = QStringLiteral("status"),
         .lockClass = IpcLockClass::Allowed,
         .description = QStringLiteral("The state of the rules, without their content."),
         .result = {.description = QStringLiteral("The state."),
                    .fields = {{.name = QStringLiteral("revision"),
                                .description = QStringLiteral("The one of the last event `changed`."),
                                .type = QStringLiteral("integer")},
                               {.name = QStringLiteral("count"),
                                .description = QStringLiteral("How many there are."),
                                .type = QStringLiteral("integer")},
                               {.name = QStringLiteral("persisted"),
                                .description = QStringLiteral(
                                    "False when the file does not have the last change since the start of the host."),
                                .type = QStringLiteral("boolean")},
                               {.name = QStringLiteral("windowRulesHeldOnRenumber"),
                                .description = QStringLiteral(
                                    "Whether the last new numbers of the desktops left the rules for windows as they "
                                    "are."),
                                .type = QStringLiteral("boolean")}}}},
        {.name = QStringLiteral("list"),
         .lockClass = IpcLockClass::Refused,
         .description = QStringLiteral("The rules in their order. A match can hold the title of a window. The event "
                                       "changed tells another answer."),
         .result = {.description = QStringLiteral("One entry for each rule."), .fields = fields}},
        {.name = QStringLiteral("get"),
         .lockClass = IpcLockClass::Refused,
         .description = QStringLiteral("One rule. The event changed has the ID of a rule that changed."),
         .arguments = {idArgument},
         .result = {.description = QStringLiteral("The rule."), .fields = fields},
         .errors = {noRule}},
        {.name = QStringLiteral("save"),
         .lockClass = IpcLockClass::Refused,
         .description = QStringLiteral("Replaces the rule with the same ID, or makes a new one."),
         .arguments = {{.name = QStringLiteral("rule"),
                        .description = QStringLiteral(
                            "All of the rule, as `get` gives it. Without an `id`, it is a new one. Without the others, "
                            "it is on, its priority is 0 and it has no name.")}},
         .result = {.description = QStringLiteral("The rule."), .fields = fields},
         .errors = {{QString::fromLatin1(PhosphorIpc::ErrorCode::InvalidArg),
                     QStringLiteral("The rule is wrong, or no rule has the ID. The detail has the place in `path`, for "
                                    "example `actions[1]`. No change was made.")},
                    writeFailed},
         .effect = IpcEffect::Saved},
        {.name = QStringLiteral("setEnabled"),
         .lockClass = IpcLockClass::Refused,
         .description = QStringLiteral("Turns a rule on or off."),
         .arguments = {idArgument,
                       {.name = QStringLiteral("enabled"), .description = QStringLiteral("Whether it is on.")}},
         .result = {.description = QStringLiteral("The rule."), .fields = fields},
         .errors = {noRule, writeFailed},
         .effect = IpcEffect::Saved},
        {.name = QStringLiteral("remove"),
         .lockClass = IpcLockClass::Refused,
         .description = QStringLiteral("Deletes a rule."),
         .arguments = {idArgument},
         .result = {.description = QStringLiteral("Nothing.")},
         .errors = {noRule, writeFailed},
         .effect = IpcEffect::Saved},
    };
}

QList<PhosphorIpc::IpcEventInfo> RulesTarget::eventInfo()
{
    return {{.name = QString(Event::Changed),
             .description = QStringLiteral("Rules came, went, changed or have another order, or the status changed."),
             .arguments =
                 {{.name = QStringLiteral("change"),
                   .description = QStringLiteral(
                       "`revision` grows by one with each event. `changed` and `removed` have IDs, and both "
                       "are empty for a new order or status. `persisted` is false when the file was not written.")}},
             .query = QStringLiteral("status")}};
}

} // namespace PhosphorPlacementIpc
