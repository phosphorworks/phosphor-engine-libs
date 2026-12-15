// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QVariant>
#include <QVariantList>
#include <QVariantMap>

namespace PhosphorPlacementDBus::DBusVariantUtils::detail {

/// Convert @p value from D-Bus wire wrappers to plain Qt types and set @p changed
/// to true only when a QDBusArgument or QDBusVariant was unwrapped.
QVariant convertDbusArgumentChecked(const QVariant& value, bool& changed);

/// Unwrap any QDBusArgument or QDBusVariant items inside @p list lazily.
/// Returns @p list without allocating when no item changed.
QVariantList unwrapVariantList(const QVariantList& list, bool* changedOut = nullptr);

/// Unwrap any QDBusArgument or QDBusVariant values inside @p map lazily.
/// Returns @p map without allocating when no value changed.
QVariantMap unwrapVariantMap(const QVariantMap& map, bool* changedOut = nullptr);

} // namespace PhosphorPlacementDBus::DBusVariantUtils::detail
