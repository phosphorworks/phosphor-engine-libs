// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVariantList>

#include <functional>

namespace PhosphorPlacementSettings {

/// The windows that run now, for the window picker of the rule editor. The
/// daemon answers a request with a signal, so the picker never blocks. It is
/// the `runningWindows` part of the Rules page.
///
/// It owns the last list that the daemon sent and the timeout of a request.
class RunningWindows : public QObject
{
    Q_OBJECT

public:
    /// How long a request waits for the daemon's answer.
    static constexpr int TimeoutMs = 3000;

    /// @p daemonRunning tells whether the daemon is on the bus. A request
    /// while it is not fails at once.
    explicit RunningWindows(std::function<bool()> daemonRunning, QObject* parent = nullptr);

    /// The last list that the daemon sent. Empty while a request waits.
    Q_INVOKABLE QVariantList cached() const;
    /// Asks the daemon for the list. It answers with available() or, after
    /// TimeoutMs, timedOut(). A request while another waits restarts the
    /// timeout.
    Q_INVOKABLE void request();

    /// Connects the daemon's runningWindowsAvailable signal. A failed
    /// connect is appended to @p failed.
    void subscribeToDaemon(QStringList& failed);

public Q_SLOTS:
    /// The daemon's answer: @p json is the window list.
    void onDaemonAnswer(const QString& json);

Q_SIGNALS:
    /// The daemon sent @p windows, maps of the window class, title and
    /// desktop file.
    void available(const QVariantList& windows);
    /// No answer came in time, or the daemon does not run.
    void timedOut();

private:
    std::function<bool()> m_daemonRunning;
    QVariantList m_cached;
    QTimer m_timeout;
};

} // namespace PhosphorPlacementSettings
