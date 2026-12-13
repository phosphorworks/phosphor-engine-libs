// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorplacementdbus_export.h"
#include <QVariant>

namespace PhosphorPlacementDBus {

/**
 * @brief D-Bus variant conversion utilities
 *
 * D-Bus wraps nested maps/lists in QDBusArgument which is read-only.
 * QML chokes on these, so we need to recursively unwrap everything
 * to plain QVariants. qdbus_cast won't help here - it only handles
 * top-level types.
 */
namespace DBusVariantUtils {

/**
 * @brief Recursively convert QDBusArgument values to plain QVariant types
 * @param value The QVariant that may contain QDBusArgument wrappers
 * @return A QVariant with all QDBusArgument wrappers converted to plain types
 *
 * Reads every element by its own wire type, so any array or dictionary a bus
 * client can send converts, not only `av` and `a{sv}`:
 * - a dictionary of any key and value types → QVariantMap (keys as strings)
 * - `as` → QStringList, `ay` → QByteArray, any other array → QVariantList
 * - a structure → QVariantList
 * - a basic value or a variant (QDBusVariant too) → the value it holds
 * - nested QVariantList/QVariantMap → recursively converted
 * - plain types → passed through unchanged
 */
PHOSPHORPLACEMENTDBUS_EXPORT QVariant convertDbusArgument(const QVariant& value);

} // namespace DBusVariantUtils

} // namespace PhosphorPlacementDBus
