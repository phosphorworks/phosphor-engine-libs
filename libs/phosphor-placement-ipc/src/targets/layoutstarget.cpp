// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "layoutstarget.h"

#include <PhosphorPlacementIpc/Names.h>

#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/LayoutService.h>
#include <PhosphorIpc/IpcProtocol.h>
#include <PhosphorLayoutApi/LayoutId.h>
#include <PhosphorZones/LayoutRegistry.h>

#include <QJsonDocument>
#include <QUuid>

namespace PhosphorPlacementIpc {

using PhosphorEngineRuntime::LayoutService;

namespace {

constexpr QLatin1StringView kId("id");
constexpr QLatin1StringView kKind("kind");

QByteArray compact(const QJsonObject& object)
{
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

/// The row of the layout list with the names of this interface.
QJsonObject toSummary(QJsonObject row)
{
    const bool isTemplate = row.take(QLatin1StringView("isScrollingTemplate")).toBool();
    const bool isAlgorithm = row.take(QLatin1StringView("isAutotile")).toBool();
    row.remove(QLatin1StringView("category"));
    row.insert(kKind, isTemplate ? LayoutKind::Template : isAlgorithm ? LayoutKind::Algorithm : LayoutKind::Zones);
    row.insert(QLatin1StringView("name"), row.take(QLatin1StringView("displayName")));
    row.insert(QLatin1StringView("hidden"), row.take(QLatin1StringView("hiddenFromSelector")).toBool());
    row.insert(QLatin1StringView("aspectRatio"), row.take(QLatin1StringView("aspectRatioClass")));
    return row;
}

} // namespace

LayoutsTarget::LayoutsTarget(PhosphorEngineRuntime::EngineRuntime* runtime)
    : EngineTarget(runtime)
    , m_known(contents())
{
    LayoutService* const service = engine()->layoutService();
    watch(service, &LayoutService::layoutListChanged);
    watch(service, &LayoutService::layoutChanged);
    watch(service, &LayoutService::layoutPropertyChanged);
    watch(service, &LayoutService::layoutCreated);
    watch(service, &LayoutService::layoutDeleted);
    watch(service, &LayoutService::scrollingTemplatesChanged);
}

QList<QJsonObject> LayoutsTarget::summaries() const
{
    const QStringList rows = engine()->layoutService()->getLayoutList();
    QList<QJsonObject> result;
    result.reserve(rows.size());
    for (const QString& row : rows) {
        result.append(toSummary(QJsonDocument::fromJson(row.toUtf8()).object()));
    }
    return result;
}

QJsonObject LayoutsTarget::fullLayout(const QString& id, const QString& kind) const
{
    LayoutService* const service = engine()->layoutService();
    QJsonObject layout;
    if (kind == LayoutKind::Template) {
        const QJsonArray templates = QJsonDocument::fromJson(service->getScrollingTemplates().toUtf8()).array();
        for (const QJsonValue& entry : templates) {
            if (entry.toObject().value(kId).toString() == id) {
                layout = entry.toObject();
            }
        }
    } else {
        layout = QJsonDocument::fromJson(service->getLayout(id).toUtf8()).object();
    }
    layout.insert(kKind, kind);
    return layout;
}

QHash<QString, QByteArray> LayoutsTarget::contents() const
{
    QHash<QString, QByteArray> result;
    const QList<QJsonObject> layouts = summaries();
    result.reserve(layouts.size());
    for (const QJsonObject& summary : layouts) {
        const QString id = summary.value(kId).toString();
        const QString kind = summary.value(kKind).toString();
        // The whole preview of an algorithm runs its script. The summary has a
        // small one, and the settings are the rest.
        const QJsonObject content = kind == LayoutKind::Algorithm
            ? engine()->layoutManager()->loadAutotileOverrides(PhosphorLayout::LayoutId::extractAlgorithmId(id))
            : fullLayout(id, kind);
        result.insert(id, compact(summary) + compact(content));
    }
    return result;
}

QJsonArray LayoutsTarget::list(const QString& kind)
{
    if (!kind.isEmpty() && kind != LayoutKind::Zones && kind != LayoutKind::Template && kind != LayoutKind::Algorithm) {
        failArgument(QStringLiteral("kind"), QStringLiteral("no kind '%1'").arg(kind));
        return {};
    }
    refresh();
    QJsonArray result;
    const QList<QJsonObject> layouts = summaries();
    for (const QJsonObject& summary : layouts) {
        if (kind.isEmpty() || summary.value(kKind).toString() == kind) {
            result.append(summary);
        }
    }
    return result;
}

QJsonObject LayoutsTarget::get(const QString& id)
{
    refresh();
    const QUuid uuid = QUuid::fromString(id);
    const QString known = uuid.isNull() ? id : uuid.toString();
    const QList<QJsonObject> layouts = summaries();
    for (const QJsonObject& summary : layouts) {
        if (summary.value(kId).toString() == known) {
            return fullLayout(known, summary.value(kKind).toString());
        }
    }
    return fail(PhosphorIpc::ErrorCode::NoLayout, QStringLiteral("no layout '%1'").arg(id));
}

void LayoutsTarget::refresh()
{
    stopTimer();
    if (!engine()) {
        return;
    }
    logRead("layouts");
    const QHash<QString, QByteArray> now = contents();
    QStringList changedIds;
    QStringList removedIds;
    for (auto it = now.cbegin(); it != now.cend(); ++it) {
        if (m_known.value(it.key()) != it.value()) {
            changedIds.append(it.key());
        }
    }
    for (auto it = m_known.cbegin(); it != m_known.cend(); ++it) {
        if (!now.contains(it.key())) {
            removedIds.append(it.key());
        }
    }
    m_known = now;
    if (changedIds.isEmpty() && removedIds.isEmpty()) {
        return;
    }
    changedIds.sort();
    removedIds.sort();
    Q_EMIT changed({{QStringLiteral("revision"), ++m_revision},
                    {QStringLiteral("changed"), QJsonArray::fromStringList(changedIds)},
                    {QStringLiteral("removed"), QJsonArray::fromStringList(removedIds)}});
}

QList<PhosphorIpc::IpcFunctionInfo> LayoutsTarget::functionInfo()
{
    using namespace PhosphorIpc;
    return {
        {.name = QStringLiteral("list"),
         .lockClass = IpcLockClass::Allowed,
         .description = QStringLiteral("The layouts, in the order for the user."),
         .arguments = {{.name = QStringLiteral("kind"),
                        .description = QStringLiteral("`zones`, `template` or `algorithm`. Empty is each kind.")}},
         .result = {.description = QStringLiteral("One entry for each layout, with what a preview needs. An algorithm "
                                                  "has more members, which tell what it supports."),
                    .fields = {{.name = QStringLiteral("id"),
                                .description = QStringLiteral("The ID for each argument `layout` or `template`.")},
                               {.name = QStringLiteral("kind"),
                                .description = QStringLiteral("`zones`, `template` or `algorithm`.")},
                               {.name = QStringLiteral("name"), .description = QStringLiteral("The name.")},
                               {.name = QStringLiteral("description"),
                                .description = QStringLiteral("Only when it has one.")},
                               {.name = QStringLiteral("zones"),
                                .description = QStringLiteral(
                                    "The preview: x, y, width and height from 0 to 1, and `zoneNumber`.")},
                               {.name = QStringLiteral("hidden"),
                                .description = QStringLiteral("Whether the layout picker leaves it out.")},
                               {.name = QStringLiteral("autoAssign"),
                                .description = QStringLiteral("Whether new windows go to an empty zone.")},
                               {.name = QStringLiteral("aspectRatio"),
                                .description = QStringLiteral("The class of the screens that it is for.")},
                               {.name = QStringLiteral("isSystem"),
                                .description = QStringLiteral("Whether it comes with the program.")}}},
         .errors = {{QString::fromLatin1(ErrorCode::InvalidArg), QStringLiteral("There is no such kind.")}}},
        {.name = QStringLiteral("get"),
         .lockClass = IpcLockClass::Allowed,
         .description =
             QStringLiteral("One layout with everything that its file has. For an algorithm, it is the preview "
                            "with the saved settings."),
         .arguments = {{.name = QStringLiteral("id"), .description = QStringLiteral("The ID.")}},
         .result = {.description = QStringLiteral("The members of the layout, and `kind`."),
                    .fields = {{.name = QStringLiteral("id"), .description = QStringLiteral("The ID.")},
                               {.name = QStringLiteral("kind"),
                                .description = QStringLiteral("`zones`, `template` or `algorithm`.")},
                               {.name = QStringLiteral("name"), .description = QStringLiteral("The name.")}}},
         .errors = {{QString::fromLatin1(ErrorCode::NoLayout), QStringLiteral("There is no such layout.")}}},
    };
}

QList<PhosphorIpc::IpcEventInfo> LayoutsTarget::eventInfo()
{
    return {{.name = QString(Event::Changed),
             .description = QStringLiteral("Layouts came, went or changed, or the preview in the summary of an "
                                           "algorithm did. A new order alone sends no event."),
             .arguments = {{.name = QStringLiteral("change"),
                            .description = QStringLiteral(
                                "`revision` grows by one with each event. `changed` and `removed` have IDs.")}},
             .query = QStringLiteral("list")}};
}

} // namespace PhosphorPlacementIpc
