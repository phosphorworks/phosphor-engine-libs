// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorengine_export.h"

#include <QString>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>

#include <optional>

/// Pure, compositor-independent touchpad gesture configuration, binding
/// resolution, state machine, and scrolling momentum landing math.
///
/// Shared across compositor integrations so deadzone axis-locking, selective
/// gesture claiming, discrete threshold crossing, 1:1 strip panning, cancel
/// rollback, and velocity-to-column landing behave identically everywhere.
namespace PhosphorEngine::TouchpadGestures {

enum class PlacementMode : int {
    None = 0,
    Snap = 1,
    Autotile = 2,
    Scroll = 3,
};

enum class GestureType : int {
    Swipe = 0,
    Pinch = 1,
    Hold = 2,
};

enum class GestureDirection : int {
    Any = 0,
    Left = 1,
    Right = 2,
    Up = 3,
    Down = 4,
    AlongAxis = 5,
    PerpendicularAxis = 6,
    PinchIn = 7,
    PinchOut = 8,
};

enum class GestureAction : int {
    None = 0,

    // Scrolling mode actions
    ScrollPanStrip = 100,
    ScrollFocusPrevious = 101,
    ScrollFocusNext = 102,
    ScrollMoveColumnPrevious = 103,
    ScrollMoveColumnNext = 104,
    ScrollFocusWindowPrevious = 105,
    ScrollFocusWindowNext = 106,
    ScrollCycleTabs = 107,
    ScrollConsumeOrExpel = 108,
    ScrollSwapColumn = 109,
    ScrollFocusFirst = 110,
    ScrollFocusLast = 111,
    ScrollCycleWidthNarrower = 112,
    ScrollCycleWidthWider = 113,
    ScrollToggleMaximizeColumn = 114,
    ScrollToggleFloat = 115,

    // Autotiling mode actions
    TileFocusDirection = 200,
    TileSwapDirection = 201,
    TileRotateLayout = 202,
    TileCycleAlgorithm = 203,
    TileMoveToMaster = 204,
    TileDecreaseMasterRatio = 205,
    TileIncreaseMasterRatio = 206,
    TileToggleMonocle = 207,
    TileToggleFloat = 208,

    // Snapping mode actions
    SnapFocusDirection = 300,
    SnapMoveDirection = 301,
    SnapSwapDirection = 302,
    SnapCycleZoneWindows = 303,
    SnapSwitchLayout = 304,
    SnapToggleOverlay = 305,
    SnapExpandAcrossZones = 306,
    SnapToggleFloat = 307,
};

struct GestureBinding
{
    PlacementMode mode = PlacementMode::None;
    GestureType type = GestureType::Swipe;
    int fingers = 3;
    GestureDirection direction = GestureDirection::Any;
    GestureAction action = GestureAction::None;

    bool operator==(const GestureBinding&) const = default;
};

struct GestureConfig
{
    static constexpr double DefaultSwipeThreshold = 80.0;
    static constexpr double MinSwipeThreshold = 20.0;
    static constexpr double MaxSwipeThreshold = 400.0;

    static constexpr double DefaultPinchThreshold = 0.25;
    static constexpr double MinPinchThreshold = 0.08;
    static constexpr double MaxPinchThreshold = 0.80;

    static constexpr double DefaultAxisLockDeadzone = 12.0;
    static constexpr double MinAxisLockDeadzone = 2.0;
    static constexpr double MaxAxisLockDeadzone = 60.0;

    static constexpr double DefaultPanSensitivity = 1.0;
    static constexpr double MinPanSensitivity = 0.2;
    static constexpr double MaxPanSensitivity = 4.0;

    static constexpr bool DefaultEnabled = false;
    static constexpr bool DefaultNaturalScroll = true;

    bool enabled = DefaultEnabled;
    bool naturalScroll = DefaultNaturalScroll;
    double swipeThreshold = DefaultSwipeThreshold;
    double pinchThreshold = DefaultPinchThreshold;
    double axisLockDeadzone = DefaultAxisLockDeadzone;
    double panSensitivity = DefaultPanSensitivity;
    QVector<GestureBinding> bindings;

