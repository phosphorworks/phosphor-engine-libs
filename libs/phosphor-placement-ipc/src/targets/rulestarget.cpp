// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "rulestarget.h"

#include <PhosphorPlacementIpc/Names.h>

#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/RuleService.h>
#include <PhosphorWorkspaces/VirtualDesktopManager.h>

#include <QHash>
#include <QJsonDocument>
#include <QUuid>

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
        return fail(Error::NoRule.data(), QStringLiteral("no rule '%1'").arg(id));
    }
    return *it;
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
        {.name = QStringLiteral("id"), .description = QStringLiteral("The ID of the rule.")},
        {.name = QStringLiteral("name"), .description = QStringLiteral("The name for the user.")},
        {.name = QStringLiteral("enabled"), .description = QStringLiteral("Whether it is on.")},
        {.name = QStringLiteral("priority"), .description = QStringLiteral("The highest one wins.")},
        {.name = QStringLiteral("match"), .description = QStringLiteral("What it is for.")},
        {.name = QStringLiteral("actions"), .description = QStringLiteral("What it does.")},
    };
    return {
        {.name = QStringLiteral("status"),
         .lockClass = IpcLockClass::Allowed,
         .description = QStringLiteral("The state of the rules, without their content."),
         .result = {.description = QStringLiteral("The state."),
                    .fields = {{.name = QStringLiteral("revision"),
                                .description = QStringLiteral("The one of the last event `changed`.")},
                               {.name = QStringLiteral("count"), .description = QStringLiteral("How many there are.")},
                               {.name = QStringLiteral("persisted"),
                                .description = QStringLiteral(
                                    "False when the file does not have the last change since the start of the host.")},
                               {.name = QStringLiteral("windowRulesHeldOnRenumber"),
                                .description = QStringLiteral(
                                    "Whether the last new numbers of the desktops left the rules for windows as they "
                                    "are.")}}}},
        {.name = QStringLiteral("list"),
         .lockClass = IpcLockClass::Refused,
         .description = QStringLiteral("The rules in their order. A match can hold the title of a window."),
         .result = {.description = QStringLiteral("One entry for each rule."), .fields = fields}},
        {.name = QStringLiteral("get"),
         .lockClass = IpcLockClass::Refused,
         .description = QStringLiteral("One rule."),
         .arguments = {{.name = QStringLiteral("id"), .description = QStringLiteral("The ID.")}},
         .result = {.description = QStringLiteral("The rule."), .fields = fields},
         .errors = {{QString(Error::NoRule), QStringLiteral("There is no such rule.")}}},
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
