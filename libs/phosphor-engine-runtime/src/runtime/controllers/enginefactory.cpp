// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRuntime/EngineFactory.h>

#include <PhosphorEngine/PlacementModePluginLoader.h>
#include <PhosphorEngine/PlacementModeRegistry.h>
#include <PhosphorEngine/PlacementModeServices.h>
#include <PhosphorEngine/WindowRegistry.h>
#include <PhosphorEngineRuntime/CrossSurfaceResolver.h>
#include <PhosphorEngineRuntime/ISettings.h>
#include <PhosphorEngineRuntime/ScreenModeRouter.h>
#include <PhosphorPlacement/WindowTrackingService.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorScrollEngine/ScrollModePlugin.h>
#include <PhosphorSnapEngine/SnapModePlugin.h>
#include <PhosphorTileEngine/AutotileModePlugin.h>
#include <PhosphorTiles/ITileAlgorithmRegistry.h>
#include <PhosphorWorkspaces/VirtualDesktopManager.h>
#include <PhosphorZones/IZoneDetector.h>
#include <PhosphorZones/LayoutRegistry.h>

namespace PhosphorEngineRuntime {

QList<std::shared_ptr<PhosphorEngine::IPlacementModePlugin>> defaultBuiltInModePlugins()
{
    return {
        std::make_shared<PhosphorSnapEngine::SnapModePlugin>(),
        std::make_shared<PhosphorTileEngine::AutotileModePlugin>(),
        std::make_shared<PhosphorScrollEngine::ScrollModePlugin>(),
    };
}

EngineSet createEngines(PhosphorZones::LayoutRegistry* layoutManager,
                        PhosphorPlacement::WindowTrackingService* windowTracker,
                        PhosphorScreens::ScreenManager* screenManager,
                        PhosphorTiles::ITileAlgorithmRegistry* algorithmRegistry,
                        PhosphorZones::IZoneDetector* zoneDetector, ISettings* settings,
                        PhosphorWorkspaces::VirtualDesktopManager* vdm, PhosphorEngine::WindowRegistry* windowRegistry,
                        std::optional<QList<std::shared_ptr<PhosphorEngine::IPlacementModePlugin>>> modePlugins)
{
    ModePluginConfig config;
    config.explicitPlugins = std::move(modePlugins);
    return createEngines(layoutManager, windowTracker, screenManager, algorithmRegistry, zoneDetector, settings, vdm,
                         windowRegistry, config);
}

EngineSet createEngines(PhosphorZones::LayoutRegistry* layoutManager,
                        PhosphorPlacement::WindowTrackingService* windowTracker,
                        PhosphorScreens::ScreenManager* screenManager,
                        PhosphorTiles::ITileAlgorithmRegistry* algorithmRegistry,
                        PhosphorZones::IZoneDetector* zoneDetector, ISettings* settings,
                        PhosphorWorkspaces::VirtualDesktopManager* vdm, PhosphorEngine::WindowRegistry* windowRegistry,
                        const ModePluginConfig& pluginConfig)
{
    auto crossSurfaceResolver = std::make_unique<CrossSurfaceResolver>(screenManager, vdm);
    std::unique_ptr<PhosphorEngine::PlacementModePluginLoader> pluginLoader;
    auto modeRegistry = std::make_unique<PhosphorEngine::PlacementModeRegistry>();

    if (pluginConfig.discoverPlugins) {
        PhosphorEngine::PlacementModePluginLoader::Options loaderOptions;
        loaderOptions.searchDirectories = pluginConfig.searchDirectories;
        loaderOptions.appPrivatePluginDir = pluginConfig.appPrivatePluginDir;
        loaderOptions.hostCapabilities = pluginConfig.hostCapabilities;
        loaderOptions.liveReload = false;
        pluginLoader = std::make_unique<PhosphorEngine::PlacementModePluginLoader>(std::move(loaderOptions));
        pluginLoader->scanAndLoad(*modeRegistry);

        if (pluginConfig.explicitPlugins.has_value()) {
            for (const std::shared_ptr<PhosphorEngine::IPlacementModePlugin>& plugin : *pluginConfig.explicitPlugins) {
                if (plugin && !modeRegistry->contains(plugin->descriptor().id)) {
                    modeRegistry->registerSharedPlugin(plugin);
                }
            }
        }
    } else {
        const QList<std::shared_ptr<PhosphorEngine::IPlacementModePlugin>> plugins =
            pluginConfig.explicitPlugins.has_value() ? *pluginConfig.explicitPlugins : defaultBuiltInModePlugins();
        for (const std::shared_ptr<PhosphorEngine::IPlacementModePlugin>& plugin : plugins) {
            modeRegistry->registerSharedPlugin(plugin);
        }
    }

    PhosphorEngine::PlacementModeServices services;
    services.windowTracker = windowTracker;
    services.virtualDesktopManager = vdm;
    services.windowRegistry = windowRegistry;
    services.crossSurfaceResolver = crossSurfaceResolver.get();
    services.modeRegistry = modeRegistry.get();
    services.settings = settings;
    services.layoutRegistry = layoutManager;
    services.screenManager = screenManager;
    services.algorithmRegistry = algorithmRegistry;
    services.zoneDetector = zoneDetector;

    modeRegistry->instantiateEngines(services);

    auto router = std::make_unique<ScreenModeRouter>(layoutManager, modeRegistry.get());

    return EngineSet{
        .crossSurfaceResolver = std::move(crossSurfaceResolver),
        .pluginLoader = std::move(pluginLoader),
        .modeRegistry = std::move(modeRegistry),
        .router = std::move(router),
    };
}

} // namespace PhosphorEngineRuntime
