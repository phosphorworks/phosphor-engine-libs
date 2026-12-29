// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// Own header
#include <PhosphorTileEngine/AutotileEngine.h>

// Project headers
#include <PhosphorTiles/AlgorithmRegistry.h>
#include <PhosphorTiles/ITileAlgorithmRegistry.h>
#include <PhosphorGeometry/GeometryUtils.h>
#include <PhosphorTileEngine/AutotileConfig.h>
#include <PhosphorTileEngine/NavigationController.h>
#include <PhosphorTileEngine/PerScreenConfigResolver.h>
#include <PhosphorTiles/AlgorithmPreviewParams.h>
#include <PhosphorTiles/TilingAlgorithm.h>
#include <PhosphorTiles/TilingState.h>
#include <PhosphorTiles/SplitTree.h>
#include <PhosphorEngine/PerScreenKeys.h>
#include <PhosphorLayoutApi/LayoutId.h>
#include <PhosphorLayoutApi/ModeId.h>
#include <PhosphorTileEngine/IAutotileSettings.h>
#include <PhosphorTiles/AutotileConstants.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include "tileenginelogging.h"
#include <PhosphorIdentity/WindowId.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorScreens/VirtualScreen.h>
#include <PhosphorZones/Zone.h>
#include <PhosphorScreens/ScreenIdentity.h>
#include "engine_internal.h"

// Qt and std
#include <QDebug>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPointer>
#include <QScopeGuard>
#include <QScreen>
#include <QTimer>

#include <QVarLengthArray>
#include <algorithm>
#include <cmath>

