// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// Settings for a client that must hear about each wrong value: one change of
// all of them or none, the preview, what each setting takes, and what the last
// read of config.json did not take. Same class as settingsservice.cpp.

#include <PhosphorEngineRuntime/SettingsService.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorAnimation/Profile.h>
#include <PhosphorProtocol/ServiceConstants.h>
#include "config/settings/settings_detail.h"
#include "runtime/services/settingsservice/settingkeys.h"

#include <QColor>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>
#include <QTimer>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace PhosphorEngineRuntime {

namespace {

using settings_detail::DisableAxis;

/// The disable lists are in rules.json.
std::optional<DisableAxis> disableAxisOf(const QString& name)
{
    if (name.endsWith(QLatin1StringView("DisabledMonitors"))) {
        return DisableAxis::Monitor;
    }
    if (name.endsWith(QLatin1StringView("DisabledDesktops"))) {
        return DisableAxis::Desktop;
    }
    if (name.endsWith(QLatin1StringView("DisabledActivities"))) {
        return DisableAxis::Activity;
    }
    return std::nullopt;
}

/// The value with the type of the setting, or an invalid one.
QVariant withType(const QJsonValue& value, const QString& type)
{
    if (type == QLatin1StringView("bool")) {
        return value.isBool() ? value.toVariant() : QVariant();
    }
    if (type == QLatin1StringView("int")) {
        const double number = value.toDouble(0.5);
        const bool isInt = value.isDouble() && std::trunc(number) == number
            && std::abs(number) <= double(std::numeric_limits<int>::max());
        return isInt ? QVariant(static_cast<int>(number)) : QVariant();
    }
    if (type == QLatin1StringView("double")) {
        return value.isDouble() ? QVariant(value.toDouble()) : QVariant();
    }
    if (type == QLatin1StringView("map")) {
        return value.isObject() ? value.toVariant() : QVariant();
    }
    const bool isMapList = type == QLatin1StringView("maplist");
    if (isMapList || type == QLatin1StringView("stringlist")) {
        const QJsonArray list = value.toArray();
        const bool isGood = value.isArray() && std::all_of(list.cbegin(), list.cend(), [&](const QJsonValue& entry) {
                                return isMapList ? entry.isObject() : entry.isString();
                            });
        if (!isGood) {
            return {};
        }
        return isMapList ? value.toVariant() : QVariant(value.toVariant().toStringList());
    }
    return value.isString() ? value.toVariant() : QVariant();
}

/// The same text for a setting: without the spaces around it, the case, and the
/// braces of an ID.
QString plainText(const QString& text)
{
    QString plain = text.trimmed().toLower();
    if (plain.size() == 38 && plain.startsWith(QLatin1Char('{')) && plain.endsWith(QLatin1Char('}'))) {
        plain = plain.mid(1, 36);
    }
    return plain;
}

bool isSameNumber(double a, double b)
{
    return qFuzzyCompare(1.0 + a, 1.0 + b);
}

bool isSameListEntry(const QString& a, const QString& b)
{
    bool isNumberA = false;
    bool isNumberB = false;
    const double numberA = a.trimmed().toDouble(&isNumberA);
    const double numberB = b.trimmed().toDouble(&isNumberB);
    // The setting has six digits.
    return isNumberA && isNumberB ? std::abs(numberA - numberB) <= 1e-5 * std::abs(numberA)
                                  : plainText(a) == plainText(b);
}

/// Whether @p now is the form that the setting has of the text @p given.
bool isSameText(const QString& given, const QString& now)
{
    if (plainText(given) == plainText(now)) {
        return true;
    }
    const QColor color(given);
    if (color.isValid() && color == QColor(now)) {
        return true;
    }
    // A list of numbers or names, with other spaces or zeros. The setting has an entry once.
    const QStringList entries = given.split(QLatin1Char(','), Qt::SkipEmptyParts);
    const QStringList entriesNow = now.split(QLatin1Char(','), Qt::SkipEmptyParts);
    qsizetype matched = 0;
    for (const QString& entry : entries) {
        if (matched < entriesNow.size() && isSameListEntry(entry, entriesNow.at(matched))) {
            ++matched;
        } else if (!entry.trimmed().isEmpty()
                   && std::none_of(entriesNow.cbegin(), entriesNow.cbegin() + matched,
                                   [&entry](const QString& earlier) {
                                       return isSameListEntry(entry, earlier);
                                   })) {
            return false;
        }
    }
    return matched == entriesNow.size();
}

bool isJsonObject(const QString& text)
{
    return QJsonDocument::fromJson(text.toUtf8()).isObject();
}

/// Whether the text setting took @p given, when it had @p before and has @p now.
bool isTextTaken(const QString& given, const QString& before, const QString& now, const QVariant& defaultValue)
{
    if (defaultValue.typeId() == QMetaType::QVariantMap) {
        return isJsonObject(given);
    }
    if (isSameText(given, now)) {
        return true;
    }
    // A setter can write a text in another form. One that it does not know leaves the
    // setting as it was, or gives it the default. A list can lose entries.
    return now != before && !now.isEmpty() && now != defaultValue.toString() && !given.contains(QLatin1Char(','));
}

/// As the backend reads it
std::optional<bool> readBool(const QJsonValue& value)
{
    const QString text = value.toVariant().toString().toLower();
    if (value.isBool() || value.isDouble() || value.isString()) {
        if (QStringList{QStringLiteral("true"), QStringLiteral("1"), QStringLiteral("yes"), QStringLiteral("on")}
                .contains(text)) {
            return true;
        }
        if (QStringList{QStringLiteral("false"), QStringLiteral("0"), QStringLiteral("no"), QStringLiteral("off")}
                .contains(text)) {
            return false;
        }
    }
    return std::nullopt;
}

bool isInEffect(const QJsonValue& inFile, const QVariant& value);

bool isSameEntry(const QJsonValue& inFile, const QVariant& value)
{
    if (!inFile.isObject()) {
        return isSameText(inFile.toVariant().toString(), value.toString());
    }
    // The setting can add members and leave out unknown ones.
    const QVariantMap map = value.toMap();
    const QJsonObject object = inFile.toObject();
    return std::all_of(map.constKeyValueBegin(), map.constKeyValueEnd(), [&](const auto& member) {
        const QJsonValue given = object.value(member.first);
        return given.isUndefined() || given == QJsonValue::fromVariant(member.second)
            || isSameText(given.toVariant().toString(), member.second.toString());
    });
}

/// Whether each number and switch of the map is the one of the file. A map can
/// leave out members and has other forms of its texts and lists, so these are no faults.
bool hasSameNumbers(const QJsonObject& inFile, const QVariantMap& map)
{
    return std::all_of(map.constKeyValueBegin(), map.constKeyValueEnd(), [&](const auto& member) {
        const QJsonValue given = inFile.value(member.first);
        const QVariant& value = member.second;
        switch (value.typeId()) {
        case QMetaType::QVariantMap:
            return given.isUndefined() || (given.isObject() && hasSameNumbers(given.toObject(), value.toMap()));
        case QMetaType::Bool:
        case QMetaType::Int:
        case QMetaType::LongLong:
        case QMetaType::Double:
            return given.isUndefined() || isInEffect(given, value);
        default:
            return true;
        }
    });
}

/// Whether the value in effect is the one of the file.
bool isInEffect(const QJsonValue& inFile, const QVariant& value)
{
    switch (value.typeId()) {
    case QMetaType::Bool:
        return readBool(inFile) == value.toBool();
    case QMetaType::Int:
    case QMetaType::LongLong:
    case QMetaType::Double: {
        bool isNumber = false;
        const double number = inFile.toVariant().toDouble(&isNumber);
        return isNumber && !inFile.isBool() && isSameNumber(number, value.toDouble());
    }
    case QMetaType::QString:
        return (inFile.isString() || inFile.isDouble() || inFile.isBool())
            && isSameText(inFile.toVariant().toString(), value.toString());
    case QMetaType::QVariantList:
    case QMetaType::QStringList: {
        const QJsonDocument text = QJsonDocument::fromJson(inFile.toString().toUtf8());
        const QJsonArray list = inFile.isString() ? text.array() : inFile.toArray();
        const QVariantList entries = value.toList();
        return (inFile.isArray() || text.isArray())
            && std::equal(list.constBegin(), list.constEnd(), entries.cbegin(), entries.cend(), isSameEntry);
    }
    case QMetaType::QVariantMap:
        return inFile.isObject() ? hasSameNumbers(inFile.toObject(), value.toMap())
                                 : isJsonObject(inFile.toString())
                && hasSameNumbers(QJsonDocument::fromJson(inFile.toString().toUtf8()).object(), value.toMap());
    default:
        return true;
    }
}

/// The profile of motion holds several settings. In place of a wrong number, its reader
/// takes one that need not be the default of the setting.
QList<SettingFault> profileFaults(const QJsonValue& inFile, const QVariantMap& defaults)
{
    using PhosphorAnimation::Profile;
    static const std::array members{
        std::pair{QLatin1StringView("animationDuration"), QLatin1StringView(Profile::JsonFieldDuration)},
        std::pair{QLatin1StringView("animationMinDistance"), QLatin1StringView(Profile::JsonFieldMinDistance)},
        std::pair{QLatin1StringView("animationSequenceMode"), QLatin1StringView(Profile::JsonFieldSequenceMode)},
        std::pair{QLatin1StringView("animationStaggerInterval"), QLatin1StringView(Profile::JsonFieldStaggerInterval)}};
    QJsonObject given =
        inFile.isObject() ? inFile.toObject() : QJsonDocument::fromJson(inFile.toString().toUtf8()).object();
    // The curve is not compared, and its registry is not here.
    given.remove(QLatin1StringView(Profile::JsonFieldCurve));
    const QJsonObject taken = Profile::fromJson(given, ConfigDefaults::fallbackCurveRegistry()).withDefaults().toJson();
    QList<SettingFault> faults;
    for (const auto& [name, member] : members) {
        const QJsonValue value = given.value(member);
        const double now = taken.value(member).toDouble();
        if (!value.isUndefined() && !isInEffect(value, now)) {
            const bool isDefault = isSameNumber(now, defaults.value(member).toDouble());
            faults.append({.name = name, .reason = isDefault ? QStringLiteral("refused") : QStringLiteral("changed")});
        }
    }
    return faults;
}

QJsonValue valueInFile(const QJsonObject& content, const QString& group, const QString& key)
{
    QJsonObject object = content;
    const QStringList path = group.split(QLatin1Char('.'));
    for (const QString& name : path) {
        object = object.value(name).toObject();
    }
    return object.value(key);
}

QString whyRefused(const SettingInfo& info)
{
    if (!info.choices.isEmpty()) {
        QStringList choices;
        for (const QVariant& choice : info.choices) {
            choices.append(choice.toString());
        }
        return QStringLiteral("none of: %1").arg(choices.join(QLatin1StringView(", ")));
    }
    if (info.minimum.isValid()) {
        return QStringLiteral("not a value from %1 to %2").arg(info.minimum.toString(), info.maximum.toString());
    }
    return QStringLiteral("the setting does not take this value");
}

/// Only settings of the look. A listener of another one can write a file, or do what
/// the end of a preview does not take back: a switch of a mode changes the
/// assignments, and the engine that tiles saves its ratio.
bool isForPreview(const QString& group)
{
    using CD = ConfigDefaults;
    static const QSet<QString> groups{CD::gapsGroup(),
                                      CD::tilingGapsGroup(),
                                      CD::scrollingDropIndicatorGroup(),
                                      CD::scrollingTabIndicatorGroup(),
                                      CD::snappingZonesBorderGroup(),
                                      CD::snappingZonesColorsGroup(),
                                      CD::snappingZonesLabelsGroup(),
                                      CD::snappingZonesOpacityGroup(),
                                      CD::windowsAppearanceGroup()};
    return groups.contains(group);
}

/// The setters of an animation write one key together, so its declaration has no range.
std::optional<std::pair<int, int>> animationRange(const QString& name)
{
    using CD = ConfigDefaults;
    if (name == QLatin1StringView("animationDuration")) {
        return std::pair{CD::animationDurationMin(), CD::animationDurationMax()};
    }
    if (name == QLatin1StringView("animationMinDistance")) {
        return std::pair{CD::animationMinDistanceMin(), CD::animationMinDistanceMax()};
    }
    if (name == QLatin1StringView("animationSequenceMode")) {
        return std::pair{CD::animationSequenceModeMin(), CD::animationSequenceModeMax()};
    }
    if (name == QLatin1StringView("animationStaggerInterval")) {
        return std::pair{CD::animationStaggerIntervalMin(), CD::animationStaggerIntervalMax()};
    }
    return std::nullopt;
}

SettingsChange badValue(const QString& name, const QString& reason)
{
    return {.status = SettingsChange::Status::BadValue, .fault = {.name = name, .reason = reason}};
}

} // namespace

