// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QVariantList>
#include <QtTypes>

#include <functional>

namespace PhosphorPlacementControlCore {
class PlacementIpcClient;
} // namespace PhosphorPlacementControlCore

namespace PhosphorPlacementSettings {

using PhosphorPlacementControlCore::PlacementIpcClient;

/// The windows that run now, for the window picker of the rule editor.
/// Queries placement.windows({}) asynchronously over the shared
/// PlacementIpcClient so the picker never blocks. It is the `runningWindows`
/// part of the Rules page.
class RunningWindows : public QObject
{
    Q_OBJECT

public:
    /// How long a request waits for the host's answer.
    static constexpr int TimeoutMs = 3000;

    /// @p daemonRunning tells whether the placement host is reachable. A
    /// request while it is not fails at once with timedOut().
    explicit RunningWindows(std::function<bool()> daemonRunning, QObject* parent = nullptr,
                            PlacementIpcClient* ipc = nullptr);

    /// The last list that the host sent. Empty while a request waits.
    Q_INVOKABLE QVariantList cached() const;
    /// Asks the host for the window list asynchronously. Answers with
    /// available() or, on error/disconnect/timeout, timedOut().
    Q_INVOKABLE void request();

Q_SIGNALS:
    /// The host sent @p windows, maps of the window class, title and
    /// desktop file.
    void available(const QVariantList& windows);
    /// No answer came in time, an error occurred, or the host does not run.
    void timedOut();

private:
    std::function<bool()> m_daemonRunning;
    QPointer<PlacementIpcClient> m_ipc;
    quint64 m_requestGen = 0;
    QVariantList m_cached;
    QTimer m_timeout;
};

} // namespace PhosphorPlacementSettings
