// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

// The groups of a config document in its nested shape. A group name is a dot
// path ("Snapping.Behavior"), and each segment is one level of objects.

#include <QJsonObject>
#include <QString>
#include <QStringList>

namespace PhosphorPlacementSettings {

/// The object of the group @p dotPath in the nested config @p root. Empty
/// when a segment is missing.
QJsonObject groupObjectAtPath(const QJsonObject& root, const QString& dotPath);

/// Set the object at @p segments in @p root to @p value. Each level is read
/// out, changed and written back, so the sibling groups at every level stay,
/// and a missing level is created. Empty @p segments change nothing.
void setGroupAtSegments(QJsonObject& root, const QStringList& segments, const QJsonObject& value);

/// Remove the object at @p segments from @p root, and each level above it
/// that is then empty. Empty @p segments change nothing.
void removeGroupAtSegments(QJsonObject& root, const QStringList& segments);

} // namespace PhosphorPlacementSettings