Settings* SettingsService::concreteSettings() const
{
    return qobject_cast<Settings*>(m_settings);
}

std::pair<QString, QString> SettingsService::keyOfSetting(const QString& name) const
{
    const auto host = m_hostSettingKeys.constFind(name);
    return host != m_hostSettingKeys.constEnd() ? *host : settingKeys().value(name);
}

std::expected<QVariantMap, SettingsChange> SettingsService::readValues(const QJsonObject& values) const
{
    for (auto it = values.constBegin(); it != values.constEnd(); ++it) {
        if (!m_getters.contains(it.key())) {
            return std::unexpected(SettingsChange{.status = SettingsChange::Status::UnknownName,
                                                  .fault = {.name = it.key(), .reason = {}}});
        }
    }
    QVariantMap result;
    for (auto it = values.constBegin(); it != values.constEnd(); ++it) {
        const QString name = it.key();
        if (!m_setters.contains(name)) {
            return std::unexpected(badValue(name, QStringLiteral("the setting is read-only")));
        }
        const QString type = m_schemas.value(name);
        const QVariant value = withType(it.value(), type);
        if (!value.isValid()) {
            return std::unexpected(badValue(name, QStringLiteral("not a value of the type %1").arg(type)));
        }
        if (const auto axis = disableAxisOf(name)) {
            const QStringList entries = value.toStringList();
            for (const QString& entry : entries) {
                if (settings_detail::canonicalDisableEntries(*axis, {entry}).isEmpty()) {
                    return std::unexpected(badValue(name, QStringLiteral("wrong entry '%1'").arg(entry)));
                }
            }
        }
        result.insert(name, value);
    }
    return result;
}

