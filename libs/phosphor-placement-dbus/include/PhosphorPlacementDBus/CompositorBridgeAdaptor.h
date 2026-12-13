// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorplacementdbus_export.h"

#include <PhosphorProtocol/BridgeMarshalling.h>

#include <QDBusAbstractAdaptor>
#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>

class QDBusContext;

namespace PhosphorPlacementDBus {

/**
 * @brief D-Bus adaptor for the compositor bridge protocol.
 *
 * Provides D-Bus interface: org.phosphor_works.Placement.CompositorBridge
 *
 * Supports two host modes:
 * - External bridge host: authenticates a single compositor bridge peer over
 *   D-Bus via setCompositorIdentityCheck() and records its unique bus name for
 *   DbusHelpers::admitCompositorReport().
 * - In-process compositor host: call setInProcessCompositor() to record the
 *   embedded compositor identity directly. All external D-Bus registerBridge()
 *   calls are rejected, and isBridgeService() returns false for every bus peer
 *   so compositor-only D-Bus methods reject all external callers.
 */
class PHOSPHORPLACEMENTDBUS_EXPORT CompositorBridgeAdaptor : public QDBusAbstractAdaptor
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.phosphor_works.Placement.CompositorBridge")

public:
    explicit CompositorBridgeAdaptor(QObject* parent = nullptr);
    ~CompositorBridgeAdaptor() override = default;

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

    [[nodiscard]] bool isBridgeRegistered() const
    {
        return !m_bridgeName.isEmpty();
    }

    [[nodiscard]] bool isInProcessCompositor() const
    {
        return m_inProcessCompositor;
    }

    /**
     * @brief Return whether @p busName is the unique bus name of the
     *        registered external bridge.
     *
     * Always false in in-process compositor mode or when no external bridge
     * registered over D-Bus.
     */
    [[nodiscard]] bool isBridgeService(const QString& busName) const
    {
        return !m_inProcessCompositor && !m_bridgeService.isEmpty() && busName == m_bridgeService;
    }

    [[nodiscard]] bool hasCapability(const QString& cap) const
    {
        return m_capabilities.contains(cap);
    }

    /// Predicate checking whether a unique bus name belongs to the compositor process.
    using CompositorIdentityCheck = std::function<bool(const QString& busName)>;

    /// Set the identity check for external D-Bus bridge registrations.
    void setCompositorIdentityCheck(CompositorIdentityCheck check)
    {
        m_compositorIdentityCheck = std::move(check);
    }

    /**
     * @brief Configure this adaptor for a host whose compositor runs in the
     *        same process and calls runtime services directly.
     *
     * Records the compositor identity, clears any external bus registration,
     * and causes registerBridge() over D-Bus to reject all callers.
     */
    void setInProcessCompositor(const QString& compositorName, const QString& version, const QStringList& capabilities);

public Q_SLOTS:
    PhosphorProtocol::BridgeRegistrationResult registerBridge(const QString& compositorName, const QString& version,
                                                              const QStringList& capabilities);

    void reportModifierState(int modifiers, int mouseButtons);

Q_SIGNALS:
    void bridgeRegistered(const QString& compositorName, const QString& version, const QStringList& capabilities);
    void modifierStateChanged(int modifiers, int mouseButtons);

private:
    bool bridgeServiceGone(const QDBusContext* context) const;

    QString m_bridgeName;
    QString m_bridgeVersion;
    QStringList m_capabilities;
    QString m_bridgeService;
    CompositorIdentityCheck m_compositorIdentityCheck;
    bool m_inProcessCompositor = false;
    bool m_identityRefusalLogged = false;
    bool m_occupiedRefusalLogged = false;
};

} // namespace PhosphorPlacementDBus
