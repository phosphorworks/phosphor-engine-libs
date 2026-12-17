// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngine/TouchpadGestures.h>

#include <algorithm>
#include <cmath>
#include <limits>

namespace PhosphorEngine::TouchpadGestures {

namespace {

struct ActionEntry
{
    GestureAction action;
    QLatin1String token;
};

constexpr ActionEntry kActionTable[] = {
    {GestureAction::None, QLatin1String("none")},
    {GestureAction::ScrollPanStrip, QLatin1String("scroll.pan_strip")},
    {GestureAction::ScrollFocusPrevious, QLatin1String("scroll.focus_previous")},
    {GestureAction::ScrollFocusNext, QLatin1String("scroll.focus_next")},
    {GestureAction::ScrollMoveColumnPrevious, QLatin1String("scroll.move_column_previous")},
    {GestureAction::ScrollMoveColumnNext, QLatin1String("scroll.move_column_next")},
    {GestureAction::ScrollFocusWindowPrevious, QLatin1String("scroll.focus_window_previous")},
    {GestureAction::ScrollFocusWindowNext, QLatin1String("scroll.focus_window_next")},
    {GestureAction::ScrollCycleTabs, QLatin1String("scroll.cycle_tabs")},
    {GestureAction::ScrollConsumeOrExpel, QLatin1String("scroll.consume_or_expel")},
    {GestureAction::ScrollSwapColumn, QLatin1String("scroll.swap_column")},
    {GestureAction::ScrollFocusFirst, QLatin1String("scroll.focus_first")},
    {GestureAction::ScrollFocusLast, QLatin1String("scroll.focus_last")},
    {GestureAction::ScrollCycleWidthNarrower, QLatin1String("scroll.cycle_width_narrower")},
    {GestureAction::ScrollCycleWidthWider, QLatin1String("scroll.cycle_width_wider")},
    {GestureAction::ScrollToggleMaximizeColumn, QLatin1String("scroll.toggle_maximize_column")},
    {GestureAction::ScrollToggleFloat, QLatin1String("scroll.toggle_float")},
    {GestureAction::TileFocusDirection, QLatin1String("tile.focus_direction")},
    {GestureAction::TileSwapDirection, QLatin1String("tile.swap_direction")},
    {GestureAction::TileRotateLayout, QLatin1String("tile.rotate_layout")},
    {GestureAction::TileCycleAlgorithm, QLatin1String("tile.cycle_algorithm")},
    {GestureAction::TileMoveToMaster, QLatin1String("tile.move_to_master")},
    {GestureAction::TileDecreaseMasterRatio, QLatin1String("tile.decrease_master_ratio")},
    {GestureAction::TileIncreaseMasterRatio, QLatin1String("tile.increase_master_ratio")},
    {GestureAction::TileToggleMonocle, QLatin1String("tile.toggle_monocle")},
    {GestureAction::TileToggleFloat, QLatin1String("tile.toggle_float")},
    {GestureAction::SnapFocusDirection, QLatin1String("snap.focus_direction")},
    {GestureAction::SnapMoveDirection, QLatin1String("snap.move_direction")},
    {GestureAction::SnapSwapDirection, QLatin1String("snap.swap_direction")},
    {GestureAction::SnapCycleZoneWindows, QLatin1String("snap.cycle_zone_windows")},
    {GestureAction::SnapSwitchLayout, QLatin1String("snap.switch_layout")},
    {GestureAction::SnapToggleOverlay, QLatin1String("snap.toggle_overlay")},
    {GestureAction::SnapExpandAcrossZones, QLatin1String("snap.expand_across_zones")},
    {GestureAction::SnapToggleFloat, QLatin1String("snap.toggle_float")},
};

constexpr double kVelocitySmoothingAlpha = 0.35;
constexpr double kMomentumLookaheadSec = 0.14;
constexpr double kFlickVelocityThresholdPxPerSec = 450.0;
constexpr double kMinDtSec = 0.001;
constexpr double kMaxDtSec = 0.25;

bool directionMatchesAxis(GestureDirection bindingDir, GestureDirection resolvedDir, bool stripVertical) noexcept
{
    if (bindingDir == GestureDirection::Any || bindingDir == resolvedDir) {
        return true;
    }
    const bool isHorizontal = (resolvedDir == GestureDirection::Left || resolvedDir == GestureDirection::Right);
    const bool isVertical = (resolvedDir == GestureDirection::Up || resolvedDir == GestureDirection::Down);
    if (!isHorizontal && !isVertical) {
        return false;
    }
    const bool alongStrip = stripVertical ? isVertical : isHorizontal;
    if (bindingDir == GestureDirection::AlongAxis) {
        return alongStrip;
    }
    if (bindingDir == GestureDirection::PerpendicularAxis) {
        return !alongStrip;
    }
    return false;
}

double sanitizeThreshold(double value, double minVal, double maxVal, double fallback) noexcept
{
    if (!std::isfinite(value)) {
        return fallback;
    }
    return std::clamp(value, minVal, maxVal);
}

} // namespace

QVector<GestureBinding> defaultBindings()
{
    // Two-finger gestures remain unbound by default so Wayland application
    // scrolling and pinch-zoom pass through untouched.
    // 4-finger swipes and 3-finger perpendicular swipes in Scrolling remain
    // unbound so KWin Overview and virtual desktop switching stay free.
    return {
        // Scrolling mode: 3-finger swipe along strip axis -> 1:1 continuous pan
        {PlacementMode::Scroll, GestureType::Swipe, 3, GestureDirection::AlongAxis, GestureAction::ScrollPanStrip},

        // Autotiling mode: 3-finger directional swipe -> focus neighbor
        {PlacementMode::Autotile, GestureType::Swipe, 3, GestureDirection::Any, GestureAction::TileFocusDirection},

        // Snapping mode: 3-finger directional swipe -> focus adjacent zone
        {PlacementMode::Snap, GestureType::Swipe, 3, GestureDirection::Any, GestureAction::SnapFocusDirection},
    };
}

GestureConfig defaultConfig()
{
    GestureConfig cfg;
    cfg.bindings = defaultBindings();
    return cfg;
}

QString modeToString(PlacementMode mode)
{
    switch (mode) {
    case PlacementMode::Snap:
        return QStringLiteral("snap");
    case PlacementMode::Autotile:
        return QStringLiteral("autotile");
    case PlacementMode::Scroll:
        return QStringLiteral("scroll");
    case PlacementMode::None:
        break;
    }
    return QStringLiteral("none");
}

std::optional<PlacementMode> modeFromString(const QString& token)
{
    if (token == QLatin1String("snap")) {
        return PlacementMode::Snap;
    }
    if (token == QLatin1String("autotile")) {
        return PlacementMode::Autotile;
    }
    if (token == QLatin1String("scroll")) {
        return PlacementMode::Scroll;
    }
    if (token == QLatin1String("none")) {
        return PlacementMode::None;
    }
    return std::nullopt;
}

QString gestureTypeToString(GestureType type)
{
    switch (type) {
    case GestureType::Swipe:
        return QStringLiteral("swipe");
    case GestureType::Pinch:
        return QStringLiteral("pinch");
    case GestureType::Hold:
        return QStringLiteral("hold");
    }
    return QStringLiteral("swipe");
}

std::optional<GestureType> gestureTypeFromString(const QString& token)
{
    if (token == QLatin1String("swipe")) {
        return GestureType::Swipe;
    }
    if (token == QLatin1String("pinch")) {
        return GestureType::Pinch;
    }
    if (token == QLatin1String("hold")) {
        return GestureType::Hold;
    }
    return std::nullopt;
}

QString directionToString(GestureDirection direction)
{
    switch (direction) {
    case GestureDirection::Any:
        return QStringLiteral("any");
    case GestureDirection::Left:
        return QStringLiteral("left");
    case GestureDirection::Right:
        return QStringLiteral("right");
    case GestureDirection::Up:
        return QStringLiteral("up");
    case GestureDirection::Down:
        return QStringLiteral("down");
    case GestureDirection::AlongAxis:
        return QStringLiteral("along_axis");
    case GestureDirection::PerpendicularAxis:
        return QStringLiteral("perpendicular_axis");
    case GestureDirection::PinchIn:
        return QStringLiteral("pinch_in");
    case GestureDirection::PinchOut:
        return QStringLiteral("pinch_out");
    }
    return QStringLiteral("any");
}

std::optional<GestureDirection> directionFromString(const QString& token)
{
    if (token == QLatin1String("any")) {
        return GestureDirection::Any;
    }
    if (token == QLatin1String("left")) {
        return GestureDirection::Left;
    }
    if (token == QLatin1String("right")) {
        return GestureDirection::Right;
    }
    if (token == QLatin1String("up")) {
        return GestureDirection::Up;
    }
    if (token == QLatin1String("down")) {
        return GestureDirection::Down;
    }
    if (token == QLatin1String("along_axis")) {
        return GestureDirection::AlongAxis;
    }
    if (token == QLatin1String("perpendicular_axis")) {
        return GestureDirection::PerpendicularAxis;
    }
    if (token == QLatin1String("pinch_in")) {
        return GestureDirection::PinchIn;
    }
    if (token == QLatin1String("pinch_out")) {
        return GestureDirection::PinchOut;
    }
    return std::nullopt;
}

QString actionToString(GestureAction action)
{
    for (const auto& entry : kActionTable) {
        if (entry.action == action) {
            return QString(entry.token);
        }
    }
    return QStringLiteral("none");
}

std::optional<GestureAction> actionFromString(const QString& token)
{
    for (const auto& entry : kActionTable) {
        if (token == entry.token) {
            return entry.action;
        }
    }
    return std::nullopt;
}

bool isContinuousAction(GestureAction action) noexcept
{
    return action == GestureAction::ScrollPanStrip;
}

bool isActionValidForMode(PlacementMode mode, GestureAction action) noexcept
{
    const int code = static_cast<int>(action);
    switch (mode) {
    case PlacementMode::Scroll:
        return code >= 100 && code < 200;
    case PlacementMode::Autotile:
        return code >= 200 && code < 300;
    case PlacementMode::Snap:
        return code >= 300 && code < 400;
    case PlacementMode::None:
        return false;
    }
    return false;
}

bool isDirectionValidForType(GestureType type, GestureDirection direction) noexcept
{
    switch (type) {
    case GestureType::Swipe:
        return direction == GestureDirection::Any || direction == GestureDirection::Left
            || direction == GestureDirection::Right || direction == GestureDirection::Up
            || direction == GestureDirection::Down || direction == GestureDirection::AlongAxis
            || direction == GestureDirection::PerpendicularAxis;
    case GestureType::Pinch:
        return direction == GestureDirection::PinchIn || direction == GestureDirection::PinchOut;
    case GestureType::Hold:
        return direction == GestureDirection::Any;
    }
    return false;
}

bool hasKwinGestureConflict(const GestureBinding& binding) noexcept
{
    if (binding.action == GestureAction::None || binding.type != GestureType::Swipe) {
        return false;
    }
    // KWin built-ins use 4-finger swipes for virtual desktop switching and
    // 4-finger / 3-finger vertical swipes for Overview / Desktop Grid.
    if (binding.fingers == 4) {
        return true;
    }
    if (binding.fingers == 3) {
        return binding.direction == GestureDirection::Up || binding.direction == GestureDirection::Down
            || binding.direction == GestureDirection::PerpendicularAxis || binding.direction == GestureDirection::Any;
    }
    return false;
}

bool hasAnyKwinGestureConflict(const QVector<GestureBinding>& bindings) noexcept
{
    return std::any_of(bindings.cbegin(), bindings.cend(), [](const GestureBinding& b) {
        return hasKwinGestureConflict(b);
    });
}

QVariantMap bindingToVariantMap(const GestureBinding& binding)
{
    return {
        {QStringLiteral("mode"), modeToString(binding.mode)},
        {QStringLiteral("gestureType"), gestureTypeToString(binding.type)},
        {QStringLiteral("fingers"), binding.fingers},
        {QStringLiteral("direction"), directionToString(binding.direction)},
        {QStringLiteral("action"), actionToString(binding.action)},
    };
}

std::optional<GestureBinding> bindingFromVariantMap(const QVariantMap& map)
{
    const auto mode = modeFromString(map.value(QStringLiteral("mode")).toString());
    const auto type = gestureTypeFromString(map.value(QStringLiteral("gestureType")).toString());
    const auto dir = directionFromString(map.value(QStringLiteral("direction")).toString());
    const auto action = actionFromString(map.value(QStringLiteral("action")).toString());
    const QVariant fingersVar = map.value(QStringLiteral("fingers"));
    const int fingersType = fingersVar.typeId();
    int fingers = 0;
    bool fingersOk = false;
    if (fingersType == QMetaType::Bool || fingersType == QMetaType::QString) {
        return std::nullopt;
    }
    if (fingersType == QMetaType::Double || fingersType == QMetaType::Float) {
        const double d = fingersVar.toDouble(&fingersOk);
        if (!fingersOk || !std::isfinite(d) || std::trunc(d) != d || d < 2.0 || d > 5.0) {
            return std::nullopt;
        }
        fingers = static_cast<int>(d);
    } else {
        fingers = fingersVar.toInt(&fingersOk);
    }
    if (!fingersOk || !mode || *mode == PlacementMode::None || !type || !dir || !action
        || *action == GestureAction::None || fingers < 2 || fingers > 5) {
        return std::nullopt;
    }
    if (!isActionValidForMode(*mode, *action) || !isDirectionValidForType(*type, *dir)) {
        return std::nullopt;
    }
    return GestureBinding{*mode, *type, fingers, *dir, *action};
}

QVariantList bindingsToVariantList(const QVector<GestureBinding>& bindings)
{
    QVariantList out;
    out.reserve(bindings.size());
    for (const GestureBinding& b : bindings) {
        out.append(bindingToVariantMap(b));
    }
    return out;
}

QVector<GestureBinding> bindingsFromVariantList(const QVariantList& list)
{
    QVector<GestureBinding> out;
    out.reserve(list.size());
    for (const QVariant& item : list) {
        if (const auto parsed = bindingFromVariantMap(item.toMap())) {
            out.append(*parsed);
        }
    }
    return out;
}

QVariantMap configToVariantMap(const GestureConfig& config)
{
    return {
        {QStringLiteral("enabled"), config.enabled},
        {QStringLiteral("naturalScroll"), config.naturalScroll},
        {QStringLiteral("swipeThreshold"), config.swipeThreshold},
        {QStringLiteral("pinchThreshold"), config.pinchThreshold},
        {QStringLiteral("axisLockDeadzone"), config.axisLockDeadzone},
        {QStringLiteral("panSensitivity"), config.panSensitivity},
        {QStringLiteral("bindings"), bindingsToVariantList(config.bindings)},
    };
}

GestureConfig configFromVariantMap(const QVariantMap& map)
{
    GestureConfig cfg = defaultConfig();
    if (map.contains(QStringLiteral("enabled"))) {
        cfg.enabled = map.value(QStringLiteral("enabled")).toBool();
    }
    if (map.contains(QStringLiteral("naturalScroll"))) {
        cfg.naturalScroll = map.value(QStringLiteral("naturalScroll")).toBool();
    }
    const auto parseDoubleOr = [&map](const QString& key, double minVal, double maxVal, double fallback) {
        if (!map.contains(key)) {
            return fallback;
        }
        const QVariant v = map.value(key);
        if (v.typeId() == QMetaType::Bool) {
            return fallback;
        }
        bool ok = false;
        const double parsed = v.toDouble(&ok);
        return ok ? sanitizeThreshold(parsed, minVal, maxVal, fallback) : fallback;
    };
    cfg.swipeThreshold = parseDoubleOr(QStringLiteral("swipeThreshold"), GestureConfig::MinSwipeThreshold,
                                       GestureConfig::MaxSwipeThreshold, GestureConfig::DefaultSwipeThreshold);
    cfg.pinchThreshold = parseDoubleOr(QStringLiteral("pinchThreshold"), GestureConfig::MinPinchThreshold,
                                       GestureConfig::MaxPinchThreshold, GestureConfig::DefaultPinchThreshold);
    cfg.axisLockDeadzone = parseDoubleOr(QStringLiteral("axisLockDeadzone"), GestureConfig::MinAxisLockDeadzone,
                                         GestureConfig::MaxAxisLockDeadzone, GestureConfig::DefaultAxisLockDeadzone);
    cfg.panSensitivity = parseDoubleOr(QStringLiteral("panSensitivity"), GestureConfig::MinPanSensitivity,
                                       GestureConfig::MaxPanSensitivity, GestureConfig::DefaultPanSensitivity);
    if (map.contains(QStringLiteral("bindings"))) {
        cfg.bindings = bindingsFromVariantList(map.value(QStringLiteral("bindings")).toList());
    }
    return cfg;
}

int computeScrollPanLanding(double currentOffsetPx, double deltaPx, double velocityPxPerSec,
                            const QVector<int>& columnSnapOffsetsPx, int minOffsetPx, int maxOffsetPx) noexcept
{
    if (minOffsetPx > maxOffsetPx) {
        std::swap(minOffsetPx, maxOffsetPx);
    }
    const double base = std::isfinite(currentOffsetPx) ? currentOffsetPx : 0.0;
    const double delta = std::isfinite(deltaPx) ? deltaPx : 0.0;
    const double vel = std::isfinite(velocityPxPerSec) ? velocityPxPerSec : 0.0;

    const double releasePos = base + delta;
    const double projected =
        std::clamp(releasePos + vel * kMomentumLookaheadSec, double(minOffsetPx), double(maxOffsetPx));
    if (columnSnapOffsetsPx.isEmpty()) {
        return int(std::lround(projected));
    }

    const bool strongFlick = std::abs(vel) >= kFlickVelocityThresholdPxPerSec;
    int bestOffset = columnSnapOffsetsPx.constFirst();
    double bestDist = std::numeric_limits<double>::infinity();

    for (const int snap : columnSnapOffsetsPx) {
        const int clamped = std::clamp(snap, minOffsetPx, maxOffsetPx);
        if (strongFlick) {
            // Bias toward snap points in the flick direction relative to releasePos.
            if (vel > 0.0 && double(clamped) < releasePos - 1.0) {
                continue;
            }
            if (vel < 0.0 && double(clamped) > releasePos + 1.0) {
                continue;
            }
        }
        const double dist = std::abs(double(clamped) - projected);
        if (dist < bestDist) {
            bestDist = dist;
            bestOffset = clamped;
        }
    }
    if (!std::isfinite(bestDist)) {
        // Every snap was behind the flick (e.g. already at strip edge): pick nearest overall.
        for (const int snap : columnSnapOffsetsPx) {
            const int clamped = std::clamp(snap, minOffsetPx, maxOffsetPx);
            const double dist = std::abs(double(clamped) - projected);
            if (dist < bestDist) {
                bestDist = dist;
                bestOffset = clamped;
            }
        }
    }
    return std::clamp(bestOffset, minOffsetPx, maxOffsetPx);
}

void GestureStateMachine::setConfig(const GestureConfig& config)
{
    m_config = config;
    m_config.swipeThreshold = sanitizeThreshold(m_config.swipeThreshold, GestureConfig::MinSwipeThreshold,
                                                GestureConfig::MaxSwipeThreshold, GestureConfig::DefaultSwipeThreshold);
    m_config.pinchThreshold = sanitizeThreshold(m_config.pinchThreshold, GestureConfig::MinPinchThreshold,
                                                GestureConfig::MaxPinchThreshold, GestureConfig::DefaultPinchThreshold);
    m_config.axisLockDeadzone =
        sanitizeThreshold(m_config.axisLockDeadzone, GestureConfig::MinAxisLockDeadzone,
                          GestureConfig::MaxAxisLockDeadzone, GestureConfig::DefaultAxisLockDeadzone);
    m_config.panSensitivity = sanitizeThreshold(m_config.panSensitivity, GestureConfig::MinPanSensitivity,
                                                GestureConfig::MaxPanSensitivity, GestureConfig::DefaultPanSensitivity);
}

bool GestureStateMachine::hasAnyBinding(PlacementMode mode, GestureType type, int fingers) const noexcept
{
    if (!m_config.enabled || mode == PlacementMode::None || fingers < 2 || fingers > 5) {
        return false;
    }
    for (const GestureBinding& b : m_config.bindings) {
        if (b.mode == mode && b.type == type && b.fingers == fingers && b.action != GestureAction::None) {
            return true;
        }
    }
    return false;
}

GestureAction GestureStateMachine::findBinding(PlacementMode mode, GestureType type, int fingers, GestureDirection dir,
                                               bool stripVertical) const noexcept
{
    // Exact direction match wins over generic AlongAxis/PerpendicularAxis/Any.
    GestureAction fallback = GestureAction::None;
    for (const GestureBinding& b : m_config.bindings) {
        if (b.mode != mode || b.type != type || b.fingers != fingers || b.action == GestureAction::None) {
            continue;
        }
        if (b.direction == dir) {
            return b.action;
        }
        if (fallback == GestureAction::None && directionMatchesAxis(b.direction, dir, stripVertical)) {
            fallback = b.action;
        }
    }
    return fallback;
}

void GestureStateMachine::resetState() noexcept
{
    m_active = false;
    m_type = GestureType::Swipe;
    m_mode = PlacementMode::None;
    m_fingers = 0;
    m_stripVertical = false;
    m_lockedAxis = LockedAxis::None;
    m_continuousPan = false;
    m_resolvedAction = GestureAction::None;
    m_resolvedDirection = GestureDirection::Any;
    m_cumX = 0.0;
    m_cumY = 0.0;
    m_panTotalPx = 0.0;
    m_velocityPxPerSec = 0.0;
    m_thresholdCrossed = false;
    m_pinchScale = 1.0;
}

bool GestureStateMachine::beginSwipe(int fingers, PlacementMode mode, bool stripVertical, bool suppressed)
{
    resetState();
    if (suppressed || !hasAnyBinding(mode, GestureType::Swipe, fingers)) {
        return false;
    }
    m_active = true;
    m_type = GestureType::Swipe;
    m_mode = mode;
    m_fingers = fingers;
    m_stripVertical = (mode == PlacementMode::Scroll) && stripVertical;
    return true;
}

SwipeUpdate GestureStateMachine::updateSwipe(double dx, double dy, double dtSec)
{
    SwipeUpdate out;
    if (!m_active || m_type != GestureType::Swipe) {
        return out;
    }
    if (!std::isfinite(dx) || !std::isfinite(dy)) {
        out.claimed = true;
        return out;
    }
    m_cumX += dx;
    m_cumY += dy;

    if (m_lockedAxis == LockedAxis::None) {
        const double dist = std::hypot(m_cumX, m_cumY);
        if (dist < m_config.axisLockDeadzone) {
            out.claimed = true;
            return out;
        }
        const bool horiz = std::abs(m_cumX) >= std::abs(m_cumY);
        m_lockedAxis = horiz ? LockedAxis::Horizontal : LockedAxis::Vertical;
        const double axisDelta = horiz ? m_cumX : m_cumY;
        if (horiz) {
            m_resolvedDirection = axisDelta >= 0.0 ? GestureDirection::Right : GestureDirection::Left;
        } else {
            m_resolvedDirection = axisDelta >= 0.0 ? GestureDirection::Down : GestureDirection::Up;
        }
        m_resolvedAction = findBinding(m_mode, GestureType::Swipe, m_fingers, m_resolvedDirection, m_stripVertical);
        if (m_resolvedAction == GestureAction::None) {
            // Nothing is bound on the locked axis: release claim cleanly.
            resetState();
            return out;
        }
        m_continuousPan = isContinuousAction(m_resolvedAction);
    }

    out.claimed = true;
    out.axisLocked = true;
    out.continuousPan = m_continuousPan;

    const bool horiz = (m_lockedAxis == LockedAxis::Horizontal);
    const double stepAxis = horiz ? dx : dy;
    const double cumAxis = horiz ? m_cumX : m_cumY;

    if (m_continuousPan) {
        // Natural scrolling moves content WITH the fingers (dragging left moves
        // viewport forward along the strip, i.e. positive strip viewOffset).
        const double sign = m_config.naturalScroll ? -1.0 : 1.0;
        const double scaledDelta = stepAxis * sign * m_config.panSensitivity;
        const double totalBefore = m_panTotalPx;
        m_panTotalPx = cumAxis * sign * m_config.panSensitivity;
        out.panDeltaPx = m_panTotalPx - totalBefore;
        out.totalPanPx = m_panTotalPx;

        const double clampedDt = std::clamp(std::isfinite(dtSec) ? dtSec : 0.016, kMinDtSec, kMaxDtSec);
        const double instVel = scaledDelta / clampedDt;
        m_velocityPxPerSec = (1.0 - kVelocitySmoothingAlpha) * m_velocityPxPerSec + kVelocitySmoothingAlpha * instVel;
        out.velocityPxPerSec = m_velocityPxPerSec;
    } else {
        // Discrete direction always follows physical finger motion. naturalScroll
        // affects only continuous strip panning.
        const GestureDirection currentDir = horiz ? (cumAxis >= 0.0 ? GestureDirection::Right : GestureDirection::Left)
                                                  : (cumAxis >= 0.0 ? GestureDirection::Down : GestureDirection::Up);
        const GestureAction currentAction =
            findBinding(m_mode, GestureType::Swipe, m_fingers, currentDir, m_stripVertical);
        if (currentAction == GestureAction::None || isContinuousAction(currentAction)) {
            m_thresholdCrossed = false;
        } else {
            m_resolvedDirection = currentDir;
            m_resolvedAction = currentAction;
            m_thresholdCrossed = std::abs(cumAxis) >= m_config.swipeThreshold;
        }
        out.thresholdCrossed = m_thresholdCrossed;
    }
    return out;
}

GestureOutcome GestureStateMachine::endSwipe()
{
    GestureOutcome out;
    if (!m_active || m_type != GestureType::Swipe) {
        resetState();
        return out;
    }
    if (m_continuousPan) {
        out.kind = OutcomeKind::CommitScrollPan;
        out.action = m_resolvedAction;
        out.resolvedDirection = m_resolvedDirection;
        out.totalPanPx = m_panTotalPx;
        out.velocityPxPerSec = m_velocityPxPerSec;
    } else if (m_thresholdCrossed && m_resolvedAction != GestureAction::None) {
        out.kind = OutcomeKind::TriggerAction;
        out.action = m_resolvedAction;
        out.resolvedDirection = m_resolvedDirection;
    }
    resetState();
    return out;
}

bool GestureStateMachine::beginPinch(int fingers, PlacementMode mode, bool suppressed)
{
    resetState();
    if (suppressed || !hasAnyBinding(mode, GestureType::Pinch, fingers)) {
        return false;
    }
    m_active = true;
    m_type = GestureType::Pinch;
    m_mode = mode;
    m_fingers = fingers;
    m_pinchScale = 1.0;
    return true;
}

bool GestureStateMachine::updatePinch(double scale)
{
    if (!m_active || m_type != GestureType::Pinch || !std::isfinite(scale) || scale <= 0.0) {
        return false;
    }
    m_pinchScale = scale;
    if (scale <= 1.0 - m_config.pinchThreshold) {
        const GestureAction act = findBinding(m_mode, GestureType::Pinch, m_fingers, GestureDirection::PinchIn, false);
        m_resolvedDirection = GestureDirection::PinchIn;
        m_resolvedAction = act;
        m_thresholdCrossed = (act != GestureAction::None);
    } else if (scale >= 1.0 + m_config.pinchThreshold) {
        const GestureAction act = findBinding(m_mode, GestureType::Pinch, m_fingers, GestureDirection::PinchOut, false);
        m_resolvedDirection = GestureDirection::PinchOut;
        m_resolvedAction = act;
        m_thresholdCrossed = (act != GestureAction::None);
    } else {
        m_thresholdCrossed = false;
    }
    return m_thresholdCrossed;
}

GestureOutcome GestureStateMachine::endPinch()
{
    GestureOutcome out;
    if (!m_active || m_type != GestureType::Pinch) {
        resetState();
        return out;
    }
    if (m_thresholdCrossed && m_resolvedAction != GestureAction::None) {
        out.kind = OutcomeKind::TriggerAction;
        out.action = m_resolvedAction;
        out.resolvedDirection = m_resolvedDirection;
    }
    resetState();
    return out;
}

bool GestureStateMachine::beginHold(int fingers, PlacementMode mode, bool suppressed)
{
    resetState();
    if (suppressed || !hasAnyBinding(mode, GestureType::Hold, fingers)) {
        return false;
    }
    const GestureAction action = findBinding(mode, GestureType::Hold, fingers, GestureDirection::Any, false);
    if (action == GestureAction::None) {
        return false;
    }
    m_active = true;
    m_type = GestureType::Hold;
    m_mode = mode;
    m_fingers = fingers;
    m_resolvedAction = action;
    m_resolvedDirection = GestureDirection::Any;
    m_thresholdCrossed = true;
    return true;
}

GestureOutcome GestureStateMachine::endHold()
{
    GestureOutcome out;
    if (!m_active || m_type != GestureType::Hold) {
        resetState();
        return out;
    }
    if (m_thresholdCrossed && m_resolvedAction != GestureAction::None) {
        out.kind = OutcomeKind::TriggerAction;
        out.action = m_resolvedAction;
        out.resolvedDirection = m_resolvedDirection;
    }
    resetState();
    return out;
}

GestureOutcome GestureStateMachine::cancel()
{
    GestureOutcome out;
    if (m_active && m_continuousPan) {
        out.kind = OutcomeKind::CancelScrollPan;
        out.action = m_resolvedAction;
    }
    resetState();
    return out;
}

} // namespace PhosphorEngine::TouchpadGestures