bool SettingsService::isTaken(const QString& name, const QVariant& given, const QVariant& before) const
{
    const QString type = m_schemas.value(name);
    const QVariant now = m_getters.value(name)();
    if (type == QLatin1StringView("bool")) {
        return given == now;
    }
    if (type == QLatin1StringView("int") || type == QLatin1StringView("double")) {
        return isSameNumber(given.toDouble(), now.toDouble());
    }
    if (type != QLatin1StringView("string")) {
        // The setter of a color, a map or a list of maps checks the value itself, and a
        // list of texts has no wrong ones after readValues().
        return true;
    }
    if (name == QLatin1StringView("animationEasingCurve")) {
        // A curve can have many names, and the setting has one form of it. It also keeps an
        // unknown one, such as the name of a file that is gone.
        return given == before || concreteSettings()->isKnownCurve(given.toString());
    }
    const auto [group, key] = keyOfSetting(name);
    const PhosphorConfig::KeyDef* const def = concreteSettings()->schema().findKey(group, key);
    return isTextTaken(given.toString(), before.toString(), now.toString(), def ? def->defaultValue : QVariant());
}

std::optional<SettingFault> SettingsService::applyValues(const QVariantMap& values)
{
    QStringList names = values.keys();
    // Its setter changes the thickness and the radius.
    if (const QString tabStyle = QStringLiteral("scrollingTabIndicatorStyle"); names.removeOne(tabStyle)) {
        names.prepend(tabStyle);
    }
    // The text of a color has all of it, and the color itself can be the one of the theme.
    names.removeIf([&values](const QString& name) {
        return values.contains(name + QStringLiteral("Raw")) && QColor(values.value(name).toString()).isValid();
    });
    QVariantMap before;
    for (const QString& name : std::as_const(names)) {
        const QVariant value = values.value(name);
        const QVariant current = m_getters.value(name)();
        before.insert(name, current);
        if (current != value && !m_setters.value(name)(value)) {
            return SettingFault{.name = name, .reason = {}};
        }
    }
    // Last, because a setter can change the value of another setting.
    for (const QString& name : std::as_const(names)) {
        if (!isTaken(name, values.value(name), before.value(name))) {
            return SettingFault{.name = name, .reason = {}};
        }
    }
    return std::nullopt;
}

