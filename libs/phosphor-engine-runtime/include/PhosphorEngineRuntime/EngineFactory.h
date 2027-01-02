// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorengineruntime_export.h"

#include <QList>
#include <QString>
#include <QStringList>

#include <memory>
#include <optional>

class QObject;

namespace PhosphorZones {
class LayoutRegistry;
class IZoneDetector;
} // namespace PhosphorZones

namespace PhosphorScreens {
class ScreenManager;
}

namespace PhosphorTiles {
class ITileAlgorithmRegistry;
}

namespace PhosphorEngine {
class IPlacementModePlugin;
class PlacementModePluginLoader;
class PlacementModeRegistry;
class WindowRegistry;
} // namespace PhosphorEngine

namespace PhosphorPlacement {
class WindowTrackingService;
}

namespace PhosphorWorkspaces {
class VirtualDesktopManager;
}

namespace PhosphorEngineRuntime {

class ISettings;
class ScreenModeRouter;
class CrossSurfaceResolver;

struct EngineSet
{
    /// Shared neighbor-output / neighbor-desktop resolver injected into the
    /// engines. Declared first so it is destroyed last, outliving every engine
    /// that borrows it.
    std::unique_ptr<CrossSurfaceResolver> crossSurfaceResolver;
    /// Dynamic placement-engine seam loader. Declared before modeRegistry so
    /// plugin libraries stay mapped until every engine and plugin handle dies.
    std::unique_ptr<PhosphorEngine::PlacementModePluginLoader> pluginLoader;
    /// Registry owning all registered placement mode plugins and their
    /// instantiated engines. Declared before router so the router is destroyed
    /// while the registry and engines remain alive.
    std::unique_ptr<PhosphorEngine::PlacementModeRegistry> modeRegistry;
    std::unique_ptr<ScreenModeRouter> router;
};

/// Configuration for mode plugin discovery and registration in createEngines().
struct ModePluginConfig
{
    bool discoverPlugins = false;
    QStringList searchDirectories = {};
    QString appPrivatePluginDir = {};
    QStringList hostCapabilities = {};
    std::optional<QList<std::shared_ptr<PhosphorEngine::IPlacementModePlugin>>> explicitPlugins = std::nullopt;
};

/// Build the default list of built-in placement mode plugins (snapping).
/// Autotile and scrolling load dynamically on the `placement-engine`
/// plugin seam or via explicit registration.
PHOSPHORENGINERUNTIME_EXPORT QList<std::shared_ptr<PhosphorEngine::IPlacementModePlugin>> defaultBuiltInModePlugins();

/// Construct a PlacementModeRegistry populated with @p modePlugins (or the
/// built-in modes when std::nullopt), instantiate each registered mode's
/// engine through PlacementModeServices, and build the ScreenModeRouter.
PHOSPHORENGINERUNTIME_EXPORT EngineSet
createEngines(PhosphorZones::LayoutRegistry* layoutManager, PhosphorPlacement::WindowTrackingService* windowTracker,
              PhosphorScreens::ScreenManager* screenManager, PhosphorTiles::ITileAlgorithmRegistry* algorithmRegistry,
              PhosphorZones::IZoneDetector* zoneDetector, ISettings* settings,
              PhosphorWorkspaces::VirtualDesktopManager* vdm, PhosphorEngine::WindowRegistry* windowRegistry,
              std::optional<QList<std::shared_ptr<PhosphorEngine::IPlacementModePlugin>>> modePlugins = std::nullopt);

/// Overload supporting dynamic placement-engine seam discovery via
/// PlacementModePluginLoader alongside optional explicit plugins.
PHOSPHORENGINERUNTIME_EXPORT EngineSet createEngines(
    PhosphorZones::LayoutRegistry* layoutManager, PhosphorPlacement::WindowTrackingService* windowTracker,
    PhosphorScreens::ScreenManager* screenManager, PhosphorTiles::ITileAlgorithmRegistry* algorithmRegistry,
    PhosphorZones::IZoneDetector* zoneDetector, ISettings* settings, PhosphorWorkspaces::VirtualDesktopManager* vdm,
    PhosphorEngine::WindowRegistry* windowRegistry, const ModePluginConfig& pluginConfig);

} // namespace PhosphorEngineRuntime
