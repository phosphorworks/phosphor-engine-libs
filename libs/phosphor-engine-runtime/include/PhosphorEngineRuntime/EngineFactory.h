// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorengineruntime_export.h"

#include <QList>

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
    /// Registry owning all registered placement mode plugins and their
    /// instantiated engines. Declared before router so the router is destroyed
    /// while the registry and engines remain alive.
    std::unique_ptr<PhosphorEngine::PlacementModeRegistry> modeRegistry;
    std::unique_ptr<ScreenModeRouter> router;
};

/// Build the default list of built-in placement mode plugins
/// (snapping, autotile, scrolling).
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

} // namespace PhosphorEngineRuntime
