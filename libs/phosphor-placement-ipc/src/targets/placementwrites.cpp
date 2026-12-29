// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "placementwrites.h"

#include "placementreads.h"

#include <PhosphorPlacementIpc/Names.h>

#include <PhosphorContext/ContextResolver.h>
#include <PhosphorEngine/IPlacementEngine.h>
#include <PhosphorEngine/NavigationContext.h>
#include <PhosphorEngine/WindowMetadata.h>
#include <PhosphorEngine/WindowRegistry.h>
#include <PhosphorEngineRuntime/AutotileService.h>
#include <PhosphorEngineRuntime/ControlService.h>
#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/LayoutService.h>
#include <PhosphorEngineRuntime/RuleService.h>
#include <PhosphorEngineRuntime/ScreenModeRouter.h>
#include <PhosphorEngineRuntime/ScrollingService.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/SnapService.h>
#include <PhosphorEngineRuntime/TilingService.h>
#include <PhosphorEngineRuntime/WindowTracker.h>
#include <PhosphorIdentity/WindowId.h>
#include <PhosphorIpc/IpcProtocol.h>
#include <PhosphorLayoutApi/ModeId.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorScrollEngine/ScrollEngine.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/Zone.h>

#include <QLatin1StringView>
#include <QStringList>
#include <QUuid>

#include <algorithm>
#include <utility>
#include <optional>

