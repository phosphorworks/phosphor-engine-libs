// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorplacementdbus_export.h"

#include <PhosphorPlacementDBus/ControlAdaptor.h>

#include <QDBusContext>
#include <QObject>
#include <QString>
#include <QStringList>

#include <cstdint>

class QDBusConnection;

namespace PhosphorEngineRuntime {
class EngineRuntime;
} // namespace PhosphorEngineRuntime

namespace PhosphorScreens {
class DBusScreenAdaptor;
} // namespace PhosphorScreens

namespace PhosphorPlacementDBus {

namespace DbusHelpers {
PHOSPHORPLACEMENTDBUS_EXPORT const QDBusContext* busContext(const QObject* adaptor);
} // namespace DbusHelpers

class AutotileAdaptor;
class CompositorBridgeAdaptor;
class LayoutAdaptor;
class OverlayAdaptor;
class RuleAdaptor;
class ScrollingAdaptor;
class SettingsAdaptor;
class ShaderAdaptor;
class SnapAdaptor;
class TilingAdaptor;
class WindowDragAdaptor;
class WindowTrackingAdaptor;
class ZoneDetectionAdaptor;

/// How the host connects to the Wayland compositor.
enum class HostMode : std::uint8_t {
    /// External compositor bridge authenticates and calls over D-Bus.
    ExternalBridge = 0,
    /// Compositor runs in the same process and calls runtime services directly.
    /// External D-Bus bridge registration and compositor-only reports are rejected.
    InProcessCompositor = 1,
};

/// Configuration supplied by a host when constructing PlacementDBusHost.
struct HostOptions
{
    HostMode mode = HostMode::ExternalBridge;
    /// Compositor name recorded in InProcessCompositor mode (for example "compositor").
    QString inProcessCompositorName;
    /// Protocol version string recorded in InProcessCompositor mode.
    QString inProcessCompositorVersion;
    /// Capabilities advertised in InProcessCompositor mode.
    QStringList inProcessCapabilities;
    /// Optional asynchronous support report provider for Control.generateSupportReport.
    ControlAdaptor::SupportReportProvider supportReportProvider;
    /// Optional quit handler for Control.quit (defaults to QCoreApplication::quit()).
    ControlAdaptor::QuitHandler quitHandler;
};

/**
 * @brief Exported D-Bus host object binding every org.phosphor_works.Placement
 *        adaptor to an EngineRuntime instance.
 *
 * Inherits QDBusContext so Qt populates message sender context for every child
 * QDBusAbstractAdaptor (DbusHelpers::busContext). Both external-bridge daemons
 * and in-process compositors instantiate this host against their EngineRuntime
 * and register it on a QDBusConnection.
 */
class PHOSPHORPLACEMENTDBUS_EXPORT PlacementDBusHost : public QObject, protected QDBusContext
{
    Q_OBJECT
    friend const QDBusContext* DbusHelpers::busContext(const QObject* adaptor);

public:
    explicit PlacementDBusHost(PhosphorEngineRuntime::EngineRuntime* runtime, HostOptions options = {},
                               QObject* parent = nullptr);
    ~PlacementDBusHost() override;

    PlacementDBusHost(const PlacementDBusHost&) = delete;
    PlacementDBusHost& operator=(const PlacementDBusHost&) = delete;

    /**
     * @brief Register this host object (and optionally the well-known service
     *        name) on @p bus.
     *
     * Registers at PhosphorProtocol::Service::ObjectPath with
     * QDBusConnection::ExportAdaptors. When @p registerServiceName is true,
     * claims PhosphorProtocol::Service::Name first.
     */
    [[nodiscard]] bool registerOnBus(QDBusConnection& bus, bool registerServiceName = true);

    /**
     * @brief Unregister this host object (and optionally release the service
     *        name) from @p bus and detach host callbacks.
     */
    void unregisterFromBus(QDBusConnection& bus, bool unregisterServiceName = true);

