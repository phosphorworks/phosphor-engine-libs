// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRuntime/EngineRegistration.h>

#include <PhosphorEngineRules/MatchFields.h>
#include <PhosphorEngineRules/Registration.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/DecorationSurfaces.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorRules/FieldRegistry.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorSurface/SurfacePackLocation.h>
#include <PhosphorZoneRendering/OverlayPackLocation.h>

#include <mutex>

namespace PhosphorEngineRuntime {

void registerEngineRuntime()
{
    if (PhosphorSurfaceShaders::surfacePackDataSubdir().isEmpty()) {
        PhosphorSurfaceShaders::setSurfacePackDataSubdir(
            PhosphorPaths::commonDataSubdir(QStringLiteral("shaders/surface")));
    }
    if (PhosphorZoneRendering::overlayPackDataSubdir().isEmpty()) {
        PhosphorZoneRendering::setOverlayPackDataSubdir(ConfigDefaults::overlaysSubdir());
    }
    static std::once_flag once;
    std::call_once(once, [] {
        registerDecorationSurfaces();
        PhosphorEngineRules::registerAllActions(PhosphorRules::ActionRegistry::instance());
        PhosphorEngineRules::registerPlacementFields(PhosphorRules::FieldRegistry::instance());
    });
}

} // namespace PhosphorEngineRuntime