namespace PhosphorPlacementIpc {

using PhosphorEngine::IPlacementEngine;
using PhosphorEngineRuntime::EngineRuntime;
using PhosphorEngineRuntime::SnapService;
using PhosphorEngineRuntime::TilingService;
using PhosphorEngineRuntime::WindowTracker;

namespace {

constexpr std::initializer_list<ScreenMode> kAnyMode{};

std::unexpected<Refusal> refuse(QLatin1StringView code, const QString& message, const QString& reason = {})
{
    return std::unexpected(Refusal{QString(code), message, reason});
}

std::unexpected<Refusal> refused(const QString& message, const QString& reason)
{
    return refuse(Error::Refused, message, reason);
}

/// The user does not see the window, so an action for the focus does not choose it.
bool isMinimized(const EngineRuntime& engine, const QString& windowId)
{
    return engine.windowRegistry()->minimizedState(windowId).value_or(false);
}

/// The desktop on which the engine places the window on this screen.
int desktopOf(const EngineRuntime& engine, const QString& windowId, const QString& screen)
{
    const int shown = currentDesktop(engine, screen);
    const auto metadata = engine.windowRegistry()->metadata(PhosphorIdentity::WindowId::extractInstanceId(windowId));
    if (!metadata || metadata->virtualDesktop < 1 || metadata->isSticky.value_or(false)
        || metadata->virtualDesktops.contains(shown)) {
        return shown;
    }
    return metadata->virtualDesktop;
}

/// The zone of the layout for the window on this screen. Null when it has none, or
/// when the screen does not snap.
PhosphorZones::Zone* findZone(const EngineRuntime& engine, const QString& windowId, const QString& screen,
                              const QString& zone)
{
    const PhosphorEngineRuntime::ScreenModeRouter* const router = engine.screenModeRouter();
    if (!router || router->modeIdFor(screen) != PhosphorLayout::ModeId::Snapping) {
        return nullptr;
    }
    PhosphorZones::LayoutRegistry* const layouts = engine.layoutManager();
    PhosphorZones::Layout* const layout =
        layouts->layoutForScreen(screen, desktopOf(engine, windowId, screen), layouts->currentActivity());
    if (!layout) {
        return nullptr;
    }
    bool isNumber = false;
    const int number = zone.toInt(&isNumber);
    return isNumber ? layout->zoneByNumber(number) : layout->zoneById(QUuid::fromString(zone));
}

/// The screen and the desktop on which the snapping engine holds the window. Two of
/// them can show the same layout, so the zone alone does not tell the place.
std::pair<QString, int> snapPlaceOf(const EngineRuntime& engine, const QString& screen, const QString& windowId)
{
    const PhosphorEngineRuntime::ScreenModeRouter* const router = engine.screenModeRouter();
    IPlacementEngine* const placement = router ? router->engineFor(screen) : nullptr;
    const auto key = placement ? placement->heldKeyForWindow(windowId) : std::nullopt;
    return key ? std::pair(key->screenId, key->desktop) : std::pair(QString(), 0);
}

/// Refuses a screen that snaps, and for which the user chose no layout.
Outcome<void> checkZones(const EngineRuntime& engine, const QString& screen)
{
    PhosphorZones::LayoutRegistry* const layouts = engine.layoutManager();
    if (!layouts->layoutForScreen(screen, currentDesktop(engine, screen), layouts->currentActivity())) {
        return refused(QStringLiteral("the user turned the layout of the screen '%1' off").arg(screen),
                       QStringLiteral("no_layout"));
    }
    return {};
}

/// The order of the tiles on the desktop of the window, without the floating and
/// the minimized windows. The first one is the main tile.
QStringList tileOrder(const EngineRuntime& engine, const QString& windowId)
{
    const PhosphorEngine::PlacementEngineBase* const tiling = engine.autotileEngine();
    if (!tiling) {
        return {};
    }
    const auto key = tiling->heldKeyForWindow(windowId);
    QStringList order = key ? tiling->managedWindowOrder(*key) : QStringList();
    order.removeIf([tiling](const QString& id) {
        return !tiling->isWindowTiled(id);
    });
    return order;
}

/// The screen of the window, which the user must not drag.
Outcome<QString> screenOf(const EngineRuntime& engine, const QString& windowId)
{
    if (engine.windowTracker()->isInteractiveDragWindow(windowId)) {
        return refused(QStringLiteral("the user drags the window '%1'").arg(windowId), QStringLiteral("dragged"));
    }
    const QString screen = engine.windowTracker()->liveScreenForWindow(windowId);
    if (screen.isEmpty()) {
        return refused(QStringLiteral("the window '%1' is on no screen").arg(windowId), QStringLiteral("no_screen"));
    }
    return screen;
}

} // namespace

ActionWatch::ActionWatch(const EngineRuntime& engine)
{
    QObject::connect(engine.windowTracker(), &WindowTracker::navigationFeedback, &m_receiver,
                     [this](bool isDone, const QString&, const QString& reason) {
                         m_isFailed = !isDone;
                         m_reason = reason;
                     });
    const auto onActivated = [this](const QString& windowId) {
        m_activated = windowId;
    };
    QObject::connect(engine.windowTracker(), &WindowTracker::activateWindowRequested, &m_receiver, onActivated);
    QObject::connect(engine.tilingService(), &TilingService::focusWindowRequested, &m_receiver, onActivated);
}

Outcome<QString> findWindow(const EngineRuntime& engine, const QString& windowId)
{
    WindowTracker* const tracker = engine.windowTracker();
    const QString id = windowId == QLatin1StringView("active") ? tracker->lastActiveWindowId() : windowId;
    if (!tracker->isRegistryTracked(id)) {
        return refuse(QLatin1StringView(PhosphorIpc::ErrorCode::NoWindow),
                      QStringLiteral("no window '%1'").arg(windowId));
    }
    return tracker->canonicalWindowIdForInstance(PhosphorIdentity::WindowId::extractInstanceId(id));
}

Outcome<void> checkScreen(const EngineRuntime& engine, const QString& screen, std::initializer_list<ScreenMode> modes,
                          bool placesWindows)
{
    const PhosphorEngineRuntime::ScreenModeRouter* const router = engine.screenModeRouter();
    const QString modeId = router ? router->modeIdFor(screen) : QString();
    if (modeId.isEmpty()) {
        return refused(QStringLiteral("no placement mode is loaded for the screen '%1'").arg(screen),
                       QStringLiteral("mode_unavailable"));
    }
    const std::optional<ScreenMode> knownMode = PhosphorZones::AssignmentEntry::modeForWireString(modeId);
    const QString modeLabel = knownMode ? modeName(*knownMode) : modeId;
    if (modes.size() > 0 && (!knownMode || std::find(modes.begin(), modes.end(), *knownMode) == modes.end())) {
        return refuse(Error::WrongMode, QStringLiteral("the mode of the screen '%1' is %2").arg(screen, modeLabel));
    }
    IPlacementEngine* const placement = router->engineFor(screen);
    if (!placement) {
        return refused(QStringLiteral("the placement mode '%1' is not loaded").arg(modeId),
                       QStringLiteral("mode_unavailable"));
    }
    // A screen that tiles can have no algorithm. No engine has it then, and the tiling
    // engine is not enabled when it has no screen.
    if (!placement->isActiveOnScreen(screen)) {
        return refused(QStringLiteral("the user turned the layout of the screen '%1' off").arg(screen),
                       QStringLiteral("no_layout"));
    }
    if (!placement->isEnabled()) {
        return refuse(Error::WrongMode, QStringLiteral("the user turned %1 off").arg(modeLabel));
    }
    const PhosphorContext::ContextResolver* const contexts = engine.contextResolver();
    if (placesWindows && contexts && contexts->isDisabled(contexts->handleFor(screen))) {
        return refused(QStringLiteral("the user turned placement off for the desktop on '%1'").arg(screen),
                       QStringLiteral("context_disabled"));
    }
    return {};
}

Outcome<QString> checkWindow(const EngineRuntime& engine, const QString& windowId,
                             std::initializer_list<ScreenMode> modes)
{
    const auto screen = screenOf(engine, windowId);
    if (!screen) {
        return screen;
    }
    return checkScreen(engine, *screen, modes).transform([&screen] {
        return *screen;
    });
}

Outcome<void> setFloating(const EngineRuntime& engine, const QString& windowId, bool floating)
{
    WindowTracker* const tracker = engine.windowTracker();
    if (const auto screen = checkWindow(engine, windowId, kAnyMode); !screen) {
        return std::unexpected(screen.error());
    }
    if (tracker->isWindowFloating(windowId) == floating) {
        return {};
    }
    const ActionWatch watch(engine);
    // The name tells the engine that the caller is not the compositor.
    tracker->setWindowFloating(windowId, floating, QStringLiteral("phosphor-ipc"));
    if (tracker->isWindowFloating(windowId) != floating) {
        return refused(floating ? QStringLiteral("the window '%1' cannot float").arg(windowId)
                                : QStringLiteral("the window '%1' has no place to go back to").arg(windowId),
                       watch.reason());
    }
    return {};
}

Outcome<void> moveToZone(const EngineRuntime& engine, const QString& windowId, const QString& zone,
                         const QString& screen)
{
    // The window can leave a screen on which the user turned placement off. It can also be past all screens.
    const auto live = screenOf(engine, windowId);
    if (!live && (screen.isEmpty() || engine.windowTracker()->isInteractiveDragWindow(windowId))) {
        return std::unexpected(live.error());
    }
    QString target = screen.isEmpty() ? *live : screen;
    const PhosphorZones::Zone* found = findZone(engine, windowId, target, zone);
    if (!found && screen.isEmpty() && !QUuid::fromString(zone).isNull()) {
        // The ID also tells the screen.
        const QStringList screens = engine.screenManager()->effectiveScreenIds();
        const auto it = std::find_if(screens.cbegin(), screens.cend(), [&](const QString& id) {
            return findZone(engine, windowId, id, zone);
        });
        if (it != screens.cend()) {
            target = *it;
            found = findZone(engine, windowId, target, zone);
        }
    }
    if (const auto allowed = checkScreen(engine, target, {ScreenMode::Snapping}); !allowed) {
        return allowed;
    }
    if (!found) {
        return refuse(Error::NoZone, QStringLiteral("no zone '%1' on the screen '%2'").arg(zone, target));
    }
    const QString id = found->id().toString();
    if (!engine.snapService()) {
        return refused(QStringLiteral("snapping mode is not loaded"), QStringLiteral("mode_unavailable"));
    }
    const ActionWatch watch(engine);
    engine.snapService()->moveWindowToZoneOnScreen(windowId, id, target);
    if (engine.windowTracker()->getMultiZoneForWindow(windowId) != QStringList{id}
        || snapPlaceOf(engine, target, windowId).first != target) {
        return refused(QStringLiteral("the window '%1' cannot go into the zone").arg(windowId), watch.reason());
    }
    return {};
}

Outcome<void> swapWindows(const EngineRuntime& engine, const QString& windowId, const QString& otherWindowId)
{
    const auto screen = checkWindow(engine, windowId, {ScreenMode::Snapping, ScreenMode::Autotile});
    if (!screen) {
        return std::unexpected(screen.error());
    }
    const ScreenMode mode = engine.screenModeRouter()->modeFor(*screen);
    if (const auto other = checkWindow(engine, otherWindowId, {mode}); !other) {
        return std::unexpected(other.error());
    }
    const auto notSwapped = [&] {
        return refused(QStringLiteral("the windows '%1' and '%2' cannot change places").arg(windowId, otherWindowId),
                       QStringLiteral("not_swapped"));
    };
    if (mode == ScreenMode::Autotile) {
        if (!engine.autotileService()) {
            return notSwapped();
        }
        QStringList expected = tileOrder(engine, windowId);
        const qsizetype from = expected.indexOf(windowId);
        const qsizetype to = expected.indexOf(otherWindowId);
        if (from < 0 || to < 0) {
            return refused(QStringLiteral("the windows '%1' and '%2' are not both tiles of one screen")
                               .arg(windowId, otherWindowId),
                           QStringLiteral("not_tiled"));
        }
        expected.swapItemsAt(from, to);
        engine.autotileService()->swapWindows(windowId, otherWindowId);
        if (tileOrder(engine, windowId) != expected) {
            return notSwapped();
        }
        return {};
    }
    WindowTracker* const tracker = engine.windowTracker();
    const QStringList zones = tracker->getMultiZoneForWindow(windowId);
    const QStringList otherZones = tracker->getMultiZoneForWindow(otherWindowId);
    const auto place = snapPlaceOf(engine, *screen, windowId);
    const auto otherPlace = snapPlaceOf(engine, *screen, otherWindowId);
    if (!engine.snapService()) {
        return notSwapped();
    }
    engine.snapService()->swapWindowsById(windowId, otherWindowId);
    if (zones.isEmpty() || otherZones.isEmpty() || tracker->getMultiZoneForWindow(windowId) != otherZones
        || tracker->getMultiZoneForWindow(otherWindowId) != zones
        || snapPlaceOf(engine, *screen, windowId) != otherPlace
        || snapPlaceOf(engine, *screen, otherWindowId) != place) {
        return notSwapped();
    }
    return {};
}

Outcome<void> restoreFocusedSize(const EngineRuntime& engine)
{
    const auto window = findWindow(engine, QStringLiteral("active"));
    if (!window) {
        return std::unexpected(window.error());
    }
    const auto screen = checkWindow(engine, *window, kAnyMode);
    if (!screen) {
        return std::unexpected(screen.error());
    }
    WindowTracker* const tracker = engine.windowTracker();
    const bool wasFloating = tracker->isWindowFloating(*window);
    const PhosphorEngineRuntime::ScreenModeRouter* const router = engine.screenModeRouter();
    IPlacementEngine* const placement = router ? router->engineFor(*screen) : nullptr;
    if (!placement) {
        return refused(QStringLiteral("no placement mode is loaded for the screen '%1'").arg(*screen),
                       QStringLiteral("mode_unavailable"));
    }
    const ActionWatch watch(engine);
    placement->restoreFocusedWindow({.windowId = *window, .screenId = *screen});
    if (watch.isFailed() || tracker->isWindowFloating(*window) == wasFloating) {
        return refused(QStringLiteral("the window '%1' has no size to go back to").arg(*window), watch.reason());
    }
    return {};
}

Outcome<void> promoteWindow(const EngineRuntime& engine, const QString& windowId)
{
    if (const auto screen = checkWindow(engine, windowId, {ScreenMode::Autotile}); !screen) {
        return std::unexpected(screen.error());
    }
    if (!engine.autotileService()) {
        return refused(QStringLiteral("autotile mode is not loaded"), QStringLiteral("mode_unavailable"));
    }
    engine.autotileService()->promoteToMaster(windowId);
    if (tileOrder(engine, windowId).value(0) != windowId) {
        return refused(QStringLiteral("the window '%1' is not a tile").arg(windowId), QStringLiteral("not_tiled"));
    }
    return {};
}

Outcome<QString> focusInDirection(const EngineRuntime& engine, const QString& direction, const QString& screen)
{
    if (const auto allowed = checkScreen(engine, screen, kAnyMode, false); !allowed) {
        return std::unexpected(allowed.error());
    }
    WindowTracker* const tracker = engine.windowTracker();
    const PhosphorEngineRuntime::ScreenModeRouter* const router = engine.screenModeRouter();
    IPlacementEngine* const placement = router ? router->engineFor(screen) : nullptr;
    if (!placement) {
        return refused(QStringLiteral("no placement mode is loaded for the screen '%1'").arg(screen),
                       QStringLiteral("mode_unavailable"));
    }
    const auto active = findWindow(engine, QStringLiteral("active"));
    const auto noTarget = [&](const QString& reason) {
        return refuse(Error::NoTarget, QStringLiteral("no window '%1' on the screen '%2'").arg(direction, screen),
                      reason);
    };
    const ActionWatch watch(engine);
    if (!active || tracker->liveScreenForWindow(*active) != screen) {
        // The focus comes from another screen, so no window here has a neighbor.
        QString entry = engine.tilingService()->managedFocusedWindow(screen);
        if (entry.isEmpty() || isMinimized(engine, entry)) {
            entry.clear();
            for (const WindowInfo& window : readWindows(engine, screen, currentDesktop(engine, screen))) {
                if (!isMinimized(engine, window.windowId)) {
                    entry = window.windowId;
                    break;
                }
            }
        }
        tracker->activateWindow(entry);
    } else if (direction == QLatin1StringView("next") || direction == QLatin1StringView("previous")) {
        placement->cycleFocus(direction == QLatin1StringView("next"), {.windowId = *active, .screenId = screen});
    } else {
        placement->focusInDirection(direction, {.windowId = *active, .screenId = screen});
    }
    if (watch.isFailed() || watch.activated().isEmpty()) {
        return noTarget(watch.reason());
    }
    return watch.activated();
}

Outcome<void> resizeStep(const EngineRuntime& engine, const QString& windowId, PhosphorEngine::ResizeEdges edges,
                         const QPoint& delta)
{
    const auto screen = checkWindow(engine, windowId, kAnyMode);
    if (!screen) {
        return std::unexpected(screen.error());
    }
    const ActionWatch watch(engine);
    if (!engine.windowTracker()->resizeWindowInteractiveStep(windowId, edges, delta, *screen)) {
        return refused(QStringLiteral("the window '%1' cannot have another size there").arg(windowId), watch.reason());
    }
    return {};
}

Outcome<void> snapAllWindows(const EngineRuntime& engine, const QString& screen)
{
    const auto allowed = checkScreen(engine, screen, {ScreenMode::Snapping}).and_then([&] {
        return checkZones(engine, screen);
    });
    if (!allowed) {
        return allowed;
    }
    if (!engine.snapService()) {
        return refused(QStringLiteral("snapping mode is not loaded"), QStringLiteral("mode_unavailable"));
    }
    const ActionWatch watch(engine);
    engine.snapService()->snapAllWindows(screen);
    if (watch.isFailed() && watch.reason() != QLatin1StringView("no_unsnapped_windows")) {
        return refused(QStringLiteral("no zone of the screen '%1' is empty").arg(screen), watch.reason());
    }
    return {};
}

Outcome<void> resnapWindows(const EngineRuntime& engine, const QString& screen)
{
    // A screen without a window in a zone is not a failure.
    return checkScreen(engine, screen, {ScreenMode::Snapping})
        .and_then([&] {
            return checkZones(engine, screen);
        })
        .and_then([&]() -> Outcome<void> {
            if (!engine.snapService()) {
                return refused(QStringLiteral("snapping mode is not loaded"), QStringLiteral("mode_unavailable"));
            }
            engine.snapService()->resnapCurrentAssignments(screen);
            return {};
        });
}

Outcome<void> retileWindows(const EngineRuntime& engine, const QString& screen)
{
    const PhosphorEngineRuntime::ScreenModeRouter* const router = engine.screenModeRouter();
    const QString modeId = router ? router->modeIdFor(screen) : QString();
    if (modeId.isEmpty()) {
        return refused(QStringLiteral("no placement mode is loaded for the screen '%1'").arg(screen),
                       QStringLiteral("mode_unavailable"));
    }
    if (modeId == PhosphorLayout::ModeId::Snapping) {
        return refuse(Error::WrongMode,
                      QStringLiteral("the mode of the screen '%1' is %2").arg(screen, modeName(ScreenMode::Snapping)));
    }
    IPlacementEngine* const placement = router->engineFor(screen);
    if (!placement) {
        return refused(QStringLiteral("the placement mode '%1' is not loaded").arg(modeId),
                       QStringLiteral("mode_unavailable"));
    }
    if (!placement->isActiveOnScreen(screen)) {
        return refused(QStringLiteral("the user turned the layout of the screen '%1' off").arg(screen),
                       QStringLiteral("no_layout"));
    }
    if (!placement->isEnabled()) {
        const std::optional<ScreenMode> knownMode = PhosphorZones::AssignmentEntry::modeForWireString(modeId);
        const QString label = knownMode ? modeName(*knownMode) : modeId;
        return refuse(Error::WrongMode, QStringLiteral("the user turned %1 off").arg(label));
    }
    const PhosphorContext::ContextResolver* const contexts = engine.contextResolver();
    if (contexts && contexts->isDisabled(contexts->handleFor(screen))) {
        return refused(QStringLiteral("the user turned placement off for the desktop on '%1'").arg(screen),
                       QStringLiteral("context_disabled"));
    }
    engine.tilingService()->retile(screen);
    return {};
}

bool isModeOn(const EngineRuntime& engine, const QString& screen, ScreenMode mode)
{
    const PhosphorContext::ContextResolver* const contexts = engine.contextResolver();
    return engine.modeEnabled(mode) && (!contexts || !contexts->isDisabled(contexts->handleForMode(screen, mode)));
}

Refusal refusalOf(const EngineRuntime& engine, PhosphorEngineRuntime::LayoutService::ModeChoiceFault fault,
                  const QString& message)
{
    using PhosphorEngineRuntime::LayoutService;
    const bool isNotSaved = fault == LayoutService::ModeChoiceFault::NotSaved;
    return {.code = isNotSaved ? QString::fromLatin1(PhosphorIpc::ErrorCode::WriteFailed) : QString(Error::Refused),
            .message = isNotSaved ? notWritten(engine.ruleService()->fileInUse(), message) : message,
            .reason = LayoutService::modeChoiceFaultName(fault)};
}

Outcome<ScreenMode> toggleTiling(const EngineRuntime& engine, const QString& screen)
{
    using PhosphorEngineRuntime::LayoutService;
    const PhosphorEngineRuntime::ScreenModeRouter* const router = engine.screenModeRouter();
    const QString modeId = router ? router->modeIdFor(screen) : QString();
    if (modeId.isEmpty()) {
        return refused(QStringLiteral("no placement mode is loaded for the screen '%1'").arg(screen),
                       QStringLiteral("mode_unavailable"));
    }
    const std::optional<ScreenMode> knownMode = PhosphorZones::AssignmentEntry::modeForWireString(modeId);
    if (!knownMode) {
        return refuse(Error::WrongMode, QStringLiteral("the mode of the screen '%1' is %2").arg(screen, modeId));
    }
    const ScreenMode target = *knownMode == ScreenMode::Autotile ? ScreenMode::Snapping : ScreenMode::Autotile;
    const auto toggled = engine.controlService()->toggleAutotileForScreen(screen);
    if (toggled && router->modeFor(screen) == target) {
        return target;
    }
    // Without an algorithm, the assignment has the mode tiling, but nothing tiles.
    switch (toggled.error_or(LayoutService::ModeChoiceFault::NoLayout)) {
    case LayoutService::ModeChoiceFault::ModeOff:
        return refused(QStringLiteral("the user turned the other mode of '%1' off").arg(screen),
                       QStringLiteral("mode_disabled"));
    case LayoutService::ModeChoiceFault::NoLayout:
        return refused(QStringLiteral("the screen '%1' has no layout for the other mode").arg(screen),
                       QStringLiteral("no_layout"));
    case LayoutService::ModeChoiceFault::NotSaved:
    case LayoutService::ModeChoiceFault::WrongValue:
    case LayoutService::ModeChoiceFault::ScreenOff:
    case LayoutService::ModeChoiceFault::ActivityOff:
    case LayoutService::ModeChoiceFault::ModeRule:
        break;
    }
    return std::unexpected(
        refusalOf(engine, toggled.error(), QStringLiteral("the screen '%1' cannot have the other mode").arg(screen)));
}

namespace {

PhosphorScrollEngine::ScrollStripModel stripOf(const EngineRuntime& engine, const QString& screen)
{
    const auto* const scroll = qobject_cast<const PhosphorScrollEngine::ScrollEngine*>(engine.scrollEngine());
    return scroll ? scroll->stripModelForScreen(screen) : PhosphorScrollEngine::ScrollStripModel();
}

Outcome<void> checkColumn(const EngineRuntime& engine, int column, const QString& screen)
{
    if (const auto allowed = checkScreen(engine, screen, {ScreenMode::Scrolling}); !allowed) {
        return allowed;
    }
    if (column < 0 || column >= stripOf(engine, screen).columns.size()) {
        return refuse(Error::NoColumn, QStringLiteral("no column %1 on the screen '%2'").arg(column).arg(screen));
    }
    return {};
}

/// Does @p action with the screen of the window, which has to scroll.
template<typename Action>
Outcome<void> changeColumn(const EngineRuntime& engine, const QString& windowId, Action action)
{
    const auto screen = checkWindow(engine, windowId, {ScreenMode::Scrolling});
    if (!screen) {
        return std::unexpected(screen.error());
    }
    if (!engine.scrollingService()) {
        return refused(QStringLiteral("scrolling mode is not loaded"), QStringLiteral("mode_unavailable"));
    }
    if (!action(*screen)) {
        return refused(QStringLiteral("the strip does not do that with the column of the window '%1'").arg(windowId),
                       QStringLiteral("not_changed"));
    }
    return {};
}

template<typename Action>
Outcome<void> moveView(const EngineRuntime& engine, const QString& screen, Action action)
{
    if (const auto allowed = checkScreen(engine, screen, {ScreenMode::Scrolling}); !allowed) {
        return allowed;
    }
    if (!engine.scrollingService()) {
        return refused(QStringLiteral("scrolling mode is not loaded"), QStringLiteral("mode_unavailable"));
    }
    const int before = stripOf(engine, screen).viewOffsetPx;
    const ActionWatch watch(engine);
    action();
    if (stripOf(engine, screen).viewOffsetPx == before) {
        return refuse(Error::NoTarget, QStringLiteral("the strip of '%1' has nothing more there").arg(screen),
                      watch.reason());
    }
    return {};
}

} // namespace

Outcome<void> focusColumn(const EngineRuntime& engine, int column, const QString& screen)
{
    if (const auto known = checkColumn(engine, column, screen); !known) {
        return known;
    }
    const auto strip = stripOf(engine, screen);
    if (strip.activeColumn == column) {
        // The focus can be on another screen, or on a floating window.
        const PhosphorScrollEngine::ScrollStripModelColumn& active = strip.columns.at(column);
        const QString window = active.tiles.value(active.activeTile).windowId;
        if (!isMinimized(engine, window)) {
            engine.windowTracker()->activateWindow(window);
            return {};
        }
    }
    if (!engine.scrollingService()) {
        return refused(QStringLiteral("scrolling mode is not loaded"), QStringLiteral("mode_unavailable"));
    }
    const ActionWatch watch(engine);
    engine.scrollingService()->focusColumnAt(screen, column);
    if (watch.isFailed() || stripOf(engine, screen).activeColumn != column) {
        return refused(QStringLiteral("the column %1 cannot have the focus").arg(column), watch.reason());
    }
    return {};
}

Outcome<StripPlace> focusNextColumn(const EngineRuntime& engine, int delta, const QString& screen)
{
    if (const auto allowed = checkScreen(engine, screen, {ScreenMode::Scrolling}); !allowed) {
        return std::unexpected(allowed.error());
    }
    const int before = stripOf(engine, screen).activeColumn;
    if (!engine.scrollingService()) {
        return refused(QStringLiteral("scrolling mode is not loaded"), QStringLiteral("mode_unavailable"));
    }
    const ActionWatch watch(engine);
    engine.scrollingService()->focusColumn(screen, delta);
    if (const int now = stripOf(engine, screen).activeColumn; now != before) {
        return StripPlace{screen, now};
    }
    const QString other =
        watch.activated().isEmpty() ? QString() : engine.windowTracker()->liveScreenForWindow(watch.activated());
    if (watch.isFailed() || other.isEmpty() || other == screen) {
        return refuse(Error::NoTarget, QStringLiteral("no other column there on the screen '%1'").arg(screen),
                      watch.reason());
    }
    const bool isStrip =
        engine.screenModeRouter() && engine.screenModeRouter()->modeIdFor(other) == PhosphorLayout::ModeId::Scrolling;
    return StripPlace{other, isStrip ? stripOf(engine, other).activeColumn : -1};
}

Outcome<void> moveColumn(const EngineRuntime& engine, int from, int to, const QString& screen)
{
    for (const int column : {from, to}) {
        if (const auto known = checkColumn(engine, column, screen); !known) {
            return known;
        }
    }
    if (from == to) {
        return {};
    }
    if (!engine.scrollingService()) {
        return refused(QStringLiteral("scrolling mode is not loaded"), QStringLiteral("mode_unavailable"));
    }
    const ActionWatch watch(engine);
    engine.scrollingService()->moveColumnTo(screen, from, to);
    if (watch.isFailed()) {
        return refused(QStringLiteral("the column %1 cannot go there").arg(from), watch.reason());
    }
    return {};
}

Outcome<void> moveToTab(const EngineRuntime& engine, const QString& windowId, int column)
{
    const auto screen = checkWindow(engine, windowId, {ScreenMode::Scrolling});
    if (!screen) {
        return std::unexpected(screen.error());
    }
    return checkColumn(engine, column, *screen).and_then([&] {
        return changeColumn(engine, windowId, [&](const QString& id) {
            return engine.scrollingService()
                && engine.scrollingService()->moveWindowToColumnAsTab(id, windowId, column);
        });
    });
}

Outcome<void> scrollStrip(const EngineRuntime& engine, int delta, const QString& screen)
{
    return moveView(engine, screen, [&] {
        if (engine.scrollingService()) {
            engine.scrollingService()->scrollView(screen, delta);
        }
    });
}

Outcome<void> scrollStripBy(const EngineRuntime& engine, int pixels, const QString& screen)
{
    return moveView(engine, screen, [&] {
        if (engine.scrollingService()) {
            engine.scrollingService()->scrollViewByPx(screen, pixels);
        }
    });
}

Outcome<void> toggleMaximizeToEdges(const EngineRuntime& engine, const QString& windowId)
{
    return changeColumn(engine, windowId, [&](const QString& screen) {
        return engine.scrollingService() && engine.scrollingService()->toggleMaximizeToEdges(screen, windowId);
    });
}

Outcome<void> toggleMaximizeColumn(const EngineRuntime& engine, const QString& windowId)
{
    return changeColumn(engine, windowId, [&](const QString& screen) {
        return engine.scrollingService() && engine.scrollingService()->toggleMaximizeColumn(screen, windowId);
    });
}

Outcome<void> linkColumn(const EngineRuntime& engine, const QString& windowId, int delta)
{
    return changeColumn(engine, windowId, [&](const QString&) {
        return engine.scrollingService() && engine.scrollingService()->linkColumn(windowId, delta);
    });
}

Outcome<void> unlinkColumn(const EngineRuntime& engine, const QString& windowId)
{
    return changeColumn(engine, windowId, [&](const QString&) {
        return engine.scrollingService() && engine.scrollingService()->unlinkColumn(windowId);
    });
}

} // namespace PhosphorPlacementIpc