SettingsChange SettingsService::changeSettings(const QJsonObject& values)
{
    Settings* const settings = concreteSettings();
    if (!settings) {
        return {.status = SettingsChange::Status::NotWritten};
    }
    const auto read = readValues(values);
    if (!read) {
        return read.error();
    }
    if (read->isEmpty()) {
        return {};
    }
    QVariantMap lists;
    QVariantMap others;
    Settings::ConfigKeyList keys;
    for (auto it = read->constBegin(); it != read->constEnd(); ++it) {
        (disableAxisOf(it.key()) ? lists : others).insert(it.key(), it.value());
        const auto [group, key] = keyOfSetting(it.key());
        keys.append({group, key});
    }
    std::optional<SettingFault> fault;
    const Settings::ChangeResult result = settings->changeTogether(
        [&] {
            fault = applyValues(others);
            return !fault;
        },
        [&] {
            // readValues() checked the entries, so only a failed write stops one.
            return !applyValues(lists);
        },
        keys);
    if (result == Settings::ChangeResult::Refused) {
        return badValue(fault->name, whyRefused(settingInfos().value(fault->name)));
    }
    if (result == Settings::ChangeResult::NotWritten) {
        return {.status = SettingsChange::Status::NotWritten};
    }
    // The file has the changes of setSetting() too.
    m_saveTimer->stop();
    return {};
}

