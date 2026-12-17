// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRuntime/SettingsSchema.h>

#include "config/settingsschema_p.h"

#include <PhosphorEngineRuntime/ConfigDefaults.h>

#include <PhosphorEngine/TouchpadGestures.h>

#include <algorithm>
#include <tuple>

namespace PhosphorEngineRuntime {

using SchemaValidators::clampDouble;

namespace {
constexpr int kMaxGestureBindingScan = 256;

auto triggerKey(const PhosphorEngine::TouchpadGestures::GestureBinding& b)
{
    return std::tuple(static_cast<int>(b.mode), static_cast<int>(b.type), b.fingers, static_cast<int>(b.direction));
}
} // namespace

QVariant canonicalGestureBindings(const QVariant& value)
{
    if (value.typeId() != QMetaType::QVariantList) {
        return QVariant(ConfigDefaults::gesturesBindings());
    }
    const QVariantList raw = value.toList();
    QVector<PhosphorEngine::TouchpadGestures::GestureBinding> kept;
    kept.reserve(qMin(static_cast<int>(raw.size()), ConfigDefaults::gesturesMaxBindings()));
    const int scanLimit = qMin(static_cast<int>(raw.size()), kMaxGestureBindingScan);
    for (int i = 0; i < scanLimit; ++i) {
        if (kept.size() >= ConfigDefaults::gesturesMaxBindings()) {
            break;
        }
        const QVariant& entry = raw.at(i);
        if (entry.typeId() != QMetaType::QVariantMap) {
            continue;
        }
        const auto parsed = PhosphorEngine::TouchpadGestures::bindingFromVariantMap(entry.toMap());
        if (!parsed.has_value()) {
            continue;
        }
        const auto key = triggerKey(*parsed);
        const bool duplicate = std::any_of(kept.cbegin(), kept.cend(), [&key](const auto& existing) {
            return triggerKey(existing) == key;
        });
        if (!duplicate) {
            kept.append(*parsed);
        }
    }
    std::sort(kept.begin(), kept.end(), [](const auto& a, const auto& b) {
        return triggerKey(a) < triggerKey(b);
    });
    return QVariant(PhosphorEngine::TouchpadGestures::bindingsToVariantList(kept));
}

void appendGesturesSchema(PhosphorConfig::Schema& schema)
{
    using CD = ConfigDefaults;
    schema.groups[CD::gesturesGroup()] = {
        {CD::enabledKey(), CD::gesturesEnabled(), QMetaType::Bool,
         QStringLiteral("Enable touchpad swipe, pinch, and hold gestures across placement modes.")},
        {CD::gesturesNaturalScrollKey(), CD::gesturesNaturalScroll(), QMetaType::Bool,
         QStringLiteral("Move the scrolling strip with your fingers during continuous panning.")},
        {CD::gesturesSwipeThresholdKey(), CD::gesturesSwipeThreshold(), QMetaType::Double,
         QStringLiteral("Swipe travel distance in pixels that triggers a discrete gesture."),
         clampDouble(CD::gesturesSwipeThresholdMin(), CD::gesturesSwipeThresholdMax())},
        {CD::gesturesPinchThresholdKey(), CD::gesturesPinchThreshold(), QMetaType::Double,
         QStringLiteral("Relative scale fraction (0.25 equals 25%) that triggers a discrete pinch gesture."),
         clampDouble(CD::gesturesPinchThresholdMin(), CD::gesturesPinchThresholdMax())},
        {CD::gesturesAxisLockDeadzoneKey(), CD::gesturesAxisLockDeadzone(), QMetaType::Double,
         QStringLiteral("Initial swipe travel in pixels before the gesture locks to an axis."),
         clampDouble(CD::gesturesAxisLockDeadzoneMin(), CD::gesturesAxisLockDeadzoneMax())},
        {CD::gesturesPanSensitivityKey(), CD::gesturesPanSensitivity(), QMetaType::Double,
         QStringLiteral(
             "Speed multiplier (1.0 equals 100%) for finger motion during continuous scrolling strip panning."),
         clampDouble(CD::gesturesPanSensitivityMin(), CD::gesturesPanSensitivityMax())},
        {CD::gesturesBindingsKey(), canonicalGestureBindings(QVariant(CD::gesturesBindings())), QMetaType::QVariantList,
         QStringLiteral("Per-mode touchpad gesture bindings. An empty list disables all gesture actions."),
         canonicalGestureBindings},
    };
}

} // namespace PhosphorEngineRuntime
