// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorplacementdbus_export.h"

#include <QDBusError>
#include <QLatin1StringView>
#include <QString>

#include <optional>

class QDBusContext;
class QObject;

namespace PhosphorPlacementDBus {

/**
 * @brief Bus-context helpers shared by the Placement D-Bus adaptors.
 *
 * Reads the caller identity from the exported host object, checks whether the
 * caller is the registered external compositor bridge, and sends D-Bus error
 * replies.
 *
 * When a host runs with an in-process compositor (no external bridge over the
 * bus), CompositorBridgeAdaptor refuses external bridge registrations and
 * leaves its bridge bus name empty. As a result, admitCompositorReport()
 * refuses every external bus caller with AccessDenied while direct in-process
 * C++ calls (no active QDBusContext) proceed.
 */
namespace DbusHelpers {

/**
 * @brief Return the QDBusContext of the host object @p adaptor is exported
 *        through, or nullptr while serving no D-Bus call.
 *
 * Qt sets QDBusContext on the exported parent object, never on the
 * QDBusAbstractAdaptor itself. The host object must inherit QDBusContext.
 */
PHOSPHORPLACEMENTDBUS_EXPORT const QDBusContext* busContext(const QObject* adaptor);

/**
 * @brief Return the unique bus name of the active D-Bus caller, or empty
 *        while serving no bus call.
 */
PHOSPHORPLACEMENTDBUS_EXPORT QString busCaller(const QObject* adaptor);

/**
 * @brief Return the unique bus name of the caller when @p adaptor is serving
 *        @p member on its own D-Bus interface (or with no interface specified).
 *
 * Returns std::nullopt for direct C++ calls and for slots invoked in-process
 * while the host serves a different D-Bus message.
 */
PHOSPHORPLACEMENTDBUS_EXPORT std::optional<QString> busCallerOf(const QObject* adaptor, QLatin1StringView member);

/**
 * @brief Return whether @p busName matches the unique bus name registered on
 *        the host's CompositorBridgeAdaptor.
 *
 * Always returns false when the host runs in in-process compositor mode or
 * before an external bridge registers over D-Bus.
 */
PHOSPHORPLACEMENTDBUS_EXPORT bool isBridgeCaller(const QObject* adaptor, const QString& busName);

/**
 * @brief Send a D-Bus error reply for the active call on @p adaptor's own
 *        interface and return whether a reply was sent.
 */
PHOSPHORPLACEMENTDBUS_EXPORT bool sendBusError(const QObject* adaptor, QDBusError::ErrorType type,
                                               const QString& message);

/**
 * @brief Gate a compositor-only D-Bus slot and return true when the slot may
 *        proceed.
 *
 * Direct C++ calls (no bus context) and nested calls made while serving a
 * different D-Bus message pass. External D-Bus callers pass only when they
 * match the registered compositor bridge's unique bus name. Any other bus
 * caller, and every external bus caller in an in-process compositor host,
 * receives AccessDenied.
 */
PHOSPHORPLACEMENTDBUS_EXPORT bool admitCompositorReport(const QObject* adaptor, QLatin1StringView member);

} // namespace DbusHelpers
} // namespace PhosphorPlacementDBus
