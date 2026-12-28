// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "settingstarget.h"

#include <PhosphorPlacementIpc/Names.h>

#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/RuleService.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorIpc/IpcProtocol.h>

#include <QJsonDocument>

#include <chrono>
#include <utility>

namespace PhosphorPlacementIpc {

using PhosphorEngineRuntime::ISettings;
using PhosphorEngineRuntime::SettingFault;
using PhosphorEngineRuntime::SettingInfo;
using PhosphorEngineRuntime::Settings;
using PhosphorEngineRuntime::SettingsChange;
using PhosphorEngineRuntime::SettingsFile;
using PhosphorEngineRuntime::SettingsService;

namespace {
/// The bridge of a compositor that is gone does not answer.
constexpr std::chrono::seconds kWindowsTimeout{3};
} // namespace

SettingsTarget::SettingsTarget(PhosphorEngineRuntime::EngineRuntime* runtime)
    : EngineTarget(runtime)
{
    m_windowTimer.setSingleShot(true);
    m_windowTimer.setInterval(kWindowsTimeout);
    m_windowTimer.callOnTimeout(this, [this] {
        for (PhosphorIpc::IpcPendingReply& reply : std::exchange(m_windowReplies, {})) {
            reply.fail(QString(Error::NoCompositor), QStringLiteral("the compositor does not answer"));
        }
    });

    const auto markValues = [this] {
        m_areValuesStale = true;
        startTimer();
    };
    Settings* const settings = engine()->settings();
    watch(settings, &ISettings::settingsChanged, markValues);
    watch(settings, &ISettings::editorSettingsChanged, markValues);
    watch(settings, &Settings::valueChanged, markValues);
    watch(settings, &Settings::hostValueChanged, markValues);
    watch(service(), &SettingsService::motionProfileTreeChanged, markValues);
    // The lists of what is off are in rules.json.
    watch(engine()->ruleService(), &PhosphorEngineRuntime::RuleService::rulesChanged, markValues);
    watch(settings, &Settings::configFileRead, [this] {
        m_isFileStale = true;
        startTimer();
    });
    watch(service(), &SettingsService::runningWindowsAvailable, [this](const QString& json) {
        finishRunningWindows(json);
    });
}

SettingsService* SettingsTarget::service() const
{
    return engine()->settingsService();
}

std::optional<QStringList> SettingsTarget::keysArgument(const QJsonArray& keys)
{
    const QStringList all = service()->getSettingKeys();
    if (keys.isEmpty()) {
        return all;
    }
    const QSet<QString> known(all.cbegin(), all.cend());
    QStringList result;
    for (qsizetype i = 0; i < keys.size(); ++i) {
        if (!keys.at(i).isString()) {
            failArgument(QStringLiteral("keys"), QStringLiteral("not a text"), static_cast<int>(i));
            return std::nullopt;
        }
        const QString key = keys.at(i).toString();
        if (!known.contains(key)) {
            failNoKey(key);
            return std::nullopt;
        }
        result.append(key);
    }
    return result;
}

QJsonObject SettingsTarget::failNoKey(const QString& key)
{
    return fail(Error::NoKey.data(), QStringLiteral("no setting '%1'").arg(key), {{QStringLiteral("key"), key}});
}

QJsonObject SettingsTarget::get(const QJsonArray& keys)
{
    refreshValues();
    const auto names = keysArgument(keys);
    if (!names) {
        return {};
    }
    QStringList wanted = *names;
    if (isReduced()) {
        const QHash<QString, SettingInfo> infos = service()->settingInfos();
        wanted.removeIf([&](const QString& name) {
            const bool isLeftOut = infos.value(name).canHavePaths;
            if (isLeftOut) {
                m_leftOut.insert(name);
            }
            return isLeftOut;
        });
    }
    return QJsonObject::fromVariantMap(service()->getSettings(wanted));
}

QJsonObject SettingsTarget::schema(const QJsonArray& keys)
{
    const auto names = keysArgument(keys);
    if (!names) {
        return {};
    }
    const QHash<QString, SettingInfo> infos = service()->settingInfos();
    QJsonObject result;
    for (const QString& name : *names) {
        const SettingInfo info = infos.value(name);
        QJsonObject entry{{QStringLiteral("type"), info.type},
                          {QStringLiteral("readOnly"), info.isReadOnly},
                          {QStringLiteral("preview"), info.canPreview}};
        if (info.defaultValue.isValid()) {
            entry.insert(QStringLiteral("default"), QJsonValue::fromVariant(info.defaultValue));
        }
        if (info.minimum.isValid()) {
            entry.insert(QStringLiteral("min"), QJsonValue::fromVariant(info.minimum));
            entry.insert(QStringLiteral("max"), QJsonValue::fromVariant(info.maximum));
        }
        if (!info.choices.isEmpty()) {
            entry.insert(QStringLiteral("values"), QJsonArray::fromVariantList(info.choices));
        }
        result.insert(name, entry);
    }
    return result;
}

bool SettingsTarget::isDone(const SettingsChange& change)
{
    switch (change.status) {
    case SettingsChange::Status::Done:
        return true;
    case SettingsChange::Status::UnknownName:
        failNoKey(change.fault.name);
        return false;
    case SettingsChange::Status::BadValue:
        failArgument(QStringLiteral("values"), change.fault.reason, -1, change.fault.name);
        return false;
    case SettingsChange::Status::NotWritten:
        break;
    }
    fail(PhosphorIpc::ErrorCode::WriteFailed, QStringLiteral("the settings were not written"));
    return false;
}

QJsonObject SettingsTarget::set(const QJsonObject& values)
{
    if (!isDone(service()->changeSettings(values))) {
        return {};
    }
    // A listener can have stopped the engine.
    if (!engine()) {
        return fail(PhosphorIpc::ErrorCode::Unavailable, QStringLiteral("the program stops"));
    }
    // An empty list would give all of them.
    return values.isEmpty() ? QJsonObject() : get(QJsonArray::fromStringList(values.keys()));
}

bool SettingsTarget::isPreviewOfAnother() const
{
    return m_previewer != 0 && m_previewer != connectionId() && service()->hasSettingsPreview();
}

void SettingsTarget::preview(const QJsonObject& values)
{
    if (isPreviewOfAnother()) {
        fail(PhosphorIpc::ErrorCode::Busy, QStringLiteral("another client has a preview"));
        return;
    }
    if (isDone(service()->previewSettings(values))) {
        m_previewer = connectionId();
    }
}

void SettingsTarget::endPreview()
{
    if (isPreviewOfAnother()) {
        fail(PhosphorIpc::ErrorCode::Busy, QStringLiteral("another client has a preview"));
        return;
    }
    connectionClosed(connectionId());
}

void SettingsTarget::connectionClosed(quint64 connection)
{
    if (m_previewer != 0 && m_previewer == connection) {
        m_previewer = 0;
        service()->endSettingsPreview();
    }
}

void SettingsTarget::releaseAll()
{
    connectionClosed(m_previewer);
    m_windowTimer.stop();
    for (PhosphorIpc::IpcPendingReply& reply : std::exchange(m_windowReplies, {})) {
        reply.fail(QString::fromLatin1(PhosphorIpc::ErrorCode::Unavailable), QStringLiteral("the program stops"));
    }
}

QJsonObject SettingsTarget::status()
{
    refreshFile();
    return {{QStringLiteral("revision"), m_revision}, {QStringLiteral("applied"), QJsonArray{*m_applied}}};
}

void SettingsTarget::runningWindows()
{
    if (!engine()->hasCompositor()) {
        fail(Error::NoCompositor.data(), QStringLiteral("no compositor is connected"));
        return;
    }
    // The answer can come in the request.
    m_windowReplies.push_back(deferReply());
    m_windowTimer.start();
    service()->requestRunningWindows();
}

void SettingsTarget::finishRunningWindows(const QString& json)
{
    if (m_windowReplies.empty()) {
        return;
    }
    m_windowTimer.stop();
    QJsonArray windows;
    const QJsonArray rows = QJsonDocument::fromJson(json.toUtf8()).array();
    for (const QJsonValue& value : rows) {
        const QJsonObject row = value.toObject();
        windows.append(
            QJsonObject{{QStringLiteral("appId"), row.value(QLatin1StringView("desktopFile")).toString()},
                        {QStringLiteral("title"), row.value(QLatin1StringView("caption")).toString()},
                        {QStringLiteral("windowClass"), row.value(QLatin1StringView("windowClass")).toString()}});
    }
    for (PhosphorIpc::IpcPendingReply& reply : std::exchange(m_windowReplies, {})) {
        reply.finish(windows);
    }
}

void SettingsTarget::setLocked(bool locked)
{
    if (!locked && !m_leftOut.isEmpty()) {
        m_unlocked.unite(std::exchange(m_leftOut, {}));
        m_areValuesStale = true;
        startTimer();
    }
}

void SettingsTarget::refresh()
{
    refreshValues();
    refreshFile();
}

void SettingsTarget::refreshAwaited()
{
    if (hasSubscribers(Event::Changed)) {
        refreshValues();
    }
    if (hasSubscribers(Event::Applied)) {
        refreshFile();
    }
}

void SettingsTarget::refreshValues()
{
    if (!engine() || !std::exchange(m_areValuesStale, false)) {
        return;
    }
    logRead("settings");
    const QJsonObject now = QJsonObject::fromVariantMap(service()->getSettings(service()->getSettingKeys()));
    QSet<QString> names = std::exchange(m_unlocked, {});
    const std::optional<QJsonObject> before = std::exchange(m_known, now);
    if (before) {
        for (auto it = now.constBegin(); it != now.constEnd(); ++it) {
            if (before->value(it.key()) != it.value()) {
                names.insert(it.key());
            }
        }
    }
    if (names.isEmpty()) {
        return;
    }
    QStringList keys(names.cbegin(), names.cend());
    keys.sort();
    Q_EMIT changed(
        {{QStringLiteral("revision"), ++m_revision}, {QStringLiteral("keys"), QJsonArray::fromStringList(keys)}});
}

void SettingsTarget::refreshFile()
{
    if (!engine() || !std::exchange(m_isFileStale, false)) {
        return;
    }
    logRead("settings file");
    const SettingsFile file = service()->settingsFile();
    QJsonArray errors;
    for (const SettingFault& fault : file.faults) {
        errors.append(QJsonObject{{QStringLiteral("key"), fault.name}, {QStringLiteral("reason"), fault.reason}});
    }
    QJsonObject now{{QStringLiteral("file"), file.name},
                    {QStringLiteral("revision"), m_fileRevision},
                    {QStringLiteral("hash"), file.hash},
                    {QStringLiteral("errors"), errors}};
    if (m_applied && now != *m_applied) {
        now.insert(QStringLiteral("revision"), ++m_fileRevision);
        m_applied = now;
        Q_EMIT applied(now);
        return;
    }
    m_applied = now;
}

QList<PhosphorIpc::IpcFunctionInfo> SettingsTarget::functionInfo()
{
    using namespace PhosphorIpc;
    const IpcErrorInfo noKey{QString(Error::NoKey),
                             QStringLiteral("No setting has the name. The detail has it in `key`.")};
    const IpcErrorInfo busy{QString::fromLatin1(ErrorCode::Busy), QStringLiteral("Another client has a preview.")};
    const IpcErrorInfo wrongValue{
        QString::fromLatin1(ErrorCode::InvalidArg),
        QStringLiteral("A setting does not take its value. The detail has its name in `path`. No change was made.")};
    const IpcArgumentInfo keys{.name = QStringLiteral("keys"),
                               .description = QStringLiteral("The names. An empty list gives all of them.")};
    const auto values = [](const QString& description) {
        return IpcArgumentInfo{.name = QStringLiteral("values"), .description = description};
    };
    return {
        {.name = QStringLiteral("get"),
         .lockClass = IpcLockClass::Reduced,
         .description = QStringLiteral("The values in effect."),
         .arguments = {keys},
         .result = {.description = QStringLiteral(
                        "The value for each name. A color that follows the theme is the one of the theme. While the "
                        "session is locked, a setting that can have a path is not in it.")},
         .errors = {noKey, {QString::fromLatin1(ErrorCode::InvalidArg), QStringLiteral("A name is no text.")}}},
        {.name = QStringLiteral("schema"),
         .lockClass = IpcLockClass::Allowed,
         .description = QStringLiteral(
             "What each setting takes. No event tells another answer, because it stays the same while the program "
             "runs."),
         .arguments = {keys},
         .result = {.description = QStringLiteral(
                        "For each name, an object with the `type`, the `default`, `min` and `max` for a range, and "
                        "`values` for a list of the good ones. `readOnly` is true for one that `set` refuses, and "
                        "`preview` is true for one that `preview` takes.")},
         .errors = {noKey, {QString::fromLatin1(ErrorCode::InvalidArg), QStringLiteral("A name is no text.")}}},
        {.name = QStringLiteral("set"),
         .lockClass = IpcLockClass::Refused,
         .description = QStringLiteral("Changes the settings and writes them, all of them or none."),
         .arguments = {values(
             QStringLiteral("The new value for each name. Of the two names of a color, the one with `Raw` counts."))},
         .result = {.description = QStringLiteral("The value in effect for each name.")},
         .errors = {noKey,
                    wrongValue,
                    {QString::fromLatin1(ErrorCode::WriteFailed),
                     QStringLiteral("A file was not written. No change was made.")}},
         .effect = IpcEffect::Saved},
        {.name = QStringLiteral("preview"),
         .lockClass = IpcLockClass::Refused,
         .description = QStringLiteral(
             "Uses the values and writes them to no file. It ends at `endPreview`, when the connection closes, or when "
             "`set` or a change of the file gives one of its settings another value. `preview` in the schema tells "
             "which settings it takes."),
         .arguments = {values(QStringLiteral("The value for each name. They replace the last preview."))},
         .result = {.description = QStringLiteral("Nothing.")},
         .errors = {noKey, wrongValue, busy},
         .effect = IpcEffect::Temporary},
        {.name = QStringLiteral("endPreview"),
         .lockClass = IpcLockClass::Refused,
         .description = QStringLiteral("Uses the values of the file again."),
         .result = {.description = QStringLiteral("Nothing.")},
         .errors = {busy},
         .effect = IpcEffect::Temporary},
        {.name = QStringLiteral("status"),
         .lockClass = IpcLockClass::Allowed,
         .description = QStringLiteral("What the engine took from its files."),
         .result = {.description = QStringLiteral("The state."),
                    .fields = {{.name = QStringLiteral("revision"),
                                .description = QStringLiteral("The one of the last event `changed`."),
                                .type = QStringLiteral("integer")},
                               {.name = QStringLiteral("applied"),
                                .description = QStringLiteral("The last event `applied` of each file."),
                                .type = QStringLiteral("array")}}}},
        {.name = QStringLiteral("runningWindows"),
         .lockClass = IpcLockClass::Refused,
         .description = QStringLiteral(
             "The windows that the compositor has, to choose one for a rule. No event tells another answer, "
             "because the program asks the compositor only for this call."),
         .result = {.description = QStringLiteral("One entry for each window."),
                    .type = QStringLiteral("array"),
                    .fields = {{.name = QStringLiteral("appId"),
                                .description = QStringLiteral("The program."),
                                .type = QStringLiteral("string")},
                               {.name = QStringLiteral("title"),
                                .description = QStringLiteral("The title."),
                                .type = QStringLiteral("string")},
                               {.name = QStringLiteral("windowClass"),
                                .description = QStringLiteral("The class that a rule compares."),
                                .type = QStringLiteral("string")}}},
         .errors = {{QString(Error::NoCompositor), QStringLiteral("No compositor is there, or it does not answer.")},
                    {QString::fromLatin1(ErrorCode::Unavailable), QStringLiteral("The program stops.")}}},
    };
}

QList<PhosphorIpc::IpcEventInfo> SettingsTarget::eventInfo()
{
    return {{.name = QString(Event::Changed),
             .description = QStringLiteral("Settings have other values. After an unlock, it also names the ones that "
                                           "an answer left out."),
             .arguments = {{.name = QStringLiteral("change"),
                            .description = QStringLiteral(
                                "`revision` grows by one with each event. `keys` has the names. `get` has the "
                                "values.")}},
             .query = QStringLiteral("get")},
            {.name = QString(Event::Applied),
             .description = QStringLiteral("The engine read a file of settings with another content."),
             .arguments =
                 {{.name = QStringLiteral("file"),
                   .description = QStringLiteral(
                       "`file` is its name, `revision` grows by one with each event, and `hash` is the SHA-256 of the "
                       "bytes. `errors` has the `key` and the `reason` of each value that is not in effect: `refused` "
                       "when the default is, `changed` when another value is, and `unreadable` with an empty key for "
                       "the whole file. Of an object, only the numbers and switches that the setting keeps are "
                       "compared, and nothing of `motionProfileTree`.")}},
             .query = QStringLiteral("status")}};
}

} // namespace PhosphorPlacementIpc
