// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorplacementipcbridge_export.h"

#include <PhosphorCompositor/IPlacementTransport.h>
#include <PhosphorPlacementIpc/Names.h>

#include <QObject>
#include <QString>
#include <QVariant>
#include <QVariantList>
#include <QtCore/qtclasshelpermacros.h>

#include <functional>
#include <memory>

namespace PhosphorPlacementIpc {

/// The transport of a compositor whose placement engine is another process, over
/// the target `bridge` of its host. It connects when the host starts, and again
/// after each restart.
///
///   - Connect the signals first, then call start(). Each time that the host is
///     there, connected() comes, and after it the signal `daemonReady` of the
///     interface LayoutRegistry. Then call CompositorBridge.registerBridge, before
///     any other method. The host refuses the others until then.
///   - At disconnected(), the host ended a drag of this compositor. It can keep other
///     state, such as the primary screen, so send all state again after the next
///     registration.
///   - The slot of a signal runs before the callback of the call that caused the
///     signal. A callback never runs inside the call.
///   - Without a connection a call fails with the error ServiceUnknown of D-Bus. The
///     errors have the names that D-Bus gives them. Nothing tells of a one-way call
///     that fails or is lost.
///   - A file descriptor is a QDBusUnixFileDescriptor, as on D-Bus. A host without a
///     socket for them gets an invalid one, and refuses the picture of the window.
///
/// Use it on one thread, which is also the one of the receivers. A slot or a
/// callback does not destroy it, and uses deleteLater().
class PHOSPHORPLACEMENTIPCBRIDGE_EXPORT IpcPlacementTransport : public QObject,
                                                                public PhosphorCompositor::IPlacementTransport
{
    Q_OBJECT
public:
    /// As a bus gives it, for a call without a limit of its own
    static constexpr int DefaultTimeoutMs = 25000;

    /// `socketPath` is as for PhosphorIpc::IpcReconnectingClient.
    explicit IpcPlacementTransport(const QString& socketPath = roleSocketPath(), QObject* parent = nullptr);
    ~IpcPlacementTransport() override;
    Q_DISABLE_COPY_MOVE(IpcPlacementTransport)

    void start();
    /// Ends the connection. disconnected() does not come for it.
    void stop();
    [[nodiscard]] bool isConnected() const;

    void callAsync(QObject* context, const QString& interface, const QString& method, const QVariantList& args,
                   ReplyCallback onReply, int timeoutMs = -1) override;
    void callFireAndForget(QObject* context, const QString& interface, const QString& method, const QVariantList& args,
                           const QString& logContext = {}) override;
    void sendOneWay(const QString& interface, const QString& method, const QVariantList& args = {}) override;
    /// False for a signal that is not in bridgeSignals(), and for a slot that does not
    /// take its arguments. The same slot gets a signal one time.
    bool connectSignal(const QString& interface, const QString& signalName, QObject* receiver,
                       const char* slot) override;
    void disconnectSignal(const QString& interface, const QString& signalName, QObject* receiver,
                          const char* slot) override;
    void loadSettingAsync(QObject* context, const QString& name, std::function<void(const QVariant&)> onValue) override;

Q_SIGNALS:
    void connected();
    /// The host went away. `reason` is for people.
    void disconnected(const QString& reason);

private:
    struct Private;
    std::unique_ptr<Private> d;
};

} // namespace PhosphorPlacementIpc
