// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorPlacementDBus/PlacementDBusHost.h>

#include <PhosphorPlacementDBus/AutotileAdaptor.h>
#include <PhosphorPlacementDBus/CompositorBridgeAdaptor.h>
#include <PhosphorPlacementDBus/ControlAdaptor.h>
#include <PhosphorPlacementDBus/DBusHelpers.h>
#include <PhosphorPlacementDBus/LayoutAdaptor.h>
#include <PhosphorPlacementDBus/OverlayAdaptor.h>
#include <PhosphorPlacementDBus/RuleAdaptor.h>
#include <PhosphorPlacementDBus/ScrollingAdaptor.h>
#include <PhosphorPlacementDBus/SettingsAdaptor.h>
#include <PhosphorPlacementDBus/ShaderAdaptor.h>
#include <PhosphorPlacementDBus/SnapAdaptor.h>
#include <PhosphorPlacementDBus/TilingAdaptor.h>
#include <PhosphorPlacementDBus/WindowDragAdaptor.h>
#include <PhosphorPlacementDBus/WindowTrackingAdaptor.h>
#include <PhosphorPlacementDBus/ZoneDetectionAdaptor.h>

#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/Logging.h>
#include <PhosphorEngineRuntime/OverlayService.h>
#include <PhosphorEngineRuntime/SettingsConfigStore.h>
#include <PhosphorProtocol/Registration.h>
#include <PhosphorProtocol/ServiceConstants.h>
#include <PhosphorScreens/DBusScreenAdaptor.h>

#include <QDBusConnection>
#include <QDBusContext>
#include <QDBusError>
#include <QPointer>

#include <utility>

