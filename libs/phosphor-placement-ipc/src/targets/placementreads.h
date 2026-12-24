// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorPlacementIpc/PlacementTypes.h>

#include <QList>
#include <QString>

namespace PhosphorEngineRuntime {
class EngineRuntime;
}

// The answers of the placement target, read from the engine.

namespace PhosphorPlacementIpc {

/// In the order of their IDs, with their titles. An empty @p screen is every
/// screen, and the desktop 0 is every desktop.
QList<WindowInfo> readWindows(const PhosphorEngineRuntime::EngineRuntime& engine, const QString& screen = {},
                              int desktop = 0);
/// The desktop that the screen shows.
int currentDesktop(const PhosphorEngineRuntime::EngineRuntime& engine, const QString& screen);
/// Empty for a screen that tiles or scrolls.
QList<ZoneInfo> readZones(const PhosphorEngineRuntime::EngineRuntime& engine, const QString& screen);
/// Empty for a screen with zones.
QList<TileInfo> readTiles(const PhosphorEngineRuntime::EngineRuntime& engine, const QString& screen);
QList<ShortcutInfo> readShortcuts(const PhosphorEngineRuntime::EngineRuntime& engine);

} // namespace PhosphorPlacementIpc
