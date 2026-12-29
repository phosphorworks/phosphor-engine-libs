// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRuntime/EngineRuntime.h>
#include "runtime/engine/helpers.h"
#include "runtime/engine/macros.h"
#include <PhosphorEngineRuntime/OverlayService.h>
#include <PhosphorEngineRuntime/UnifiedLayoutController.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorContext/ContextResolver.h>
#include <PhosphorEngine/IPlacementEngine.h>
#include <PhosphorScrollEngine/ScrollEngine.h>
#include <PhosphorSnapEngine/SnapEngine.h>
#include <PhosphorEngineRuntime/Constants.h>
#include <PhosphorEngineRuntime/Logging.h>
#include <PhosphorEngineRuntime/ScreenModeRouter.h>
#include <PhosphorEngineRuntime/Utils.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorScreens/Swapper.h>
#include <PhosphorWorkspaces/VirtualDesktopManager.h>
#include <PhosphorEngineRuntime/SnapService.h>
#include <PhosphorEngineRuntime/WindowTrackerInternal.h>
#include <PhosphorEngineRuntime/WindowTracker.h>
#include <PhosphorIdentity/VirtualScreenId.h>
#include <PhosphorEngine/PlacementEngineBase.h>
#include <PhosphorTiles/AlgorithmRegistry.h>
#include <QScreen>