namespace PhosphorPlacementDBus {

using namespace PhosphorEngineRuntime;

PlacementDBusHost::PlacementDBusHost(EngineRuntime* runtime, HostOptions options, QObject* parent)
    : QObject(parent)
    , m_mode(options.mode)
{
    Q_ASSERT(runtime);
    if (!runtime) {
        qCCritical(lcDbus) << "PlacementDBusHost: null EngineRuntime";
        return;
    }

    PhosphorProtocol::registerWireTypes();

    const bool externalAuth = (m_mode == HostMode::ExternalBridge);

    m_layoutAdaptor = new LayoutAdaptor(runtime->layoutService(), this);
    m_settingsAdaptor = new SettingsAdaptor(runtime->settingsService(), this);
    m_shaderAdaptor = new ShaderAdaptor(runtime->shaderService(), this);
    m_ruleAdaptor = new RuleAdaptor(runtime->ruleService(), this);

    m_compositorBridge = new CompositorBridgeAdaptor(this);
    m_overlayAdaptor =
        new OverlayAdaptor(runtime->overlayControlService(), runtime->overlayService(), this, externalAuth);

    if (externalAuth) {
        m_compositorBridge->setCompositorIdentityCheck(
            [bridge = m_compositorBridge, overlay = m_overlayAdaptor](const QString& busName) {
                const QDBusContext* const ctx = DbusHelpers::busContext(bridge);
                const QDBusConnection bus = ctx ? ctx->connection() : QDBusConnection::sessionBus();
                return overlay->isCompositorPeerOn(bus, busName);
            });
        QPointer<EngineRuntime> safeRuntime(runtime);
        m_bridgeRegisteredConn = connect(m_compositorBridge, &CompositorBridgeAdaptor::bridgeRegistered, this,
                                         [this, safeRuntime](const QString& compositorName, const QString& version,
                                                             const QStringList& capabilities) {
                                             if (safeRuntime) {
                                                 safeRuntime->compositorConnected(compositorName);
                                             }
                                             Q_EMIT externalBridgeRegistered(compositorName, version, capabilities);
                                         });
    } else {
        m_compositorBridge->setInProcessCompositor(options.inProcessCompositorName, options.inProcessCompositorVersion,
                                                   options.inProcessCapabilities);
    }

    m_zoneDetectionAdaptor = new ZoneDetectionAdaptor(runtime->zoneQueryService(), this);

    m_windowTrackingAdaptor = new WindowTrackingAdaptor(runtime->windowTracker(), this);
    m_windowTrackingAdaptor->setBridgeCallerCheck(
        [bridge = QPointer<CompositorBridgeAdaptor>(m_compositorBridge)](const QString& busName) {
            return bridge && !bridge->isInProcessCompositor() && bridge->isBridgeService(busName);
        });

    m_screenAdaptor =
        new PhosphorScreens::DBusScreenAdaptor(runtime->screenManager(), runtime->virtualScreenStore(), this);
    m_screenAdaptor->setCompositorReportGate([adaptor = m_screenAdaptor](QLatin1StringView member) {
        return DbusHelpers::admitCompositorReport(adaptor, member);
    });

    m_windowDragAdaptor = new WindowDragAdaptor(runtime->dragResolver(), this);
    m_snapAdaptor = new SnapAdaptor(runtime->snapService(), this);
    m_tilingAdaptor = new TilingAdaptor(runtime->tilingService(), this);
    m_autotileAdaptor = new AutotileAdaptor(runtime->autotileService(), this);
    m_scrollingAdaptor = new ScrollingAdaptor(runtime->scrollingService(), this);

    m_controlAdaptor = new ControlAdaptor(runtime->controlService(), this);
    if (options.supportReportProvider) {
        m_controlAdaptor->setSupportReportProvider(std::move(options.supportReportProvider));
    }
    if (options.quitHandler) {
        m_controlAdaptor->setQuitHandler(std::move(options.quitHandler));
    }
}

PlacementDBusHost::~PlacementDBusHost()
{
    detach();
}

bool PlacementDBusHost::registerOnBus(QDBusConnection& bus, bool registerServiceName)
{
    if (m_detached || !m_layoutAdaptor) {
        qCCritical(lcDbus) << "PlacementDBusHost: cannot register an uninitialized or detached host";
        return false;
    }
    if (!bus.isConnected()) {
        qCCritical(lcDbus) << "PlacementDBusHost: D-Bus connection is not connected";
        return false;
    }

    if (registerServiceName) {
        const QString serviceName = QString(PhosphorProtocol::Service::Name);
        if (!bus.registerService(serviceName)) {
            qCCritical(lcDbus) << "PlacementDBusHost: failed to register D-Bus service" << serviceName << ":"
                               << bus.lastError().message();
            return false;
        }
    }

    const QString objectPath = QString(PhosphorProtocol::Service::ObjectPath);
    if (!bus.registerObject(objectPath, this, QDBusConnection::ExportAdaptors)) {
        qCCritical(lcDbus) << "PlacementDBusHost: failed to register D-Bus object" << objectPath << ":"
                           << bus.lastError().message();
        if (registerServiceName) {
            bus.unregisterService(QString(PhosphorProtocol::Service::Name));
        }
        return false;
    }

    return true;
}

void PlacementDBusHost::unregisterFromBus(QDBusConnection& bus, bool unregisterServiceName)
{
    if (bus.isConnected()) {
        bus.unregisterObject(QString(PhosphorProtocol::Service::ObjectPath));
        if (unregisterServiceName) {
            bus.unregisterService(QString(PhosphorProtocol::Service::Name));
        }
    }
    detach();
}

void PlacementDBusHost::detach()
{
    m_detached = true;
    if (m_bridgeRegisteredConn) {
        disconnect(m_bridgeRegisteredConn);
        m_bridgeRegisteredConn = {};
    }
    if (m_controlAdaptor) {
        m_controlAdaptor->detach();
    }
    if (m_windowTrackingAdaptor) {
        m_windowTrackingAdaptor->setBridgeCallerCheck({});
    }
    if (m_screenAdaptor) {
        // Fail closed: an empty gate on DBusScreenAdaptor admits all callers.
        m_screenAdaptor->setCompositorReportGate([](QLatin1StringView) {
            return false;
        });
    }
    if (m_compositorBridge) {
        m_compositorBridge->setCompositorIdentityCheck({});
    }
}

} // namespace PhosphorPlacementDBus