namespace PhosphorTileEngine {

bool AutotileEngine::warnIfEmptyWindowId(const QString& windowId, const char* operation) const
{
    if (windowId.isEmpty()) {
        qCWarning(PhosphorTileEngine::lcTileEngine) << operation << "called with empty windowId";
        return false;
    }
    return true;
}

void AutotileEngine::setWindowRegistry(QObject* registry)
{
    // Drop the previous registration hook up front. Both early returns below
    // leave the engine WITHOUT a usable registry, so a hook installed by an
    // earlier successful call must not keep installing appId resolvers on
    // newly registered (hot-reloaded) algorithms — this is a re-wireable seam,
    // and setWindowRegistry(nullptr) is the documented way to unwire it.
    disconnect(m_appIdResolverHook);
    m_windowRegistry = dynamic_cast<PhosphorEngine::IWindowRegistry*>(registry);
    if (!m_windowRegistry) {
        if (registry) {
            // A non-null object of the wrong type is a WIRING BUG, not the
            // legitimate registry-less test configuration — degrade loudly.
            qCWarning(PhosphorTileEngine::lcTileEngine)
                << "setWindowRegistry: object does not implement IWindowRegistry — registry-dependent"
                << "behavior (minimize deferral, appId resolution) disabled";
        }
        return;
    }
    const QPointer<AutotileEngine> self(this);
    auto resolver = [self](const QString& windowId) {
        return self ? self->currentAppIdFor(windowId) : QString();
    };
    auto* algoRegistry = m_algorithmRegistry;
    if (!algoRegistry) {
        // Symmetric loud degrade with the wrong-type branch above: without an
        // algorithm registry neither the existing-algorithm resolver sweep nor
        // the registered-hook can be installed.
        qCWarning(PhosphorTileEngine::lcTileEngine)
            << "setWindowRegistry: no algorithm registry attached — appId resolvers not installed";
        return;
    }
    for (PhosphorTiles::TilingAlgorithm* algo : algoRegistry->allAlgorithms()) {
        if (algo) {
            algo->setAppIdResolver(resolver);
        }
    }
    // The entry-point disconnect above is THE de-dup guard (nothing between
    // it and here re-populates the handle), so this connect installs onto an
    // always-clean slot.
    m_appIdResolverHook = connect(algoRegistry, &PhosphorTiles::ITileAlgorithmRegistry::algorithmRegistered, this,
                                  [this, resolver](const QString& id) {
                                      auto* reg = m_algorithmRegistry;
                                      if (!reg) {
                                          return;
                                      }
                                      if (auto* algo = reg->algorithm(id)) {
                                          algo->setAppIdResolver(resolver);
                                      }
                                  });
}

QString AutotileEngine::canonicalizeWindowId(const QString& rawWindowId)
{
    if (rawWindowId.isEmpty()) {
        return rawWindowId;
    }
    // When a registry is attached (production daemon), delegate so every
    // service in the daemon agrees on the same canonical form for a given
    // instance id. Unit tests construct the engine without a registry and
    // fall back to a local map to keep the canonicalization invariant.
    if (m_windowRegistry) {
        return m_windowRegistry->canonicalizeWindowId(rawWindowId);
    }
    const QString instanceId = PhosphorIdentity::WindowId::extractInstanceId(rawWindowId);
    auto it = m_canonicalByInstance.constFind(instanceId);
    if (it != m_canonicalByInstance.constEnd()) {
        return it.value();
    }
    m_canonicalByInstance.insert(instanceId, rawWindowId);
    return rawWindowId;
}

void AutotileEngine::cleanupCanonical(const QString& anyWindowId)
{
    if (anyWindowId.isEmpty()) {
        return;
    }
    // Do NOT release the registry-owned canonical map here: the registry is
    // shared across services and only the compositor bridge's close path
    // (via WindowTrackingAdaptor::windowClosed) is authorized to release it.
    // Other services might still resolve this instance id after the engine
    // has cleaned up its own state.
    if (m_windowRegistry) {
        return;
    }
    const QString instanceId = PhosphorIdentity::WindowId::extractInstanceId(anyWindowId);
    m_canonicalByInstance.remove(instanceId);
}

QString AutotileEngine::canonicalizeForLookup(const QString& rawWindowId) const
{
    if (rawWindowId.isEmpty()) {
        return rawWindowId;
    }
    if (m_windowRegistry) {
        return m_windowRegistry->canonicalizeForLookup(rawWindowId);
    }
    const QString instanceId = PhosphorIdentity::WindowId::extractInstanceId(rawWindowId);
    auto it = m_canonicalByInstance.constFind(instanceId);
    return (it != m_canonicalByInstance.constEnd()) ? it.value() : rawWindowId;
}

QString AutotileEngine::currentAppIdFor(const QString& anyWindowId) const
{
    if (anyWindowId.isEmpty()) {
        return QString();
    }
    if (m_windowRegistry) {
        const QString instanceId = PhosphorIdentity::WindowId::extractInstanceId(anyWindowId);
        const QString fromRegistry = m_windowRegistry->appIdFor(instanceId);
        if (!fromRegistry.isEmpty()) {
            return fromRegistry;
        }
    }
    // Fallback: parse the string. Note this returns the FIRST-seen class for
    // canonical ids; accurate only when the window has never renamed.
    return PhosphorIdentity::WindowId::extractAppId(anyWindowId);
}

bool AutotileEngine::cleanupPendingOrderIfResolved(const QString& screenId)
{
    auto pit = m_pendingInitialOrders.find(screenId);
    if (pit == m_pendingInitialOrders.end()) {
        return false;
    }

    // Non-creating lookup: this runs from removeWindow paths too, and a
    // pre-seeded window that closes before ever arriving must not create
    // and persist an empty TilingState for the pending screen.
    PhosphorTiles::TilingState* state = m_states.stateForKey(currentKeyForScreen(screenId));
    if (!state) {
        return false;
    }

    for (const QString& pendingWin : std::as_const(pit.value())) {
        if (!state->containsWindow(pendingWin)) {
            return false;
        }
    }

    qCDebug(PhosphorTileEngine::lcTileEngine) << "All pre-seeded windows resolved for screen" << screenId;
    m_pendingInitialOrders.erase(pit);
    m_pendingOrderGeneration.remove(screenId);
    m_strictInitialOrderScreens.remove(screenId);
    return true;
}

PhosphorTiles::TilingState* AutotileEngine::stateForWindow(const QString& windowId, QString* outScreenId)
{
    const auto key = m_states.windowKey(windowId);
    if (!key || key->screenId.isEmpty()) {
        if (outScreenId) {
            outScreenId->clear();
        }
        return nullptr;
    }

    if (outScreenId) {
        *outScreenId = key->screenId;
    }
    // The window's PRIMARY membership: the state holding it in the context its
    // screen is showing, or its sole state when it has only one. Resolving
    // through the membership map rather than the current key still returns the
    // owning state when the desktop/activity has moved since the window was
    // added, which is what every caller here depends on.
    return m_states.stateForKey(*key);
}

void AutotileEngine::setInnerGap(int gap)
{
    gap = std::clamp(gap, PhosphorTiles::AutotileDefaults::MinGap, PhosphorTiles::AutotileDefaults::MaxGap);
    if (m_config && m_config->innerGap != gap) {
        m_config->innerGap = gap;
        retile(QString());
    }
}

void AutotileEngine::setOuterGap(int gap)
{
    gap = std::clamp(gap, PhosphorTiles::AutotileDefaults::MinGap, PhosphorTiles::AutotileDefaults::MaxGap);
    if (m_config && m_config->outerGap != gap) {
        m_config->outerGap = gap;
        retile(QString());
    }
}

void AutotileEngine::setSmartGaps(bool enabled)
{
    if (m_config && m_config->smartGaps != enabled) {
        m_config->smartGaps = enabled;
        retile(QString());
    }
}

void AutotileEngine::setFocusNewWindows(bool enabled)
{
    if (m_config) {
        m_config->focusNewWindows = enabled;
    }
}

// ═══════════════════════════════════════════════════════════════════════════════
// IPlacementEngine — navigation overrides
//
// Each method absorbs what AutotileNavigationAdapter did: translate
// the user-intent-shaped IPlacementEngine call into the existing
// concrete AutotileEngine method with the right parameters.
// ═══════════════════════════════════════════════════════════════════════════════

void AutotileEngine::focusInDirection(const QString& direction, const NavigationContext& ctx)
{
    // Daemon-authoritative windowId overrides the per-state focusedWindow()
    // tracker, which can drift when focus moves through floating, snapped, or
    // never-tracked windows that don't update it (same root cause as the
    // toggleFocusedFloat fix).
    m_navigation->focusInDirection(direction, QStringLiteral("focus"), canonicalizeForLookup(ctx.windowId));
}

void AutotileEngine::moveFocusedInDirection(const QString& direction, const NavigationContext& ctx)
{
    // In autotile, "move in direction" is implemented as swap-with-neighbor
    // in the tiling order — the only way to move is to trade places with
    // the neighbor. OSD label "move" keeps the user-facing wording.
    m_navigation->swapFocusedInDirection(direction, QStringLiteral("move"), canonicalizeForLookup(ctx.windowId));
}

void AutotileEngine::spanFocusedInDirection(const QString& direction, const NavigationContext& ctx)
{
    Q_UNUSED(direction)
    // Zone spanning is a snap-mode concept with no autotile equivalent.
    // Report it instead of absorbing the press silently: every other
    // navigation shortcut on an autotile screen produces feedback, and a
    // silent shortcut reads as broken.
    Q_EMIT navigationFeedback(false, QStringLiteral("span"), QStringLiteral("not_supported"), QString(), QString(),
                              ctx.screenId);
}

void AutotileEngine::swapFocusedInDirection(const QString& direction, const NavigationContext& ctx)
{
    m_navigation->swapFocusedInDirection(direction, QStringLiteral("swap"), canonicalizeForLookup(ctx.windowId));
}

QString AutotileEngine::entryWindowForCrossing(const QString& screenId, const QString& direction) const
{
    return m_navigation->entryWindowOnScreen(screenId, direction);
}

int AutotileEngine::windowOrderIndexForWindow(const QString& screenId, const QString& windowId) const
{
    return m_navigation->windowOrderIndexOnScreen(screenId, canonicalizeForLookup(windowId));
}

void AutotileEngine::moveFocusedToPosition(int position, const NavigationContext& ctx)
{
    m_navigation->moveFocusedToPosition(position, canonicalizeForLookup(ctx.windowId));
}

void AutotileEngine::rotateWindows(bool clockwise, const NavigationContext& ctx)
{
    rotateWindows(clockwise, ctx.screenId);
}

void AutotileEngine::reapplyLayout(const NavigationContext& ctx)
{
    retile(ctx.screenId);
}

void AutotileEngine::reapplyManagedWindowAppearance()
{
    // Re-emit the tile geometry + borderless state for every tracked window so
    // the compositor re-applies each window's border / hidden title bar after a
    // bridge reconnect. retile() recomputes the current layout, but with the
    // same windows and layout it yields identical geometry — so no window moves;
    // it just re-drives the tile-request signal the compositor consumes to
    // re-apply chrome. Empty screenId = all autotile screens.
    retile(QString());
}

std::optional<PhosphorEngine::WindowPlacement> AutotileEngine::capturePlacement(const QString& windowId) const
{
    const auto primary = m_states.windowKey(canonicalizeForLookup(windowId));
    if (!primary) {
        return std::nullopt;
    }
    return capturePlacementForKey(windowId, *primary);
}

bool AutotileEngine::isMinimizedOrSuspended(const QString& windowId) const
{
    return (m_windowRegistry && m_windowRegistry->minimizedState(windowId).value_or(false))
        || (m_windowTracker && m_windowTracker->isSuspensionFloat(windowId));
}

std::optional<PhosphorEngine::WindowPlacement>
AutotileEngine::capturePlacementForKey(const QString& windowId, const PhosphorEngine::TilingStateKey& key) const
{
    using PhosphorEngine::WindowPlacement;
    const QString wid = canonicalizeForLookup(windowId);
    PhosphorTiles::TilingState* state = m_states.stateForKey(key);
    if (!state || !state->containsWindow(wid)) {
        // Membership, not just a live key: windowOpened keys the window
        // BEFORE onWindowAdded can refuse it, and a phantom-keyed window
        // would capture a bogus "tiled at order -1" slot that then blocks
        // the free-geometry write downstream (same guard as isWindowTiled).
        return std::nullopt;
    }
    // Live minimize state via the IWindowRegistry contract (defaulted virtual
    // reporting unknown), so no per-window RTTI on the capture sweeps. The
    // preserve branch fires only on ENGAGED true — the capture must not
    // preserve-and-freeze a visible window's slot just because its record is
    // missing.
    // isSuspensionFloat covers the unminimize grace: the live minimize bit
    // flips false at the edge while the window is still suspension-floated
    // until the deferred unfloat commits, and a capture in that window must
    // still preserve rather than record the float.
    // A window has one record for all its desktops, and it can be that of
    // another one. A float without the mark of the engine is the user's, so the
    // live state of this desktop answers for it.
    const bool isUserFloatHere =
        state->isFloating(wid) && !state->isEngineFloat(wid) && !m_overflow.isOverflowIn(wid, key);
    const bool minimized = !isUserFloatHere && isMinimizedOrSuspended(wid);
    // The window is a tile here, and floats only until it is shown again. A
    // record that says floating is older than that tile.
    const bool isSuspendedTile =
        minimized && m_windowTracker && m_windowTracker->isSuspendedPlace(wid, engineId(), key);
    // A float that the engine decided floats only its own window
    // (EngineSlot::engineDecided): the reopen gives it to no other window of
    // the app that no float rule matches. The float is the engine's when a
    // "Float this app" rule matches the window, or when the state has its
    // mark. The open restores the mark from the window's own record. The record
    // itself cannot tell, since it can be that of another desktop. The user-float
    // marker cannot tell: the daemon's passive float sync sets it for a rule
    // float too. A float that the user made of a window that a float rule
    // matches thus reads as the engine's. That costs nothing, since the
    // reopen gives it to the app's windows that the rule matches.
    // A float that came from outside this engine has its mark (markEngineFloat).
    const auto engineFloat = [&]() {
        return state->isEngineFloat(wid) || (m_floatPredicate && m_floatPredicate(wid, key.screenId));
    };
    if (minimized && m_windowTracker) {
        const auto existing = m_windowTracker->placementStore().peekExact(wid);
        PhosphorEngine::EngineSlot slot = existing ? existing->slotFor(engineId()) : PhosphorEngine::EngineSlot{};
        // A released slot tells what the window lost, and not what it is here.
        const bool isOutdatedFloat = isSuspendedTile && slot.state == WindowPlacement::stateFloating();
        if (existing && !slot.isEmpty() && slot.state != WindowPlacement::stateReleased() && !isOutdatedFloat) {
            // A minimized window is temporarily represented as floating so it
            // leaves tiledWindows(). Preserve the durable state, but refresh
            // its order and context from the retained live TilingState so a
            // recent swap or migration is not reverted by a stale store entry.
            // Refresh the order ONLY when the live state still contains the
            // window as a non-floating member: a minimize-floated window's
            // position in windowOrder() is the artifact of the suspension
            // (handoffReceive inserts at the insert-position index), not the
            // pre-minimize position this branch exists to preserve. And never
            // write indexOf's -1 over a valid persisted order — a keyed-but-
            // unmembered window (mid-migration) must keep its stored slot.
            if (slot.state == WindowPlacement::stateTiled() && !state->isFloating(wid)) {
                const int liveIdx = state->windowOrder().indexOf(wid);
                if (liveIdx >= 0) {
                    slot.order = liveIdx;
                }
            }
            // The mark can be younger than the record, and the record can be
            // that of another desktop. The live float here answers.
            if (slot.state == WindowPlacement::stateFloating() && state->isFloating(wid)
                && !m_overflow.isOverflowIn(wid, key)) {
                slot.engineDecided = engineFloat();
                slot.userFloat = !slot.engineDecided;
            }
            WindowPlacement preserved;
            preserved.windowId = wid;
            preserved.appId = currentAppIdFor(windowId);
            preserved.screenId = key.screenId;
            preserved.virtualDesktop = key.desktop;
            preserved.activity = key.activity;
            slot.placeByContext = userFloatsForRecord(wid, key.screenId);
            preserved.engines.insert(engineId(), slot);
            return preserved;
        }
    }

    WindowPlacement p;
    // Canonical id, not the raw argument: every engine map is keyed on the
    // canonical form, and a record persisted under a mutated-appId alias
    // would never exact-match again (only the appId FIFO fallback rescues it).
    p.windowId = wid;
    p.appId = currentAppIdFor(windowId);
    p.screenId = key.screenId;
    p.virtualDesktop = key.desktop;
    p.activity = key.activity;

    // The slot carries only the autotile engine's STATE + slot reference (tile
    // order) — NEVER a rectangle. The shared free/float geometry is filled by the
    // capture orchestrator from the live frame, and ONLY when floating.
    //
    // A genuine float persists across mode toggles. The discriminator is the
    // OVERFLOW set, NOT the user-float marker: the daemon's passive float sync
    // (windowFloatingStateSynced) sets the marker for every float, a drag float
    // and a rule float included, and a user float must persist either way.
    // Only an OVERFLOW float (auto-floated by the maxWindows cap) is recorded
    // as tiled so it re-tiles — and overflows again if it still doesn't fit —
    // on restore, rather than sticking as a phantom user float.
    PhosphorEngine::EngineSlot slot;
    if (minimized) {
        // No prior autotile slot tells it. The temporary minimize float was
        // entered before the first persistence sweep, so reconstruct the
        // durable pre-minimize state from the retained window order. The
        // floating marker cannot tell a suspended tile, since the passive float
        // sync sets it for the float of the minimize too. A window past the
        // limit is a tile here too.
        const bool isFloat = !isSuspendedTile && isAutotileFloated(wid) && !m_overflow.isOverflowIn(wid, key);
        slot.state = isFloat ? QString(WindowPlacement::stateFloating()) : QString(WindowPlacement::stateTiled());
        slot.order = state->windowOrder().indexOf(wid);
        slot.engineDecided = slot.state == WindowPlacement::stateFloating() && engineFloat();
        slot.userFloat = slot.state == WindowPlacement::stateFloating() && !slot.engineDecided;
    } else if (state->isFloating(wid) && !m_overflow.isOverflowIn(wid, key)) {
        slot.state = WindowPlacement::stateFloating();
        // Retain the live order as a stable slot reference even when the
        // frame is still on its former tile and free geometry cannot yet be
        // captured. This preserves genuine float intent through an immediate
        // minimize/teardown without making geometry-less unmanaged residue.
        slot.order = state->windowOrder().indexOf(wid);
        slot.engineDecided = engineFloat();
        slot.userFloat = !slot.engineDecided;
    } else {
        slot.state = WindowPlacement::stateTiled();
        // The order at capture time, recorded as context only: the reopen
        // path takes floating slots only, and a tiled slot's job is to stand
        // as the exact-final evidence that the window closed tiled.
        slot.order = state->windowOrder().indexOf(wid);
        // Read back once after a daemon restart (insertWindow), so a tile the
        // user maximized keeps its maximize across it.
        slot.maximizedToEdges = isMaximizedToEdges(wid);
    }
    slot.placeByContext = userFloatsForRecord(wid, key.screenId);
    p.engines.insert(engineId(), slot);
    return p;
}

void AutotileEngine::snapAllWindows(const NavigationContext& ctx)
{
    // Autotile has no distinct "snap all": a retile re-lays every TILED
    // window. Deliberately narrower than the other engines' interpretation —
    // user/rule floats stay floating (only overflow floats are recovered,
    // by retile's recoverIfRoom pass); pulling every float back in would be
    // a semantic change to autotile floating that needs its own decision.
    retile(ctx.screenId);
}

void AutotileEngine::toggleFocusedFloat(const NavigationContext& ctx)
{
    // Prefer the daemon-provided windowId from KWin's authoritative focus
    // tracking. The legacy toggleFocusedWindowFloat() uses state->focusedWindow()
    // which is updated only when KWin emits windowActivated for an
    // autotile-tracked window — focus moves through floating, snapped, or
    // never-tracked windows leave it stale, and the next float shortcut then
    // toggles the wrong window.
    //
    // Fall back to the legacy "find a focused state" lookup only when ctx
    // doesn't carry a windowId (some test paths and direct invocations).
    if (!ctx.windowId.isEmpty()) {
        const QString screenId = ctx.screenId.isEmpty() ? m_activeScreen : ctx.screenId;
        toggleWindowFloat(ctx.windowId, screenId);
        return;
    }
    toggleFocusedWindowFloat();
}

void AutotileEngine::cycleFocus(bool forward, const NavigationContext& ctx)
{
    const QString dir = forward ? QStringLiteral("right") : QStringLiteral("left");
    m_navigation->focusInDirection(dir, QStringLiteral("cycle"), canonicalizeForLookup(ctx.windowId));
}

void AutotileEngine::pushToEmptyZone(const NavigationContext& ctx)
{
    // Autotile has no concept of empty zones — every tracked window is
    // placed by the layout algorithm. Report it like span does (and like
    // the scroll engine's push): a silent shortcut reads as broken, and
    // IPlacementEngine documents the feedback policy for this intent.
    Q_EMIT navigationFeedback(false, QStringLiteral("push"), QStringLiteral("not_supported"), ctx.windowId, QString(),
                              ctx.screenId);
}

void AutotileEngine::restoreFocusedWindow(const NavigationContext& ctx)
{
    // "Restore" in autotile means pulling the focused window out of the
    // tiling layout — toggling its float state achieves exactly that.
    // Same daemon-authoritative routing as toggleFocusedFloat: prefer
    // ctx.windowId over the engine's per-state focusedWindow() tracker.
    // Routed through the per-verb body so a failure reports action
    // "restore", matching the scroll engine's convention.
    if (!ctx.windowId.isEmpty()) {
        const QString screenId = ctx.screenId.isEmpty() ? m_activeScreen : ctx.screenId;
        toggleWindowFloatAs(ctx.windowId, screenId, QStringLiteral("restore"));
        return;
    }
    toggleFocusedWindowFloat();
}

// ═══════════════════════════════════════════════════════════════════════════════
// IPlacementEngine — state access
// ═══════════════════════════════════════════════════════════════════════════════

PhosphorEngine::IPlacementState* AutotileEngine::stateForScreen(const QString& screenId)
{
    // Non-creating, matching the const overload below: a read accessor that
    // persists an empty TilingState for an unknown screen is the create-on-read
    // leak the cross-surface lookups explicitly guard against.
    if (screenId.isEmpty()) {
        return nullptr;
    }
    return m_states.stateForKey(currentKeyForScreen(screenId));
}

const PhosphorEngine::IPlacementState* AutotileEngine::stateForScreen(const QString& screenId) const
{
    if (screenId.isEmpty()) {
        return nullptr;
    }
    const TilingStateKey key = currentKeyForScreen(screenId);
    return m_states.stateForKey(key);
}

const PhosphorEngine::IPlacementState* AutotileEngine::stateForContext(const QString& screenId, int desktop,
                                                                       const QString& activity) const
{
    if (screenId.isEmpty()) {
        return nullptr;
    }
    // The pin comes first, as in currentKeyForScreen(): the desktop can still have an empty state of its own.
    const int stateDesktop = m_context.hasStickyPin(screenId) ? m_context.stickyPinnedDesktop(screenId) : desktop;
    return m_states.stateForKey(TilingStateKey{screenId, stateDesktop, activity});
}

// ═══════════════════════════════════════════════════════════════════════════════
// Modular placement mode hooks
// ═══════════════════════════════════════════════════════════════════════════════

QString AutotileEngine::modeId() const
{
    return QString(PhosphorLayout::ModeId::Autotile);
}

bool AutotileEngine::isMasterEnabled() const
{
    auto* settings = qobject_cast<PhosphorEngine::IAutotileSettings*>(engineSettings());
    return !settings || settings->autotileEnabled();
}

bool AutotileEngine::shouldClaimContext(const PhosphorEngine::ContextClaimQuery& query) const
{
    if (!isMasterEnabled() || query.contextDisabled || query.assignedModeId != PhosphorLayout::ModeId::Autotile) {
        return false;
    }
    if (query.assignedPayload == PhosphorZones::NoTilingAlgorithm) {
        return false;
    }
    if (query.assignedPayload.isEmpty()) {
        auto* settings = qobject_cast<PhosphorEngine::IAutotileSettings*>(engineSettings());
        if (query.defaultSuppressed
            || (settings && settings->defaultAutotileAlgorithm() == PhosphorZones::NoTilingAlgorithm)) {
            return false;
        }
    }
    return true;
}

QString AutotileEngine::formatActiveLayoutId(const QString& payload) const
{
    return PhosphorLayout::LayoutId::makeAutotileId(payload);
}

std::optional<QString> AutotileEngine::parseLayoutId(const QString& id) const
{
    if (!PhosphorLayout::LayoutId::isAutotile(id)) {
        return std::nullopt;
    }
    return PhosphorLayout::LayoutId::extractAlgorithmId(id);
}

QList<PhosphorEngine::PlacementModePreset> AutotileEngine::availablePresets(const QString& screenId) const
{
    Q_UNUSED(screenId)
    QList<PhosphorEngine::PlacementModePreset> presets;
    if (!m_algorithmRegistry) {
        return presets;
    }
    const QStringList ids = m_algorithmRegistry->availableAlgorithms();
    presets.reserve(ids.size() + 1);
    for (const QString& algoId : ids) {
        const PhosphorTiles::TilingAlgorithm* algo = m_algorithmRegistry->algorithm(algoId);
        presets.append(PhosphorEngine::PlacementModePreset{
            .id = PhosphorLayout::LayoutId::makeAutotileId(algoId),
            .name = algo ? algo->name() : algoId,
            .description = algo ? algo->description() : QString(),
            .icon = QStringLiteral("view-split-left-right"),
            .isNone = false,
            .metadata = {{QStringLiteral("algorithmId"), algoId}},
        });
    }
    presets.append(PhosphorEngine::PlacementModePreset{
        .id = PhosphorLayout::LayoutId::makeAutotileId(QString(PhosphorZones::NoTilingAlgorithm)),
        .name = QStringLiteral("None"),
        .description = {},
        .icon = {},
        .isNone = true,
        .metadata = {{QStringLiteral("algorithmId"), QString(PhosphorZones::NoTilingAlgorithm)}},
    });
    return presets;
}

bool AutotileEngine::applyPreset(const QString& screenId, const QString& presetId, bool sessionOnly)
{
    if (screenId.isEmpty()) {
        return false;
    }
    if (PhosphorLayout::LayoutId::hasModePrefix(presetId) && !PhosphorLayout::LayoutId::isAutotile(presetId)) {
        return false;
    }
    const QString algoId = PhosphorLayout::LayoutId::isAutotile(presetId)
        ? PhosphorLayout::LayoutId::extractAlgorithmId(presetId)
        : presetId;
    if (algoId.isEmpty()) {
        return false;
    }
    if (algoId != PhosphorZones::NoTilingAlgorithm && m_algorithmRegistry
        && !m_algorithmRegistry->hasAlgorithm(algoId)) {
        return false;
    }
    const QString wireId = PhosphorLayout::LayoutId::makeAutotileId(algoId);
    if (m_layoutManager) {
        const int desktop = m_layoutManager->currentVirtualDesktopForScreen(screenId);
        const QString activity = m_layoutManager->currentActivity();
        if (sessionOnly) {
            PhosphorZones::LayoutRegistry::AssignmentUpdate update;
            update.screenId = screenId;
            update.virtualDesktop = desktop;
            update.activity = activity;
            update.entry = m_layoutManager->assignmentEntryForScreen(screenId, desktop, activity);
            update.entry.setModeId(QString(PhosphorLayout::ModeId::Autotile));
            update.entry.setPayload(QString(PhosphorLayout::ModeId::Autotile), algoId);
            m_layoutManager->setSessionAssignmentEntries({update});
        } else if (!m_layoutManager->assignLayoutById(screenId, desktop, activity, wireId)) {
            return false;
        }
        if (algoId != PhosphorZones::NoTilingAlgorithm && isActiveOnScreen(screenId)) {
            retile(screenId);
        }
        return true;
    }
    if (sessionOnly || algoId == PhosphorZones::NoTilingAlgorithm) {
        return false;
    }
    setAlgorithm(algoId);
    return true;
}

PhosphorEngine::PlacementModeDragModel AutotileEngine::dragPolicyForScreen(const QString& screenId) const
{
    return isActiveOnScreen(screenId) ? PhosphorEngine::PlacementModeDragModel::DragInsert
                                      : PhosphorEngine::PlacementModeDragModel::Passthrough;
}

QVariantMap AutotileEngine::overlayVisualModel(const QString& screenId, const QString& role,
                                               const QVariantMap& params) const
{
    Q_UNUSED(params)
    QVariantMap result;
    result.insert(QStringLiteral("modeId"), modeId());
    result.insert(QStringLiteral("role"), role);
    result.insert(QStringLiteral("active"), isActiveOnScreen(screenId));
    result.insert(QStringLiteral("algorithmId"), effectiveAlgorithmId(screenId));
    if (const auto* state = stateForScreen(screenId)) {
        result.insert(QStringLiteral("tiledWindowCount"), state->tiledWindowCount());
    }
    return result;
}

QVariantMap AutotileEngine::describeContextOsd(const QString& screenId, const QString& payload) const
{
    const QString algoId = !payload.isEmpty() ? payload : effectiveAlgorithmId(screenId);
    const PhosphorTiles::TilingAlgorithm* algo = m_algorithmRegistry ? m_algorithmRegistry->algorithm(algoId) : nullptr;
    return {
        {QStringLiteral("modeId"), modeId()},
        {QStringLiteral("screenId"), screenId},
        {QStringLiteral("kind"), QStringLiteral("algorithm")},
        {QStringLiteral("id"), PhosphorLayout::LayoutId::makeAutotileId(algoId)},
        {QStringLiteral("algorithmId"), algoId},
        {QStringLiteral("title"), algo ? algo->name() : algoId},
    };
}

QVariantMap AutotileEngine::handoffMetadata(const QString& windowId) const
{
    const QString screenId = screenForTrackedWindow(windowId);
    return {
        {QStringLiteral("modeId"), modeId()},
        {QStringLiteral("engineId"), engineId()},
        {QStringLiteral("screenId"), screenId},
        {QStringLiteral("tracked"), isWindowTracked(windowId)},
        {QStringLiteral("tiled"), isWindowTiled(windowId)},
        {QStringLiteral("floating"), isWindowFloatingInAutotile(windowId)},
        {QStringLiteral("maximizedToEdges"), isMaximizedToEdges(windowId)},
        {QStringLiteral("slotIndex"), screenId.isEmpty() ? -1 : windowOrderIndexForWindow(screenId, windowId)},
    };
}

QVariantMap AutotileEngine::invokeModeAction(const QString& actionId, const QVariantMap& params)
{
    const QString screenId = params.value(QStringLiteral("screenId")).toString();
    if (!screenId.isEmpty()) {
        setActiveScreenHint(screenId);
    }
    if (actionId == QLatin1String("increaseMasterRatio")) {
        qreal delta = effectiveSplitRatioStep(screenId);
        if (params.contains(QStringLiteral("delta"))) {
            bool ok = false;
            const qreal parsed = params.value(QStringLiteral("delta")).toReal(&ok);
            if (!ok || !std::isfinite(parsed)) {
                return {{QStringLiteral("handled"), false}};
            }
            delta = parsed;
        }
        increaseMasterRatio(delta);
        return {{QStringLiteral("handled"), true}};
    }
    if (actionId == QLatin1String("decreaseMasterRatio")) {
        qreal delta = effectiveSplitRatioStep(screenId);
        if (params.contains(QStringLiteral("delta"))) {
            bool ok = false;
            const qreal parsed = params.value(QStringLiteral("delta")).toReal(&ok);
            if (!ok || !std::isfinite(parsed)) {
                return {{QStringLiteral("handled"), false}};
            }
            delta = parsed;
        }
        decreaseMasterRatio(delta);
        return {{QStringLiteral("handled"), true}};
    }
    if (actionId == QLatin1String("increaseMasterCount")) {
        increaseMasterCount();
        return {{QStringLiteral("handled"), true}};
    }
    if (actionId == QLatin1String("decreaseMasterCount")) {
        decreaseMasterCount();
        return {{QStringLiteral("handled"), true}};
    }
    if (actionId == QLatin1String("focusMaster")) {
        focusMaster();
        return {{QStringLiteral("handled"), true}};
    }
    if (actionId == QLatin1String("swapFocusedWithMaster")) {
        swapFocusedWithMaster();
        return {{QStringLiteral("handled"), true}};
    }
    if (actionId == QLatin1String("retile")) {
        retile(screenId);
        return {{QStringLiteral("handled"), true}};
    }
    if (actionId == QLatin1String("setAlgorithm")) {
        const QString algoId = params.value(QStringLiteral("algorithmId")).toString();
        if (!algoId.isEmpty()) {
            setAlgorithm(algoId);
            return {{QStringLiteral("handled"), true}};
        }
    }
    return {{QStringLiteral("handled"), false}};
}

QVariantMap AutotileEngine::queryModeState(const QString& screenId) const
{
    QVariantMap state = IPlacementEngine::queryModeState(screenId);
    state.insert(QStringLiteral("algorithmId"), effectiveAlgorithmId(screenId));
    if (const auto* s = stateForScreen(screenId)) {
        state.insert(QStringLiteral("tiledWindowCount"), s->tiledWindowCount());
        state.insert(QStringLiteral("floatingWindowCount"), s->floatingWindows().size());
    }
    return state;
}

bool AutotileEngine::isWindowFloating(const QString& windowId) const
{
    return isWindowFloatingInAutotile(windowId);
}

QStringList AutotileEngine::floatingWindows() const
{
    return allFloatingWindows();
}

int AutotileEngine::handoffSlotIndex(const QString& screenId, const QString& windowId) const
{
    return windowOrderIndexForWindow(screenId, windowId);
}

} // namespace PhosphorTileEngine
