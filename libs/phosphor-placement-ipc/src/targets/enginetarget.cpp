// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "enginetarget.h"

#include <PhosphorPlacementIpc/Names.h>

#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorIdentity/VirtualScreenId.h>
#include <PhosphorIpc/IpcProtocol.h>
#include <PhosphorScreens/Manager.h>

#include <QLatin1String>
#include <QList>
#include <QLoggingCategory>

namespace PhosphorPlacementIpc {

namespace {
Q_LOGGING_CATEGORY(lcReads, "org.phosphor.placementipc.reads", QtInfoMsg)
} // namespace

QString notWritten(const QString& fileInUse, const QString& other)
{
    return fileInUse.isEmpty() ? other : QStringLiteral("Another program uses %1 now. Try again").arg(fileInUse);
}

void EngineTarget::logRead(const char* part)
{
    qCDebug(lcReads) << part;
}

std::optional<QString> EngineTarget::screenArgument(const QString& screen)
{
    if (engine()) {
        const QString id = screen.isEmpty() ? engine()->focusedScreenId() : screen;
        if (engine()->screenManager()->effectiveScreenIds().contains(id)) {
            return id;
        }
    }
    fail(PhosphorIpc::ErrorCode::NoScreen, QStringLiteral("no screen '%1'").arg(screen));
    return std::nullopt;
}

PhosphorIpc::IpcErrorInfo EngineTarget::noScreenInfo()
{
    return {QString::fromLatin1(PhosphorIpc::ErrorCode::NoScreen),
            QStringLiteral("There is no such screen. A split monitor has only its parts.")};
}

std::optional<QString> EngineTarget::monitorArgument(const QString& screen)
{
    using PhosphorIdentity::VirtualScreenId::extractPhysicalId;
    if (PhosphorIdentity::VirtualScreenId::isVirtual(screen)) {
        failArgument(QStringLiteral("screen"),
                     QStringLiteral("'%1' is a part. Give the ID of its monitor").arg(screen));
        return std::nullopt;
    }
    if (engine()) {
        const QString id = screen.isEmpty() ? extractPhysicalId(engine()->focusedScreenId()) : screen;
        const QStringList screens = engine()->screenManager()->effectiveScreenIds();
        for (const QString& known : screens) {
            if (extractPhysicalId(known) == id) {
                return id;
            }
        }
    }
    fail(PhosphorIpc::ErrorCode::NoScreen, QStringLiteral("no monitor '%1'").arg(screen));
    return std::nullopt;
}

QJsonObject EngineTarget::fail(const Refusal& refusal)
{
    QJsonObject detail;
    if (!refusal.reason.isEmpty()) {
        detail.insert(Error::Reason, refusal.reason);
    }
    sendErrorReply(refusal.code, refusal.message, detail);
    return {};
}

QJsonObject EngineTarget::fail(const char* code, const QString& message, const QJsonObject& detail)
{
    sendErrorReply(QString::fromLatin1(code), message, detail);
    return {};
}

QJsonObject EngineTarget::failArgument(const QString& argument, const QString& message, int index, const QString& path)
{
    QJsonObject detail{{QLatin1String(PhosphorIpc::ErrorDetail::Argument), argument}};
    if (index >= 0) {
        detail.insert(QLatin1String(PhosphorIpc::ErrorDetail::Index), index);
    }
    if (!path.isEmpty()) {
        detail.insert(QLatin1String(PhosphorIpc::ErrorDetail::Path), path);
    }
    return fail(PhosphorIpc::ErrorCode::InvalidArg, message, detail);
}

} // namespace PhosphorPlacementIpc
