// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorSnapEngine/SnapModePlugin.h>

#include <PhosphorEngine/WindowRegistry.h>
#include <PhosphorLayoutApi/ModeId.h>
#include <PhosphorSnapEngine/SnapEngine.h>
#include <PhosphorZones/IZoneDetector.h>
#include <PhosphorZones/LayoutRegistry.h>

namespace PhosphorSnapEngine {

PhosphorEngine::PlacementModeDescriptor SnapModePlugin::descriptor() const
{
    return PhosphorEngine::PlacementModeDescriptor{
        .id = QString(PhosphorLayout::ModeId::Snapping),
        .apiVersion = PhosphorEngine::PlacementModeDescriptor::CurrentApiVersion,
        .name = QStringLiteral("Snapping"),
        .description = QStringLiteral("Manual zone-based window snapping layouts"),
        .icon = QStringLiteral("view-grid-symbolic"),
        .order = 10,
        .layoutIdPrefix = QString(),
        .supportsLayouts = true,
        .layoutSupport = PhosphorEngine::LayoutSupport::Placement,
        .dragModel = PhosphorEngine::PlacementModeDragModel::ZoneOverlay,
        .requiresHostCapabilities = {},
        .optionalHostCapabilities = {},
        .settingsModuleId = QStringLiteral("placement-snapping"),
        .defaultEnabled = true,
        .fallbackEligible = true,
        .shortcutScope = QStringLiteral("snapping"),
        .overviewActions =
            {
                PhosphorEngine::PlacementModeOverviewAction{
                    .id = QStringLiteral("snapAllWindows"),
                    .icon = QStringLiteral("view-grid-symbolic"),
                    .label = QStringLiteral("Snap All Windows"),
                },
                PhosphorEngine::PlacementModeOverviewAction{
                    .id = QStringLiteral("reapplyLayout"),
                    .icon = QStringLiteral("view-refresh-symbolic"),
                    .label = QStringLiteral("Reapply Layout"),
                },
            },
    };
}

std::unique_ptr<PhosphorEngine::PlacementEngineBase>
SnapModePlugin::createEngine(const PhosphorEngine::PlacementModeServices& services, QObject* parent) const
{
    auto* layoutManager = qobject_cast<PhosphorZones::LayoutRegistry*>(services.layoutRegistry);
    auto* zoneDetector = qobject_cast<PhosphorZones::IZoneDetector*>(services.zoneDetector);

    auto engine = std::make_unique<SnapEngine>(layoutManager, services.windowTracker, zoneDetector,
                                               services.virtualDesktopManager, parent);
    if (services.settings) {
        engine->setEngineSettings(services.settings);
    }
    if (services.windowRegistry) {
        engine->setWindowRegistry(services.windowRegistry);
    }
    if (services.crossSurfaceResolver) {
        engine->setCrossSurfaceResolver(services.crossSurfaceResolver);
    }
    if (services.modeRegistry) {
        engine->setModeRegistry(services.modeRegistry);
    }
    return engine;
}

} // namespace PhosphorSnapEngine
