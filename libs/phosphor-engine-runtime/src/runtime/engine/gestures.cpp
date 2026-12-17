// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRuntime/EngineRuntime.h>
#include "runtime/engine/helpers.h"

#include <PhosphorEngineRuntime/Logging.h>
#include <PhosphorEngineRuntime/OverlayService.h>
#include <PhosphorEngineRuntime/ScreenModeRouter.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/ShortcutManager.h>
#include <PhosphorEngineRuntime/UnifiedLayoutController.h>
#include <PhosphorEngineRuntime/WindowTracker.h>
#include <PhosphorEngineRuntime/WindowTrackerInternal.h>

#include <PhosphorEngine/IPlacementEngine.h>
#include <PhosphorEngine/PlacementEngineBase.h>
#include <PhosphorEngine/TouchpadGestures.h>
#include <PhosphorLayoutApi/LayoutId.h>
#include <PhosphorScrollEngine/ScrollEngine.h>
#include <PhosphorZones/AssignmentEntry.h>
#include <PhosphorZones/LayoutRegistry.h>

#include <optional>

namespace PhosphorEngineRuntime {

namespace {

using namespace PhosphorEngine::TouchpadGestures;

std::optional<NavigationDirection> toNavDirection(GestureDirection direction)
{
    switch (direction) {
    case GestureDirection::Left:
        return NavigationDirection::Left;
    case GestureDirection::Right:
        return NavigationDirection::Right;
    case GestureDirection::Up:
        return NavigationDirection::Up;
    case GestureDirection::Down:
        return NavigationDirection::Down;
    case GestureDirection::Any:
    case GestureDirection::AlongAxis:
    case GestureDirection::PerpendicularAxis:
    case GestureDirection::PinchIn:
    case GestureDirection::PinchOut:
        return std::nullopt;
    }
    return std::nullopt;
}

int signedDeltaForDirection(GestureDirection direction)
{
    switch (direction) {
    case GestureDirection::Left:
    case GestureDirection::Up:
    case GestureDirection::PinchIn:
        return -1;
    case GestureDirection::Right:
    case GestureDirection::Down:
    case GestureDirection::PinchOut:
        return 1;
    case GestureDirection::Any:
    case GestureDirection::AlongAxis:
    case GestureDirection::PerpendicularAxis:
        return 1;
    }
    return 1;
}

QString monocleContextKey(const QString& screenId, int desktop, const QString& activity)
{
    return screenId + QLatin1Char('|') + QString::number(desktop) + QLatin1Char('|') + activity;
}

} // namespace

void EngineRuntime::dispatchGestureAction(const QString& screenId, int modeInt, int actionInt, int directionInt)
{
    const auto action = static_cast<GestureAction>(actionInt);
    const auto direction = static_cast<GestureDirection>(directionInt);
    const auto requestedMode = static_cast<PlacementMode>(modeInt);
    if (action == GestureAction::None || action == GestureAction::ScrollPanStrip || !m_screenModeRouter) {
        return;
    }

    const QString targetScreen =
        !screenId.isEmpty() ? screenId : resolveCursorScreenId(m_screenManager.get(), m_windowTracker);
    if (targetScreen.isEmpty()) {
        return;
    }

    const int delta = signedDeltaForDirection(direction);
    const std::optional<NavigationDirection> navDir = toNavDirection(direction);
    const QString navDirStr = navDir ? navigationDirectionToString(*navDir) : QString();

    // Build a screen-targeted NavigationContext so multi-monitor gestures always
    // act on targetScreen rather than on whichever monitor holds keyboard focus.
    const auto buildContext = [this,
                               &targetScreen](bool placesWindow) -> std::optional<PhosphorEngine::NavigationContext> {
        PhosphorEngine::NavigationContext ctx;
        ctx.screenId = targetScreen;
        if (m_windowTracker) {
            const QString activeWin = m_windowTracker->lastActiveWindowId();
            if (!activeWin.isEmpty() && m_windowTracker->lastActiveScreenName() == targetScreen) {
                ctx.windowId = activeWin;
            }
            if (placesWindow && !ctx.windowId.isEmpty() && m_windowTracker->isInteractiveDragWindow(ctx.windowId)) {
                return std::nullopt;
            }
        }
        return ctx;
    };

    const auto engineForScreen = [this, &targetScreen]() -> PhosphorEngine::IPlacementEngine* {
        PhosphorEngine::IPlacementEngine* nav = m_screenModeRouter->engineFor(targetScreen);
        return (nav && nav->isEnabled()) ? nav : nullptr;
    };

    const auto dispatchFloat = [this, &buildContext, &engineForScreen, &targetScreen]() {
        auto* nav = engineForScreen();
        if (!nav || isFocusedContextGated(targetScreen)) {
            return;
        }
        const auto ctx = buildContext(/*placesWindow=*/true);
        if (!ctx) {
            return;
        }
        if (m_windowTracker
            && WindowTrackingInternal::onOptOutContext(*m_windowTracker, ctx->windowId, ctx->screenId)) {
            return;
        }
        nav->toggleFocusedFloat(*ctx);
    };

    // Scrolling mode actions
    if (isActionValidForMode(PlacementMode::Scroll, action)) {
        if (requestedMode != PlacementMode::Scroll && requestedMode != PlacementMode::None) {
            return;
        }
        auto* scroll = qobject_cast<PhosphorScrollEngine::ScrollEngine*>(m_scrollEngine.get());
        if (!scroll || !m_screenModeRouter->isScrollingMode(targetScreen)) {
            return;
        }
        if (isFocusedContextGatedForMode(targetScreen, PhosphorZones::AssignmentEntry::Scrolling)) {
            return;
        }
        scroll->setActiveScreenHint(targetScreen);
        switch (action) {
        case GestureAction::ScrollFocusPrevious:
            scroll->focusColumnByDelta(navDir ? delta : -1, targetScreen);
            return;
        case GestureAction::ScrollFocusNext:
            scroll->focusColumnByDelta(navDir ? delta : 1, targetScreen);
            return;
        case GestureAction::ScrollMoveColumnPrevious:
            scroll->moveColumnByDelta(navDir ? delta : -1, targetScreen);
            return;
        case GestureAction::ScrollMoveColumnNext:
            scroll->moveColumnByDelta(navDir ? delta : 1, targetScreen);
            return;
        case GestureAction::ScrollFocusWindowPrevious:
            scroll->focusWindowByCrossDelta(navDir ? delta : -1, targetScreen);
            return;
        case GestureAction::ScrollFocusWindowNext:
            scroll->focusWindowByCrossDelta(navDir ? delta : 1, targetScreen);
            return;
        case GestureAction::ScrollCycleTabs:
            scroll->cycleTab(delta, targetScreen);
            return;
        case GestureAction::ScrollConsumeOrExpel:
            scroll->consumeOrExpelWindow(delta, targetScreen);
            return;
        case GestureAction::ScrollSwapColumn:
            scroll->swapColumnByDelta(delta, targetScreen);
            return;
        case GestureAction::ScrollFocusFirst:
            scroll->focusColumnFirst(targetScreen);
            return;
        case GestureAction::ScrollFocusLast:
            scroll->focusColumnLast(targetScreen);
            return;
        case GestureAction::ScrollCycleWidthNarrower:
            scroll->cycleColumnPresetWidth(-1, targetScreen);
            return;
        case GestureAction::ScrollCycleWidthWider:
            scroll->cycleColumnPresetWidth(1, targetScreen);
            return;
        case GestureAction::ScrollToggleMaximizeColumn:
            scroll->toggleMaximizeColumn(targetScreen);
            return;
        case GestureAction::ScrollToggleFloat:
            dispatchFloat();
            return;
        default:
            return;
        }
    }

    // Autotiling mode actions
    if (isActionValidForMode(PlacementMode::Autotile, action)) {
        if (requestedMode != PlacementMode::Autotile && requestedMode != PlacementMode::None) {
            return;
        }
        if (!isAutotileScreen(targetScreen)) {
            return;
        }
        auto* nav = engineForScreen();
        switch (action) {
        case GestureAction::TileFocusDirection:
            if (nav && !navDirStr.isEmpty()) {
                if (const auto ctx = buildContext(/*placesWindow=*/false)) {
                    nav->focusInDirection(navDirStr, *ctx);
                }
            }
            return;
        case GestureAction::TileSwapDirection:
            if (nav && !navDirStr.isEmpty()
                && !isFocusedContextGatedForMode(targetScreen, PhosphorZones::AssignmentEntry::Autotile)) {
                if (const auto ctx = buildContext(/*placesWindow=*/true)) {
                    nav->swapFocusedInDirection(navDirStr, *ctx);
                }
            }
            return;
        case GestureAction::TileRotateLayout:
            if (nav && !isFocusedContextGatedForMode(targetScreen, PhosphorZones::AssignmentEntry::Autotile)) {
                if (const auto ctx = buildContext(/*placesWindow=*/false)) {
                    nav->rotateWindows(delta >= 0, *ctx);
                }
            }
            return;
        case GestureAction::TileCycleAlgorithm:
            if (!isFocusedContextGatedForMode(targetScreen, PhosphorZones::AssignmentEntry::Autotile)) {
                handleCycleLayout(targetScreen, delta >= 0);
            }
            return;
        case GestureAction::TileMoveToMaster:
            if (m_autotileEngine && m_autotileEngine->isEnabled() && m_autotileEngine->isActiveOnScreen(targetScreen)
                && !isFocusedContextGatedForMode(targetScreen, PhosphorZones::AssignmentEntry::Autotile)) {
                const auto ctx = buildContext(/*placesWindow=*/true);
                const PhosphorEngine::IPlacementState* tilingState = m_autotileEngine->stateForScreen(targetScreen);
                if (ctx && tilingState && tilingState->tiledWindowCount() > 0) {
                    m_autotileEngine->setActiveScreenHint(targetScreen);
                    m_autotileEngine->swapFocusedWithMaster();
                }
            }
            return;
        case GestureAction::TileDecreaseMasterRatio:
            if (m_autotileEngine && m_autotileEngine->isEnabled() && m_autotileEngine->isActiveOnScreen(targetScreen)
                && !isFocusedContextGatedForMode(targetScreen, PhosphorZones::AssignmentEntry::Autotile)) {
                m_autotileEngine->setActiveScreenHint(targetScreen);
                m_autotileEngine->decreaseMasterRatio(m_autotileEngine->effectiveSplitRatioStep(targetScreen));
            }
            return;
        case GestureAction::TileIncreaseMasterRatio:
            if (m_autotileEngine && m_autotileEngine->isEnabled() && m_autotileEngine->isActiveOnScreen(targetScreen)
                && !isFocusedContextGatedForMode(targetScreen, PhosphorZones::AssignmentEntry::Autotile)) {
                m_autotileEngine->setActiveScreenHint(targetScreen);
                m_autotileEngine->increaseMasterRatio(m_autotileEngine->effectiveSplitRatioStep(targetScreen));
            }
            return;
        case GestureAction::TileToggleMonocle: {
            if (!m_unifiedLayoutController || !m_layoutManager
                || isFocusedContextGatedForMode(targetScreen, PhosphorZones::AssignmentEntry::Autotile)
                || isScreenLockedForLayoutChange(targetScreen)) {
                return;
            }
            const int desktop = currentDesktopForScreen(targetScreen);
            const QString activity = currentActivity();
            const QString ctxKey = monocleContextKey(targetScreen, desktop, activity);
            const QString monocleId = PhosphorLayout::LayoutId::makeAutotileId(QStringLiteral("monocle"));
            const QString currentId = m_layoutManager->assignmentIdForScreen(targetScreen, desktop, activity);
            const bool leavingMonocle = (currentId == monocleId);
            QString targetId = monocleId;
            if (leavingMonocle) {
                const QString previous = m_preMonocleAlgorithm.value(ctxKey);
                targetId = previous.isEmpty() ? PhosphorLayout::LayoutId::makeAutotileId(QStringLiteral("master-stack"))
                                              : previous;
            }
            m_unifiedLayoutController->setCurrentScreenName(targetScreen);
            m_unifiedLayoutController->setCurrentLayoutSupport(layoutSupportForScreen(targetScreen));
            m_unifiedLayoutController->setLayoutFilter(false, true, false);
            const PhosphorZones::LayoutRegistry::LayoutSwitchScope layoutSwitch(m_layoutManager.get());
            if (m_unifiedLayoutController->applyLayoutById(targetId)) {
                if (leavingMonocle) {
                    m_preMonocleAlgorithm.remove(ctxKey);
                } else if (!currentId.isEmpty()) {
                    m_preMonocleAlgorithm.insert(ctxKey, currentId);
                }
            } else {
                updateLayoutFilter();
            }
            return;
        }
        case GestureAction::TileToggleFloat:
            dispatchFloat();
            return;
        default:
            return;
        }
    }

    // Snapping mode actions
    if (isActionValidForMode(PlacementMode::Snap, action)) {
        if (requestedMode != PlacementMode::Snap && requestedMode != PlacementMode::None) {
            return;
        }
        if (currentModeFor(targetScreen) != PhosphorZones::AssignmentEntry::Snapping) {
            return;
        }
        auto* nav = engineForScreen();
        switch (action) {
        case GestureAction::SnapFocusDirection:
            if (nav && !navDirStr.isEmpty()) {
                if (const auto ctx = buildContext(/*placesWindow=*/false)) {
                    nav->focusInDirection(navDirStr, *ctx);
                }
            }
            return;
        case GestureAction::SnapMoveDirection:
            if (nav && !navDirStr.isEmpty()
                && !isFocusedContextGatedForMode(targetScreen, PhosphorZones::AssignmentEntry::Snapping)) {
                if (const auto ctx = buildContext(/*placesWindow=*/true)) {
                    nav->moveFocusedInDirection(navDirStr, *ctx);
                }
            }
            return;
        case GestureAction::SnapSwapDirection:
            if (nav && !navDirStr.isEmpty()
                && !isFocusedContextGatedForMode(targetScreen, PhosphorZones::AssignmentEntry::Snapping)) {
                if (const auto ctx = buildContext(/*placesWindow=*/true)) {
                    nav->swapFocusedInDirection(navDirStr, *ctx);
                }
            }
            return;
        case GestureAction::SnapCycleZoneWindows:
            if (nav) {
                if (const auto ctx = buildContext(/*placesWindow=*/false)) {
                    nav->cycleFocus(delta >= 0, *ctx);
                }
            }
            return;
        case GestureAction::SnapSwitchLayout:
            if (!isFocusedContextGatedForMode(targetScreen, PhosphorZones::AssignmentEntry::Snapping)) {
                handleCycleLayout(targetScreen, delta >= 0);
            }
            return;
        case GestureAction::SnapToggleOverlay:
            if (m_settings && m_settings->snappingEnabled()
                && !isFocusedContextGatedForMode(targetScreen, PhosphorZones::AssignmentEntry::Snapping)) {
                if (m_overlayService && m_overlayService->isVisible()) {
                    hideOverlay();
                } else {
                    showOverlay();
                }
            }
            return;
        case GestureAction::SnapExpandAcrossZones:
            if (nav && !navDirStr.isEmpty()
                && !isFocusedContextGatedForMode(targetScreen, PhosphorZones::AssignmentEntry::Snapping)) {
                if (const auto ctx = buildContext(/*placesWindow=*/true)) {
                    nav->spanFocusedInDirection(navDirStr, *ctx);
                }
            }
            return;
        case GestureAction::SnapToggleFloat:
            dispatchFloat();
            return;
        default:
            return;
        }
    }
}

} // namespace PhosphorEngineRuntime
