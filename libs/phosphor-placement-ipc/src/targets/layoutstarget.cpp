// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "layoutstarget.h"

#include <PhosphorPlacementIpc/Names.h>

#include <PhosphorEngineRuntime/Constants.h>
#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/LayoutService.h>
#include <PhosphorEngineRuntime/Utils.h>
#include <PhosphorIpc/IpcProtocol.h>
#include <PhosphorLayoutApi/LayoutId.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/ZoneJsonKeys.h>

#include <QJsonDocument>
#include <QUuid>

#include <expected>

namespace PhosphorPlacementIpc {

using PhosphorEngineRuntime::LayoutService;

namespace {

constexpr QLatin1StringView kId("id");
constexpr QLatin1StringView kKind("kind");

QByteArray compact(const QJsonObject& object)
{
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

/// Whether the name is one after the engine cuts it.
bool hasName(const QJsonObject& layout)
{
    const QString name = layout.value(PhosphorZones::ZoneJsonKeys::Name).toString();
    return !PhosphorEngineRuntime::clampName(name).isEmpty();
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

QString LayoutsTarget::engineId(const QString& id)
{
    const QUuid uuid = QUuid::fromString(id);
    return uuid.isNull() ? id : uuid.toString();
}

std::optional<QJsonObject> LayoutsTarget::summary(const QString& id) const
{
    const QString known = engineId(id);
    const QList<QJsonObject> layouts = summaries();
    for (const QJsonObject& candidate : layouts) {
        if (candidate.value(kId).toString() == known) {
            return candidate;
        }
    }
    return std::nullopt;
}

QJsonObject LayoutsTarget::failNoLayout(const QString& id)
{
    return fail(PhosphorIpc::ErrorCode::NoLayout, QStringLiteral("no layout '%1'").arg(id));
}

QJsonObject LayoutsTarget::failWrite()
{
    return fail(PhosphorIpc::ErrorCode::WriteFailed, QStringLiteral("the layout was not written"));
}

QJsonObject LayoutsTarget::failLayout(const LayoutFault& fault)
{
    if (fault.isReadOnly) {
        return fail(Error::ReadOnly.data(), fault.message,
                    {{QLatin1String(PhosphorIpc::ErrorDetail::Path), fault.path}});
    }
    return failArgument(QStringLiteral("layout"), fault.message, -1, fault.path);
}

QJsonObject LayoutsTarget::written(const QString& id)
{
    return id.isEmpty() ? failWrite() : get(id);
}

QJsonObject LayoutsTarget::get(const QString& id)
{
    refresh();
    const std::optional<QJsonObject> known = summary(id);
    return known ? fullLayout(engineId(id), known->value(kKind).toString()) : failNoLayout(id);
}

QJsonObject LayoutsTarget::save(const QJsonObject& layout)
{
    QJsonObject content = layout;
    // `get` has these, and no file does or no client can change them.
    const QJsonValue kindValue = content.take(kKind);
    content.remove(PhosphorZones::ZoneJsonKeys::SystemSourcePath);
    content.remove(PhosphorZones::ZoneJsonKeys::IsSystem);
    const QJsonValue id = content.value(kId);
    QString kind = QString(LayoutKind::Zones);
    if (!id.isUndefined()) {
        const std::optional<QJsonObject> known = id.isString() ? summary(id.toString()) : std::nullopt;
        if (!known) {
            return failLayout({.message = QStringLiteral("no layout '%1'").arg(id.toString()), .path = QString(kId)});
        }
        kind = known->value(kKind).toString();
        content.insert(kId, engineId(id.toString()));
    } else if (kindValue == QJsonValue(QString(LayoutKind::Template))) {
        kind = QString(LayoutKind::Template);
    }
    if (!kindValue.isUndefined() && kindValue != QJsonValue(kind)) {
        return failLayout({.message = QStringLiteral("this is not the kind of the layout, or a client cannot make one"),
                           .path = QString(kKind)});
    }
    if (kind == LayoutKind::Zones && !id.isUndefined()) {
        // These stay when they are left out, and one of them limits the other one.
        const QJsonObject current = fullLayout(engineId(id.toString()), kind);
        for (const auto& key :
             {PhosphorZones::ZoneJsonKeys::MinAspectRatio, PhosphorZones::ZoneJsonKeys::MaxAspectRatio}) {
            if (!content.contains(key) && current.contains(key)) {
                content.insert(key, current.value(key));
            }
        }
    }
    const bool isTemplate = kind == LayoutKind::Template;
    const bool isAlgorithm = kind == LayoutKind::Algorithm;
    const auto checked = isTemplate ? checkTemplate(content)
        : isAlgorithm               ? checkAlgorithm(content, fullLayout(id.toString(), kind))
                                    : checkZoneLayout(content);
    if (!checked) {
        return failLayout(checked.error());
    }
    LayoutService* const service = engine()->layoutService();
    const auto text = [&content] {
        return QString::fromUtf8(compact(content));
    };
    if (isTemplate) {
        return written(service->saveScrollingTemplate(text()));
    }
    if (!id.isUndefined()) {
        return service->updateLayout(text()) ? get(id.toString()) : failWrite();
    }
    // The schema asks for an ID.
    content.insert(kId, QUuid::createUuid().toString());
    return written(service->createLayoutFromJson(text()));
}

QJsonObject LayoutsTarget::setFlags(const QString& id, const QJsonObject& flags)
{
    const std::optional<QJsonObject> before = summary(id);
    if (!before) {
        return failNoLayout(id);
    }
    const auto wanted = readFlags(flags, before->value(kKind).toString());
    if (!wanted) {
        return failArgument(QStringLiteral("flags"), wanted.error().message, -1, wanted.error().path);
    }
    LayoutService* const service = engine()->layoutService();
    // Of the others, only an algorithm has a switch, and only this one.
    const bool isWritten = before->value(kKind).toString() == LayoutKind::Zones
        ? service->setLayoutFlags(
              engineId(id),
              {.hidden = wanted->hidden, .autoAssign = wanted->autoAssign, .aspectRatioClass = wanted->aspectRatio})
        : !wanted->hidden || service->setLayoutHidden(id, *wanted->hidden);
    if (!isWritten) {
        return failWrite();
    }
    refresh();
    return summary(id).value_or(QJsonObject());
}

QJsonObject LayoutsTarget::duplicate(const QString& id)
{
    const std::optional<QJsonObject> known = summary(id);
    if (!known) {
        return failNoLayout(id);
    }
    const QString kind = known->value(kKind).toString();
    if (kind == LayoutKind::Algorithm) {
        return fail(Error::ReadOnly.data(), QStringLiteral("a client cannot make an algorithm"));
    }
    LayoutService* const service = engine()->layoutService();
    return written(kind == LayoutKind::Template ? service->duplicateScrollingTemplate(engineId(id))
                                                : service->duplicateLayout(engineId(id)));
}

void LayoutsTarget::remove(const QString& id)
{
    const std::optional<QJsonObject> known = summary(id);
    if (!known) {
        failNoLayout(id);
        return;
    }
    const QString kind = known->value(kKind).toString();
    if (kind == LayoutKind::Algorithm || known->value(QLatin1StringView("isSystem")).toBool()) {
        fail(Error::ReadOnly.data(), QStringLiteral("the program owns the layout '%1'").arg(id));
        return;
    }
    LayoutService* const service = engine()->layoutService();
    if (!(kind == LayoutKind::Template ? service->deleteScrollingTemplate(engineId(id))
                                       : service->deleteLayout(engineId(id)))) {
        failWrite();
        return;
    }
    refresh();
}

QJsonObject LayoutsTarget::importFile(const QString& path)
{
    const QString safePath = PhosphorEngineRuntime::Utils::sanitizeIOPath(path);
    if (safePath.isEmpty()) {
        return failArgument(QStringLiteral("path"), QStringLiteral("'%1' is not an absolute path").arg(path));
    }
    const std::expected<QJsonObject, QString> content = PhosphorZones::LayoutRegistry::readJsonFile(safePath);
    if (!content) {
        return fail(Error::FileError.data(), content.error());
    }
    LayoutService* const service = engine()->layoutService();
    if (!content->contains(PhosphorZones::ZoneJsonKeys::Zones) && content->contains(QLatin1StringView("columns"))) {
        // As with a layout, the engine repairs a wrong value of a file. Without a name,
        // there is nothing to repair.
        if (!content->value(QLatin1StringView("columns")).isArray() || !hasName(*content)) {
            return fail(Error::FileError.data(), QStringLiteral("'%1' is not a template").arg(safePath));
        }
        QJsonObject imported = *content;
        // The copy never replaces a template that is there.
        imported.remove(kId);
        return written(service->saveScrollingTemplate(QString::fromUtf8(compact(imported))));
    }
    if (!hasName(*content) || !PhosphorZones::LayoutRegistry::isLayoutJsonValid(*content, safePath)) {
        return fail(Error::FileError.data(), QStringLiteral("'%1' is not a layout").arg(safePath));
    }
    return written(service->importLayoutJson(*content));
}

void LayoutsTarget::exportFile(const QString& id, const QString& path)
{
    const std::optional<QJsonObject> known = summary(id);
    if (!known) {
        failNoLayout(id);
        return;
    }
    if (known->value(kKind).toString() == LayoutKind::Algorithm) {
        failArgument(QStringLiteral("id"), QStringLiteral("an algorithm is a script, and not a layout file"));
        return;
    }
    const QString safePath = PhosphorEngineRuntime::Utils::sanitizeIOPath(path);
    if (safePath.isEmpty()) {
        failArgument(QStringLiteral("path"), QStringLiteral("'%1' is not an absolute path").arg(path));
        return;
    }
    if (!engine()->layoutService()->exportLayout(engineId(id), safePath)) {
        fail(Error::FileError.data(), QStringLiteral("'%1' was not written").arg(safePath));
    }
}

void LayoutsTarget::edit(const QString& id, const QString& screen, const QString& kind)
{
    const std::optional<QJsonObject> known = id.isEmpty() ? std::nullopt : summary(id);
    if (!id.isEmpty() && !known) {
        failNoLayout(id);
        return;
    }
    const QString idKind = known ? known->value(kKind).toString() : kind;
    if (idKind != kind && !kind.isEmpty()) {
        failArgument(QStringLiteral("kind"), QStringLiteral("the layout has the kind '%1'").arg(idKind));
        return;
    }
    if (!known && !kind.isEmpty() && kind != LayoutKind::Template) {
        failArgument(QStringLiteral("kind"), QStringLiteral("without an ID, the kind is `template` or empty"));
        return;
    }
    if (!screen.isEmpty() && !screenArgument(screen)) {
        return;
    }
    LayoutService* const service = engine()->layoutService();
    const bool isOpen = idKind == LayoutKind::Template
        ? service->openEditorForScrollingTemplate(known ? engineId(id) : QString())
        : known            ? service->openEditorForLayoutOnScreen(engineId(id), screen)
        : screen.isEmpty() ? service->openEditor()
                           : service->openEditorForScreen(screen);
    if (!isOpen) {
        fail(Error::NoEditor.data(), QStringLiteral("the layout editor did not start"));
    }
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
    const IpcArgumentInfo idArgument{.name = QStringLiteral("id"), .description = QStringLiteral("The ID.")};
    const QList<IpcResultField> layoutFields{
        {.name = QStringLiteral("id"), .description = QStringLiteral("The ID."), .type = QStringLiteral("string")},
        {.name = QStringLiteral("kind"),
         .description = QStringLiteral("`zones`, `template` or `algorithm`."),
         .type = QStringLiteral("string")},
        {.name = QStringLiteral("name"), .description = QStringLiteral("The name."), .type = QStringLiteral("string")}};
    const IpcErrorInfo noLayout{QString::fromLatin1(ErrorCode::NoLayout), QStringLiteral("There is no such layout.")};
    const IpcErrorInfo writeFailed{QString::fromLatin1(ErrorCode::WriteFailed),
                                   QStringLiteral("The file was not written. No change was made.")};
    return {
        {.name = QStringLiteral("list"),
         .lockClass = IpcLockClass::Allowed,
         .description = QStringLiteral("The layouts, in the order for the user."),
         .arguments = {{.name = QStringLiteral("kind"),
                        .description = QStringLiteral("Empty is each kind."),
                        .allowedValues = {QString(), LayoutKind::Zones, LayoutKind::Template, LayoutKind::Algorithm}}},
         .result = {.description = QStringLiteral("One entry for each layout, with what a preview needs. An algorithm "
                                                  "has more members, which tell what it supports."),
                    .fields = {{.name = QStringLiteral("id"),
                                .description = QStringLiteral("The ID for each argument `layout` or `template`."),
                                .type = QStringLiteral("string")},
                               {.name = QStringLiteral("kind"),
                                .description = QStringLiteral("`zones`, `template` or `algorithm`."),
                                .type = QStringLiteral("string")},
                               {.name = QStringLiteral("name"),
                                .description = QStringLiteral("The name."),
                                .type = QStringLiteral("string")},
                               {.name = QStringLiteral("description"),
                                .description = QStringLiteral("Only when it has one."),
                                .type = QStringLiteral("string")},
                               {.name = QStringLiteral("zones"),
                                .description = QStringLiteral(
                                    "The preview: x, y, width and height from 0 to 1, and `zoneNumber`."),
                                .type = QStringLiteral("array")},
                               {.name = QStringLiteral("hidden"),
                                .description = QStringLiteral("Whether the layout picker leaves it out."),
                                .type = QStringLiteral("boolean")},
                               {.name = QStringLiteral("autoAssign"),
                                .description = QStringLiteral("Whether new windows go to an empty zone."),
                                .type = QStringLiteral("boolean")},
                               {.name = QStringLiteral("aspectRatio"),
                                .description = QStringLiteral("The class of the screens that it is for."),
                                .type = QStringLiteral("string")},
                               {.name = QStringLiteral("isSystem"),
                                .description = QStringLiteral("Whether it comes with the program."),
                                .type = QStringLiteral("boolean")}}},
         .errors = {{QString::fromLatin1(ErrorCode::InvalidArg), QStringLiteral("There is no such kind.")}}},
        {.name = QStringLiteral("get"),
         .lockClass = IpcLockClass::Allowed,
         .description = QStringLiteral(
             "One layout with everything that its file has. For an algorithm, it is the preview with the saved "
             "settings. The event changed has the ID of a layout that changed. For an algorithm, another number of "
             "windows in the settings brings the event settings.changed."),
         .arguments = {idArgument},
         .result = {.description = QStringLiteral("The members of the layout, and `kind`."), .fields = layoutFields},
         .errors = {noLayout}},
        {.name = QStringLiteral("save"),
         .lockClass = IpcLockClass::Refused,
         .description =
             QStringLiteral("Replaces the layout with the same ID, or makes a new one. Of an algorithm, only "
                            "the gaps, `overlayDisplayMode` and the allowed screens, desktops and "
                            "activities can change."),
         .arguments = {{.name = QStringLiteral("layout"),
                        .description = QStringLiteral(
                            "All of the layout, as `get` gives it. Without an `id`, it is a new one with zones, or a "
                            "template with the `kind` `template`. A member that is left out gets its default. Of a "
                            "layout with zones, `description`, `showZoneNumbers`, `defaultOrder`, `minAspectRatio`, "
                            "`maxAspectRatio`, `hiddenFromSelector` and `autoAssign` stay. Of an algorithm, leave out "
                            "`zones`: it is a preview, and an old one is `READ_ONLY`. A zone with the ID of a zone in "
                            "another layout gets a new ID.")}},
         .result = {.description = QStringLiteral("The layout, as from `get`."), .fields = layoutFields},
         .errors = {{QString::fromLatin1(ErrorCode::InvalidArg),
                     QStringLiteral("The layout is wrong, or no layout has the ID. The detail has the place in `path`, "
                                    "for example `zones[1].name`. No change was made.")},
                    {QString(Error::ReadOnly),
                     QStringLiteral(
                         "A client cannot change this member of an algorithm. The detail has its name in `path`.")},
                    writeFailed},
         .effect = IpcEffect::Saved},
        {.name = QStringLiteral("setFlags"),
         .lockClass = IpcLockClass::Refused,
         .description =
             QStringLiteral("Changes the switches of a layout, all of the given ones or none. `aspectRatio` of a "
                            "layout of the program makes a file of the user."),
         .arguments = {idArgument,
                       {.name = QStringLiteral("flags"),
                        .description = QStringLiteral(
                            "`hidden` and `autoAssign` as a bool, and `aspectRatio` as `any`, `standard`, `ultrawide`, "
                            "`super-ultrawide` or `portrait`. An algorithm has only `hidden`, and a template has "
                            "none.")}},
         .result = {.description = QStringLiteral("The entry of the layout in `list`."),
                    .fields = {{.name = QStringLiteral("id"),
                                .description = QStringLiteral("The ID."),
                                .type = QStringLiteral("string")},
                               {.name = QStringLiteral("hidden"),
                                .description = QStringLiteral("Whether the layout picker leaves it out."),
                                .type = QStringLiteral("boolean")},
                               {.name = QStringLiteral("autoAssign"),
                                .description = QStringLiteral("Whether new windows go to an empty zone."),
                                .type = QStringLiteral("boolean")},
                               {.name = QStringLiteral("aspectRatio"),
                                .description = QStringLiteral("The class of the screens that it is for."),
                                .type = QStringLiteral("string")}}},
         .errors = {noLayout,
                    {QString::fromLatin1(ErrorCode::InvalidArg),
                     QStringLiteral("A switch is wrong. The detail has its name in `path`. No change was made.")},
                    writeFailed},
         .effect = IpcEffect::Saved},
        {.name = QStringLiteral("duplicate"),
         .lockClass = IpcLockClass::Refused,
         .description = QStringLiteral("Makes a copy, which each screen, desktop and activity can use."),
         .arguments = {idArgument},
         .result = {.description = QStringLiteral("The copy, as from `get`."), .fields = layoutFields},
         .errors = {noLayout, {QString(Error::ReadOnly), QStringLiteral("It is an algorithm.")}, writeFailed},
         .effect = IpcEffect::Saved},
        {.name = QStringLiteral("remove"),
         .lockClass = IpcLockClass::Refused,
         .description = QStringLiteral("Deletes the file of the user. A changed layout of the program is then as the "
                                       "program has it."),
         .arguments = {idArgument},
         .result = {.description = QStringLiteral("Nothing.")},
         .errors = {noLayout,
                    {QString(Error::ReadOnly), QStringLiteral("The program owns it, and it has no file of the user.")},
                    writeFailed},
         .effect = IpcEffect::Saved},
        {.name = QStringLiteral("importFile"),
         .lockClass = IpcLockClass::Refused,
         .description = QStringLiteral("Makes a layout or a template from a file. It gets a new ID when the ID is in "
                                       "use, and a template always does. A layout is then for each screen, desktop and "
                                       "activity, and it is not hidden. A long name is cut. A wrong value that the "
                                       "format of the file allows is repaired or left out, as with each layout file."),
         .arguments = {{.name = QStringLiteral("path"), .description = QStringLiteral("The absolute path.")}},
         .result = {.description = QStringLiteral("The layout, as from `get`."), .fields = layoutFields},
         .errors = {{QString::fromLatin1(ErrorCode::InvalidArg), QStringLiteral("The path is not absolute.")},
                    {QString(Error::FileError),
                     QStringLiteral("The file cannot be read, or it does not have the format of a layout.")},
                    writeFailed},
         .effect = IpcEffect::Saved},
        {.name = QStringLiteral("exportFile"),
         .lockClass = IpcLockClass::Refused,
         .description = QStringLiteral("Writes a layout or a template to a file, and replaces one that is there."),
         .arguments = {idArgument,
                       {.name = QStringLiteral("path"), .description = QStringLiteral("The absolute path.")}},
         .result = {.description = QStringLiteral("Nothing.")},
         .errors = {noLayout,
                    {QString::fromLatin1(ErrorCode::InvalidArg),
                     QStringLiteral("The path is not absolute, or it is an algorithm.")},
                    {QString(Error::FileError), QStringLiteral("The file was not written.")}}},
        {.name = QStringLiteral("edit"),
         .lockClass = IpcLockClass::Refused,
         .description = QStringLiteral("Starts the layout editor of the host. A host with the capability `editor` has "
                                       "one."),
         .arguments = {{.name = QStringLiteral("id"),
                        .description = QStringLiteral("The layout to open. Empty opens the editor as it is.")},
                       {.name = QStringLiteral("screen"),
                        .description =
                            QStringLiteral("The screen to edit for. The editor of a template does not use it.")},
                       {.name = QStringLiteral("kind"),
                        .description = QStringLiteral("The kind of the layout. `template` without an ID opens a new "
                                                      "template, and the other kinds need an ID."),
                        .allowedValues = {QString(), LayoutKind::Zones, LayoutKind::Template, LayoutKind::Algorithm}}},
         .result = {.description = QStringLiteral("Nothing.")},
         .errors = {noLayout,
                    noScreenInfo(),
                    {QString::fromLatin1(ErrorCode::InvalidArg), QStringLiteral("The kind is wrong.")},
                    {QString(Error::NoEditor), QStringLiteral("The host has no editor, or it did not start.")}}},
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
