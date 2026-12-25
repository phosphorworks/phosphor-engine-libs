// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorPlacementDBus/ControlAdaptor.h>
#include <PhosphorPlacementDBus/DBusHelpers.h>

#include <PhosphorEngineRuntime/ControlService.h>
#include <PhosphorEngineRuntime/Logging.h>
#include <PhosphorProtocol/ServiceConstants.h>

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusContext>

#include <memory>
#include <tuple>
#include <utility>

namespace PhosphorPlacementDBus {

using namespace PhosphorEngineRuntime;

ControlAdaptor::ControlAdaptor(ControlService* service, QObject* parent)
    : QDBusAbstractAdaptor(parent)
    , m_service(service)
{
    Q_ASSERT(service);
    connect(service, &ControlService::shortcutsChanged, this, &ControlAdaptor::shortcutsChanged);
}

ControlAdaptor::~ControlAdaptor() = default;

void ControlAdaptor::setSupportReportProvider(SupportReportProvider provider)
{
    m_supportReportProvider = std::move(provider);
}

void ControlAdaptor::setQuitHandler(QuitHandler handler)
{
    m_quitHandler = std::move(handler);
}

void ControlAdaptor::detach()
{
    m_detached = true;
    m_supportReportProvider = {};
    m_quitHandler = {};
    if (auto fail = std::move(m_failInFlightReport)) {
        fail();
    }
}

void ControlAdaptor::snapWindowToZone(const QString& windowId, int zoneNumber, const QString& screenId)
{
    if (m_service) {
        m_service->snapWindowToZone(windowId, zoneNumber, screenId);
    }
}

void ControlAdaptor::toggleAutotileForScreen(const QString& screenId)
{
    if (m_service) {
        // The slot has no result. The engine shows the reason of a refusal.
        std::ignore = m_service->toggleAutotileForScreen(screenId);
    }
}

void ControlAdaptor::triggerGestureAction(const QString& screenId, int mode, int action, int direction)
{
    if (m_service) {
        m_service->triggerGestureAction(screenId, mode, action, direction);
    }
}

QString ControlAdaptor::getFullState()
{
    return m_service ? m_service->getFullState() : QString();
}

QString ControlAdaptor::getShortcutsJson()
{
    return m_service ? m_service->getShortcutsJson() : QStringLiteral("[]");
}

QString ControlAdaptor::generateSupportReport(int sinceMinutes, const QDBusMessage& message)
{
    qCInfo(lcDbus) << "generateSupportReport: sinceMinutes=" << sinceMinutes;

    const QDBusContext* const context = DbusHelpers::busContext(this);
    const QDBusConnection replyBus = context ? context->connection() : QDBusConnection::sessionBus();

    if (m_detached) {
        message.setDelayedReply(true);
        auto error = message.createErrorReply(QString(PhosphorProtocol::Service::Error::Shutdown),
                                              QStringLiteral("Host shutting down"));
        replyBus.send(error);
        return {};
    }

    if (m_reportWatcher) {
        message.setDelayedReply(true);
        auto error = message.createErrorReply(QString(PhosphorProtocol::Service::Error::Busy),
                                              QStringLiteral("A support report is already being generated"));
        replyBus.send(error);
        return {};
    }

    if (!m_supportReportProvider) {
        message.setDelayedReply(true);
        auto error = message.createErrorReply(
            QDBusError::NotSupported, QStringLiteral("Support report generation is not configured on this host"));
        replyBus.send(error);
        return {};
    }

    message.setDelayedReply(true);

    // Copy the callback before invoking so a reentrant detach() cannot destroy
    // the active std::function target mid-call.
    QPointer<ControlAdaptor> self(this);
    const SupportReportProvider provider = m_supportReportProvider;
    QFuture<QString> future = provider(sinceMinutes);
    if (!self || m_detached) {
        auto error = message.createErrorReply(QString(PhosphorProtocol::Service::Error::Shutdown),
                                              QStringLiteral("Host shutting down"));
        replyBus.send(error);
        return {};
    }
    auto* watcher = new QFutureWatcher<QString>();
    m_reportWatcher = watcher;
    auto replied = std::make_shared<bool>(false);

    auto failShutdown = [this, message, replyBus, watcher, replied]() {
        if (*replied) {
            return;
        }
        *replied = true;
        QObject::disconnect(watcher, &QFutureWatcher<QString>::finished, nullptr, nullptr);
        if (m_reportWatcher == watcher) {
            m_reportWatcher = nullptr;
        }
        auto error = message.createErrorReply(QString(PhosphorProtocol::Service::Error::Shutdown),
                                              QStringLiteral("Host shutting down"));
        replyBus.send(error);
        watcher->deleteLater();
    };
    m_failInFlightReport = failShutdown;

    connect(watcher, &QFutureWatcher<QString>::finished, this, [this, message, replyBus, watcher, replied]() {
        if (*replied) {
            return;
        }
        *replied = true;
        m_reportWatcher = nullptr;
        m_failInFlightReport = {};

        const QFuture<QString> finishedFuture = watcher->future();
        if (watcher->isCanceled() || finishedFuture.resultCount() == 0) {
            auto error = message.createErrorReply(QDBusError::Failed,
                                                  QStringLiteral("Support report generation failed or was canceled"));
            replyBus.send(error);
        } else {
            replyBus.send(message.createReply(finishedFuture.result()));
        }
        watcher->deleteLater();
    });
    connect(this, &QObject::destroyed, watcher, [message, replyBus, watcher, replied]() {
        if (*replied) {
            return;
        }
        *replied = true;
        QObject::disconnect(watcher, &QFutureWatcher<QString>::finished, nullptr, nullptr);
        auto error = message.createErrorReply(QString(PhosphorProtocol::Service::Error::Shutdown),
                                              QStringLiteral("Host shutting down"));
        replyBus.send(error);
        watcher->deleteLater();
    });

    watcher->setFuture(std::move(future));
    return {};
}

void ControlAdaptor::quit()
{
    if (m_detached) {
        return;
    }
    qCInfo(lcDbus) << "Shutdown requested over D-Bus (org.phosphor_works.Placement.Control.quit)";
    if (m_quitHandler) {
        const QuitHandler handler = m_quitHandler;
        handler();
        return;
    }
    QCoreApplication::quit();
}

} // namespace PhosphorPlacementDBus
