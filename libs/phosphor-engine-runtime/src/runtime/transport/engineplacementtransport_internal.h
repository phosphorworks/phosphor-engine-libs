// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorCompositor/IPlacementTransport.h>

#include <QLatin1String>
#include <QMetaType>
#include <QString>
#include <QVariant>
#include <QVariantList>

#ifdef QT_DBUS_LIB
#include <QDBusUnixFileDescriptor>
#endif

#include <limits>
#include <type_traits>

namespace PhosphorEngineRuntime::EngineTransportDetail {

inline constexpr QLatin1String kErrUnknownMethod("org.freedesktop.DBus.Error.UnknownMethod");
inline constexpr QLatin1String kErrInvalidArgs("org.freedesktop.DBus.Error.InvalidArgs");
inline constexpr QLatin1String kErrUnknownProperty("org.freedesktop.DBus.Error.UnknownProperty");
inline constexpr QLatin1String kErrServiceUnavailable("org.freedesktop.DBus.Error.ServiceUnknown");

[[nodiscard]] inline PhosphorCompositor::TransportReply makeOk(QVariantList values = {})
{
    PhosphorCompositor::TransportReply reply;
    reply.ok = true;
    reply.values = std::move(values);
    return reply;
}

[[nodiscard]] inline PhosphorCompositor::TransportReply makeError(const QString& errorName, const QString& errorMessage)
{
    PhosphorCompositor::TransportReply reply;
    reply.ok = false;
    reply.errorName = errorName;
    reply.errorMessage = errorMessage;
    return reply;
}

[[nodiscard]] inline PhosphorCompositor::TransportReply makeUnknownMethod(const QString& interface,
                                                                          const QString& method)
{
    return makeError(QString(kErrUnknownMethod),
                     QStringLiteral("Unknown method %1 on interface %2").arg(method, interface));
}

[[nodiscard]] inline PhosphorCompositor::TransportReply makeInvalidArgs(const QString& interface, const QString& method,
                                                                        const QString& detail = {})
{
    const QString msg = detail.isEmpty()
        ? QStringLiteral("Invalid arguments for %1.%2").arg(interface, method)
        : QStringLiteral("Invalid arguments for %1.%2: %3").arg(interface, method, detail);
    return makeError(QString(kErrInvalidArgs), msg);
}

[[nodiscard]] inline PhosphorCompositor::TransportReply makeUnavailable(const QString& reason)
{
    return makeError(QString(kErrServiceUnavailable), reason);
}

[[nodiscard]] inline bool checkArity(const QVariantList& args, qsizetype expected) noexcept
{
    return args.size() == expected;
}

[[nodiscard]] inline bool checkArityRange(const QVariantList& args, qsizetype minExpected,
                                          qsizetype maxExpected) noexcept
{
    return args.size() >= minExpected && args.size() <= maxExpected;
}

[[nodiscard]] inline bool isSignedIntegerType(int typeId) noexcept
{
    switch (typeId) {
    case QMetaType::SChar:
    case QMetaType::Short:
    case QMetaType::Int:
    case QMetaType::Long:
    case QMetaType::LongLong:
        return true;
    default:
        return false;
    }
}

[[nodiscard]] inline bool isUnsignedIntegerType(int typeId) noexcept
{
    switch (typeId) {
    case QMetaType::UChar:
    case QMetaType::UShort:
    case QMetaType::UInt:
    case QMetaType::ULong:
    case QMetaType::ULongLong:
        return true;
    default:
        return false;
    }
}

/// Strict typed argument extraction that rejects cross-family Qt coercions
/// (such as QString -> bool, QString -> QStringList, int -> QString, or
/// negative signed integers -> unsigned types).
template<typename T>
[[nodiscard]] inline bool readArg(const QVariantList& args, int index, T& out)
{
    if (index < 0 || index >= args.size()) {
        return false;
    }
    const QVariant& val = args.at(index);
    if (!val.isValid()) {
        return false;
    }

    const QMetaType targetType = QMetaType::fromType<T>();
    if (val.metaType() == targetType) {
        out = val.value<T>();
        return true;
    }

    const int srcType = val.typeId();

    if constexpr (std::is_same_v<T, bool>) {
        return false;
    } else if constexpr (std::is_integral_v<T> && std::is_signed_v<T>) {
        if (isSignedIntegerType(srcType)) {
            bool ok = false;
            const qlonglong v = val.toLongLong(&ok);
            if (!ok || v < static_cast<qlonglong>(std::numeric_limits<T>::min())
                || v > static_cast<qlonglong>(std::numeric_limits<T>::max())) {
                return false;
            }
            out = static_cast<T>(v);
            return true;
        }
        if (isUnsignedIntegerType(srcType)) {
            bool ok = false;
            const qulonglong v = val.toULongLong(&ok);
            if (!ok || v > static_cast<qulonglong>(std::numeric_limits<T>::max())) {
                return false;
            }
            out = static_cast<T>(v);
            return true;
        }
        return false;
    } else if constexpr (std::is_integral_v<T> && std::is_unsigned_v<T>) {
        if (isUnsignedIntegerType(srcType)) {
            bool ok = false;
            const qulonglong v = val.toULongLong(&ok);
            if (!ok || v > static_cast<qulonglong>(std::numeric_limits<T>::max())) {
                return false;
            }
            out = static_cast<T>(v);
            return true;
        }
        if (isSignedIntegerType(srcType)) {
            bool ok = false;
            const qlonglong v = val.toLongLong(&ok);
            if (!ok || v < 0 || static_cast<qulonglong>(v) > static_cast<qulonglong>(std::numeric_limits<T>::max())) {
                return false;
            }
            out = static_cast<T>(v);
            return true;
        }
        return false;
    } else if constexpr (std::is_floating_point_v<T>) {
        if (srcType == QMetaType::Float || srcType == QMetaType::Double || isSignedIntegerType(srcType)
            || isUnsignedIntegerType(srcType)) {
            bool ok = false;
            const double v = val.toDouble(&ok);
            if (!ok) {
                return false;
            }
            out = static_cast<T>(v);
            return true;
        }
        return false;
    } else {
        // Exact metatype match only for strings, containers, and custom wire structs.
        return false;
    }
}

/// Extract a file descriptor argument supplied either as a plain int or as a
/// QDBusUnixFileDescriptor (when built with QtDBus in scope).
[[nodiscard]] inline bool readFdArg(const QVariantList& args, int index, int& outFd)
{
    if (index < 0 || index >= args.size()) {
        return false;
    }
    const QVariant& val = args.at(index);
    if (!val.isValid()) {
        return false;
    }
#ifdef QT_DBUS_LIB
    if (val.userType() == qMetaTypeId<QDBusUnixFileDescriptor>()) {
        const auto ufd = val.value<QDBusUnixFileDescriptor>();
        outFd = ufd.isValid() ? ufd.fileDescriptor() : -1;
        return true;
    }
#endif
    return readArg<int>(args, index, outFd);
}

} // namespace PhosphorEngineRuntime::EngineTransportDetail