SettingsChange SettingsService::previewSettings(const QJsonObject& values)
{
    Settings* const settings = concreteSettings();
    if (!settings) {
        return {.status = SettingsChange::Status::NotWritten};
    }
    const auto read = readValues(values);
    if (!read) {
        return read.error();
    }
    const QHash<QString, SettingInfo> infos = settingInfos();
    const QString noPreview = QStringLiteral("the setting has no preview");
    for (auto it = read->constBegin(); it != read->constEnd(); ++it) {
        if (!infos.value(it.key()).canPreview) {
            return badValue(it.key(), noPreview);
        }
    }
    std::optional<SettingFault> fault;
    const bool isShown = settings->preview([&] {
        fault = applyValues(*read);
        return !fault;
    });
    if (isShown) {
        return {};
    }
    return fault ? badValue(fault->name, whyRefused(infos.value(fault->name)))
                 : badValue(read->isEmpty() ? QString() : read->firstKey(), noPreview);
}

void SettingsService::endSettingsPreview()
{
    if (Settings* const settings = concreteSettings()) {
        settings->endPreview();
    }
}

bool SettingsService::hasSettingsPreview() const
{
    const Settings* const settings = concreteSettings();
    return settings && settings->hasPreview();
}

QHash<QString, SettingInfo> SettingsService::settingInfos()
{
    namespace Property = PhosphorProtocol::Service::SettingProperty;
    static const QSet<QString> withPaths{QString(Property::ShaderProfileTree), QString(Property::MotionProfileTree),
                                         QString(Property::AnimationShaderSearchPaths),
                                         QString(Property::DecorationProfileTree),
                                         QString(Property::OverlayShaderTree)};
    QHash<QString, SettingInfo> infos;
    Settings* const settings = concreteSettings();
    if (!settings) {
        return infos;
    }
    QVariantMap defaults;
    settings->readDefaults([&] {
        for (auto it = m_setters.constBegin(); it != m_setters.constEnd(); ++it) {
            defaults.insert(it.key(), disableAxisOf(it.key()) ? QVariant(QStringList()) : m_getters.value(it.key())());
        }
    });
    for (auto it = m_getters.constBegin(); it != m_getters.constEnd(); ++it) {
        const QString& name = it.key();
        SettingInfo info;
        info.type = m_schemas.value(name);
        info.defaultValue = defaults.value(name);
        info.isReadOnly = !m_setters.contains(name);
        info.canHavePaths = withPaths.contains(name) || info.type == QLatin1StringView("map")
            || info.type == QLatin1StringView("maplist");
        const auto [group, key] = keyOfSetting(name);
        if (const PhosphorConfig::KeyDef* const def = settings->schema().findKey(group, key)) {
            if (const auto range = def->range()) {
                info.minimum = range->minimum;
                info.maximum = range->maximum;
            }
            for (const PhosphorConfig::ChoiceDef& choice : def->choices) {
                info.choices.append(choice.value);
            }
            // The text of the file, where an empty one is the color of the theme.
            if (info.type == QLatin1StringView("color")) {
                info.defaultValue = def->defaultValue.toString();
            }
            info.canPreview = !info.isReadOnly && isForPreview(group);
        }
        if (const auto range = animationRange(name)) {
            info.minimum = range->first;
            info.maximum = range->second;
        }
        infos.insert(name, info);
    }
    return infos;
}

