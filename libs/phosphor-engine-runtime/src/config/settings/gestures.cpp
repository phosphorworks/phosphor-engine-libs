// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRuntime/Settings.h>
#include "config/settings/settings_detail.h"
#include "config/settings/settingsstore.h"
#include <PhosphorEngineRuntime/ConfigDefaults.h>

#include <PhosphorEngine/TouchpadGestures.h>

namespace PhosphorEngineRuntime {

using TouchpadConfig = PhosphorEngine::TouchpadGestures::GestureConfig;

static_assert(ConfigDefaults::gesturesEnabled() == ISettings::GesturesEnabledDefault,
              "ConfigDefaults and ISettings disagree on gesturesEnabled default");
static_assert(ConfigDefaults::gesturesNaturalScroll() == ISettings::GesturesNaturalScrollDefault,
              "ConfigDefaults and ISettings disagree on gesturesNaturalScroll default");
static_assert(ConfigDefaults::gesturesSwipeThreshold() == ISettings::GesturesSwipeThresholdDefault,
              "ConfigDefaults and ISettings disagree on gesturesSwipeThreshold default");
static_assert(ConfigDefaults::gesturesPinchThreshold() == ISettings::GesturesPinchThresholdDefault,
              "ConfigDefaults and ISettings disagree on gesturesPinchThreshold default");
static_assert(ConfigDefaults::gesturesAxisLockDeadzone() == ISettings::GesturesAxisLockDeadzoneDefault,
              "ConfigDefaults and ISettings disagree on gesturesAxisLockDeadzone default");
static_assert(ConfigDefaults::gesturesPanSensitivity() == ISettings::GesturesPanSensitivityDefault,
              "ConfigDefaults and ISettings disagree on gesturesPanSensitivity default");
static_assert(ConfigDefaults::gesturesEnabled() == TouchpadConfig::DefaultEnabled,
              "ConfigDefaults and TouchpadGestures disagree on enabled default");
static_assert(ConfigDefaults::gesturesNaturalScroll() == TouchpadConfig::DefaultNaturalScroll,
              "ConfigDefaults and TouchpadGestures disagree on naturalScroll default");
static_assert(ConfigDefaults::gesturesSwipeThreshold() == TouchpadConfig::DefaultSwipeThreshold,
              "ConfigDefaults and TouchpadGestures disagree on swipeThreshold default");
static_assert(ConfigDefaults::gesturesSwipeThresholdMin() == TouchpadConfig::MinSwipeThreshold
                  && ConfigDefaults::gesturesSwipeThresholdMax() == TouchpadConfig::MaxSwipeThreshold,
              "ConfigDefaults and TouchpadGestures disagree on swipeThreshold range");
static_assert(ConfigDefaults::gesturesPinchThreshold() == TouchpadConfig::DefaultPinchThreshold,
              "ConfigDefaults and TouchpadGestures disagree on pinchThreshold default");
static_assert(ConfigDefaults::gesturesPinchThresholdMin() == TouchpadConfig::MinPinchThreshold
                  && ConfigDefaults::gesturesPinchThresholdMax() == TouchpadConfig::MaxPinchThreshold,
              "ConfigDefaults and TouchpadGestures disagree on pinchThreshold range");
static_assert(ConfigDefaults::gesturesAxisLockDeadzone() == TouchpadConfig::DefaultAxisLockDeadzone,
              "ConfigDefaults and TouchpadGestures disagree on axisLockDeadzone default");
static_assert(ConfigDefaults::gesturesAxisLockDeadzoneMin() == TouchpadConfig::MinAxisLockDeadzone
                  && ConfigDefaults::gesturesAxisLockDeadzoneMax() == TouchpadConfig::MaxAxisLockDeadzone,
              "ConfigDefaults and TouchpadGestures disagree on axisLockDeadzone range");
static_assert(ConfigDefaults::gesturesPanSensitivity() == TouchpadConfig::DefaultPanSensitivity,
              "ConfigDefaults and TouchpadGestures disagree on panSensitivity default");
static_assert(ConfigDefaults::gesturesPanSensitivityMin() == TouchpadConfig::MinPanSensitivity
                  && ConfigDefaults::gesturesPanSensitivityMax() == TouchpadConfig::MaxPanSensitivity,
              "ConfigDefaults and TouchpadGestures disagree on panSensitivity range");

P_STORE_GET(bool, gesturesEnabled, gesturesGroup, enabledKey, bool)
P_STORE_SET_BOOL(setGesturesEnabled, gesturesGroup, enabledKey, gesturesEnabledChanged)

P_STORE_GET(bool, gesturesNaturalScroll, gesturesGroup, gesturesNaturalScrollKey, bool)
P_STORE_SET_BOOL(setGesturesNaturalScroll, gesturesGroup, gesturesNaturalScrollKey, gesturesNaturalScrollChanged)

P_STORE_GET(qreal, gesturesSwipeThreshold, gesturesGroup, gesturesSwipeThresholdKey, double)
P_STORE_SET_DOUBLE(setGesturesSwipeThreshold, gesturesGroup, gesturesSwipeThresholdKey, gesturesSwipeThresholdChanged)

P_STORE_GET(qreal, gesturesPinchThreshold, gesturesGroup, gesturesPinchThresholdKey, double)
P_STORE_SET_DOUBLE(setGesturesPinchThreshold, gesturesGroup, gesturesPinchThresholdKey, gesturesPinchThresholdChanged)

P_STORE_GET(qreal, gesturesAxisLockDeadzone, gesturesGroup, gesturesAxisLockDeadzoneKey, double)
P_STORE_SET_DOUBLE(setGesturesAxisLockDeadzone, gesturesGroup, gesturesAxisLockDeadzoneKey,
                   gesturesAxisLockDeadzoneChanged)

P_STORE_GET(qreal, gesturesPanSensitivity, gesturesGroup, gesturesPanSensitivityKey, double)
P_STORE_SET_DOUBLE(setGesturesPanSensitivity, gesturesGroup, gesturesPanSensitivityKey, gesturesPanSensitivityChanged)

QVariantList Settings::gesturesBindings() const
{
    return m_store->readVariant(ConfigDefaults::gesturesGroup(), ConfigDefaults::gesturesBindingsKey()).toList();
}

void Settings::setGesturesBindings(const QVariantList& bindings)
{
    refreshCleanBackendFromDisk();
    const QVariantList before =
        m_store->readVariant(ConfigDefaults::gesturesGroup(), ConfigDefaults::gesturesBindingsKey()).toList();
    m_store->write(ConfigDefaults::gesturesGroup(), ConfigDefaults::gesturesBindingsKey(), bindings);
    const QVariantList after =
        m_store->readVariant(ConfigDefaults::gesturesGroup(), ConfigDefaults::gesturesBindingsKey()).toList();
    if (before == after) {
        return;
    }
    Q_EMIT gesturesBindingsChanged();
    Q_EMIT settingsChanged();
}

} // namespace PhosphorEngineRuntime
