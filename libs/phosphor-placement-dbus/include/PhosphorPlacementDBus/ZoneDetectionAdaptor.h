// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorplacementdbus_export.h"

#include <PhosphorProtocol/ZoneMarshalling.h>

#include <QDBusAbstractAdaptor>
#include <QPointer>
#include <QString>
#include <QStringList>

namespace PhosphorEngineRuntime {
class ZoneQueryService;
} // namespace PhosphorEngineRuntime

namespace PhosphorPlacementDBus {

/**
 * @brief The D-Bus binding of PhosphorEngineRuntime::ZoneQueryService: org.phosphor_works.Placement.ZoneDetection
 *
 * Every method and signal here is one the interface XML names, with the
 * signature it pins; each method's behavior is documented on the
 * PhosphorEngineRuntime::ZoneQueryService method of the same name. Nothing here is compositor-only,
 * so the binding only forwards and relays zoneDetected.
 */
class PHOSPHORPLACEMENTDBUS_EXPORT ZoneDetectionAdaptor : public QDBusAbstractAdaptor
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.phosphor_works.Placement.ZoneDetection")

public:
    /// @param service Not owned. A call that arrives after it is gone is answered empty.
    /// @param parent The object the adaptor is exported through
    ZoneDetectionAdaptor(PhosphorEngineRuntime::ZoneQueryService* service, QObject* parent);
    ~ZoneDetectionAdaptor() override;

public Q_SLOTS:
    QString detectZoneAtPosition(int x, int y);
    QStringList detectMultiZoneAtPosition(int x, int y);
    PhosphorProtocol::ZoneGeometryRect getZoneGeometry(const QString& zoneId);
    PhosphorProtocol::ZoneGeometryRect getZoneGeometryForScreen(const QString& zoneId, const QString& screenId);
    QStringList getZonesForScreen(const QString& screenId);
    Q_INVOKABLE QString getAdjacentZone(const QString& currentZoneId, const QString& direction,
                                        const QString& screenId = QString()) const;
    Q_INVOKABLE QString getFirstZoneInDirection(const QString& direction, const QString& screenId = QString()) const;
    QString getZoneByNumber(int zoneNumber, const QString& screenId = QString());
    PhosphorProtocol::NamedZoneGeometryList getAllZoneGeometries(const QString& screenId = QString());
    int getKeyboardModifiers();
    QString detectZoneWithModifiers(int x, int y);

Q_SIGNALS:
    void zoneDetected(const QString& zoneId, const PhosphorProtocol::ZoneGeometryRect& geometry);

private:
    QPointer<PhosphorEngineRuntime::ZoneQueryService> m_service;
};

} // namespace PhosphorPlacementDBus
