// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "runningwindows.h"

#include "placementsettingsnamespace.h"
#include "rules/rulepickeroptions.h"
#include "utils/placementipcclient.h"

#include <PhosphorEngineRuntime/Logging.h>
#include <PhosphorPlacementIpc/Names.h>

#include <utility>

namespace PhosphorPlacementSettings {

RunningWindows::RunningWindows(std::function<bool()> daemonRunning, QObject* parent, PlacementIpcClient* ipc)
    : QObject(parent)
    , m_daemonRunning(std::move(daemonRunning))
    , m_ipc(ipc)
{
    m_timeout.setSingleShot(true);
    m_timeout.setInterval(TimeoutMs);
    connect(&m_timeout, &QTimer::timeout, this, [this]() {
        ++m_requestGen;
        qCWarning(PhosphorPlacementSettings::lcCore) << "requestRunningWindows: no reply within" << TimeoutMs << "ms";
        Q_EMIT timedOut();
    });

    if (m_ipc) {
        connect(m_ipc, &PlacementIpcClient::disconnected, this, [this](const QString&) {
            if (!m_timeout.isActive()) {
                return;
            }
            m_timeout.stop();
            ++m_requestGen;
            Q_EMIT timedOut();
        });
    }
}

QVariantList RunningWindows::cached() const
{
    return m_cached;
}

void RunningWindows::request()
{
    if (!m_daemonRunning || !m_daemonRunning() || !m_ipc || !m_ipc->isConnected()) {
        ++m_requestGen;
        m_cached.clear();
        m_timeout.stop();
        Q_EMIT timedOut();
        return;
    }

    const quint64 gen = ++m_requestGen;
    m_cached.clear();
    m_timeout.start();
    m_ipc->call(
        PhosphorPlacementIpc::Target::Settings, QLatin1StringView("runningWindows"), {}, this,
        [this, gen](const PhosphorIpc::IpcReply& reply) {
            if (gen != m_requestGen) {
                return;
            }
            m_timeout.stop();
            if (reply.isError() || !reply.result.isArray()) {
                qCWarning(PhosphorPlacementSettings::lcCore)
                    << "requestRunningWindows: settings.runningWindows IPC call failed:" << reply.errorCode
                    << reply.errorMessage;
                m_cached.clear();
                Q_EMIT timedOut();
                return;
            }
            m_cached = RulePickerOptions::runningWindows(reply.result);
            Q_EMIT available(m_cached);
        },
        TimeoutMs);
}

} // namespace PhosphorPlacementSettings
