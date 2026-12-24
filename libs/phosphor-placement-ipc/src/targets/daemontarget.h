// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "enginetarget.h"

#include <PhosphorIpc/IpcAccess.h>
#include <PhosphorIpc/IpcPendingReply.h>
#include <PhosphorPlacementIpc/PlacementIpcHost.h>

#include <QFuture>
#include <QList>
#include <QObject>
#include <QString>

namespace PhosphorPlacementIpc {

/// The program that runs the engine. The host gives its functions.
class DaemonTarget : public EngineTarget
{
    Q_OBJECT
public:
    DaemonTarget(PhosphorEngineRuntime::EngineRuntime* runtime, const HostOptions& options);

    Q_INVOKABLE void quit();
    Q_INVOKABLE void report(int sinceMinutes = 0);

    void releaseAll() override;

    static QList<PhosphorIpc::IpcFunctionInfo> functionInfo();
    static QList<PhosphorIpc::IpcEventInfo> eventInfo();

private:
    void refresh() override
    {
    }
    void finishReport(const QFuture<QString>& report);

    const HostOptions::Quit m_quit;
    const HostOptions::SupportReport m_makeReport;
    // The answer for the client that waits for the report.
    PhosphorIpc::IpcPendingReply m_reply;
    bool m_isReporting = false;
};

} // namespace PhosphorPlacementIpc
