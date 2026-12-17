// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorplacementdbus_export.h"

#include <QDBusAbstractAdaptor>
#include <QDBusMessage>
#include <QFuture>
#include <QFutureWatcher>
#include <QPointer>
#include <QString>

#include <functional>

namespace PhosphorEngineRuntime {
class ControlService;
} // namespace PhosphorEngineRuntime

namespace PhosphorPlacementDBus {

/**
 * @brief D-Bus adaptor for org.phosphor_works.Placement.Control.
 *
 * Forwards placement control queries and commands to ControlService, and
 * delegates host-specific support report generation and shutdown handling to
 * callbacks installed by the embedding host.
 */
class PHOSPHORPLACEMENTDBUS_EXPORT ControlAdaptor : public QDBusAbstractAdaptor
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.phosphor_works.Placement.Control")

public:
    /// Asynchronous support report generator supplied by the host.
    /// Runs any main-thread snapshotting immediately and returns a QFuture<QString>
    /// that finishes with the formatted report text.
    using SupportReportProvider = std::function<QFuture<QString>(int sinceMinutes)>;

    /// Host shutdown handler invoked by quit(). Defaults to QCoreApplication::quit().
    using QuitHandler = std::function<void()>;

    explicit ControlAdaptor(PhosphorEngineRuntime::ControlService* service, QObject* parent = nullptr);
    ~ControlAdaptor() override;

    void setSupportReportProvider(SupportReportProvider provider);
    void setQuitHandler(QuitHandler handler);

    /// Drop host callbacks during shutdown so in-flight or late support report
    /// calls fail cleanly with the Shutdown error.
    void detach();

public Q_SLOTS:
    void snapWindowToZone(const QString& windowId, int zoneNumber, const QString& screenId);
    void toggleAutotileForScreen(const QString& screenId);
    void triggerGestureAction(const QString& screenId, int mode, int action, int direction);
    QString getFullState();
    QString getShortcutsJson();
    QString generateSupportReport(int sinceMinutes, const QDBusMessage& message);
    void quit();

Q_SIGNALS:
    void shortcutsChanged();

private:
    QPointer<PhosphorEngineRuntime::ControlService> m_service;
    SupportReportProvider m_supportReportProvider;
    QuitHandler m_quitHandler;
    bool m_detached = false;
    QPointer<QFutureWatcher<QString>> m_reportWatcher;
    std::function<void()> m_failInFlightReport;
};

} // namespace PhosphorPlacementDBus