    bool operator==(const GestureConfig&) const = default;
};

PHOSPHORENGINE_EXPORT QVector<GestureBinding> defaultBindings();
PHOSPHORENGINE_EXPORT GestureConfig defaultConfig();

PHOSPHORENGINE_EXPORT QString modeToString(PlacementMode mode);
PHOSPHORENGINE_EXPORT std::optional<PlacementMode> modeFromString(const QString& token);

PHOSPHORENGINE_EXPORT QString gestureTypeToString(GestureType type);
PHOSPHORENGINE_EXPORT std::optional<GestureType> gestureTypeFromString(const QString& token);

PHOSPHORENGINE_EXPORT QString directionToString(GestureDirection direction);
PHOSPHORENGINE_EXPORT std::optional<GestureDirection> directionFromString(const QString& token);

PHOSPHORENGINE_EXPORT QString actionToString(GestureAction action);
PHOSPHORENGINE_EXPORT std::optional<GestureAction> actionFromString(const QString& token);

PHOSPHORENGINE_EXPORT bool isContinuousAction(GestureAction action) noexcept;
PHOSPHORENGINE_EXPORT bool isActionValidForMode(PlacementMode mode, GestureAction action) noexcept;
PHOSPHORENGINE_EXPORT bool isDirectionValidForType(GestureType type, GestureDirection direction) noexcept;
/// True when a bound gesture overlaps KWin 6 built-in touchpad gestures
/// (3-finger and 4-finger swipes for virtual desktops and Overview, and
/// 3-finger pinches for desktop Zoom).
PHOSPHORENGINE_EXPORT bool hasKwinGestureConflict(const GestureBinding& binding) noexcept;
PHOSPHORENGINE_EXPORT bool hasAnyKwinGestureConflict(const QVector<GestureBinding>& bindings) noexcept;

PHOSPHORENGINE_EXPORT QVariantMap bindingToVariantMap(const GestureBinding& binding);
PHOSPHORENGINE_EXPORT std::optional<GestureBinding> bindingFromVariantMap(const QVariantMap& map);

PHOSPHORENGINE_EXPORT QVariantList bindingsToVariantList(const QVector<GestureBinding>& bindings);
PHOSPHORENGINE_EXPORT QVector<GestureBinding> bindingsFromVariantList(const QVariantList& list);

PHOSPHORENGINE_EXPORT QVariantMap configToVariantMap(const GestureConfig& config);
PHOSPHORENGINE_EXPORT GestureConfig configFromVariantMap(const QVariantMap& map);

enum class OutcomeKind : int {
    None = 0,
    TriggerAction = 1,
    CommitScrollPan = 2,
    CancelScrollPan = 3,
};

struct SwipeUpdate
{
    /// False when the gesture has no matching binding on the locked axis and
    /// should be passed through unclaimed to the compositor / client.
    bool claimed = false;
    bool axisLocked = false;
    bool continuousPan = false;
    bool thresholdCrossed = false;
    /// Incremental pan delta in logical pixels along the strip axis for
    /// 1:1 tracking (0.0 for discrete gestures or before axis lock).
    double panDeltaPx = 0.0;
    /// Cumulative signed pan offset from gesture start along the strip axis.
    double totalPanPx = 0.0;
    /// Smoothed velocity along the strip axis in logical pixels per second.
    double velocityPxPerSec = 0.0;
};

struct GestureOutcome
{
    OutcomeKind kind = OutcomeKind::None;
    GestureAction action = GestureAction::None;
    GestureDirection resolvedDirection = GestureDirection::Any;
    double totalPanPx = 0.0;
    double velocityPxPerSec = 0.0;

    bool operator==(const GestureOutcome&) const = default;
};

/// Velocity-preserving column landing offset for a scrolling strip pan.
/// Projects the release position forward by momentum lookahead, clamps to
/// [minOffsetPx, maxOffsetPx], and snaps to the nearest alignment offset in
/// @p columnSnapOffsetsPx (biasing toward the flick direction when velocity
/// exceeds the flick threshold).
PHOSPHORENGINE_EXPORT int computeScrollPanLanding(double currentOffsetPx, double deltaPx, double velocityPxPerSec,
                                                  const QVector<int>& columnSnapOffsetsPx, int minOffsetPx,
                                                  int maxOffsetPx) noexcept;

/// Pure gesture state machine for one pointer-gesture stream.
class PHOSPHORENGINE_EXPORT GestureStateMachine
{
public:
    GestureStateMachine() = default;

    void setConfig(const GestureConfig& config);
    const GestureConfig& config() const noexcept
    {
        return m_config;
    }

    bool isActive() const noexcept
    {
        return m_active;
    }
    bool isContinuousPanActive() const noexcept
    {
        return m_active && m_continuousPan;
    }

    /// Starts a swipe gesture. Returns true only when enabled, not suppressed,
    /// and at least one binding exists for (mode, Swipe, fingers). Returns
    /// false for all unbound finger counts (including 2-finger client swipes).
    bool beginSwipe(int fingers, PlacementMode mode, bool stripVertical, bool suppressed = false);
    SwipeUpdate updateSwipe(double dx, double dy, double dtSec);
    GestureOutcome endSwipe();

    /// Starts a pinch gesture. Returns true only when enabled, not suppressed,
    /// and at least one binding exists for (mode, Pinch, fingers).
    bool beginPinch(int fingers, PlacementMode mode, bool suppressed = false);
    bool updatePinch(double scale);
    GestureOutcome endPinch();

    /// Starts a hold gesture. Returns true only when enabled, not suppressed,
    /// and a binding exists for (mode, Hold, fingers).
    bool beginHold(int fingers, PlacementMode mode, bool suppressed = false);
    GestureOutcome endHold();

    /// Cancels any active gesture cleanly. Returns CancelScrollPan if a
    /// continuous scrolling pan was in progress so the compositor reverts the
    /// live offset cleanly. Returns None otherwise.
    GestureOutcome cancel();

private:
    enum class LockedAxis {
        None,
        Horizontal,
        Vertical,
    };

    GestureAction findBinding(PlacementMode mode, GestureType type, int fingers, GestureDirection dir,
                              bool stripVertical) const noexcept;
    bool hasAnyBinding(PlacementMode mode, GestureType type, int fingers) const noexcept;
    void resetState() noexcept;

    GestureConfig m_config = defaultConfig();
    bool m_active = false;
    GestureType m_type = GestureType::Swipe;
    PlacementMode m_mode = PlacementMode::None;
    int m_fingers = 0;
    bool m_stripVertical = false;
    LockedAxis m_lockedAxis = LockedAxis::None;
    bool m_continuousPan = false;
    GestureAction m_resolvedAction = GestureAction::None;
    GestureDirection m_resolvedDirection = GestureDirection::Any;
    double m_cumX = 0.0;
    double m_cumY = 0.0;
    double m_panTotalPx = 0.0;
    double m_velocityPxPerSec = 0.0;
    bool m_thresholdCrossed = false;
    double m_pinchScale = 1.0;
};

} // namespace PhosphorEngine::TouchpadGestures