    /// Detach host callbacks before EngineRuntime teardown.
    void detach();

    [[nodiscard]] HostMode mode() const noexcept
    {
        return m_mode;
    }

    [[nodiscard]] LayoutAdaptor* layoutAdaptor() const noexcept
    {
        return m_layoutAdaptor;
    }

    [[nodiscard]] SettingsAdaptor* settingsAdaptor() const noexcept
    {
        return m_settingsAdaptor;
    }

    [[nodiscard]] ShaderAdaptor* shaderAdaptor() const noexcept
    {
        return m_shaderAdaptor;
    }

    [[nodiscard]] RuleAdaptor* ruleAdaptor() const noexcept
    {
        return m_ruleAdaptor;
    }

    [[nodiscard]] CompositorBridgeAdaptor* compositorBridge() const noexcept
    {
        return m_compositorBridge;
    }

    [[nodiscard]] OverlayAdaptor* overlayAdaptor() const noexcept
    {
        return m_overlayAdaptor;
    }

    [[nodiscard]] ZoneDetectionAdaptor* zoneDetectionAdaptor() const noexcept
    {
        return m_zoneDetectionAdaptor;
    }

    [[nodiscard]] WindowTrackingAdaptor* windowTrackingAdaptor() const noexcept
    {
        return m_windowTrackingAdaptor;
    }

    [[nodiscard]] PhosphorScreens::DBusScreenAdaptor* screenAdaptor() const noexcept
    {
        return m_screenAdaptor;
    }

    [[nodiscard]] WindowDragAdaptor* windowDragAdaptor() const noexcept
    {
        return m_windowDragAdaptor;
    }

    [[nodiscard]] SnapAdaptor* snapAdaptor() const noexcept
    {
        return m_snapAdaptor;
    }

    [[nodiscard]] TilingAdaptor* tilingAdaptor() const noexcept
    {
        return m_tilingAdaptor;
    }

    [[nodiscard]] AutotileAdaptor* autotileAdaptor() const noexcept
    {
        return m_autotileAdaptor;
    }

    [[nodiscard]] ScrollingAdaptor* scrollingAdaptor() const noexcept
    {
        return m_scrollingAdaptor;
    }

    [[nodiscard]] ControlAdaptor* controlAdaptor() const noexcept
    {
        return m_controlAdaptor;
    }

Q_SIGNALS:
    /// Emitted when an external compositor bridge completes registration.
    void externalBridgeRegistered(const QString& compositorName, const QString& version,
                                  const QStringList& capabilities);

private:
    QMetaObject::Connection m_bridgeRegisteredConn;
    HostMode m_mode = HostMode::ExternalBridge;
    bool m_detached = false;

    LayoutAdaptor* m_layoutAdaptor = nullptr;
    SettingsAdaptor* m_settingsAdaptor = nullptr;
    ShaderAdaptor* m_shaderAdaptor = nullptr;
    RuleAdaptor* m_ruleAdaptor = nullptr;
    CompositorBridgeAdaptor* m_compositorBridge = nullptr;
    OverlayAdaptor* m_overlayAdaptor = nullptr;
    ZoneDetectionAdaptor* m_zoneDetectionAdaptor = nullptr;
    WindowTrackingAdaptor* m_windowTrackingAdaptor = nullptr;
    PhosphorScreens::DBusScreenAdaptor* m_screenAdaptor = nullptr;
    WindowDragAdaptor* m_windowDragAdaptor = nullptr;
    SnapAdaptor* m_snapAdaptor = nullptr;
    TilingAdaptor* m_tilingAdaptor = nullptr;
    AutotileAdaptor* m_autotileAdaptor = nullptr;
    ScrollingAdaptor* m_scrollingAdaptor = nullptr;
    ControlAdaptor* m_controlAdaptor = nullptr;
};

} // namespace PhosphorPlacementDBus