namespace PhosphorEngineRuntime {

// ═══════════════════════════════════════════════════════════════════════════════
// Local helper: mode check with nullptr-safe fallback. Every daemon
// navigation handler routes through this so the autotile-vs-snap branch
// is expressed as "does the router say autotile?" rather than inspecting
// the engine pointer directly.
bool EngineRuntime::isAutotileScreen(const QString& screenId) const
{
    if (m_screenModeRouter) {
        return m_screenModeRouter->isAutotileMode(screenId);
    }
    const auto* tileEngine = autotileEngine();
    return tileEngine && tileEngine->isActiveOnScreen(screenId);
}

QString EngineRuntime::currentModeIdFor(const QString& screenId) const
{
    if (m_screenModeRouter) {
        return m_screenModeRouter->modeIdFor(screenId);
    }
    return m_modeRegistry ? m_modeRegistry->fallbackModeId() : QString();
}

PhosphorZones::AssignmentEntry::Mode EngineRuntime::currentModeFor(const QString& screenId) const
{
    if (m_screenModeRouter) {
        return m_screenModeRouter->modeFor(screenId);
    }
    return PhosphorZones::AssignmentEntry::Snapping;
}

PhosphorEngine::IPlacementEngine::LayoutSupport EngineRuntime::layoutSupportForScreen(const QString& screenId) const
{
    if (m_screenModeRouter) {
        if (const auto* engine = m_screenModeRouter->engineFor(screenId)) {
            return engine->layoutSupport();
        }
        return PhosphorEngine::IPlacementEngine::LayoutSupport::None;
    }
    return PhosphorEngine::IPlacementEngine::LayoutSupport::Placement;
}

bool EngineRuntime::dragInsertSelectorForScreen(const QString& screenId) const
{
    if (m_screenModeRouter) {
        if (const auto* engine = m_screenModeRouter->engineFor(screenId)) {
            return engine->providesDragInsertSelector();
        }
    }
    // Null-router shutdown window only (see layoutSupportForScreen above).
    // False is the safe default: the drag popup falls back to zone-layout
    // semantics rather than offering strip targets no engine will commit.
    return false;
}

// ═══════════════════════════════════════════════════════════════════════════════
// Navigation handlers — single code path per operation, dispatched through
// ScreenModeRouter::engineFor() so there's no mode-branching in the daemon
// itself. Each handler resolves the target screen, looks up the engine's
// IPlacementEngine, and forwards the user-intent call. Autotile
// vs. snap-specific behavior lives inside each engine's override.
// ═══════════════════════════════════════════════════════════════════════════════

// A placement verb on the window being dragged would commit a zone or a slot
// the drop then overrides (F773). Refused silently, like every other shortcut
// refusal.
static bool refusesDraggedWindow(WindowTracker* wta, const QString& windowId, const char* shortcutName)
{
    if (!wta || !wta->isInteractiveDragWindow(windowId)) {
        return false;
    }
    qCInfo(lcDaemon) << shortcutName << "shortcut: ignored," << windowId << "is being dragged";
    return true;
}

// A float verb on the focused window where it sits on the tiling opt-out
// ("autotile:none"), which no engine owns a float on. Refused silently.
static bool focusedOnOptOut(WindowTracker* wta, const PhosphorEngine::NavigationContext& ctx, const char* shortcutName)
{
    if (!wta || !WindowTrackingInternal::onOptOutContext(*wta, ctx.windowId, ctx.screenId)) {
        return false;
    }
    qCInfo(lcDaemon) << shortcutName << "shortcut: ignored," << ctx.windowId << "is on the tiling opt-out"
                     << ctx.screenId;
    return true;
}

// Local helper: build the navigation context for a shortcut handler.
// Resolves the active screen and active window from WTA's compositor-layer
// shadow, then fetches the IPlacementEngine for that screen from the
// router. Returns nullptr if either step fails. Centralizes the "no screen
// info" early return and the context population so individual handlers
// stay short and all shortcut dispatches use the same resolution logic.
// @p placesFocusedWindow: the verb places the focused window, so it is refused
// for the window being dragged.
static PhosphorEngine::IPlacementEngine* navigatorForShortcut(ScreenModeRouter* router, WindowTracker* wta,
                                                              PhosphorScreens::ScreenManager* screenManager,
                                                              PhosphorEngine::NavigationContext& outCtx,
                                                              const char* shortcutName,
                                                              bool placesFocusedWindow = false)
{
    outCtx.screenId = resolveShortcutScreenId(screenManager, wta);
    if (outCtx.screenId.isEmpty()) {
        qCDebug(lcDaemon) << shortcutName << "shortcut: no screen info";
        return nullptr;
    }
    if (wta) {
        outCtx.windowId = wta->lastActiveWindowId();
    }
    if (placesFocusedWindow && refusesDraggedWindow(wta, outCtx.windowId, shortcutName)) {
        return nullptr;
    }
    if (!router) {
        return nullptr;
    }
    PhosphorEngine::IPlacementEngine* nav = router->engineFor(outCtx.screenId);
    // Global feature-toggle gate. engineFor() routes purely on the screen's
    // layout mode; it does not consult whether that mode's master toggle is
    // on. isEnabled() reports the effective on/off state per engine
    // (SnapEngine → snappingEnabled, AutotileEngine → any-screen autotiling,
    // ScrollEngine → any scrolling screen exists, a set-membership fact
    // rather than a user toggle), so one check here suppresses every
    // mode shortcut whose feature is globally disabled — for snap and
    // autotile the keyboard-nav counterpart of the auto-snap-on-open
    // kill-switch in SnapEngine::resolveWindowRestore. A screen the router
    // resolves to scrolling is necessarily in the scroll engine's set, so
    // the gate can never wrongly refuse a scrolling shortcut.
    if (nav && !nav->isEnabled()) {
        qCDebug(lcDaemon) << shortcutName << "shortcut: ignored — engine disabled for screen" << outCtx.screenId;
        return nullptr;
    }
    return nav;
}

// Local helper: per-context disable cascade gate for navigation shortcuts
// that commit window-geometry side effects on the focused screen.
//
// Returns true when the handler should silently no-op (resolver null
// during the daemon's shutdown window, or the focused (monitor, desktop,
// activity) is on the user's disable list). Mirrors the inline check
// every gated handler used to carry. Centralizing it makes the bug class
// from discussion #461 — "shortcut still fires on a disabled context" —
// a single line per handler to opt into.
//
// Handlers that only manipulate focus (handleFocus / handleCycle) do NOT
// use this gate because focus changes are not a geometry side effect and
// the user expects them to keep working on a "disabled" context.
bool EngineRuntime::isFocusedContextGated(const QString& screenId) const
{
    return !m_contextResolver || m_contextResolver->isDisabled(m_contextResolver->handleFor(screenId));
}

bool EngineRuntime::isFocusedContextGatedForMode(const QString& screenId,
                                                 PhosphorZones::AssignmentEntry::Mode mode) const
{
    return !m_contextResolver || m_contextResolver->isDisabled(m_contextResolver->handleForMode(screenId, mode));
}

void EngineRuntime::handleRotate(bool clockwise)
{
    if (m_rotateDebounce.isValid() && m_rotateDebounce.elapsed() < kShortcutDebounceMs) {
        return;
    }

    NavigationContext ctx;
    if (auto* nav =
            navigatorForShortcut(m_screenModeRouter.get(), m_windowTracker, m_screenManager.get(), ctx, "Rotate")) {
        if (isFocusedContextGated(ctx.screenId)) {
            return;
        }
        // Restart only on actual dispatch so a guard-rejected press doesn't
        // consume the window and swallow a valid press that follows within
        // it. Matches handleSpan.
        m_rotateDebounce.restart();
        nav->rotateWindows(clockwise, ctx);
    }
}

void EngineRuntime::handleFloat()
{
    // Debounce keyboard auto-repeat — float toggling kicks unsnap →
    // float → resnap on un-float, each of which is a real geometry
    // commit. Mirrors the rotate handler's pile-up guard.
    if (m_floatDebounce.isValid() && m_floatDebounce.elapsed() < kShortcutDebounceMs) {
        return;
    }

    // Float toggles the active window regardless of which screen it's on.
    // The navigatorForShortcut helper pulls both windowId and screenId
    // from the WTA shadow, so the engine call is fully resolved without
    // reaching back into WTA state.
    NavigationContext ctx;
    if (auto* nav = navigatorForShortcut(m_screenModeRouter.get(), m_windowTracker, m_screenManager.get(), ctx, "Float",
                                         true)) {
        // Honor the per-context disable lists, same as handleSnap. Un-floating
        // a window re-runs commitSnap; without this gate that re-snaps the
        // window on a monitor / desktop / activity the user disabled
        // (discussion #461 — observed re-snapping on a disabled desktop).
        if (isFocusedContextGated(ctx.screenId)) {
            return;
        }
        // No engine owns a float on the tiling opt-out (user decision
        // autotile_none_float_owner), so the shortcut does nothing there. The
        // router hands it the autotile engine, which runs nothing there and
        // would only report the window untracked.
        if (focusedOnOptOut(m_windowTracker, ctx, "Float")) {
            return;
        }
        // Restart only on actual dispatch — see handleSpan.
        m_floatDebounce.restart();
        // Dispatch log: performToggleFloat's "now floating" line is emitted
        // for shortcut and engine paths alike, so without this line a user
        // Meta+F is indistinguishable in the journal from an engine float.
        qCInfo(lcDaemon) << "handleFloat: toggling float for focused window" << ctx.windowId << "screen"
                         << ctx.screenId;
        nav->toggleFocusedFloat(ctx);
    }
}

void EngineRuntime::handleMove(NavigationDirection direction)
{
    NavigationContext ctx;
    auto* nav =
        navigatorForShortcut(m_screenModeRouter.get(), m_windowTracker, m_screenManager.get(), ctx, "Move", true);
    if (!nav) {
        return;
    }
    const QString dirStr = navigationDirectionToString(direction);
    if (dirStr.isEmpty()) {
        qCWarning(lcDaemon) << "Unknown move navigation direction:" << static_cast<int>(direction);
        return;
    }
    if (isFocusedContextGated(ctx.screenId)) {
        return;
    }
    nav->moveFocusedInDirection(dirStr, ctx);
}

void EngineRuntime::handleSpan(NavigationDirection direction)
{
    // Thin keyboard auto-repeat to one span step per debounce window.
    // Unlike move, span is not monotonic: once the grow direction hits the
    // layout boundary the same keypress shrinks the opposite edge, so
    // unthrottled repeat would grow to the edge and collapse the span at
    // full repeat rate. Full prevention would need press/repeat
    // discrimination the shortcut backend doesn't expose; the window slows
    // the walk enough for the user to release the key.
    //
    // One timer covers all four directions, so a deliberate reversal inside
    // the window (grow right, then grow left within kShortcutDebounceMs) is
    // dropped too. That is accepted: the reversal corrects a press whose
    // result the user has not seen yet, and per-direction timers would let
    // auto-repeat on one arrow chain past a boundary flip while the opposite
    // arrow was still settling. m_virtualScreenDebounce reasons about
    // alternation differently because its two ops are not each other's
    // inverse.
    if (m_spanDebounce.isValid() && m_spanDebounce.elapsed() < kShortcutDebounceMs) {
        return;
    }

    NavigationContext ctx;
    auto* nav =
        navigatorForShortcut(m_screenModeRouter.get(), m_windowTracker, m_screenManager.get(), ctx, "Span", true);
    if (!nav) {
        return;
    }
    const QString dirStr = navigationDirectionToString(direction);
    if (dirStr.isEmpty()) {
        qCWarning(lcDaemon) << "Unknown span navigation direction:" << static_cast<int>(direction);
        return;
    }
    if (isFocusedContextGated(ctx.screenId)) {
        return;
    }
    // Restart only when the press actually dispatches: a press rejected by
    // the guards above must not consume the window and swallow a valid
    // press that follows within it.
    m_spanDebounce.restart();
    nav->spanFocusedInDirection(dirStr, ctx);
}

void EngineRuntime::handleFocus(NavigationDirection direction)
{
    NavigationContext ctx;
    auto* nav = navigatorForShortcut(m_screenModeRouter.get(), m_windowTracker, m_screenManager.get(), ctx, "Focus");
    if (!nav) {
        return;
    }
    const QString dirStr = navigationDirectionToString(direction);
    if (dirStr.isEmpty()) {
        qCWarning(lcDaemon) << "Unknown focus navigation direction:" << static_cast<int>(direction);
        return;
    }
    nav->focusInDirection(dirStr, ctx);
}

void EngineRuntime::handlePush()
{
    NavigationContext ctx;
    if (auto* nav = navigatorForShortcut(m_screenModeRouter.get(), m_windowTracker, m_screenManager.get(), ctx,
                                         "PushToEmptyZone", true)) {
        if (isFocusedContextGated(ctx.screenId)) {
            return;
        }
        // Off snapping, empty zones don't exist; both non-snap engines
        // answer with a "push"/"not_supported" feedback emit (the policy
        // the interface documents) instead of the daemon branching at entry.
        nav->pushToEmptyZone(ctx);
    }
}

void EngineRuntime::handleRestore()
{
    NavigationContext ctx;
    if (auto* nav = navigatorForShortcut(m_screenModeRouter.get(), m_windowTracker, m_screenManager.get(), ctx,
                                         "Restore", true)) {
        // Autotile: toggle float (restore out of layout).
        // Snap: restore to captured pre-snap geometry.
        if (isFocusedContextGated(ctx.screenId)) {
            return;
        }
        // A float verb in both modes, so nothing on the tiling opt-out either.
        if (focusedOnOptOut(m_windowTracker, ctx, "Restore")) {
            return;
        }
        nav->restoreFocusedWindow(ctx);
    }
}

void EngineRuntime::handleSwap(NavigationDirection direction)
{
    NavigationContext ctx;
    auto* nav =
        navigatorForShortcut(m_screenModeRouter.get(), m_windowTracker, m_screenManager.get(), ctx, "Swap", true);
    if (!nav) {
        return;
    }
    const QString dirStr = navigationDirectionToString(direction);
    if (dirStr.isEmpty()) {
        qCWarning(lcDaemon) << "Unknown swap navigation direction:" << static_cast<int>(direction);
        return;
    }
    if (isFocusedContextGated(ctx.screenId)) {
        return;
    }
    nav->swapFocusedInDirection(dirStr, ctx);
}

void EngineRuntime::handleSnap(int zoneNumber)
{
    NavigationContext ctx;
    if (auto* nav = navigatorForShortcut(m_screenModeRouter.get(), m_windowTracker, m_screenManager.get(), ctx,
                                         "SnapToZone", true)) {
        // Honor the per-context disable lists. engineFor() routes purely on
        // mode and never consults them, so a keyboard snap-to-zone would
        // otherwise place a window on a monitor / desktop / activity the user
        // disabled (discussion #461).
        if (isFocusedContextGated(ctx.screenId)) {
            return;
        }
        nav->moveFocusedToPosition(zoneNumber, ctx);
    }
}

void EngineRuntime::handleCycle(bool forward)
{
    NavigationContext ctx;
    if (auto* nav =
            navigatorForShortcut(m_screenModeRouter.get(), m_windowTracker, m_screenManager.get(), ctx, "Cycle")) {
        nav->cycleFocus(forward, ctx);
    }
}

void EngineRuntime::handleResnap()
{
    NavigationContext ctx;
    if (auto* nav =
            navigatorForShortcut(m_screenModeRouter.get(), m_windowTracker, m_screenManager.get(), ctx, "Resnap")) {
        if (isFocusedContextGated(ctx.screenId)) {
            return;
        }
        nav->reapplyLayout(ctx);
    }
}

void EngineRuntime::handleSwitchFocusFloatTiling()
{
    // Mode-agnostic since all three engines implement the verb on the
    // shared resolver; the router picks the focused screen's engine. Snap
    // resolves its own state for exactly that screen; scroll and autotile
    // prefer it but may re-resolve (scroll to its active/first scrolling
    // screen for a non-scrolling id, autotile to the focused screen when
    // the named screen has no state).
    //
    // No isFocusedContextGated() call: this verb only moves focus (all
    // three engine bodies emit activation + feedback, no geometry), and
    // per the gate's contract focus-only handlers keep working on a
    // "disabled" context, matching handleFocus/handleCycle.
    NavigationContext ctx;
    if (auto* nav = navigatorForShortcut(m_screenModeRouter.get(), m_windowTracker, m_screenManager.get(), ctx,
                                         "SwitchFocusFloatTiling")) {
        nav->switchFocusBetweenFloatingAndTiling(ctx.screenId);
    }
}

void EngineRuntime::handleSnapAll()
{
    NavigationContext ctx;
    if (auto* nav = navigatorForShortcut(m_screenModeRouter.get(), m_windowTracker, m_screenManager.get(), ctx,
                                         "SnapAllWindows")) {
        if (isFocusedContextGated(ctx.screenId)) {
            return;
        }
        nav->snapAllWindows(ctx);
    }
}

// DRY macro invocations for identical autotile-only handlers
HANDLE_AUTOTILE_ONLY(FocusMaster, focusMaster())
// HANDLE_AUTOTILE_ONLY's body plus the drag refusal: the swap places the
// focused window (refusesDraggedWindow).
void EngineRuntime::handleSwapWithMaster()
{
    auto* const tileEngine = autotileEngine();
    if (!tileEngine || !tileEngine->isEnabled())
        return;
    const QString screenId = resolveShortcutScreenId(m_screenManager.get(), m_windowTracker);
    if (screenId.isEmpty() || !m_screenModeRouter || !m_screenModeRouter->isAutotileMode(screenId))
        return;
    if (isFocusedContextGatedForMode(screenId, PhosphorZones::AssignmentEntry::Autotile))
        return;
    if (m_windowTracker
        && refusesDraggedWindow(m_windowTracker, m_windowTracker->lastActiveWindowId(), "SwapWithMaster"))
        return;
    if (!tileEngine->isActiveOnScreen(screenId))
        return;
    const PhosphorEngine::IPlacementState* tilingState = tileEngine->stateForScreen(screenId);
    if (!tilingState || tilingState->tiledWindowCount() == 0)
        return;
    tileEngine->setActiveScreenHint(screenId);
    tileEngine->swapFocusedWithMaster();
}
void EngineRuntime::handleIncreaseMasterRatio()
{
    auto* const tileEngine = autotileEngine();
    if (!tileEngine || !tileEngine->isEnabled())
        return;
    const QString screenId = resolveShortcutScreenId(m_screenManager.get(), m_windowTracker);
    if (screenId.isEmpty() || !isAutotileScreen(screenId))
        return;
    if (isFocusedContextGatedForMode(screenId, PhosphorZones::AssignmentEntry::Autotile))
        return;
    if (!tileEngine->isActiveOnScreen(screenId)) {
        return;
    }
    tileEngine->setActiveScreenHint(screenId);
    const qreal step = tileEngine->effectiveSplitRatioStep(screenId);
    tileEngine->increaseMasterRatio(step);
}

QString EngineRuntime::focusedScreenId() const
{
    // The reports of the tracker stay when their screen goes away.
    const QStringList screens = m_screenManager->effectiveScreenIds();
    const QString candidates[] = {resolveShortcutScreenId(m_screenManager.get(), m_windowTracker),
                                  m_windowTracker ? m_windowTracker->lastCursorScreenName() : QString(),
                                  Utils::primaryScreenId(m_screenManager.get())};
    for (const QString& candidate : candidates) {
        if (screens.contains(candidate)) {
            return candidate;
        }
        const QString monitor = Utils::resolvePhysicalScreenId(
            m_screenManager.get(), PhosphorIdentity::VirtualScreenId::extractPhysicalId(candidate));
        for (const QString& screen : screens) {
            if (!monitor.isEmpty() && PhosphorIdentity::VirtualScreenId::extractPhysicalId(screen) == monitor) {
                return screen;
            }
        }
    }
    return {};
}

void EngineRuntime::handleDecreaseMasterRatio()
{
    auto* const tileEngine = autotileEngine();
    if (!tileEngine || !tileEngine->isEnabled())
        return;
    const QString screenId = resolveShortcutScreenId(m_screenManager.get(), m_windowTracker);
    if (screenId.isEmpty() || !isAutotileScreen(screenId))
        return;
    if (isFocusedContextGatedForMode(screenId, PhosphorZones::AssignmentEntry::Autotile))
        return;
    if (!tileEngine->isActiveOnScreen(screenId)) {
        return;
    }
    tileEngine->setActiveScreenHint(screenId);
    const qreal step = tileEngine->effectiveSplitRatioStep(screenId);
    tileEngine->decreaseMasterRatio(step);
}
HANDLE_AUTOTILE_ONLY(IncreaseMasterCount, increaseMasterCount())
HANDLE_AUTOTILE_ONLY(DecreaseMasterCount, decreaseMasterCount())

void EngineRuntime::handleRetile()
{
    const QString focusedScreen = resolveShortcutScreenId(m_screenManager.get(), m_windowTracker);
    if (focusedScreen.isEmpty()) {
        return;
    }
    const QString modeId = currentModeIdFor(focusedScreen);
    if (modeId == PhosphorLayout::ModeId::Scrolling) {
        auto* scroll = scrollEngine();
        if (!scroll || isFocusedContextGatedForMode(focusedScreen, PhosphorZones::AssignmentEntry::Scrolling)) {
            return;
        }
        if (!scroll->isActiveOnScreen(focusedScreen)) {
            return;
        }
        scroll->invokeModeAction(QStringLiteral("resetStripToDefaults"), {{QStringLiteral("screenId"), focusedScreen}});
        return;
    }
    if (modeId == PhosphorLayout::ModeId::Autotile) {
        auto* const tileEngine = autotileEngine();
        if (!tileEngine || !tileEngine->isEnabled()) {
            return;
        }
        if (!isAutotileScreen(focusedScreen)) {
            return;
        }
        if (isFocusedContextGatedForMode(focusedScreen, PhosphorZones::AssignmentEntry::Autotile)) {
            return;
        }
        if (!tileEngine->stateForScreen(focusedScreen)) {
            return;
        }
        tileEngine->retile();
        if (navigationOsdAllowed(focusedScreen)) {
            m_overlayService->showNavigationOsd(true, QStringLiteral("retile"), QStringLiteral("retiled"), QString(),
                                                QString(), focusedScreen);
        }
        return;
    }
    if (modeId != PhosphorLayout::ModeId::Snapping && !modeId.isEmpty()) {
        auto* customEngine = engine(modeId);
        if (!customEngine || !customEngine->isEnabled() || !customEngine->isActiveOnScreen(focusedScreen)
            || isFocusedContextGated(focusedScreen)) {
            return;
        }
        customEngine->retile();
    }
}

void EngineRuntime::resnapIfManualMode()
{
    if (!snapEngine()) {
        return;
    }
    QSet<QString> switchedScreens;
    if (m_unifiedLayoutController) {
        const QString screenId = m_unifiedLayoutController->currentScreenName();
        if (screenId.isEmpty()) {
            return;
        }
        if (currentModeIdFor(screenId) != PhosphorLayout::ModeId::Snapping) {
            return;
        }
        switchedScreens.insert(screenId);
    }
    if (m_windowTracker) {
        QSet<QString> engineManagedScreens;
        if (m_screenModeRouter && m_screenManager) {
            const auto byMode = m_screenModeRouter->partitionByModeId(m_screenManager->effectiveScreenIds());
            for (auto it = byMode.constBegin(); it != byMode.constEnd(); ++it) {
                if (it.key() != PhosphorLayout::ModeId::Snapping) {
                    engineManagedScreens.unite(QSet<QString>(it.value().begin(), it.value().end()));
                }
            }
        }
        m_windowTracker->resnapScreensToTheirLayouts(engineManagedScreens, switchedScreens, currentDesktop());
    }
    emitPendingSnapFloatRestoresForResnapBuffer();
    reclaimWaitingZonesForLayoutChanges();
}

void EngineRuntime::emitPendingSnapFloatRestoresForResnapBuffer(bool preserveZoneEntries)
{
    if (m_pendingSnapFloatRestores.isEmpty()) {
        return;
    }
    // A snap-float restore is a SNAPPING-mode action. An entry whose screen
    // currently resolves to a tiling-family mode is HELD, not emitted:
    // replaying it would float the window out of the live autotile grid or
    // scroll strip (observed as dolphin popping out of Aligned Grid seconds
    // after a snapping→autotile toggle — the presave for the RETURN trip
    // was drained into the mode it was saved against).
    //
    // A held entry is DROPPED, not durably queued: updateEngineScreens clears
    // the whole batch at entry, and the engines' placementChanged count gates
    // re-enter it within the same adoption burst, so a held float survives
    // milliseconds at most. That is by design — the durable restore source is
    // the window's snap slot in its placement record, which
    // handleEngineWindowsReleased re-reads on the return trip. Holding here
    // only has to stop the replay landing in the wrong mode.
    const auto snapOwnsEntryScreen = [this](const ZoneAssignmentEntry& e) {
        if (!snapEngine()) {
            return false;
        }
        if (e.targetScreenId.isEmpty()) {
            return true; // unscreened: historical permissive path
        }
        // Router-backed (downgrades disabled modes to Snapping) — the same
        // verdict every shortcut dispatch uses.
        return currentModeIdFor(e.targetScreenId) == PhosphorLayout::ModeId::Snapping;
    };
    QVector<ZoneAssignmentEntry> floatEntries;
    QVector<ZoneAssignmentEntry> heldFloatEntries;
    QVector<ZoneAssignmentEntry> zoneEntries;
    for (const ZoneAssignmentEntry& e : std::as_const(m_pendingSnapFloatRestores)) {
        if (e.targetZoneId != RestoreSentinel && e.restatement && snapOwnsEntryScreen(e)) {
            // The zone of a window that is new to snapping. No later resnap knows it.
            floatEntries.append(e);
        } else if (e.targetZoneId == RestoreSentinel) {
            if (snapOwnsEntryScreen(e)) {
                floatEntries.append(e);
            } else {
                heldFloatEntries.append(e);
            }
        } else {
            zoneEntries.append(e);
        }
    }
    if (preserveZoneEntries) {
        // Tail-drain mode (updateEngineScreens): the float half is emitted
        // now — floats are excluded from every downstream resnap, so this
        // batch's window set is disjoint from anything a consumer emits
        // later. Only a window that is new to snapping can come again, with
        // the zone that it gets here — but the snap-ZONE half MUST survive for the mode-toggle
        // and autotile-disable consumers, which feed it into
        // preClaimedZoneIds / the batched restore. Clearing it here was a
        // regression that left previously-floated-then-toggled windows
        // stranded off their zones.
        m_pendingSnapFloatRestores = zoneEntries + heldFloatEntries;
    } else {
        // Full consume: the caller is (or stands in for) the final
        // consumer on its path. Remaining zone entries are deliberately
        // handed to an in-flight resnapToNewLayout when one exists, else
        // dropped (a prune-origin batch's zones reference a dead screen).
        // Held floats are carried past THIS caller for the same reason they
        // were held — it is not a snapping consumer — but see the note above:
        // the next recompute clears them, and the record is the durable source.
        m_pendingSnapFloatRestores = heldFloatEntries;
    }
    if (floatEntries.isEmpty()) {
        return;
    }
    if (m_entersActivity) {
        restate(floatEntries);
    }
    if (!snapEngine()) {
        qCWarning(lcDaemon) << "emitPendingSnapFloatRestoresForResnapBuffer: dropping" << floatEntries.size()
                            << "snap-float restores — no snap engine to apply them";
        return;
    }
    if (auto* concreteSnap = qobject_cast<PhosphorSnapEngine::SnapEngine*>(snapEngine())) {
        concreteSnap->emitBatchedResnap(floatEntries);
    } else {
        qCWarning(lcDaemon) << "emitPendingSnapFloatRestoresForResnapBuffer: dropping" << floatEntries.size()
                            << "snap-float restores — snap engine is not a SnapEngine";
    }
}

void EngineRuntime::flushPendingSnapZoneRestores()
{
    // Nested inside an outer recompute: our updateEngineScreens() call was
    // deferred to a queued re-run by the re-entrancy latch, so the batch we
    // would drain here belongs to the OUTER pass and its consumer (the
    // mode-toggle / autotile-disable paths feed the zone half into
    // preClaimedZoneIds). Draining it here strands those windows off their
    // zones — the exact regression the tail drain's preserveZoneEntries mode
    // was added to avoid.
    if (m_updateEngineScreensInProgress) {
        return;
    }
    if (m_pendingSnapFloatRestores.isEmpty()) {
        return;
    }
    QVector<ZoneAssignmentEntry> zoneEntries;
    for (const ZoneAssignmentEntry& e : std::as_const(m_pendingSnapFloatRestores)) {
        if (e.targetZoneId != RestoreSentinel) {
            zoneEntries.append(e);
        }
    }
    // The EMITTABLE float half was already emitted by the updateEngineScreens
    // tail drain on every path that reaches here; HELD float entries (the
    // RestoreSentinel ones the drain re-queues) are deliberately dropped by
    // this clear, per the drop policy documented at
    // emitPendingSnapFloatRestoresForResnapBuffer. Clear wholesale so a
    // leftover entry can never be replayed by a later unrelated consumer.
    m_pendingSnapFloatRestores.clear();
    if (zoneEntries.isEmpty()) {
        return;
    }
    if (m_entersActivity) {
        restate(zoneEntries);
    }
    if (!snapEngine()) {
        qCWarning(lcDaemon) << "flushPendingSnapZoneRestores: dropping" << zoneEntries.size()
                            << "snap-zone restores — no snap engine to apply them";
        return;
    }
    auto* concreteSnap = qobject_cast<PhosphorSnapEngine::SnapEngine*>(snapEngine());
    if (!concreteSnap) {
        qCWarning(lcDaemon) << "flushPendingSnapZoneRestores: dropping" << zoneEntries.size()
                            << "snap-zone restores — snap engine is not a SnapEngine";
        return;
    }
    qCInfo(lcDaemon) << "flushPendingSnapZoneRestores: restoring" << zoneEntries.size()
                     << "windows to their snap zones";
    concreteSnap->emitBatchedResnap(zoneEntries);
}

void EngineRuntime::handleSwapVirtualScreen(NavigationDirection direction)
{
    if (m_virtualScreenDebounce.isValid() && m_virtualScreenDebounce.elapsed() < kShortcutDebounceMs) {
        return;
    }

    const QString screenId = resolveShortcutScreenId(m_screenManager.get(), m_windowTracker);
    if (screenId.isEmpty()) {
        qCDebug(lcDaemon) << "SwapVirtualScreen shortcut: no screen info";
        return;
    }
    // VS swap is a monitor-scope action, so the OSD should render on the
    // physical monitor's full geometry rather than inside one virtual screen.
    const QString physId = PhosphorIdentity::VirtualScreenId::isVirtual(screenId)
        ? PhosphorIdentity::VirtualScreenId::extractPhysicalId(screenId)
        : screenId;

    const QString dirStr = navigationDirectionToString(direction);
    if (dirStr.isEmpty()) {
        qCWarning(lcDaemon) << "SwapVirtualScreen: unknown direction" << static_cast<int>(direction);
        return;
    }
    // Restart only on actual dispatch — see handleSpan.
    m_virtualScreenDebounce.restart();

    // Run the swap through the daemon-held swapper. The Result enum carries
    // the rejection reason directly, so the OSD can show a specific failure
    // (no_subdivision, no_sibling, …) instead of echoing the raw direction.
    // m_virtualScreenSwapper is constructed in EngineRuntime::init() before any
    // shortcut signals are wired, so it's always non-null on this path —
    // no per-call assertion needed.
    const auto result = m_virtualScreenSwapper->swapInDirection(screenId, dirStr);
    const bool ok = (result == PhosphorScreens::VirtualScreenSwapper::Result::Ok);
    qCDebug(lcDaemon) << "SwapVirtualScreen:" << screenId << dirStr << "->" << static_cast<int>(result);

    // GATE on the focused EFFECTIVE screen, RENDER on the physical monitor.
    // The two ids answer different questions: navigationOsdAllowed resolves the
    // per-context SetOsdEnabled rule, whose contexts are keyed by effective id,
    // and a subdivided output's physical id matches no context at all — asking
    // with it made virtual-screen rules unable to match. The card's target
    // stays physId because the ACTION is monitor-scope.
    if (navigationOsdAllowed(screenId)) {
        // On success, surface the direction, which the display shows as an
        // arrow. On failure, surface the structured reason.
        const QString osdReason = ok ? dirStr : PhosphorScreens::VirtualScreenSwapper::reasonString(result);
        m_overlayService->showNavigationOsd(ok, QStringLiteral("swap_vs"), osdReason, QString(), QString(), physId);
    }
}

void EngineRuntime::handleRotateVirtualScreens(bool clockwise)
{
    if (m_virtualScreenDebounce.isValid() && m_virtualScreenDebounce.elapsed() < kShortcutDebounceMs) {
        return;
    }

    const QString screenId = resolveShortcutScreenId(m_screenManager.get(), m_windowTracker);
    if (screenId.isEmpty()) {
        qCDebug(lcDaemon) << "RotateVirtualScreens shortcut: no screen info";
        return;
    }
    const QString physId = PhosphorIdentity::VirtualScreenId::isVirtual(screenId)
        ? PhosphorIdentity::VirtualScreenId::extractPhysicalId(screenId)
        : screenId;
    // Restart only on actual dispatch — see handleSpan.
    m_virtualScreenDebounce.restart();

    // Swapper is always non-null on the shortcut path — see matching
    // comment in handleSwapVirtualScreen above.
    const auto result = m_virtualScreenSwapper->rotate(physId, clockwise);
    const bool ok = (result == PhosphorScreens::VirtualScreenSwapper::Result::Ok);
    qCDebug(lcDaemon) << "RotateVirtualScreens:" << physId << "cw=" << clockwise << "->" << static_cast<int>(result);

    // Gate on the focused EFFECTIVE screen, render on the physical monitor —
    // see handleSwapVirtualScreen for why the two ids differ here.
    if (navigationOsdAllowed(screenId)) {
        // VS rotate is a monitor-scope action — show the OSD on the physical
        // monitor, not inside whichever VS held focus. On success surface the
        // rotation direction; on failure surface the structured reason so the
        // user sees "no_subdivision" instead of an ambiguous "clockwise" fail.
        const QString osdReason = ok ? (clockwise ? QStringLiteral("clockwise") : QStringLiteral("counterclockwise"))
                                     : PhosphorScreens::VirtualScreenSwapper::reasonString(result);
        m_overlayService->showNavigationOsd(ok, QStringLiteral("rotate_vs"), osdReason, QString(), QString(), physId);
    }
}

} // namespace PhosphorEngineRuntime
