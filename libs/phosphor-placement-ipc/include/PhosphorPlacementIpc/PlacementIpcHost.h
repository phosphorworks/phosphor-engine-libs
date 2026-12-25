// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorplacementipchost_export.h"

#include <PhosphorIpc/IpcAccess.h>

#include <QFuture>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QtTypes>
#include <QtCore/qtclasshelpermacros.h>

#include <functional>
#include <memory>

namespace PhosphorEngineRuntime {
class EngineRuntime;
}
namespace PhosphorIpc {
class IpcRouter;
}

namespace PhosphorPlacementIpc {

struct HostOptions
{
    enum class Mode {
        /// The host is the compositor.
        InProcessCompositor,
        /// A compositor in another process reports the windows to the host.
        ExternalBridge,
    };
    Mode mode = Mode::InProcessCompositor;
    QString hostName = {};
    QString hostVersion = {};

    using Quit = std::function<void()>;
    using SupportReport = std::function<QFuture<QString>(int sinceMinutes)>;
    /// daemon.quit(). It runs from the event loop, after the answer. Stop the
    /// routers with IpcRouter::StopMode::Flush, so that the client gets it.
    Quit quit = {};
    /// daemon.report(). It must not wait for the report, and it runs for one report
    /// at a time. 0 is the default age of the log lines, which the program chooses.
    SupportReport supportReport = {};
    // The target `daemon` exists when one of them is set.

    /// Whether the process is the compositor. The target `bridge` of an
    /// ExternalBridge host asks it, and without it no process can use the target.
    /// A host on Wayland takes waylandCompositorCheck() of CompositorProcess.h.
    std::function<bool(qint64 pid)> isCompositor = {};
    /// The absolute path of a socket for the pictures of windows that the bridge
    /// sends as file descriptors. The host makes the socket. Empty is none.
    QString descriptorSocket = {};
};

/// Metadata of the external compositor bridge currently registered with the host.
struct CompositorBridgeInfo
{
    bool registered = false;
    QString name = {};
    QString version = {};
    QStringList capabilities = {};

    bool operator==(const CompositorBridgeInfo&) const = default;
};

/// The targets of a placement engine, for the routers of its host. The host
/// makes and starts the routers itself, after the engine is ready. A
/// connection then means that the engine answers.
///
/// Only one thread uses the host, the engine and the routers.
class PHOSPHORPLACEMENTIPCHOST_EXPORT PlacementIpcHost : public QObject
{
    Q_OBJECT
public:
    /// `runtime` ran init() and start(). The targets go away when it stops
    /// (EngineRuntime::servicesClosing), and the host then does nothing.
    PlacementIpcHost(PhosphorEngineRuntime::EngineRuntime* runtime, HostOptions options, QObject* parent = nullptr);
    ~PlacementIpcHost() override;
    Q_DISABLE_COPY_MOVE(PlacementIpcHost)

    /// Puts all targets on the router, with their function and event tables.
    /// It can run for more than one router. An event goes to each of them.
    /// False when another object has one of the names, or after the engine
    /// stopped. The router then has none of the targets. An ExternalBridge host
    /// lets the router read lines of BridgeRequestLineBytes.
    [[nodiscard]] bool registerOn(PhosphorIpc::IpcRouter& router);
    /// Takes the targets off each router.
    void unregister();

    /// The session is locked until the first call, so a host that does not
    /// know the state yet runs only what a locked session allows.
    void setSessionLocked(bool locked);
    [[nodiscard]] bool isSessionLocked() const;

    /// Whether the host has a target with this name, also after the engine
    /// stopped. The access check of the router asks checkAccess() for the calls
    /// of these targets.
    [[nodiscard]] bool hasTarget(const QString& name) const;
    /// While the session is locked, a function runs only when its class allows
    /// it. A function without a class does not run then. The bridge can call each
    /// function also then. Only the compositor can call the target `bridge`.
    [[nodiscard]] PhosphorIpc::IpcAccess checkAccess(const PhosphorIpc::IpcCallInfo& call) const;

    /// The external compositor bridge currently registered, or an unregistered
    /// value when no bridge is connected or the host runs in-process.
    [[nodiscard]] CompositorBridgeInfo compositorBridge() const;

Q_SIGNALS:
    /// Emitted when an external compositor registers through `bridge.open()`.
    void compositorBridgeRegistered(const QString& name, const QString& version, const QStringList& capabilities);
    /// Emitted when the registered external compositor bridge disconnects or is released.
    void compositorBridgeDisconnected();

private:
    struct Private;
    std::unique_ptr<Private> d;
};

} // namespace PhosphorPlacementIpc
