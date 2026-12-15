// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorPlacementDBus/DBusVariantUtils.h>
#include "dbusvariantutils_p.h"
#include <PhosphorEngineRuntime/Logging.h>

#include <QDBusArgument>
#include <QDBusVariant>

#include <utility>

namespace PhosphorPlacementDBus {

using namespace PhosphorEngineRuntime;
namespace DBusVariantUtils {

namespace {

/// Every element of the array @p arg is positioned on, each read by its own
/// type. Reading the array whole with `arg >> QVariantList` is correct only
/// for `av`: libdbus reads each element as a variant, so an `aa{sv}` gives
/// garbage and an `ai` crashes the process.
QVariantList convertArray(const QDBusArgument& arg)
{
    QVariantList result;
    arg.beginArray();
    while (!arg.atEnd()) {
        result.append(convertDbusArgument(arg.asVariant()));
    }
    arg.endArray();
    return result;
}

/// The dictionary @p arg is positioned on, whatever its key and value types.
/// `arg >> QVariantMap` fits only `a{sv}`, for the reason convertArray gives.
/// A key that is not a string becomes its string form, as QVariantMap needs.
QVariantMap convertMap(const QDBusArgument& arg)
{
    QVariantMap result;
    arg.beginMap();
    while (!arg.atEnd()) {
        arg.beginMapEntry();
        const QString key = convertDbusArgument(arg.asVariant()).toString();
        QVariant value = convertDbusArgument(arg.asVariant());
        arg.endMapEntry();
        result.insert(key, std::move(value));
    }
    arg.endMap();
    return result;
}

QVariant convertArgument(const QDBusArgument& arg)
{
    switch (arg.currentType()) {
    case QDBusArgument::MapType:
        return convertMap(arg);
    case QDBusArgument::ArrayType: {
        // `as` stays a QStringList and `ay` a QByteArray, the types a Qt
        // client would have sent for them.
        const QString sig = arg.currentSignature();
        if (sig == QLatin1String("as")) {
            QStringList strList;
            arg >> strList;
            return QVariant::fromValue(std::move(strList));
        }
        if (sig == QLatin1String("ay")) {
            QByteArray bytes;
            arg >> bytes;
            return bytes;
        }
        return convertArray(arg);
    }
    case QDBusArgument::StructureType: {
        QVariantList result;
        arg.beginStructure();
        while (!arg.atEnd()) {
            result.append(convertDbusArgument(arg.asVariant()));
        }
        arg.endStructure();
        return result;
    }
    case QDBusArgument::BasicType:
    case QDBusArgument::VariantType:
        // asVariant decodes a basic type, and unwraps a variant to what it
        // holds, which may itself be a QDBusArgument to convert.
        return convertDbusArgument(arg.asVariant());
    default:
        qCWarning(lcCore) << "Unhandled QDBusArgument type:" << arg.currentType();
        return {};
    }
}

} // namespace

namespace detail {

QVariantList unwrapVariantList(const QVariantList& list, bool* changedOut)
{
    bool changed = false;
    QVariantList result;
    const qsizetype count = list.size();
    for (qsizetype i = 0; i < count; ++i) {
        bool itemChanged = false;
        QVariant converted = convertDbusArgumentChecked(list.at(i), itemChanged);
        if (itemChanged) {
            if (!changed) {
                changed = true;
                result.reserve(count);
                for (qsizetype j = 0; j < i; ++j) {
                    result.append(list.at(j));
                }
            }
            result.append(std::move(converted));
        } else if (changed) {
            result.append(list.at(i));
        }
    }
    if (changedOut) {
        *changedOut = changed;
    }
    if (changed) {
        return result;
    }
    return list;
}

QVariantMap unwrapVariantMap(const QVariantMap& map, bool* changedOut)
{
    bool changed = false;
    QVariantMap result;
    for (auto it = map.constBegin(); it != map.constEnd(); ++it) {
        bool itemChanged = false;
        QVariant converted = convertDbusArgumentChecked(it.value(), itemChanged);
        if (itemChanged) {
            if (!changed) {
                changed = true;
                result = map;
            }
            result.insert(it.key(), std::move(converted));
        }
    }
    if (changedOut) {
        *changedOut = changed;
    }
    if (changed) {
        return result;
    }
    return map;
}

QVariant convertDbusArgumentChecked(const QVariant& value, bool& changed)
{
    const int typeId = value.typeId();
    if (typeId < QMetaType::User) {
        if (typeId == QMetaType::QVariantList) {
            const auto* list = static_cast<const QVariantList*>(value.constData());
            if (!list) {
                changed = false;
                return value;
            }
            QVariantList unwrapped = unwrapVariantList(*list, &changed);
            return changed ? QVariant::fromValue(std::move(unwrapped)) : value;
        }
        if (typeId == QMetaType::QVariantMap) {
            const auto* map = static_cast<const QVariantMap*>(value.constData());
            if (!map) {
                changed = false;
                return value;
            }
            QVariantMap unwrapped = unwrapVariantMap(*map, &changed);
            return changed ? QVariant::fromValue(std::move(unwrapped)) : value;
        }
        // Built-in scalar and container types (bool, int, QString, QStringList,
        // QByteArray, etc.) cannot contain QDBusArgument or QDBusVariant.
        changed = false;
        return value;
    }

    static const int dbusArgumentTypeId = qMetaTypeId<QDBusArgument>();
    static const int dbusVariantTypeId = qMetaTypeId<QDBusVariant>();
    Q_ASSERT(dbusArgumentTypeId >= QMetaType::User);
    Q_ASSERT(dbusVariantTypeId >= QMetaType::User);

    if (typeId == dbusArgumentTypeId) {
        changed = true;
        const auto* arg = static_cast<const QDBusArgument*>(value.constData());
        return arg ? convertArgument(*arg) : QVariant{};
    }
    // asVariant hands back each `v` element of a container as a QDBusVariant.
    if (typeId == dbusVariantTypeId) {
        changed = true;
        const auto* dbusVar = static_cast<const QDBusVariant*>(value.constData());
        if (!dbusVar) {
            return {};
        }
        bool nestedChanged = false;
        return convertDbusArgumentChecked(dbusVar->variant(), nestedChanged);
    }

    changed = false;
    return value;
}

} // namespace detail

QVariant convertDbusArgument(const QVariant& value)
{
    bool changed = false;
    return detail::convertDbusArgumentChecked(value, changed);
}

} // namespace DBusVariantUtils
} // namespace PhosphorPlacementDBus
