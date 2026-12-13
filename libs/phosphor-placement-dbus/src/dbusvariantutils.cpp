// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorPlacementDBus/DBusVariantUtils.h>
#include <PhosphorEngineRuntime/Logging.h>

#include <QDBusArgument>
#include <QDBusVariant>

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
        const QVariant value = convertDbusArgument(arg.asVariant());
        arg.endMapEntry();
        result.insert(key, value);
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
            return QVariant::fromValue(strList);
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

QVariant convertDbusArgument(const QVariant& value)
{
    if (value.metaType() == QMetaType::fromType<QDBusArgument>()) {
        return convertArgument(value.value<QDBusArgument>());
    }
    // asVariant hands back each `v` element of a container as a QDBusVariant.
    if (value.metaType() == QMetaType::fromType<QDBusVariant>()) {
        return convertDbusArgument(value.value<QDBusVariant>().variant());
    }
    // Handle QVariantList that might contain nested QDBusArgument objects
    if (value.typeId() == QMetaType::QVariantList) {
        const QVariantList list = value.toList();
        QVariantList result;
        result.reserve(list.size());
        for (const QVariant& item : list) {
            result.append(convertDbusArgument(item));
        }
        return result;
    }

    // Handle QVariantMap that might contain nested QDBusArgument objects
    if (value.typeId() == QMetaType::QVariantMap) {
        const QVariantMap map = value.toMap();
        QVariantMap result;
        for (auto it = map.constBegin(); it != map.constEnd(); ++it) {
            result.insert(it.key(), convertDbusArgument(it.value()));
        }
        return result;
    }

    // Plain types pass through unchanged
    return value;
}

} // namespace DBusVariantUtils
} // namespace PhosphorPlacementDBus
