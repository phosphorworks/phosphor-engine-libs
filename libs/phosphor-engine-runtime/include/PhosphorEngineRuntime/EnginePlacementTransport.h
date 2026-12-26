// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorengineruntime_export.h"

#include <PhosphorCompositor/IPlacementTransport.h>

#include <QMetaObject>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVector>

#include <functional>
#include <memory>
#include <vector>

namespace PhosphorEngineRuntime {

class EngineRuntime;

/// In-process PhosphorCompositor::IPlacementTransport backed directly by an
/// EngineRuntime and its C++ service objects, with no D-Bus hop.
///
/// Implements the compositor-bridge surface (CompositorBridge, Screen,
/// WindowTracking, WindowDrag, Snap, Tiling, Autotile, Scrolling, Settings,
/// Rules, Overlay, and LayoutRegistry) plus D-Bus Properties.Get and
/// Introspectable.Introspect.
///
/// Preserves the IPlacementTransport ordering contract:
///   - Connects every signal subscription with Qt::QueuedConnection.
///   - Posts every callAsync() reply via QMetaObject::invokeMethod(...,
///     Qt::QueuedConnection) after the service call returns.
///   - Qt's per-thread event queue is FIFO, so signals emitted during a call
///     arrive before its ReplyCallback.
///   - callAsync() never re-enters the caller synchronously.
///
/// Connects to EngineRuntime::servicesClosing so teardown detaches before any
/// service object is destroyed.
class PHOSPHORENGINERUNTIME_EXPORT EnginePlacementTransport : public QObject,
                                                              public PhosphorCompositor::IPlacementTransport
{
    Q_OBJECT

public:
    explicit EnginePlacementTransport(EngineRuntime* runtime, QObject* parent = nullptr);
    ~EnginePlacementTransport() override;

    /// Detach from the EngineRuntime and drop all tracked signal subscriptions.
    /// Idempotent. Suppresses replies queued before detach(). Calls made after
    /// detach() deliver a queued ServiceUnknown transport error.
    void detach();

    /// True after detach() or after the backing EngineRuntime has been destroyed.
    [[nodiscard]] bool isDetached() const noexcept;

    /// Most recently registered bridge metadata from CompositorBridge.registerBridge.
    [[nodiscard]] QString bridgeName() const
    {
        return m_bridgeName;
    }
    [[nodiscard]] QString bridgeVersion() const
    {
        return m_bridgeVersion;
    }
    [[nodiscard]] QStringList bridgeCapabilities() const
    {
        return m_capabilities;
    }

    /// The call of callAsync(), with the reply as its result. A host that
    /// carries the calls of a compositor in another process uses it.
    [[nodiscard]] PhosphorCompositor::TransportReply call(const QString& interface, const QString& method,
                                                          const QVariantList& args);

    using SignalHandler = std::function<void(const QVariantList& args)>;
    /// Runs @p handler inside each emission of the signal, where connectSignal()
    /// queues it. So the handler ran for each signal of a call before call()
    /// returns. False when nothing sends the signal. detach() ends it.
    bool observeSignal(const QString& interface, const QString& signalName, SignalHandler handler);

    // IPlacementTransport
    void callAsync(QObject* context, const QString& interface, const QString& method, const QVariantList& args,
                   ReplyCallback onReply, int timeoutMs = -1) override;

    void getPropertyAsync(QObject* context, const QString& interface, const QString& property, ReplyCallback onReply,
                          int timeoutMs = -1) override;

    void callFireAndForget(QObject* context, const QString& interface, const QString& method, const QVariantList& args,
                           const QString& logContext = {}) override;

    void sendOneWay(const QString& interface, const QString& method, const QVariantList& args = {}) override;

    bool connectSignal(const QString& interface, const QString& signalName, QObject* receiver,
                       const char* slot) override;

    void disconnectSignal(const QString& interface, const QString& signalName, QObject* receiver,
                          const char* slot) override;

    void loadSettingAsync(QObject* context, const QString& name, std::function<void(const QVariant&)> onValue) override;

Q_SIGNALS:
    /// CompositorBridge interface signals.
    void bridgeRegistered(const QString& compositorName, const QString& version, const QStringList& capabilities);
    void modifierStateChanged(int modifiers, int mouseButtons);

    /// Screen interface signals carrying effective screen IDs.
    void screenAdded(const QString& screenId);
    void screenRemoved(const QString& screenId);
    void screenGeometryChanged(const QString& screenId);
    void availableGeometryChanged(const QString& screenId);
    /// Carries the physical screen ID whose virtual screen split changed.
    void virtualScreensChanged(const QString& physicalScreenId);

private:
    class SignalObserver;
    struct TrackedConnection
    {
        QPointer<QObject> sender;
        QPointer<QObject> receiver;
        QString interface;
        QString signalName;
        QByteArray normalizedSlot;
        QMetaObject::Connection connection;
    };

    void ensureScreenSignalRelay();
    void disconnectScreenSignalRelay();
    void emitForEffectiveScreens(const QString& physicalScreenId, const std::function<void(const QString&)>& emitFn);
    void pruneDeadConnections();
    [[nodiscard]] QObject* signalSenderForInterface(const QString& interface, const QString& signalName);

    [[nodiscard]] PhosphorCompositor::TransportReply dispatchCall(const QString& interface, const QString& method,
                                                                  const QVariantList& args);
    [[nodiscard]] PhosphorCompositor::TransportReply dispatchPropertyGet(const QString& interface,
                                                                         const QString& property);

    [[nodiscard]] PhosphorCompositor::TransportReply dispatchCompositorBridge(const QString& method,
                                                                              const QVariantList& args);
    [[nodiscard]] PhosphorCompositor::TransportReply dispatchScreen(const QString& method, const QVariantList& args);
    [[nodiscard]] PhosphorCompositor::TransportReply dispatchWindowTracking(const QString& method,
                                                                            const QVariantList& args);
    [[nodiscard]] PhosphorCompositor::TransportReply dispatchWindowDrag(const QString& method,
                                                                        const QVariantList& args);
    [[nodiscard]] PhosphorCompositor::TransportReply dispatchSnap(const QString& method, const QVariantList& args);
    [[nodiscard]] PhosphorCompositor::TransportReply dispatchTiling(const QString& method, const QVariantList& args);
    [[nodiscard]] PhosphorCompositor::TransportReply dispatchAutotile(const QString& method, const QVariantList& args);
    [[nodiscard]] PhosphorCompositor::TransportReply dispatchScrolling(const QString& method, const QVariantList& args);
    [[nodiscard]] PhosphorCompositor::TransportReply dispatchSettings(const QString& method, const QVariantList& args);
    [[nodiscard]] PhosphorCompositor::TransportReply dispatchRules(const QString& method, const QVariantList& args);
    [[nodiscard]] PhosphorCompositor::TransportReply dispatchOverlay(const QString& method, const QVariantList& args);
    [[nodiscard]] PhosphorCompositor::TransportReply dispatchLayoutRegistry(const QString& method,
                                                                            const QVariantList& args);
    [[nodiscard]] PhosphorCompositor::TransportReply dispatchControl(const QString& method, const QVariantList& args);

    QPointer<EngineRuntime> m_runtime;
    bool m_detached = false;
    QMetaObject::Connection m_servicesClosingConn;
    QPointer<QObject> m_relayedScreenManager;
    QVector<QMetaObject::Connection> m_screenRelayConns;
    QVector<TrackedConnection> m_signalConnections;
    std::vector<std::unique_ptr<SignalObserver>> m_observers;

    QString m_bridgeName;
    QString m_bridgeVersion;
    QStringList m_capabilities;
    QString m_primaryScreenOverride;
};

} // namespace PhosphorEngineRuntime
