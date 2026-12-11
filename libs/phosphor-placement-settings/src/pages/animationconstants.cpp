// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "animationconstants.h"
#include "placementsettingsnamespace.h"

#include <PhosphorEngineRuntime/ConfigDefaults.h>

namespace PhosphorPlacementSettings {

// The global motion Profile is one config key that holds a blob, so meta()
// has no range for its fields. The setters of Settings clamp each field to
// the bounds of ConfigDefaults, and the page reads the same bounds here
// instead of writing the numbers again in QML.
QVariantMap animationConstants()
{
    return {
        {QStringLiteral("staggerIntervalMin"), ConfigDefaults::animationStaggerIntervalMin()},
        {QStringLiteral("staggerIntervalMax"), ConfigDefaults::animationStaggerIntervalMax()},
        {QStringLiteral("minDistanceMin"), ConfigDefaults::animationMinDistanceMin()},
        {QStringLiteral("minDistanceMax"), ConfigDefaults::animationMinDistanceMax()},
    };
}

} // namespace PhosphorPlacementSettings
