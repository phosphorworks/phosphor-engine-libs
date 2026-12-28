// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRuntime/ConfigMistakes.h>
#include <PhosphorEngineRuntime/RuntimeI18n.h>

#include "config/configmistakes_p.h"

#include <QJsonArray>
#include <QJsonValue>
#include <QVariant>

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

namespace PhosphorEngineRuntime {

namespace {
/// Whether the text that a read gives has each part of the text in the file. A read may trim a part, drop a repeated
/// one and write a number in another way.
bool hasAllParts(const QString& read, const QString& written)
{
    const QStringList kept = read.split(QLatin1Char(','));
    const QStringList parts = written.split(QLatin1Char(','));
    return std::ranges::all_of(parts, [&kept](const QString& entry) {
        const QString part = entry.trimmed();
        bool isNumber = false;
        const double number = part.toDouble(&isNumber);
        return part.isEmpty() || std::ranges::any_of(kept, [&](const QString& other) {
                   bool isOtherNumber = false;
                   const double otherNumber = other.toDouble(&isOtherNumber);
                   return other.trimmed().compare(part, Qt::CaseInsensitive) == 0
                       || (isNumber && isOtherNumber && std::abs(number - otherNumber) < 1e-5);
               });
    });
}

bool isAccepted(const PhosphorConfig::KeyDef& def, const QVariant& value)
{
    const QVariant read = def.validator ? def.validator(value) : value;
    if (!def.choices.isEmpty() && std::ranges::none_of(def.choices, [&read](const PhosphorConfig::ChoiceDef& choice) {
            return choice.value == read;
        })) {
        return false;
    }
    switch (value.typeId()) {
    case QMetaType::Double:
        return qFuzzyCompare(1.0 + read.toDouble(), 1.0 + value.toDouble());
    case QMetaType::QString:
        return hasAllParts(read.toString(), value.toString());
    case QMetaType::QVariantList:
        return read.toList().size() == value.toList().size();
    case QMetaType::QVariantMap:
        return true;
    default:
        return read == value;
    }
}
} // namespace

namespace ConfigMistakeDetail {
QJsonValue entryAt(const QJsonObject& root, const QStringList& path)
{
    QJsonValue entry = root;
    for (const QString& name : path) {
        entry = entry.toObject().value(name);
    }
    return entry;
}

std::optional<QVariant> typedValue(QMetaType::Type type, const QJsonValue& raw)
{
    switch (type) {
    case QMetaType::Bool: {
        if (raw.isBool()) {
            return raw.toBool();
        }
        const QString text = raw.isDouble() ? QString::number(raw.toDouble()) : raw.toString().toLower();
        if (QStringList{QStringLiteral("true"), QStringLiteral("1"), QStringLiteral("yes"), QStringLiteral("on")}
                .contains(text)) {
            return true;
        }
        if (QStringList{QStringLiteral("false"), QStringLiteral("0"), QStringLiteral("no"), QStringLiteral("off")}
                .contains(text)) {
            return false;
        }
        return std::nullopt;
    }
    case QMetaType::Int: {
        bool isNumber = raw.isDouble();
        const double number = isNumber ? raw.toDouble() : double(raw.toString().toInt(&isNumber));
        if (!isNumber || number != std::floor(number) || number < double(std::numeric_limits<int>::min())
            || number > double(std::numeric_limits<int>::max())) {
            return std::nullopt;
        }
        return int(number);
    }
    case QMetaType::Double: {
        bool isNumber = raw.isDouble();
        const double number = isNumber ? raw.toDouble() : raw.toString().toDouble(&isNumber);
        return isNumber ? std::optional<QVariant>(number) : std::nullopt;
    }
    case QMetaType::QString:
        return raw.isString() || raw.isDouble() || raw.isBool() ? std::optional<QVariant>(raw.toVariant().toString())
                                                                : std::nullopt;
    case QMetaType::QVariantList:
        return raw.isArray() ? std::optional<QVariant>(raw.toArray().toVariantList()) : std::nullopt;
    case QMetaType::QVariantMap:
        return raw.isObject() ? std::optional<QVariant>(raw.toObject().toVariantMap()) : std::nullopt;
    default:
        // The key does not tell its type.
        return raw.toVariant();
    }
}

QJsonObject withEntry(QJsonObject object, const QStringList& path, const QJsonValue& value)
{
    const QString& name = path.constFirst();
    const QJsonValue before = object.value(name);
    if (path.size() > 1 && (before.isObject() || !value.isUndefined())) {
        object.insert(name, withEntry(before.toObject(), path.sliced(1), value));
    } else if (path.size() == 1 && value.isUndefined()) {
        object.remove(name);
    } else if (path.size() == 1) {
        object.insert(name, value);
    }
    return object;
}

bool hasEntries(const QJsonObject& object, const QJsonObject& part)
{
    const QStringList names = part.keys();
    return std::ranges::all_of(names, [&](const QString& name) {
        return object.value(name) == part.value(name);
    });
}

QString mustBeObject(const QString& name)
{
    return RuntimeI18n::tr("%1 must be an object").arg(name);
}

QString mustBeBool(const QString& name)
{
    return RuntimeI18n::tr("%1 must be true or false").arg(name);
}

QString mustBeText(const QString& name)
{
    return RuntimeI18n::tr("%1 must be text").arg(name);
}

QString mustBeList(const QString& name)
{
    return RuntimeI18n::tr("%1 must be a list").arg(name);
}

QString mustBeWholeNumber(const QString& name)
{
    return RuntimeI18n::tr("%1 must be a whole number").arg(name);
}

QString mustBeWholeNumber(const QString& name, const QVariant& minimum, const QVariant& maximum)
{
    return RuntimeI18n::tr("%1 must be a whole number from %2 to %3").arg(name, minimum.toString(), maximum.toString());
}

QString mustBeNumber(const QString& name)
{
    return RuntimeI18n::tr("%1 must be a number").arg(name);
}

QString mustBeNumber(const QString& name, const QVariant& minimum, const QVariant& maximum)
{
    return RuntimeI18n::tr("%1 must be a number from %2 to %3").arg(name, minimum.toString(), maximum.toString());
}

QString notValid(const QString& name)
{
    return RuntimeI18n::tr("%1 has a value that is not valid").arg(name);
}

QString wrongScreenSplit(const QString& name)
{
    return RuntimeI18n::tr("%1 is not a valid split of the screen").arg(name);
}

QString mustBeNested(const QString& name)
{
    return RuntimeI18n::tr("%1 has a period in its name, so it must be an object in another object").arg(name);
}
} // namespace ConfigMistakeDetail

using namespace ConfigMistakeDetail;

namespace {
QString reasonFor(const PhosphorConfig::KeyDef& def, const QString& name, bool isTypeGood)
{
    if (!def.choices.isEmpty()) {
        QStringList values;
        for (const PhosphorConfig::ChoiceDef& choice : def.choices) {
            values.append(choice.value.toString());
        }
        return RuntimeI18n::tr("%1 must be one of: %2").arg(name, values.join(QLatin1String(", ")));
    }
    const std::optional<PhosphorConfig::KeyRange> range = def.range();
    if (range && def.expectedType == QMetaType::Int) {
        return mustBeWholeNumber(name, range->minimum, range->maximum);
    }
    if (range && def.expectedType == QMetaType::Double) {
        return mustBeNumber(name, range->minimum, range->maximum);
    }
    if (isTypeGood) {
        return def.expectedType == QMetaType::QVariantList
            ? RuntimeI18n::tr("%1 has an entry that is not valid").arg(name)
            : notValid(name);
    }
    switch (def.expectedType) {
    case QMetaType::Bool:
        return mustBeBool(name);
    case QMetaType::Int:
        return mustBeWholeNumber(name);
    case QMetaType::Double:
        return mustBeNumber(name);
    case QMetaType::QString:
        return mustBeText(name);
    case QMetaType::QVariantList:
        return mustBeList(name);
    default:
        return mustBeObject(name);
    }
}
} // namespace

QList<ConfigMistake> configMistakes(const PhosphorConfig::Schema& schema, const QJsonObject& root)
{
    QList<ConfigMistake> mistakes;
    for (auto group = schema.groups.cbegin(); group != schema.groups.cend(); ++group) {
        if (group->isEmpty()) {
            continue;
        }
        const QStringList names = group.key().split(QLatin1Char('.'));
        QJsonValue entry = root;
        qsizetype depth = 0;
        while (depth < names.size() && entry.isObject()) {
            entry = entry.toObject().value(names.at(depth++));
        }
        if (entry.isUndefined()) {
            continue;
        }
        if (!entry.isObject()) {
            // The groups below the same entry share its mistake.
            const QStringList path = names.first(depth);
            auto mistake = std::ranges::find(mistakes, path, &ConfigMistake::path);
            if (mistake == mistakes.end()) {
                mistakes.append({path, mustBeObject(path.join(QLatin1Char('.'))), {}});
                mistake = std::prev(mistakes.end());
            }
            for (const PhosphorConfig::KeyDef& def : *group) {
                mistake->keys.append({group.key(), def.key});
            }
            continue;
        }
        const QJsonObject values = entry.toObject();
        for (const PhosphorConfig::KeyDef& def : *group) {
            const auto raw = values.constFind(def.key);
            if (raw == values.constEnd()) {
                continue;
            }
            const std::optional<QVariant> value = typedValue(def.expectedType, *raw);
            if (value && isAccepted(def, *value)) {
                continue;
            }
            const QString name = group.key() + QLatin1Char('.') + def.key;
            mistakes.append(
                {QStringList(names) << def.key, reasonFor(def, name, value.has_value()), {{group.key(), def.key}}});
        }
    }
    return mistakes;
}

QJsonObject withoutConfigMistakes(const PhosphorConfig::Schema& schema, QJsonObject root)
{
    for (const ConfigMistake& mistake : configMistakes(schema, root)) {
        const auto& [group, key] = mistake.keys.constFirst();
        if (mistake.path.join(QLatin1Char('.')) != group + QLatin1Char('.') + key) {
            // No migration writes something else in place of an object. The user did.
            continue;
        }
        const PhosphorConfig::KeyDef* const def = schema.findKey(group, key);
        QJsonValue corrected(QJsonValue::Undefined);
        if (const auto value = typedValue(def->expectedType, entryAt(root, mistake.path))) {
            const QVariant read = def->validator ? def->validator(*value) : *value;
            const QVariant standard = def->validator ? def->validator(def->defaultValue) : def->defaultValue;
            if (read != standard) {
                corrected = QJsonValue::fromVariant(read);
            }
        }
        root = withEntry(root, mistake.path, corrected);
    }
    return root;
}

} // namespace PhosphorEngineRuntime
