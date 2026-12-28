// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "daemontarget.h"

#include <PhosphorIpc/IpcProtocol.h>

#include <QFutureWatcher>
#include <QTimer>

namespace PhosphorPlacementIpc {

using namespace PhosphorIpc;

DaemonTarget::DaemonTarget(PhosphorEngineRuntime::EngineRuntime* runtime, const HostOptions& options)
    : EngineTarget(runtime)
    , m_quit(options.quit)
    , m_makeReport(options.supportReport)
{
}

void DaemonTarget::quit()
{
    if (!m_quit) {
        fail(ErrorCode::NotSupported, QStringLiteral("this program does not quit for a client"));
        return;
    }
    // The answer goes out first.
    QTimer::singleShot(0, this, m_quit);
}

void DaemonTarget::report(int sinceMinutes)
{
    if (!m_makeReport) {
        fail(ErrorCode::NotSupported, QStringLiteral("this program makes no report"));
        return;
    }
    if (sinceMinutes < 0) {
        failArgument(QStringLiteral("sinceMinutes"), QStringLiteral("not a number from 0"));
        return;
    }
    if (m_isReporting) {
        fail(ErrorCode::Busy, QStringLiteral("another report is not ready yet"));
        return;
    }
    m_isReporting = true;
    m_reply = deferReply();
    // One for each report. It is quiet for a future that it already had.
    auto* const watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcher<QString>::finished, this, [this, watcher] {
        finishReport(watcher->future());
        watcher->deleteLater();
    });
    watcher->setFuture(m_makeReport(sinceMinutes));
}

void DaemonTarget::finishReport(const QFuture<QString>& report)
{
    m_isReporting = false;
    // An exception also cancels the future.
    if (report.isCanceled() || report.resultCount() == 0) {
        m_reply.fail(QStringLiteral("cannot make the report"));
        return;
    }
    m_reply.finish(report.result());
}

void DaemonTarget::releaseAll()
{
    m_reply.fail(QString::fromLatin1(ErrorCode::Unavailable), QStringLiteral("the program stops"));
}

QList<IpcFunctionInfo> DaemonTarget::functionInfo()
{
    const IpcErrorInfo notSupported{QString::fromLatin1(ErrorCode::NotSupported),
                                    QStringLiteral("The program does not have it.")};
    return {
        {.name = QStringLiteral("quit"),
         .lockClass = IpcLockClass::Allowed,
         .description = QStringLiteral("Ends the program that places the windows, after the answer."),
         .errors = {notSupported}},
        {.name = QStringLiteral("report"),
         .lockClass = IpcLockClass::Refused,
         .timeoutMs = 120000,
         .description = QStringLiteral(
             "Makes a report of the program for its developers. No event tells another answer, because the program "
             "makes it only for this call."),
         .arguments = {{.name = QStringLiteral("sinceMinutes"),
                        .description = QStringLiteral("The age of its oldest log line. 0 is the default."),
                        .minimum = 0,
                        .unit = QStringLiteral("min")}},
         .result = {.description = QStringLiteral("The report, as a text."), .type = QStringLiteral("string")},
         .errors = {notSupported,
                    {QString::fromLatin1(ErrorCode::InvalidArg), QStringLiteral("The number is negative.")},
                    {QString::fromLatin1(ErrorCode::Busy), QStringLiteral("Another report is not ready yet.")},
                    {QString::fromLatin1(ErrorCode::CallFailed), QStringLiteral("The program cannot make it.")},
                    {QString::fromLatin1(ErrorCode::Unavailable), QStringLiteral("The program stops.")}}},
    };
}

QList<IpcEventInfo> DaemonTarget::eventInfo()
{
    return {};
}

} // namespace PhosphorPlacementIpc
