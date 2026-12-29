// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorEngine/PlacementModeDescriptor.h>
#include <PhosphorPlacementIpc/PlacementTypes.h>

#include <PhosphorZones/AssignmentEntry.h>

#include <QHash>
#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>

namespace PhosphorEngineRuntime {
class EngineRuntime;
}
namespace PhosphorZones {
class Layout;
}

// The answers of the placement target, read from the engine.

namespace PhosphorPlacementIpc {

/// The name of Mode for the mode of the engine.
QString modeName(PhosphorZones::AssignmentEntry::Mode mode);
/// In the order of their IDs, with their titles. An empty @p screen is every
/// screen, and the desktop 0 is every desktop.
QList<WindowInfo> readWindows(const PhosphorEngineRuntime::EngineRuntime& engine, const QString& screen = {},
                              int desktop = 0);
/// The desktop that the screen shows.
int currentDesktop(const PhosphorEngineRuntime::EngineRuntime& engine, const QString& screen);
/// The layout with the zones that the screen shows. Null for a screen that tiles or
/// scrolls, and where the user turned the layout off.
PhosphorZones::Layout* shownLayout(const PhosphorEngineRuntime::EngineRuntime& engine, const QString& screen);
/// Empty without a shownLayout().
QList<ZoneInfo> readZones(const PhosphorEngineRuntime::EngineRuntime& engine, const QString& screen);
/// Empty for a screen with zones.
QList<TileInfo> readTiles(const PhosphorEngineRuntime::EngineRuntime& engine, const QString& screen);
QList<ShortcutInfo> readShortcuts(const PhosphorEngineRuntime::EngineRuntime& engine);
QString layoutSupportWireName(PhosphorEngine::LayoutSupport support);
QString dragModelWireName(PhosphorEngine::PlacementModeDragModel model);
QHash<QString, QStringList> groupScreensByActiveMode(const QMap<QString, QString>& activeByScreen);
QList<ModeOverviewActionInfo> readOverviewActions(const QList<PhosphorEngine::PlacementModeOverviewAction>& actions);
QList<ModeSummaryInfo> readModeSummaries(const PhosphorEngineRuntime::EngineRuntime& engine);
QMap<QString, QString> readActiveModesByScreen(const PhosphorEngineRuntime::EngineRuntime& engine);

} // namespace PhosphorPlacementIpc