SettingsFile SettingsService::settingsFile() const
{
    const Settings* const settings = concreteSettings();
    if (!settings) {
        return {};
    }
    const Settings::ReadFile& read = settings->lastReadFile();
    SettingsFile file{.name = QFileInfo(settings->configFilePath()).fileName(), .hash = QString::fromLatin1(read.hash)};
    if (read.isUnreadable) {
        file.faults.append({.name = {}, .reason = QStringLiteral("unreadable")});
        return file;
    }
    QHash<std::pair<QString, QString>, QStringList> names;
    for (auto it = m_getters.constBegin(); it != m_getters.constEnd(); ++it) {
        if (const auto key = keyOfSetting(it.key()); !key.second.isEmpty()) {
            names[key].append(it.key());
        }
    }
    const auto nameOf = [&names](const QString& group, const QString& key) {
        const QStringList all = names.value({group, key});
        QStringList found = all;
        // A color has a second name for the text of the file.
        found.removeIf([&all](const QString& name) {
            return name.endsWith(QLatin1StringView("Raw")) && all.contains(name.chopped(3));
        });
        return found.size() == 1 ? found.first() : group + QLatin1Char('.') + key;
    };
    const auto& groups = settings->schema().groups;
    for (auto group = groups.constBegin(); group != groups.constEnd(); ++group) {
        const QVariantMap values = read.values.value(group.key());
        for (const PhosphorConfig::KeyDef& def : group.value()) {
            const QJsonValue inFile = valueInFile(read.content, group.key(), def.key);
            const QVariant value = values.value(def.key);
            if (group.key() == ConfigDefaults::animationsGroup() && def.key == ConfigDefaults::animationProfileKey()) {
                file.faults.append(profileFaults(inFile, def.defaultValue.toMap()));
            }
            if (!inFile.isUndefined() && !isInEffect(inFile, value)) {
                file.faults.append(
                    {.name = nameOf(group.key(), def.key),
                     .reason = value == def.defaultValue ? QStringLiteral("refused") : QStringLiteral("changed")});
            }
        }
    }
    return file;
}

} // namespace PhosphorEngineRuntime
