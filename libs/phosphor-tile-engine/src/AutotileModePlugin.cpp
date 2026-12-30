// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorTileEngine/AutotileModePlugin.h>

#include <PhosphorEngine/WindowRegistry.h>
#include <PhosphorLayoutApi/ModeId.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorTileEngine/AutotileEngine.h>
#include <PhosphorTiles/ITileAlgorithmRegistry.h>
#include <PhosphorZones/LayoutRegistry.h>

namespace PhosphorTileEngine {

PhosphorEngine::PlacementModeDescriptor AutotileModePlugin::descriptor() const
{
    return PhosphorEngine::PlacementModeDescriptor{
        .id = QString(PhosphorLayout::ModeId::Autotile),
        .apiVersion = PhosphorEngine::PlacementModeDescriptor::CurrentApiVersion,
        .name = QStringLiteral("Autotile"),
        .description = QStringLiteral("Automatic algorithmic window tiling"),
        .icon = QStringLiteral("view-split-left-right"),
        .order = 20,
        .layoutIdPrefix = QStringLiteral("autotile:"),
        .supportsLayouts = true,
        .layoutSupport = PhosphorEngine::LayoutSupport::Placement,
        .dragModel = PhosphorEngine::PlacementModeDragModel::DragInsert,
        .requiresHostCapabilities = {},
        .optionalHostCapabilities = {},
        .settingsModuleId = QStringLiteral("placement-tiling"),
        .defaultEnabled = true,
        .fallbackEligible = false,
        .shortcutScope = QStringLiteral("autotile"),
        .overviewActions =
            {
                PhosphorEngine::PlacementModeOverviewAction{
                    .id = QStringLiteral("retile"),
                    .icon = QStringLiteral("view-refresh-symbolic"),
                    .label = QStringLiteral("Retile"),
                },
                PhosphorEngine::PlacementModeOverviewAction{
                    .id = QStringLiteral("swapFocusedWithMaster"),
                    .icon = QStringLiteral("object-flip-horizontal"),
                    .label = QStringLiteral("Swap With Master"),
                },
            },
    };
}

std::unique_ptr<PhosphorEngine::PlacementEngineBase>
AutotileModePlugin::createEngine(const PhosphorEngine::PlacementModeServices& services, QObject* parent) const
{
    auto* layoutManager = qobject_cast<PhosphorZones::LayoutRegistry*>(services.layoutRegistry);
    auto* screenManager = qobject_cast<PhosphorScreens::ScreenManager*>(services.screenManager);
    auto* algorithmRegistry = qobject_cast<PhosphorTiles::ITileAlgorithmRegistry*>(services.algorithmRegistry);

    auto engine = std::make_unique<AutotileEngine>(layoutManager, services.windowTracker, screenManager,
                                                   algorithmRegistry, parent);
    if (services.windowRegistry) {
        engine->setWindowRegistry(services.windowRegistry);
    }
    if (services.settings) {
        engine->setEngineSettings(services.settings);
    }
    if (services.crossSurfaceResolver) {
        engine->setCrossSurfaceResolver(services.crossSurfaceResolver);
    }
    return engine;
}

} // namespace PhosphorTileEngine
