// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QJsonValue>
#include <QString>
#include <QVariantList>
#include <QVector>

namespace PhosphorZones {
class Layout;
}

/// The option lists behind the rule editor's value pickers that are built from
/// live state rather than from the rule vocabulary: the Zone condition's zones
/// and the running-windows picker's rows. Free functions over plain inputs, so
/// each is unit-testable without the settings app or a host.
namespace PhosphorPlacementSettings::RulePickerOptions {

/// One Zone-condition option per zone of every layout in @p layouts. Each entry
/// is `{ id, displayName, zoneName, layoutName, layoutOrder }`.
QVariantList zoneMatchOptions(const QVector<PhosphorZones::Layout*>& layouts);

/// Converts a settings.runningWindows() IPC JSON array of
/// `{ appId, title, windowClass }` objects into
/// `{ windowClass, rawWindowClass, appName, caption, desktopFile }` maps for
/// the window picker dialog. A payload that is not a JSON array gives an empty
/// list and a warning, and a non-object element is skipped.
QVariantList runningWindows(const QJsonValue& payload);

} // namespace PhosphorPlacementSettings::RulePickerOptions
