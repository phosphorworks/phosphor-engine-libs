// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "runningwindows.h"

#include "placementsettingsnamespace.h"
#include "rules/rulepickeroptions.h"
#include "utils/dbusutils.h"

#include <PhosphorEngineRuntime/Logging.h>
#include <PhosphorProtocol/ServiceConstants.h>

#include <utility>

namespace PhosphorPlacementSettings {

RunningWindows::RunningWindows(std::function<bool()> daemonRunning, QObject* parent)
    : QObject(parent)
    , m_daemonRunning(std::move(daemonRunning))
{
    // If the daemon never fans out a runningWindowsAvailable signal (the
    // compositor plugin unloaded, crashed or slow), the timer reports timedOut() so the
    // UI can switch from a spinner to an error state.
    m_timeout.setSingleShot(true);
    m_timeout.setInterval(TimeoutMs);
    connect(&m_timeout, &QTimer::timeout, this, [this]() {
        qCWarning(PhosphorPlacementSettings::lcCore)
            << "requestRunningWindows: no reply within" << TimeoutMs << "ms - is the compositor plugin unresponsive?";
        Q_EMIT timedOut();
    });
}

QVariantList RunningWindows::cached() const
{
    return m_cached;
}

// The QML picker dialog calls this and binds to available(list), with no
// blocking D-Bus round trip. The cache is dropped before the call, so a reader
// during a refresh sees an empty list: "loading", not "stale but cached". A
// later timeout then truly means "no fresh data".
void RunningWindows::request()
{
    // Fire-and-forget: the daemon emits runningWindowsRequested to the compositor
    // effect, which answers through provideRunningWindows, which the daemon
    // fans out on runningWindowsAvailable, which reaches onDaemonAnswer.
    //
    // With the daemon down, the call would still go through D-Bus auto-start
    // (or fail outright), and the user would see an empty list for the whole
    // timeout with no sign that the request never went out. So report the
    // timeout at once, and the page shows its no-response state.
    if (!m_daemonRunning || !m_daemonRunning()) {
        m_cached.clear();
        m_timeout.stop();
        Q_EMIT timedOut();
        return;
    }
    // Start (or restart) the timeout. Repeated calls coalesce: the most
    // recent deadline wins, as the daemon side is fire-and-forget.
    m_cached.clear();
    m_timeout.start();
    DaemonDBus::callDaemon(QString(PhosphorProtocol::Service::Interface::Settings),
                           QStringLiteral("requestRunningWindows"));
}

void RunningWindows::subscribeToDaemon(QStringList& failed)
{
    // The answer of the async window picker carries the list itself, so no
    // blocking fetch follows.
    DaemonDBus::subscribe(QString(PhosphorProtocol::Service::Interface::Settings),
                          QStringLiteral("runningWindowsAvailable"), this, SLOT(onDaemonAnswer(QString)), failed);
}

void RunningWindows::onDaemonAnswer(const QString& json)
{
    // Stop the timeout, so a stale timedOut() does not follow fresh data.
    m_timeout.stop();
    m_cached = RulePickerOptions::runningWindows(json);
    Q_EMIT available(m_cached);
}

} // namespace PhosphorPlacementSettings
