// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorScrollEngine/ScrollModePlugin.h>

#include <PhosphorEngine/WindowRegistry.h>
#include <PhosphorLayoutApi/ModeId.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorScrollEngine/ScrollEngine.h>

namespace PhosphorScrollEngine {

PhosphorEngine::PlacementModeDescriptor ScrollModePlugin::descriptor() const
{
    return PhosphorEngine::PlacementModeDescriptor{
        .id = QString(PhosphorLayout::ModeId::Scrolling),
        .apiVersion = PhosphorEngine::PlacementModeDescriptor::CurrentApiVersion,
        .name = QStringLiteral("Scrolling"),
        .description = QStringLiteral("Infinite scrollable column strip placement"),
        .icon = QStringLiteral("view-column"),
        .order = 30,
        .layoutIdPrefix = QStringLiteral("scrolling:"),
        .supportsLayouts = true,
        .layoutSupport = PhosphorEngine::LayoutSupport::Templates,
        .dragModel = PhosphorEngine::PlacementModeDragModel::DragInsert,
        .requiresHostCapabilities = {},
        .optionalHostCapabilities = {},
        .settingsModuleId = QStringLiteral("placement-scrolling"),
        .defaultEnabled = true,
        .fallbackEligible = false,
        .shortcutScope = QStringLiteral("scrolling"),
        .overviewActions =
            {
                PhosphorEngine::PlacementModeOverviewAction{
                    .id = QStringLiteral("centerColumn"),
                    .icon = QStringLiteral("align-horizontal-center"),
                    .label = QStringLiteral("Center Column"),
                },
                PhosphorEngine::PlacementModeOverviewAction{
                    .id = QStringLiteral("toggleColumnTabbed"),
                    .icon = QStringLiteral("tab-new"),
                    .label = QStringLiteral("Toggle Tabbed Column"),
                },
            },
    };
}

std::unique_ptr<PhosphorEngine::PlacementEngineBase>
ScrollModePlugin::createEngine(const PhosphorEngine::PlacementModeServices& services, QObject* parent) const
{
    auto* screenManager = qobject_cast<PhosphorScreens::ScreenManager*>(services.screenManager);

    auto engine = std::make_unique<ScrollEngine>(services.windowTracker, screenManager, parent);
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

} // namespace PhosphorScrollEngine
