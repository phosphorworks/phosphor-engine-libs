// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorsnapengine_export.h"
#include <PhosphorEngine/EngineTypes.h>
#include <PhosphorZones/AssignmentEntry.h>
#include <PhosphorEngine/IVirtualDesktopManager.h>
#include <PhosphorSnapEngine/ISnapSettings.h>
#include <PhosphorEngine/IWindowTrackingService.h>
#include <PhosphorEngine/PerScreenStates.h>
#include <PhosphorEngine/PlacementEngineBase.h>
#include <PhosphorEngine/ScreenContextTracker.h>
#include <PhosphorSnapEngine/SnapState.h>
#include <PhosphorSnapEngine/PlacementDirective.h>
#include <PhosphorProtocol/NavigationTypes.h>
#include <PhosphorProtocol/WindowTypes.h>
#include <PhosphorRules/RuleEvaluator.h>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QRect>
#include <QSet>
#include <QString>
#include <QStringList>
#include <functional>
#include <optional>
#include <memory>

namespace PhosphorZones {
class IZoneDetector;
class LayoutRegistry;
}

namespace PhosphorEngine {
class IWindowRegistry;
class PlacementModeRegistry;
}

// PhosphorRules::RuleEvaluator is included as a member type of
// std::optional below (needs a complete type at declaration); RuleSet
// is referenced only by pointer / reference, so a forward declaration would
// suffice — but including RuleEvaluator.h pulls in RuleSet.h
// transitively anyway, so leave the explicit forward decls out and let
// RuleEvaluator.h provide both.

namespace PhosphorSnapEngine {

class INavigationStateProvider;
class IZoneAdjacencyResolver;
class SnapNavigationTargetResolver;
struct SnapEvacueePark;
struct SnapPendingCarries;

/**
 * @brief Engine for manual zone-based window snapping
 *
 * Implements IPlacementEngine for screens running snapping (autotile and
 * scrolling screens have their own engines): auto-snap on window open, zone
 * navigation, floating state, rotation and resnap.
 *
 * The engine owns the per-(screen, desktop, activity) SnapState stores.
 * WindowTrackingService is the facade the daemon writes through, and it
 * keeps the placement records and the float-back geometry.
 *
 * @see PhosphorEngine::IPlacementEngine, AutotileEngine, WindowTrackingService
 */
class PHOSPHORSNAPENGINE_EXPORT SnapEngine : public PhosphorEngine::PlacementEngineBase
{
    Q_OBJECT

public:
    explicit SnapEngine(PhosphorZones::LayoutRegistry* layoutManager,
                        PhosphorEngine::IWindowTrackingService* windowTracker,
                        PhosphorZones::IZoneDetector* zoneDetector, PhosphorEngine::IVirtualDesktopManager* vdm,
                        QObject* parent = nullptr);
    ~SnapEngine() override;

    /// Current virtual desktop (1-based; 0 when no virtual-desktop manager
    /// is wired) and activity, forwarded from the injected managers.
    /// Public for symmetry with AutotileEngine's analogous accessors and
    /// to keep the engine's "current context" surface coherent — the
    /// daemon uses `Daemon::currentDesktop()` / `Daemon::currentActivity()`
    /// directly rather than going through the engine.
    /// `currentActivity()` is read throughout the engine's sources; the no-arg
    /// `currentVirtualDesktop()` has no in-tree caller. Note the fallback it
    /// mirrors lives in IVirtualDesktopManager, not here:
    /// currentVirtualDesktopForScreen goes straight to the VDM's
    /// currentDesktopForScreen and never routes through this accessor. Both
    /// stay public so a future adaptor that wants the engine's own view (e.g.
    /// for a per-engine OSD) doesn't have to wire its own VDM.
    int currentVirtualDesktop() const;
    /// This screen's current virtual desktop (Plasma 6.7 per-output virtual
    /// desktops, #648). Goes STRAIGHT to the VDM's currentDesktopForScreen —
    /// the per-screen-to-global fallback lives inside IVirtualDesktopManager,
    /// not here, so this never routes through currentVirtualDesktop().
    int currentVirtualDesktopForScreen(const QString& screenId) const;
    QString currentActivity() const;

    /// Whether @p screenId resolves to SNAPPING mode in its current
    /// (desktop, activity) context — the same verdict resolveWindowRestore's
    /// screen-mode ownership gate reads, permissive when no layout manager is
    /// wired (tests). Public for the SnapAdaptor: its open claim names the
    /// opening screen's engine from it, and its DesktopArrival held-zone
    /// re-apply only runs on a screen that snaps (a re-statement of a zone on
    /// a screen another engine runs would fight that engine).
    bool isSnapModeScreen(const QString& screenId) const;

    /// Resolve the zone on @p screenId's @p targetDesktop layout that is
    /// positionally equivalent to @p currentZoneId (1-based index of zones sorted
    /// by number), plus its pixel geometry. Returns an empty pair when the target
    /// desktop has no layout, no matching slot, or invalid geometry. The layout is
    /// that of @p targetActivity, or of the current activity without one. Public (like
    /// the desktop/activity accessors) so cross-surface handoff logic and tests
    /// can map a window's slot onto another desktop's layout.
    std::pair<QString, QRect>
    resolveCrossDesktopZone(const QString& currentZoneId, const QString& screenId, int targetDesktop,
                            const std::optional<QString>& targetActivity = std::nullopt) const;

    /// The zone a window ENTERS crossing onto @p neighbourScreen in @p direction: the edge zone facing back
    /// toward the source (crossing "right" enters the left-edge zone), on @p desktop's layout (<= 0: the one
    /// shown). Empty with no adjacency resolver or no such zone. The cross-mode handoff lands a window there,
    /// and the cross-mode focus and swap read their target there.
    QString entryZoneForCrossing(const QString& direction, const QString& neighbourScreen) const;
    QString entryZoneForCrossing(const QString& direction, const QString& neighbourScreen, int desktop) const;

    /// The window snapped to @p zoneId on @p screenId in the context the screen
    /// shows, or empty if the zone has no window there that is not minimized. Read by the cross-mode
    /// swap (its partner when THIS engine is the target) and the cross-mode
    /// focus (the window to activate).
    QString windowInZoneOnScreen(const QString& zoneId, const QString& screenId) const;

    // ═══════════════════════════════════════════════════════════════════════════
    // IPlacementEngine — lifecycle
    // ═══════════════════════════════════════════════════════════════════════════

    bool isActiveOnScreen(const QString& screenId) const override;
    /// True when snapping is globally enabled. Read by the daemon's shortcut dispatch after the
    /// router picks the engine (the router itself asks only isActiveOnScreen), by
    /// resolveWindowRestore's kill switch and by the no-match float default. Without this
    /// override SnapEngine inherits IPlacementEngine's `return false` default,
    /// which made every snap engine a no-op to any isEnabled() caller.
    bool isEnabled() const noexcept override;
    /// Snapping is on and not disabled in @p key's (screen, desktop, activity) context. Where it is off, a layout
    /// switch moves no window, so the stale-zone prune keeps the zones there.
    bool snapsInContext(const PhosphorEngine::PlacementStateKey& key) const;
    using IPlacementEngine::windowOpened;
    void windowOpened(const QString& windowId, const QString& screenId, int minWidth, int minHeight) override;

    /**
     * @brief Predicate deciding whether snapping may place a window on
     *        (@p screenId, @p desktop, @p activity), so nothing is placed in a
     *        context the user disabled snapping for.
     *
     * True if the context is active for snap mode. The daemon injects it (the
     * engine library is settings-agnostic). Asked for the desktop a restore puts the window ONTO
     * (not always the one the screen shows), the context a SnapToZone rule
     * targets, or the opening screen's current desktop for the auto-snap
     * levels. Applied by, among others, resolveWindowRestore, the desktop
     * carry, the adoption's remembered-zone restore, the membership re-apply,
     * the layout-switch resnap, the rotation and the landing of a keyboard
     * move or swap (#461 item 7, F445, F208). Unset, every context is active.
     */
    using ShouldRestorePredicate = std::function<bool(const QString& screenId, int desktop, const QString& activity)>;

    /**
     * @brief Inject the disabled-context placement gate. See ShouldRestorePredicate.
     *
     * Ownership: the caller keeps any captured state valid for the engine's lifetime. To detach safely, clear
     * via `setShouldRestorePredicate({})` before destroying the captured object.
     */
    void setShouldRestorePredicate(ShouldRestorePredicate predicate)
    {
        m_shouldRestorePredicate = std::move(predicate);
    }

    /**
     * @brief Predicate consulted in `resolveWindowRestore` to decide whether a
     *        FLOATED window should have its previous global position restored
     *        on open. (Snapping is two-state: snapped, or floated.)
     *
     * Keyed by the live windowId so the daemon closure can evaluate the
     * per-window RestorePosition rule from its WindowRegistry, falling back to
     * the `snappingRestoreFloatedWindowsOnLogin` setting. Returns true to
     * restore the position, the ONE thing it governs for a FLOATED record:
     * such a record always re-marks the window floating, but its position is
     * re-applied only when the predicate opts in, the rect is not a managed
     * size (a zone-sized "free" rect is a spawn frame) and this is no re-entry
     * (the window's own record, any reason but Open). A declined move still
     * gets a first placement its free SIZE. When UNSET (default), a floated
     * record is consumed only on the screen it reopens on and is marked
     * floating without a move, the path unit tests rely on.
     */
    using RestorePositionPredicate = std::function<bool(const QString& windowId)>;

    /// Inject the unsnapped-position-restore gate (see RestorePositionPredicate). Same lifetime contract as
    /// setShouldRestorePredicate: clear with `{}` before destroying any captured state.
    void setRestorePositionPredicate(RestorePositionPredicate predicate)
    {
        m_restorePositionPredicate = std::move(predicate);
    }

    /**
     * @brief Predicate consulted in `resolveWindowRestore` to decide whether a
     *        window that was SNAPPED at logout should be restored to its recorded
     *        zone on reopen/login (the "managed restore").
     *
     * The snapped-to-zone analogue of @ref RestorePositionPredicate. Keyed by
     * the live windowId so the daemon closure stays settings-agnostic (LGPL
     * boundary). The daemon wires it to `restoreWindowsToZonesOnLogin` and the
     * per-window SetRestoreToZoneOnLogin rule. It governs an Open and a FIFO
     * match only: a re-entry of the window's own record skips it.
     *
     * When it returns false the stored snap is not re-applied and the window
     * falls through to the auto-snap chain, as a disabled-context rejection
     * does. It governs every zone the record remembers, not only the restore
     * desktop's: a FLOATED record's zones on its other desktops are seeded into
     * their stores only when it opts in, and a decline, on either leg, forgets
     * every per-desktop zone the record keeps. The forget is durable, so the
     * adoption on a first visit to another of the window's desktops does not
     * put the declined zone back either. Asked only where the record remembers
     * a zone. When UNSET (default) snapped records restore unconditionally,
     * the behavior unit tests rely on. Independent of
     * @ref ShouldRestorePredicate (the disabled-context gate); both must opt in.
     */
    using ManagedRestorePredicate = std::function<bool(const QString& windowId)>;

    /// Inject the managed (snapped-to-zone) restore gate (see ManagedRestorePredicate). Same lifetime contract as
    /// setRestorePositionPredicate: clear with `{}` before destroying any captured state.
    void setManagedRestorePredicate(ManagedRestorePredicate predicate)
    {
        m_managedRestorePredicate = std::move(predicate);
    }

    /// Ends the zones in the record of @p windowId, which names @p screenId, when the managed restore gate declines
    /// them. The floats stay. For a genuine open on a tiling desktop, where no restore of snapping does this.
    void forgetDeclinedZones(const QString& windowId, const QString& screenId);

    /**
     * @brief Whether the desktop session is in its login phase.
     *
     * On a genuine open in the login phase, `resolveWindowRestore` may restore
     * a sibling's record snapped on another connected output
     * (PhosphorEngine::loginCrossOutputSnapRestore, #1381). The daemon wires
     * it to WindowTrackingService::inLoginPhase, the same answer the open
     * claim reads. When UNSET (default), no open is a login open.
     */
    using LoginPhasePredicate = std::function<bool()>;

    /// Inject the login-phase gate (see LoginPhasePredicate). Same lifetime contract as
    /// setRestorePositionPredicate: clear with `{}` before destroying any captured state.
    void setLoginPhasePredicate(LoginPhasePredicate predicate)
    {
        m_loginPhasePredicate = std::move(predicate);
    }

    /**
     * @brief Whether a window stands on another screen than its record names.
     *
     * Asked before a take that no restore requested: when a desktop or activity shows (@p isVisit), or after a change
     * of the window. Such a window keeps its record until its restore, or until the check of the host at the start
     * releases it. When UNSET (default), no window left its screen.
     */
    using LeftScreenPredicate = std::function<bool(const QString& windowId, bool isVisit)>;

    /// Inject the left-screen check (see LeftScreenPredicate). Same lifetime contract as setManagedRestorePredicate.
    void setLeftScreenPredicate(LeftScreenPredicate predicate)
    {
        m_leftScreenPredicate = std::move(predicate);
    }

    /// Whether the records and the windows count the desktops in the same way now. They do not while the list of
    /// desktops changes, or while the first one is late. When unset (default), they do.
    using DesktopNumbersPredicate = std::function<bool()>;

    /// Inject the check of the desktop numbers. Same lifetime contract as setManagedRestorePredicate.
    void setDesktopNumbersPredicate(DesktopNumbersPredicate predicate)
    {
        m_desktopNumbersPredicate = std::move(predicate);
    }

    /// The daemon's live mode resolver (its ScreenModeRouter, an unclaimed tiling mode downgraded to Snapping).
    /// isActiveOnScreen, isSnapModeScreen, the capture gate and isTilingOutput consult it, so a screen ENTERING a
    /// tiling mode can still presave its snap state, which the raw cascade would refuse. Unset, isActiveOnScreen
    /// falls back to "no other mode active" and the others to the registry's cascade. Clear with {} at teardown.
    using LiveModeResolver = std::function<PhosphorZones::AssignmentEntry::Mode(const QString& screenId)>;
    void setLiveModeResolver(LiveModeResolver resolver)
    {
        m_liveModeResolver = std::move(resolver);
    }

    /// String-keyed live mode resolver taking precedence over LiveModeResolver.
    using LiveModeIdResolver = std::function<QString(const QString& screenId)>;
    void setLiveModeIdResolver(LiveModeIdResolver resolver)
    {
        m_liveModeIdResolver = std::move(resolver);
    }

    /// The mode the daemon resolves for a (screenId, desktop, activity) context, in view or hidden: readoptParked
    /// takes a parked zone back only into one answered Snapping (F1137). Unset, the raw assignment answers. A
    /// floating handoffReceive floats only in one answered Snapping too, and anywhere while it is unset.
    using ContextModeResolver =
        std::function<PhosphorZones::AssignmentEntry::Mode(const QString&, int, const QString&)>;
    void setContextModeResolver(ContextModeResolver resolver)
    {
        m_contextModeResolver = std::move(resolver);
    }

    /// String-keyed context mode resolver taking precedence over ContextModeResolver.
    using ContextModeIdResolver = std::function<QString(const QString&, int, const QString&)>;
    void setContextModeIdResolver(ContextModeIdResolver resolver)
    {
        m_contextModeIdResolver = std::move(resolver);
    }

    /**
     * @brief Predicate deciding whether an opening window should start FLOATING
     *        because a "Float this app" rule matched it. Daemon-injected,
     *        keyed by the live windowId, evaluated on the window-open path. When
     *        UNSET (default) no window is rule-floated and the engine keeps its
     *        historical open behavior (path unit tests rely on this). Same
     *        lifetime contract as setRestorePositionPredicate — clear with `{}`
     *        before destroying any state the closure captured.
     */
    /// Takes the OPENING SCREEN as well, so the resolver can stamp ScreenId and derive Mode — without which a rule
    /// pairing either with Float is silently inert.
    using FloatPredicate = std::function<bool(const QString& windowId, const QString& screenId)>;

    void setFloatPredicate(FloatPredicate predicate)
    {
        m_floatPredicate = std::move(predicate);
    }

    /**
     * @brief Predicate deciding whether an unfloat with NO remembered
     *        pre-float zone falls back to a zone anyway (the
     *        SetUnfloatFallbackToZone rule layered over the global
     *        `unfloatFallbackToZone` setting — the predicate itself
     *        implements rule ?? config). Daemon-injected, keyed by the live
     *        windowId plus the RESOLVED restore screen (so the resolver can
     *        stamp ScreenId and derive Mode), consulted inside
     *        resolveFallbackUnfloatGeometry — which covers both the live
     *        user-toggle unfloat and SnapAdaptor::calculateUnfloatRestore.
     *        When UNSET (default) the engine reads the ISnapSettings bool
     *        directly, preserving the historical behavior the unit tests
     *        rely on. Same lifetime contract as setFloatPredicate — clear
     *        with `{}` before destroying any state the closure captured.
     */
    using UnfloatFallbackPredicate = std::function<bool(const QString& windowId, const QString& screenId)>;

    void setUnfloatFallbackPredicate(UnfloatFallbackPredicate predicate)
    {
        m_unfloatFallbackPredicate = std::move(predicate);
    }

    /**
     * @brief Resolver yielding the open-placement directive — SnapToZone ordinals
     *        and/or zone names, plus an optional RouteToScreen target and an
     *        optional RouteToDesktop target — for an opening window because a placement rule matched
     *        it. Daemon-injected, keyed by the live windowId plus the screen the
     *        window is opening on (so a rule carrying a `ScreenId` constraint
     *        resolves against the window's current screen). The open path
     *        (resolveWindowRestore) resolves it ONCE per pass and feeds the same
     *        directive to calculateSnapToPlacementRule and to the desktop its
     *        float terminals pin to; the Meta+F unfloat's rule tier and the
     *        Snap.snapToAppRule bus slot resolve it on their own. See
     *        PlacementDirective. Both lists empty ⇒ no SnapToZone rule matched;
     *        multiple targets across the two lists request a zone span (their
     *        unioned bounding rect). The engine stays settings/rule-store-agnostic
     *        (LGPL boundary) — it only asks.
     *
     *        Not a pure query. The daemon's resolver hands the open's routing
     *        verdict (the desktop and monitor its routing pass sent the window
     *        to, a realized RouteToWorkspace included) to the FIRST resolve of
     *        the pass and to nothing after it, so a second resolve in the same
     *        pass sees only the rules' own RouteToScreen and RouteToDesktop.
     *        Resolve once and pass the directive along. When UNSET (default) no
     *        window is rule-snapped and the engine keeps its historical open
     *        behavior (path unit tests rely on this). Same lifetime contract as
     *        setFloatPredicate — clear with `{}` before destroying any captured state.
     */
    using PlacementZonesResolver = std::function<PlacementDirective(const QString& windowId, const QString& screenId)>;

    void setPlacementZonesResolver(PlacementZonesResolver resolver)
    {
        m_placementZonesResolver = std::move(resolver);
    }

    /// A no-op: snap's close is WindowTrackingService-driven (WTS::windowClosed
    /// clears the window's SnapState), so the daemon's engine close loop skips it.
    void windowClosed(const QString& windowId) override;

    /// Track the window currently under an interactive move (empty clears) so
    /// late zone reclamation never pulls a dragged window out of the user's hand.
    void setInteractiveDragWindow(const QString& windowId) override;

    /// Reclaim remembered snapping zones for contexts whose effective layout or
    /// snapping mode just changed. Windows currently busy (dragged, minimized,
    /// maximized, fullscreen) or already snapped/floating in the context wait.
    void reclaimWaitingZonesForContexts(const QList<PhosphorEngine::PlacementStateKey>& contexts);

    /// Forget a waiting zone for @p rawWindowId when it holds no live zone there.
    /// Uses @p screenHint, or falls back to the live or recorded screen when empty.
    void clearWaitingZone(const QString& rawWindowId, const QString& screenHint = QString());

    /// The key of the store that genuinely holds @p windowId, in ANY context:
    /// membership-grade, NOT scoped to the screen's current desktop. Read by
    /// isWindowTracked's multi-desktop arm, toggleWindowFloat's managed test,
    /// the Snap adaptor's swapWindowsById and the WindowTracking state query;
    /// the daemon's desktop reconcile asks only the lifecycle engines. The
    /// globals holder is excluded (it has no desktop identity).
    std::optional<PhosphorEngine::PlacementStateKey> heldKeyForWindow(const QString& windowId) const override;

    /// Silently release every membership off @p keepScreenId (every one when it
    /// is empty): zone with the last-used naming it, float bit, residence,
    /// pre-float home and persisted per-desktop entry. Emits nothing.
    void releaseWindowOffScreen(const QString& windowId, const QString& keepScreenId) override;

    /// Whether snapping holds @p windowId on the screen of @p key, but only in
    /// other contexts. A write for the window then goes to one of those.
    bool holdsOnlyBeside(const QString& windowId, const PhosphorEngine::PlacementStateKey& key) const;

    /// Silently release every membership @p windowId holds outside where it
    /// actually is: one off @p screenId (in any spelling of it), and, when
    /// @p span is known, one in a context @p span does not cover. This is what
    /// a refused workspace move leaves behind: the snap-target handoff
    /// re-keyed the window into the destination's store before the compositor
    /// was asked, and the compositor kept the window where it was. Each
    /// membership goes the way releaseWindowOffScreen releases one (zone with
    /// the last-used naming it, float bit, residence, pre-float home and
    /// persisted per-desktop entry), and a pre-float home off @p screenId goes
    /// too. An unknown span releases only the memberships off @p screenId.
    ///
    /// Emits nothing. The answer lists each released (window, key) in
    /// MembershipReconcileResult::released so the caller drives the placement
    /// re-capture and the effect's zone mirror as it does after a membership
    /// pass.
    PhosphorEngine::MembershipReconcileResult releaseWindowOutsideSpan(const QString& windowId, const QString& screenId,
                                                                       const PhosphorEngine::DesktopSpan& span);

    // Evacuee park (src/evacueepark.cpp; the contract is IPlacementEngine's).
    QStringList parkOutput(const QString& physicalScreenId) override;
    bool readoptParked(const QString& windowId, const QString& parkedPhysicalId,
                       const QString& returnedPhysicalId) override;
    void dropParked(const QString& windowId, const QString& physicalScreenId, int desktop,
                    const QString& activity) override;
    bool hasParked(const QString& windowId, const QString& physicalScreenId) const override;
    /// Drops what is parked for @p windowId on the monitor of @p key and does not fit beside a place in @p key: that of
    /// the same desktop and activity, and those on another part of a split monitor.
    void dropParkedBeside(const QString& windowId, const PhosphorEngine::PlacementStateKey& key);
    QList<PhosphorEngine::WaitingPlace> parkedPlaces(const QString& windowId,
                                                     const QString& physicalScreenId) const override;
    void restoreParked(const QString& windowId, const QString& physicalScreenId,
                       const QList<PhosphorEngine::WaitingPlace>& places) override;
    /// Whether @p windowId has a live (non-frozen) float parked for @p physicalScreenId.
    bool hasActiveParkedFloat(const QString& windowId, const QString& physicalScreenId) const;
    /// Whether @p windowId has a live (non-frozen, non-minimize) user float parked for @p physicalScreenId.
    bool hasActiveParkedUserFloat(const QString& windowId, const QString& physicalScreenId) const;
    /// Marks live snapping floats on non-snapping contexts as frozen memory, and
    /// unmarks floats on contexts that run snapping again.
    void syncFrozenFloats();
    /// Marks live snapping floats of @p windowId on non-snapping contexts (and any
    /// screenless global float) as frozen memory when another engine adopts @p windowId.
    void markFloatsOutsideSnapping(const QString& windowId);

    void windowFocused(const QString& windowId, const QString& screenId) override;
    void toggleWindowFloat(const QString& windowId, const QString& screenId) override;
    void setWindowFloat(const QString& windowId, bool shouldFloat, const QString& screenId = QString()) override;
    void saveState() override;
    void loadState() override;

    // Layout capability (see IPlacementEngine's Layout capability section)
    /// Snap placement is driven by user-selectable zone layouts.
    LayoutSupport layoutSupport() const override
    {
        return LayoutSupport::Placement;
    }

    // Cross-engine handoff
    QString engineId() const override
    {
        return QStringLiteral("snap");
    }
    QString modeId() const override;
    bool isMasterEnabled() const override;
    bool shouldClaimContext(const PhosphorEngine::ContextClaimQuery& query) const override;
    QString formatActiveLayoutId(const QString& payload) const override;
    std::optional<QString> parseLayoutId(const QString& id) const override;
    QList<PhosphorEngine::PlacementModePreset> availablePresets(const QString& screenId) const override;
    bool applyPreset(const QString& screenId, const QString& presetId, bool sessionOnly) override;
    PhosphorEngine::PlacementModeDragModel dragPolicyForScreen(const QString& screenId) const override;
    QVariantMap overlayVisualModel(const QString& screenId, const QString& role,
                                   const QVariantMap& params) const override;
    QVariantMap describeContextOsd(const QString& screenId, const QString& payload) const override;
    bool isMaximizedToEdges(const QString& windowId) const override;
    QVariantMap handoffMetadata(const QString& windowId) const override;
    QVariantMap invokeModeAction(const QString& actionId, const QVariantMap& params) override;
    QVariantMap queryModeState(const QString& screenId) const override;
    bool isWindowFloating(const QString& windowId) const override;
    QString entryWindowForCrossing(const QString& screenId, const QString& direction) const override;
    QStringList handoffSourceZones(const QString& windowId) const override;
    QStringList handoffEntryZones(const QString& screenId, const QString& direction) const override;
    void handoffReceive(const HandoffContext& ctx) override;
    /// Per context: keeps a membership on another desktop still in snapping
    /// mode (the window stays snapped there); forgets the window otherwise.
    void handoffRelease(const QString& windowId) override;
    /// Keeps the zones of a snapped window that leaves for its own workspace.
    /// A trip to a desktop that another engine runs releases them, and the
    /// return (handoffReceive into the context it left) takes them back.
    void holdForOwnWorkspace(const QString& windowId) override;
    void dropOwnWorkspaceHold(const QString& windowId) override;
    QJsonObject ownWorkspaceHoldJson(const QString& windowId) const override;
    void restoreOwnWorkspaceHold(const QString& windowId, const QJsonObject& hold) override;
    QString screenForTrackedWindow(const QString& windowId) const override;
    /// Whether some store of this engine holds the window, in any context:
    /// snapped, snap-floated, a residence, a screenless float in the global
    /// holder, or another desktop's store (heldKeyForWindow). Read by, among
    /// others, the daemon's handoff verification and its float routing's
    /// source and destination picks.
    bool isWindowTracked(const QString& windowId) const override;

    /// Whether a resnap that finds nothing says so (no_windows_to_resnap): a
    /// user verb does, a layout switch or a settings reflow does not.
    enum class ResnapFeedback {
        Report,
        Silent
    };

    /// Resnap a switch's populated buffer into the new layouts: a window back in
    /// the layout it was snapped in gets the zones of it that layout still
    /// holds (a span stays a span), any other window the zone at its primary
    /// zone's position, or its pre-tile geometry when the new layout has no
    /// zone there.
    void resnapToNewLayout();
    void resnapToNewLayout(ResnapFeedback feedback);

    /// Re-apply the zones windows hold, on @p screenFilter (all when empty),
    /// only @p onlyWindows when it is not empty. Reports.
    void resnapCurrentAssignments(const QString& screenFilter = QString(), const QSet<QString>& onlyWindows = {});
    void resnapCurrentAssignments(const QString& screenFilter, const QSet<QString>& onlyWindows,
                                  ResnapFeedback feedback);

    /// No in-tree caller (the SnapAdaptor slot of this name calls
    /// calculateResnapEntriesFromAutotileOrder and commits the batch itself); kept
    /// as installed API. Falls back to the current zones when the order yields nothing.
    void resnapFromAutotileOrder(const QStringList& autotileWindowOrder, const QString& screenId);

    /**
     * @brief Calculate resnap entries from autotile order WITHOUT emitting signal
     *
     * Returns the entries without committing them, falling back to the current-assignment entries
     * when the order yields nothing. Its caller is the SnapAdaptor's single-screen D-Bus slot; the
     * daemon's multi-screen autotile → snap batch calls calculateResnapFromAutotileOrder with its pre-claims.
     *
     * @param autotileWindowOrder Ordered list of window IDs from autotile engine
     * @param screenId Screen to resnap on
     * @param preClaimedZoneIds Zones another producer is already restoring into: they seed the claim
     *        ledger so the positional fallback never reuses one (two windows, one zone).
     * @return Vector of PhosphorEngine::ZoneAssignmentEntry (may be empty)
     */
    QVector<PhosphorEngine::ZoneAssignmentEntry>
    calculateResnapEntriesFromAutotileOrder(const QStringList& autotileWindowOrder, const QString& screenId,
                                            const QStringList& preClaimedZoneIds = {});

    /**
     * @brief Calculate snap-all-windows assignments without applying them
     * @param windowIds List of window IDs to snap
     * @param screenId Screen to snap on
     * @return the snap-all entries the KWin effect applies
     */
    PhosphorProtocol::SnapAllResultList calculateSnapAllWindows(const QStringList& windowIds, const QString& screenId);

    /**
     * @brief Emit a single batched resnapToNewLayoutRequested signal
     *
     * Serializes the given entries and emits the D-Bus signal once.
     * Used by the daemon to combine entries from multiple screens into
     * one signal, eliminating the per-screen race condition.
     *
     * @param entries Combined PhosphorEngine::ZoneAssignmentEntry vector from all screens
     */
    void emitBatchedResnap(const QVector<PhosphorEngine::ZoneAssignmentEntry>& entries);

    /**
     * @brief Request the KWin effect to collect and snap all unsnapped windows
     * @param screenId Screen to operate on
     */
    void snapAllWindows(const QString& screenId);

    // ═══════════════════════════════════════════════════════════════════════════
    // Window restore (auto-snap on window open)
    // ═══════════════════════════════════════════════════════════════════════════

    /**
     * @brief Resolve auto-snap for a newly opened window
     *
     * A matched SnapToZone rule (chain level 1) outranks any stored placement
     * (the store still re-binds the record first, so the float-back geometry
     * survives). Otherwise the WindowPlacementStore reopens the window from a
     * record it may restore WHERE IT OPENS (its own, on its screen; another
     * instance's, on its output), never one that would move it to another
     * monitor; a window whose own record names another screen left it and is
     * released. Then levels 2 (empty zone) and 3 (last-used zone). A window
     * nothing places is FLOATED; a re-entry never re-snaps a floating one.
     *
     * @param windowId Window identifier
     * @param screenId Screen where the window appeared
     * @param sticky Whether the window is on all desktops
     * @param reason Why this resolve runs: gates the size restore, the FIFO, a re-entry re-snap and a leaver's rule.
     * @return PhosphorEngine::SnapResult with geometry and zone info, or PhosphorEngine::SnapResult::noSnap()
     */
    PhosphorEngine::SnapResult
    resolveWindowRestore(const QString& windowId, const QString& screenId, bool sticky,
                         PhosphorEngine::RestoreReason reason = PhosphorEngine::RestoreReason::Open);

    // ═══════════════════════════════════════════════════════════════════════════
    // Placement mode registry reference (for isActiveOnScreen fallback routing)
    // ═══════════════════════════════════════════════════════════════════════════

    /// Set the shared placement mode registry for screen ownership queries
    /// when no live mode resolver closure is wired. Not owned.
    void setModeRegistry(const PhosphorEngine::PlacementModeRegistry* registry);

    /// Attach the daemon's shared window registry. Threaded into every SnapState
    /// (the per-screen stores, the global-scalar holder, and any created later)
    /// plus the engine's own canonicalization so the reverse map keys on the same
    /// stable first-seen composite the stores do (issue #628). Not owned.
    ///
    /// Overrides IPlacementEngine::setWindowRegistry(QObject*): the interface hands
    /// engines a QObject carrying the registry and each casts to its concrete type.
    void setWindowRegistry(QObject* registry) override;

    // ═══════════════════════════════════════════════════════════════════════════
    // Per-screen state resolution
    //
    // The engine owns one SnapState per (screen, desktop, activity)
    // PlacementStateKey (via PerScreenStates) plus a single global-scalar holder
    // (m_globals, keyed under the empty-screen sentinel). Each per-key store now
    // tracks its OWN last-used zone; m_globals keeps the user-snapped classes (a
    // per-app preference, not a placement) and the single representative last-used
    // restored from disk. A window is placed under the key derived from its
    // screen on first snap/float; a window present on several desktops holds
    // a membership, and its own zone, in one store per desktop (the
    // membership map is authoritative). Its screen is a per-window value; a
    // pinned write naming another screen re-homes it (stateForWindowOnScreen).
    // ═══════════════════════════════════════════════════════════════════════════

    /// The SnapState that owns @p windowId (via the reverse map), or the global
    /// holder when the window is untracked — NEVER null (the holder is
    /// constructed in the ctor; see the fallback rationale on the definition).
    /// An untracked window then reads the holder's per-window data: empty, except
    /// a screenless float parked there (isFloating and commitSnapImpl read it). Never
    /// creates. Callers must not null-check the result as a tracked/untracked
    /// test; use isWindowTracked() for that.
    SnapState* stateForWindow(const QString& windowId);
    const SnapState* stateForWindow(const QString& windowId) const;

    /// The global-scalar holder (last-used-zone + user-snapped classes). Also the
    /// fallback home for screenless float bookkeeping. Never null after construction.
    SnapState* globalState() const
    {
        return m_globals;
    }

    /// The global-scalar holder (alias of globalState), for callers that only need the last-used-zone / user-snapped
    /// scalars; per-window data lives in the per-screen stores, reached via stateForWindow.
    SnapState* snapState() const
    {
        return m_globals;
    }

    /// Every SnapState the engine owns, including the global holder, for whole-store
    /// enumerations (occupied zones, snapped/floating windows, flat-map views).
    QList<SnapState*> allSnapStates() const;

    /// Resolve-or-register the state @p windowId's data belongs in for a write on @p screenId, and return it. With
    /// @p desktop pinned (>= 1) that is the store for (screen, desktop, activity), created and granted a membership
    /// on first use: a commit that names a desktop other than the one the screen is showing (a RouteToDesktop rule, a
    /// cross-desktop move, a restore onto a background desktop) has to land in THAT desktop's store, or the
    /// membership pass reads the store's key as the assignment's desktop and releases it on the next switch. A pinned
    /// write naming another screen than the window's tracked one re-homes it there first: a window is on one screen.
    /// In the daemon every zone commit is pinned (commitSnap pins the screen's current desktop from the desktop
    /// manager, a copy the daemon keeps in step with the key in view). Unpinned (0: restoreFocusedWindow's float, a
    /// handoff naming no desktop, every write in a fixture without a desktop manager), a tracked window keeps its
    /// primary store whatever screen it names, and a first placement derives the key from the screen's current
    /// context, or takes the global holder when screenless. Public so the WTS facade routes its writes here.
    SnapState* stateForWindowOnScreen(const QString& windowId, const QString& screenId, int desktop = 0);

    /// Drop every membership @p windowId holds AND its data in each member store (closed / removed): a window on
    /// several desktops holds a zone in each, and clearing only the one in view left a dead zone occupant.
    void forgetWindow(const QString& windowId);
    /// Whether @p state holds a MEMBERSHIP for @p windowId, not a leftover from
    /// before a re-key (the WTS facade's aggregate walks, via the resolver seam).
    bool holdsWindowInState(const QString& windowId, const SnapState* state) const;
    /// The key @p state is filed under; nullopt for the global holder or a foreign store.
    std::optional<PhosphorEngine::PlacementStateKey> keyForState(const SnapState* state) const;
    /// The screen a navigation verb on @p windowId acts on: its stored screen when snapped,
    /// else @p preferredScreen, else the cursor's, else the last active one.
    QString navigationScreenFor(const QString& windowId, const QString& preferredScreen) const;

    /// Re-home a tracked window onto the store for @p newScreenId's current
    /// context. On a screen change every membership on the screen left is
    /// released as releaseWindowOffScreen does; the float bit, auto-snap flag
    /// and residence move, re-stamped to the destination key's desktop. A
    /// same-screen move only re-keys. True when it moved.
    bool migrateWindowToScreen(const QString& windowId, const QString& newScreenId);
    /// After a split or un-split of @p physicalScreenId rewrote the stores' screen values, re-file each membership
    /// on the monitor under the key for the screen its store records (else its pre-float screen), desktop, activity
    /// and zone kept. Releases nothing (F105): left on the old key, the next pinned commit on the new id read as a
    /// move off the monitor and released the window's other desktops. Reached through the WTS resolver seam.
    void rekeyMembershipsToRecordedScreens(const QString& physicalScreenId);
    /// Re-file every membership keyed on monitor @p oldPhysicalId (its virtual screens too) under the same key on
    /// @p newPhysicalId, desktop, activity and zone kept: an EDID twin's identifier flip (F189), after the WTS facade
    /// rewrote the screen values. Nothing is released. Reached through the WTS resolver seam.
    void renameScreen(const QString& oldPhysicalId, const QString& newPhysicalId) override;

    // ═══════════════════════════════════════════════════════════════════════════
    // Current-context feed (ScreenContextTracker)
    //
    // The daemon pushes the current virtual desktop / per-output desktop (#648) /
    // activity here so currentKeyForScreen resolves a window's owning
    // (screen, desktop, activity) key, mirroring the pushes it already makes into
    // AutotileEngine. Snap keys are per-monitor first (the load-bearing #724 fix);
    // the desktop/activity dimensions match autotile's per-context semantics.
    // ═══════════════════════════════════════════════════════════════════════════

    void setCurrentDesktop(int desktop) override;
    void setCurrentDesktopForScreen(const QString& screenId, int desktop) override;
    /// A window on several desktops holds its own zone on each. The pass grants
    /// and releases memberships, carries a moved window's state and re-states the
    /// context entered (membership.cpp).
    PhosphorEngine::MembershipReconcileResult
    reconcileDesktopMemberships(const QString& screenId, const PhosphorEngine::DesktopSpanQuery& spanOf) override;
    PhosphorEngine::MembershipReconcileResult
    reconcileWindowMemberships(const QString& windowId, const PhosphorEngine::DesktopSpanQuery& spanOf) override;
    /// Point the container's primary resolution at currentKeyForScreen.
    void installContextResolver();
    /// Float @p windowId in its primary store. A window present on several desktops that holds no screen in that
    /// store (adopted into the desktop in view, never snapped there) has its screen and desktop residence recorded
    /// with the float (setFloatingOnScreen), so the capture and the cross-desktop focus walk can place it; every
    /// other float is the bare bit, as before.
    void setFloatingWithResidence(const QString& windowId, const QString& screenId);
    /// A float that comes back is one of the user when the record says so for the desktop of @p key. It has the zone
    /// of that float then.
    void takeRecordedChoice(SnapState* state, const QString& windowId, const PhosphorEngine::PlacementStateKey& key);
    /// Takes the places of a restored record besides the one of @p shown, which the caller gives.
    void takeOtherPlaces(const QString& windowId, const PhosphorEngine::WindowPlacement& record,
                         const PhosphorEngine::PlacementStateKey& shown);
    /// Where @p window is, as the membership passes count it.
    static PhosphorEngine::DesktopSpan spanOfWindow(const PhosphorEngine::WindowDesktopContext& window);
    /// The activity whose places of @p record count now: the current one, or that
    /// of the last save while none is known.
    QString recordedActivity(const PhosphorEngine::WindowPlacement& record) const;
    /// The places of a record, each with the context where it counts.
    using RecordedPlaces = QList<std::pair<PhosphorEngine::PlacementStateKey, PhosphorEngine::DesktopPlace>>;
    struct RequestedPlaces
    {
        RecordedPlaces places;
        PhosphorEngine::DesktopSpan span;
    };
    /// The places of @p record for a window that is where @p span tells.
    RecordedPlaces recordedKeys(const PhosphorEngine::WindowPlacement& record,
                                const PhosphorEngine::DesktopSpan& span) const;
    /// The record of @p windowId, when its monitor is connected and snapping holds the window on no other screen. Not
    /// one of an older program: such a window gets what its record tells for the desktop where the restore finds it.
    std::optional<PhosphorEngine::WindowPlacement> recordOnItsScreen(const QString& windowId) const;
    /// The same record, when snapping can take places from it now: snapping is on, and does not exclude the window.
    std::optional<PhosphorEngine::WindowPlacement> recordToTake(const QString& windowId) const;
    /// Whether a window that is where @p span tells left one of @p places.
    static bool hasLeftOneOf(const RecordedPlaces& places, const PhosphorEngine::DesktopSpan& span);
    /// Takes each of @p places that snapping does not hold and can hold now, and each that the window left, for the
    /// normal move. The others stay in the record.
    void takePlaces(const QString& windowId, const RecordedPlaces& places, const PhosphorEngine::DesktopSpan& span);
    /// Puts @p places of a screen that is back into the record of the window. They wait there for their layout or their
    /// mode, as after a restart.
    void keepUnseatedPlaces(const QString& windowId, const QList<PhosphorEngine::WaitingPlace>& places);
    /// Whether the record has a place in the context @p key that cannot show there now. One without an activity ends
    /// with the place that a window leaves on that desktop, so it does not count when one of @p stale is there.
    bool keepsPlaceInRecord(const QString& windowId, const PhosphorEngine::PlacementStateKey& key,
                            const QList<PhosphorEngine::PlacementStateKey>& stale) const;
    /// Whether no desktop of the window shows on @p screenId, and its place on one of them waits in the record.
    bool waitsOutOfView(const QString& windowId, const QString& screenId) const;
    /// The recorded places for a restore on @p screenId. A genuine open without the restore to zones forgets the zones.
    RequestedPlaces placesForRequest(const QString& windowId, const QString& screenId,
                                     PhosphorEngine::RestoreReason reason);
    /// Drops the recorded place of @p key, a context that a window with @p span left.
    void forgetPlace(const QString& windowId, const PhosphorEngine::PlacementStateKey& key,
                     const PhosphorEngine::DesktopSpan& span);
    /// Drops each recorded place that a window with @p span left. Snapping cannot take it, so it does not go along.
    /// Nothing ends while the desktop numbers of the record and of the window can differ.
    void endLeftPlaces(const QString& windowId, const PhosphorEngine::DesktopSpan& span);
    /// The same for a window that asks for its restore, with the desktops that it has now. A rule places the window
    /// instead, or snapping does not.
    void endLeftPlaces(const QString& windowId);
    /// Takes the places and runs the normal move, when the window left one of them while the host did not run. The
    /// answer is whether it did.
    bool moveFromRecordedPlaces(const QString& windowId, const RequestedPlaces& requested);
    /// Takes the places when snapping shows the window nowhere. The answer is whether it is so.
    bool holdOutOfView(const QString& windowId, const QString& screenId, const RequestedPlaces& requested);
    /// Whether the context @p key can give the window the recorded @p place now.
    bool canHoldPlace(const QString& windowId, const PhosphorEngine::PlacementStateKey& key,
                      const PhosphorEngine::DesktopPlace& place) const;
    /// Takes the recorded places before a move, or for a window that shows again. The places then go along or stay as
    /// the live ones do.
    void takeRecordedPlaces(const QString& windowId, const PhosphorEngine::DesktopSpan& span) override;
    /// Write the recorded @p place into the store of @p key, with no signal.
    void restorePlace(const QString& windowId, const PhosphorEngine::PlacementStateKey& key,
                      const PhosphorEngine::DesktopPlace& place);
    void setCurrentActivity(const QString& activity) override;

    // Reclaim per-(screen,desktop,activity) stores whose context no longer exists,
    // and move the live ones through a change of KWin's desktop list. Without these
    // the stores accumulate across desktop/activity/output removal (the global holder
    // has an empty screenId, so it is never a target). The daemon prunes from its
    // desktop-count / activities-changed / screenRemoved handlers; the desktop moves
    // are remapDesktops (src/desktopremap.cpp), of which the renumber is one removal.
    QSet<int> desktopsWithActiveState() const override;
    void pruneStatesForDesktop(int removedDesktop) override;
    void renumberDesktopsAfterRemoval(int removedDesktop) override;
    void remapDesktops(const PhosphorEngine::DesktopRemap& remap) override;
    void pruneStatesForActivities(const QStringList& validActivities) override;
    void pruneStatesForRemovedScreen(const QString& physicalScreenId) override;

    // Float facade over the per-screen stores (the daemon's float resolver/writer/lister route here).
    bool isFloating(const QString& windowId) const;
    void setFloating(const QString& windowId, bool floating);
    QStringList floatingWindows() const override;

    /// The no-match float-default terminal of resolveWindowRestore for a caller
    /// outside it. No in-tree caller since the tile-defer channel was removed
    /// (installed API, kept). No-op with a definite snap state, snapping off,
    /// or empty args. Pins the residence and restores the free size like the
    /// in-line terminals; the caller must establish that the screen snaps.
    /// @p placedBefore is the caller's lineage snapshot (wasPlacedByPreviousLineage).
    /// @p placedBefore has no default: false lets the resize through.
    void applyNoMatchFloatDefault(const QString& windowId, const QString& screenId,
                                  PhosphorEngine::RestoreReason reason, bool placedBefore);

    /// That snapshot, taken before anything can re-bind a slot-bearing record
    /// under this uuid. No in-tree caller (see applyNoMatchFloatDefault).
    bool wasPlacedByPreviousLineage(const QString& windowId) const;

    /// The zone of @p windowId's PRIMARY membership (the store in view when it is a
    /// member there, else its first): empty there even when another desktop holds one.
    /// Read by, among others, uncommitSnap, tryCrossDesktopMove, restoreFocusedWindow and the cross-mode handoff.
    QString zoneForWindow(const QString& windowId) const;

    // ═══════════════════════════════════════════════════════════════════════════
    // Zone adjacency resolver (for daemon-driven navigation)
    // ═══════════════════════════════════════════════════════════════════════════

    /**
     * @brief Set typed zone-adjacency resolver for directional navigation.
     *
     * Replaces the opaque QObject* setZoneDetectionAdaptor() that dispatched
     * via QMetaObject::invokeMethod. The daemon's ZoneDetectionAdaptor must
     * implement (or wrap) IZoneAdjacencyResolver.
     *
     * @param resolver Not owned; a QObject one's destroyed signal nulls it, any other must outlive SnapEngine.
     */
    void setZoneAdjacencyResolver(IZoneAdjacencyResolver* resolver);

    /// Inject the cross-surface resolver (neighbor output / desktop lookup),
    /// threaded into the navigation target resolver so a no-adjacent-zone
    /// boundary crosses into the neighboring output. Not owned.
    /// True while @p rawWindowId has an in-flight overflow move awaiting target arrival.
    bool hasPendingOverflowMove(const QString& rawWindowId) const;
    /// Clear overflow move tracking when a window closes.
    void clearOverflowTracking(const QString& rawWindowId) override;

    void setCrossSurfaceResolver(PhosphorEngine::ICrossSurfaceResolver* resolver) override;

    // ═══════════════════════════════════════════════════════════════════════════
    // Navigation state provider
    // ═══════════════════════════════════════════════════════════════════════════

    /**
     * @brief Wire the typed navigation-state provider.
     *
     * Replaces the opaque QObject* setWindowTrackingAdaptor() that dispatched
     * lastActiveWindowId / lastActiveScreenName / lastCursorScreenName /
     * frameGeometry via QMetaObject::invokeMethod. The daemon's
     * WindowTrackingAdaptor must implement (or wrap) INavigationStateProvider.
     *
     * Must be set after construction and before any navigation method is
     * called. Not owned; a QObject provider's destroyed signal nulls it, any
     * other must outlive SnapEngine.
     */
    void setNavigationStateProvider(INavigationStateProvider* provider);

    // Navigation: every verb takes the daemon's NavigationContext except
    // switchFocusBetweenFloatingAndTiling(screenId) and rotateWindowsInLayout(clockwise,
    // screenId); an empty ctx.windowId falls back to m_navState's last-active window.

    // ═══════════════════════════════════════════════════════════════════════════
    // IPlacementEngine — navigation overrides
    // ═══════════════════════════════════════════════════════════════════════════

    /// Walk to the adjacent window in @p direction and transfer keyboard focus; at the layout edge, into a
    /// neighbor output's entry zone, a tiling neighbor's engine, or the next desktop. An empty direction
    /// refuses (invalid_direction).
    void focusInDirection(const QString& direction, const PhosphorEngine::NavigationContext& ctx) override;

    /// Move the focused window into the adjacent zone in @p direction (it stacks with an occupant; swap
    /// exchanges), or snap an unsnapped one into the edge zone that way. At the layout edge it enters a
    /// neighbor output's entry zone, hands off to a tiling neighbor, or moves to the next desktop. An empty
    /// direction refuses (invalid_direction).
    void moveFocusedInDirection(const QString& direction, const PhosphorEngine::NavigationContext& ctx) override;

    /// Grow the focused window's zone span into the adjacent zone(s) in
    /// @p direction, or retract the opposite edge when nothing lies that way
    /// (pressing back toward the span undoes the last grow). An unsnapped window is snapped into the
    /// edge zone in @p direction. Never crosses outputs or desktops. An empty direction refuses (invalid_direction).
    void spanFocusedInDirection(const QString& direction, const PhosphorEngine::NavigationContext& ctx) override;

    /// Swap the focused window with the window in the adjacent zone in @p direction, exchanging whole zone
    /// sets; into an empty zone it moves (moved_to_empty). At the layout edge it swaps across a neighbor
    /// output or with a tiling neighbor, never across desktops. An empty direction refuses.
    void swapFocusedInDirection(const QString& direction, const PhosphorEngine::NavigationContext& ctx) override;

    /// Move the focused window to the layout zone with @p zoneNumber (1-based) on the screen the verb acts on
    /// (navigationScreenFor). PhosphorZones::Zone numbers outside [1,9] are rejected.
    void moveFocusedToPosition(int zoneNumber, const PhosphorEngine::NavigationContext& ctx) override;

    /// Rotate snapped windows through the layout's zone order, dispatched
    /// via IPlacementEngine. Forwards to rotateWindowsInLayout().
    void rotateWindows(bool clockwise, const PhosphorEngine::NavigationContext& ctx) override;

    /// Re-apply the zones the windows on ctx.screenId hold in the context in
    /// view. Never replays a pending layout-switch buffer.
    void reapplyLayout(const PhosphorEngine::NavigationContext& ctx) override;

    /// Re-emit the zone geometry of every non-floating window snapped in view
    /// (the shown desktop's store on a screen snap runs) so the compositor
    /// re-applies its snap border / hidden title bar after a bridge reconnect.
    /// See IPlacementEngine::reapplyManagedWindowAppearance().
    void reapplyManagedWindowAppearance() override;

    /// Unified placement model — report this window's current snap state
    /// (snapped or floated) for persistence, or nullopt if untracked.
    std::optional<PhosphorEngine::WindowPlacement> capturePlacement(const QString& windowId) const override;

    /// capturePlacement with the mode gate resolved at an EXPLICIT desktop.
    ///
    /// The public capture gates on the window's screen at its CURRENT desktop,
    /// which is the right question for the periodic refresh but the wrong one
    /// for a cross-desktop handoff: the daemon routed the handoff here because
    /// (screen, toDesktop) resolves to Snapping, yet the screen's visible
    /// desktop may be a tiling one, so the current-desktop gate refused the
    /// capture and the durable record silently kept the OLD desktop.
    /// @p gateDesktop <= 0 means "the screen's current desktop" (the public
    /// capture's behavior, including its live-resolver fast path).
    std::optional<PhosphorEngine::WindowPlacement> capturePlacementAtDesktop(const QString& windowId,
                                                                             int gateDesktop) const;

    /// Snap every unmanaged window on the screen. The IPlacementEngine
    /// override takes PhosphorEngine::NavigationContext; coexists with the existing
    /// snapAllWindows(const QString&) method which it delegates to.
    void snapAllWindows(const PhosphorEngine::NavigationContext& ctx) override;

    /// Move the focused window to the first empty zone on the screen it acts on.
    void pushToEmptyZone(const PhosphorEngine::NavigationContext& ctx) override;

    /// Restore the focused window in a zone to its float-back on its screen and float it; one in no zone is refused.
    void restoreFocusedWindow(const PhosphorEngine::NavigationContext& ctx) override;

    /// Toggle the focused window between snapped and floating.
    void toggleFocusedFloat(const PhosphorEngine::NavigationContext& ctx) override;

    /// Jump focus between the float layer and the snapped layout (niri's
    /// switch-focus-between-floating-and-tiling). Activates the last
    /// focused window on the OTHER layer, falling back to a scan when the
    /// memory is stale; windows the compositor has reported minimized are
    /// skipped (an unreported state is treated as visible — a focus verb
    /// must not refuse a window merely because its state is unknown).
    /// Whether the float layer holds focus is derived live from the
    /// navigation state provider's active window, not stored. Only windows on
    /// the screen's current desktop count. Success reports "snapped" or
    /// "floating"; no screen or no store reports "no_windows", nothing on the
    /// other layer "no_target".
    void switchFocusBetweenFloatingAndTiling(const QString& screenId) override;

    /// Cycle keyboard focus forward/backward through the windows stacked in the
    /// focused window's zone on its output; a lone window reports single_window.
    void cycleFocus(bool forward, const PhosphorEngine::NavigationContext& ctx) override;

    // ═══════════════════════════════════════════════════════════════════════════
    // Snap commit orchestration
    //
    // Full snap lifecycle: clear floating, assign to zone, update tracking,
    // emit state-changed signals. Owns the orchestration that was previously
    // on WindowTrackingService.
    // ═══════════════════════════════════════════════════════════════════════════

    /// @p virtualDesktop pins the assignment to a specific 1-based desktop; 0
    /// (default) records it on @p screenId's current desktop, and a @p screenId
    /// other than the window's tracked one re-homes it (stateForWindowOnScreen). Non-zero is used by
    /// the RouteToDesktop placement path (track the assignment on the destination
    /// desktop) and by batch resnap entries that preserve a window's recorded
    /// desktop through the commit (see ZoneAssignmentEntry::virtualDesktop).
    void commitSnap(const QString& windowId, const QString& zoneId, const QString& screenId,
                    PhosphorEngine::SnapIntent intent = PhosphorEngine::SnapIntent::UserInitiated,
                    int virtualDesktop = 0);

    void commitMultiZoneSnap(const QString& windowId, const QStringList& zoneIds, const QString& screenId,
                             PhosphorEngine::SnapIntent intent = PhosphorEngine::SnapIntent::UserInitiated,
                             int virtualDesktop = 0);

    void uncommitSnap(const QString& windowId);

    /// Record a window's live frame as its float-back, ahead of a user snap the
    /// DAEMON drives (keys, snap-all, every user unfloat, the D-Bus snap), the free
    /// frame's last chance before the commit makes the effect's capture refused.
    /// Filed under the screen the frame is on, which a cross-screen snap is
    /// leaving; @p screenId when no screen manager can place it. Refuses a
    /// minimized, suspension-floated, maximized (either axis) or fullscreen window.
    void recordFreeFrameBeforeUserSnap(const QString& windowId, const QString& screenId);
    /// The tail of every user snap the daemon drives: record the free frame the window leaves
    /// (on @p captureScreen; nothing when empty), commit @p zoneIds on @p screenId pinned to
    /// @p virtualDesktop (0: the window's own), record the snap intent and apply @p geometry as
    /// the user's verb. Refuses an invalid @p geometry or no zone; the resolvers validate first.
    void commitUserSnap(const QString& windowId, const QStringList& zoneIds, const QString& screenId,
                        const QRect& geometry, const QString& captureScreen, int virtualDesktop = 0);

    /// The ABI-stable signature exported before the confinement parameter.
    PhosphorEngine::UnfloatResult resolveUnfloatGeometry(const QString& windowId, const QString& fallbackScreen) const;
    /// Not-found when the RECORDED (raw) home screen names a different
    /// physical monitor than @p fallbackScreen, for every cause: a window
    /// moved to another monitor forgets the zone it floated from, so a home
    /// there can only be stale. Compared before resolveUnfloatScreen, so an
    /// unplugged home refuses too. @p confineToFallbackScreen is inert.
    PhosphorEngine::UnfloatResult resolveUnfloatGeometry(const QString& windowId, const QString& fallbackScreen,
                                                         bool confineToFallbackScreen) const;

    /// Fallback unfloat target for a window with NO pre-float zone (a never-snapped
    /// window that defaulted to floating). Opt-in: it returns a found result only
    /// when the fallback is enabled for this window, which is the injected
    /// predicate's verdict (rule ?? config layering) when one is wired via
    /// setUnfloatFallbackPredicate, else the `unfloatFallbackToZone` setting read
    /// through ISnapSettings. Enabled, it resolves last-used → first-empty → first
    /// zone in the resolved screen's layout. The screen is @p fallbackScreen (the
    /// caller's live output) when it still exists, else the window's tracked float
    /// screen, and it is resolved BEFORE the opt-in gate because the predicate is
    /// evaluated against it. Returns not-found when the fallback is disabled or no
    /// zone resolves (so the caller keeps the window floating with feedback).
    PhosphorEngine::UnfloatResult resolveFallbackUnfloatGeometry(const QString& windowId,
                                                                 const QString& fallbackScreen) const;

    PhosphorProtocol::WindowGeometryList
    applyBatchAssignments(const QVector<PhosphorEngine::ZoneAssignmentEntry>& entries,
                          PhosphorEngine::SnapIntent intent = PhosphorEngine::SnapIntent::UserInitiated,
                          std::function<QString()> fallbackScreenResolver = {});

    // ═══════════════════════════════════════════════════════════════════════════
    // Auto-snap calculations (moved from WTS)
    // ═══════════════════════════════════════════════════════════════════════════

    /// The SnapToZone placement of a matched rule on @p screenId; the four-argument form takes a resolved directive.
    PhosphorEngine::SnapResult calculateSnapToPlacementRule(const QString& windowId, const QString& screenId,
                                                            bool isSticky) const;
    PhosphorEngine::SnapResult calculateSnapToPlacementRule(const QString& windowId, const QString& screenId,
                                                            bool isSticky, const PlacementDirective& directive) const;
    PhosphorEngine::SnapResult calculateSnapToLastZone(const QString& windowId, const QString& windowScreenId,
                                                       bool isSticky) const;
    /// The first free zone. A zone in @p reserved does not count as free.
    PhosphorEngine::SnapResult calculateSnapToEmptyZone(const QString& windowId, const QString& windowScreenId,
                                                        bool isSticky, const QSet<QUuid>& reserved = {}) const;
    /// The place of a window that comes from a tiling engine and is new to
    /// snapping in @p context (WindowPlacement::isNewToSnapping). A zone rule
    /// comes first, then the first free zone, then the last used zone. The
    /// zones that the records give to other windows, and those of @p taken, are
    /// not free. No snap means that the window floats, by a rule or because no
    /// zone is left. There is no value where the window is not placed as a new
    /// one: automatic zones are off, or a rule excludes it or names another place.
    /// @p keepsZonesForLost is that of zonesOfOtherRecords().
    std::optional<PhosphorEngine::SnapResult> calculateSnapForNewcomer(const QString& windowId,
                                                                       const PhosphorEngine::PlacementStateKey& context,
                                                                       const QSet<QUuid>& taken = {},
                                                                       bool keepsZonesForLost = false) const;

    // ═══════════════════════════════════════════════════════════════════════════
    // Resnap / rotation calculations (moved from WTS)
    // ═══════════════════════════════════════════════════════════════════════════

    QVector<PhosphorEngine::ZoneAssignmentEntry> calculateResnapFromPreviousLayout();
    QVector<PhosphorEngine::ZoneAssignmentEntry>
    calculateResnapFromCurrentAssignments(const QString& screenFilter = QString(),
                                          const QSet<QString>& onlyWindows = {}) const;
    /// The same for the windows of one context, in view or not. A window on
    /// several desktops gets the zones that it holds in @p context.
    QVector<PhosphorEngine::ZoneAssignmentEntry>
    calculateResnapForContext(const PhosphorEngine::PlacementStateKey& context) const;
    QVector<PhosphorEngine::ZoneAssignmentEntry>
    calculateResnapFromAutotileOrder(const QStringList& autotileWindowOrder, const QString& screenId,
                                     const QStringList& preClaimedZoneIds = {}) const;
    QVector<PhosphorEngine::ZoneAssignmentEntry> calculateSnapAllWindowEntries(const QStringList& windowIds,
                                                                               const QString& screenId) const;
    QVector<PhosphorEngine::ZoneAssignmentEntry> calculateRotation(bool clockwise,
                                                                   const QString& screenFilter = QString()) const;

    /// Drops the state-index membership of every window not in the
    /// (canonical) alive set. See the definition for why only the membership.
    int pruneStaleWindows(const QSet<QString>& aliveWindowIds) override;

    // ═══════════════════════════════════════════════════════════════════════════
    // IPlacementEngine — state access
    //
    // Resolves the per-(screen,desktop,activity) SnapState for a screen via the
    // shared ScreenContextTracker + PerScreenStates. The non-const overload lazily
    // creates the store; an empty screenId resolves to the global-scalar holder.
    // ═══════════════════════════════════════════════════════════════════════════

    PhosphorEngine::IPlacementState* stateForScreen(const QString& screenId) override;
    const PhosphorEngine::IPlacementState* stateForScreen(const QString& screenId) const override;
    const PhosphorEngine::IPlacementState* stateForContext(const QString& screenId, int desktop,
                                                           const QString& activity) const override;
    /// SnapState::isMinimizeFloat() of the float that isFloating() answers for.
    bool isMinimizeFloat(const QString& windowId) const;
    void setMinimizeFloat(const QString& windowId, bool isMinimizeFloat);
    /// Tells whether the float comes from a key, a menu or a command of the user, and saves it at once. The next
    /// capture can come after the user left the context, and then it does not find the float.
    void setUserFloat(const QString& windowId, bool isUserFloat);
    bool isUserFloat(const QString& windowId) const;
    bool isFrozenFloat(const QString& windowId) const;
    /// Ends the floats that a minimize made in contexts out of view. The window gets back the zones that the float took
    /// it from. When the layout there does not have them any more, the window stays a normal float.
    /// Returns whether there was such a float.
    bool endMinimizeFloatsOutOfView(const QString& windowId);

    // ═══════════════════════════════════════════════════════════════════════════
    // Internal navigation helpers (concrete SnapEngine methods that the
    // IPlacementEngine overrides delegate to)
    // ═══════════════════════════════════════════════════════════════════════════

    /// Move the focused window to the first empty zone on the screen it acts on.
    /// The IPlacementEngine override pushToEmptyZone() delegates here.
    void pushFocusedToEmptyZone(const PhosphorEngine::NavigationContext& ctx);

    /// Rotate snapped windows through the layout's zone order on @p screenId.
    void rotateWindowsInLayout(bool clockwise, const QString& screenId);

    // ═══════════════════════════════════════════════════════════════════════════
    // Persistence delegate
    // ═══════════════════════════════════════════════════════════════════════════

    /**
     * @brief Set persistence callbacks for save/load
     *
     * Persistence is owned by WindowTrackingAdaptor (its PhosphorConfig session
     * backend). These callbacks let SnapEngine fulfil the IPlacementEngine
     * persistence contract without a config dependency.
     *
     * @param saveFn Called by saveState() to persist WTS state
     * @param loadFn Called by loadState() to restore WTS state
     */
    void setPersistenceDelegate(std::function<void()> saveFn, std::function<void()> loadFn)
    {
        m_saveFn = std::move(saveFn);
        m_loadFn = std::move(loadFn);
    }

    /// Last screen the engine saw via windowFocused (each activation and each
    /// focused-screen report). Two readers: the resnap OSD feedback's screen,
    /// and the float verb's last screen fallback (float.cpp). A const getter
    /// so tests can verify the focus-tracking contract without signal stubs.
    QString lastActiveScreenId() const
    {
        return m_lastActiveScreenId;
    }

    /// Wire the daemon's filtered placement-exclusion rule set (rules carrying an
    /// `Exclude` or `ExcludePlacement` action). Borrowed: it must outlive every
    /// later exclusion resolve (isWindowExcluded, evaluateExcludeRules, the
    /// isAppIdExcluded test seam). The daemon declares m_excludeRuleSet before
    /// m_snapEngine and also clears the borrow in its teardown before the engine
    /// goes. The cached evaluator drops on a pointer change. Declared outside
    /// Q_SIGNALS: moc would make it a signal there and the link would fail.
    void setExcludeRuleSet(const PhosphorRules::RuleSet* ruleSet);

    /// Provider that builds the full WindowQuery for a live windowId. Its only
    /// producer is the daemon's buildContextualRuleQuery, which stamps the
    /// window's attributes, ScreenId / ActiveLayout / Mode and the screen shape
    /// (orientation, width, height, aspect ratio) for @p screenHint (or the
    /// screen the daemon tracks the window on) and the live frame, which the
    /// minimum-window-size thresholds are checked against.
    /// Every caller passes the screen it asks about: the open path the one the
    /// window lands on, the navigation verbs the one they act on, the drag
    /// selector the source screen or none. Unset, or an empty optional (no
    /// metadata yet), falls back to the appId-only query unit tests rely on.
    using ExclusionQueryProvider =
        std::function<std::optional<PhosphorRules::WindowQuery>(const QString& windowId, const QString& screenHint)>;

    /// Inject the exclusion query provider. See ExclusionQueryProvider. Same
    /// lifetime contract as setExcludeRuleSet — the caller keeps captured state
    /// valid for the engine's lifetime; clear with `{}` before destroying it.
    void setExclusionQueryProvider(ExclusionQueryProvider provider)
    {
        m_exclusionQueryProvider = std::move(provider);
    }
    /// Builds the rule admission for an exclusion query: a rule naming a field
    /// the query left unstamped is skipped, since a negated leaf on it would
    /// match every window. Unset admits every rule.
    using ExclusionAdmission =
        std::function<std::function<bool(const PhosphorRules::Rule&)>(const PhosphorRules::WindowQuery&)>;
    void setExclusionAdmission(ExclusionAdmission admission)
    {
        m_exclusionAdmission = std::move(admission);
    }

    /// True if @p appId matches an enabled rule of the borrowed exclusion set
    /// (`Exclude` or `ExcludePlacement`) on an appId-ONLY query. A test seam for
    /// the rule-set wiring (null borrow, empty set, rebind, revision bump):
    /// isWindowExcluded builds the same appId-only query itself when it has no
    /// metadata, and only its full query sees a rule on another field. Const, apart from the
    /// mutable evaluator cache.
    bool isAppIdExcluded(const QString& appId) const;

    /// Resolve exclusion for a live windowId using the FULL window attributes
    /// when the exclusion query provider is wired (matching the autotile
    /// engine): evaluates the Exclude rule set against the complete WindowQuery
    /// and applies the minimum-window-size thresholds to the query's frame
    /// size. Falls back to the appId-only path (@ref isAppIdExcluded's query
    /// shape) when no provider is set or window metadata is not yet known.
    /// @p screenHint is forwarded to the provider (see ExclusionQueryProvider):
    /// the screen the navigation verbs act on, the open path's landing screen,
    /// or the drag selector's source screen.
    bool isWindowExcluded(const QString& windowId, const QString& screenHint = QString()) const;
    /// isWindowExcluded without the minimum-window-size floor: the Exclude rule
    /// set alone, against the same full query. For a caller that judges the
    /// floor on a size of its own, as the drag selector does on the size the
    /// window holds as its own rather than the frame a zone or tile gave it.
    bool isWindowExcludedByRule(const QString& windowId, const QString& screenHint = QString()) const;

Q_SIGNALS:
    // ── Signals (relayed to the effect by SnapAdaptor and the WTA) ──

    /// Snap state changed (commit / uncommit). WTA relays to D-Bus windowStateChanged.
    void windowSnapStateChanged(const QString& windowId, const PhosphorProtocol::WindowStateEntry& entry);

    /// The user gave the window a zone in the context @p key, which is in view. A restore, an automatic zone, a zone
    /// that comes with a move and a zone that the window had there already do not count.
    void snappedByUser(const QString& windowId, const PhosphorEngine::PlacementStateKey& key);

    /// Floating state cleared as part of a commit. WTA relays as windowFloatingChanged(id, false, screen).
    void windowFloatingClearedForSnap(const QString& windowId, const QString& screenId);

    /// Places the window a user verb is about (relayed as PlacementPurpose::UserVerb).
    void applyGeometryRequested(const QString& windowId, int x, int y, int width, int height, const QString& zoneId,
                                const QString& screenId, bool sizeOnly);

    /// Batched resnap data, committed by SnapAdaptor's applyEngineResnap relay
    void resnapToNewLayoutRequested(const QString& resnapData);

    /// Request KWin effect to collect unsnapped windows and snap them all
    void snapAllWindowsRequested(const QString& screenId);

    /// Window geometries the effect applies in one go; the engine itself emits only action="rotate". Named for the
    /// action it requests, like the D-Bus signal it feeds: the interface names a request by its verb and an
    /// effect-to-daemon notice by the event it reports (orchestrator_phaseb_1, F820).
    void applyGeometriesBatch(const PhosphorProtocol::WindowGeometryList& geometries, const QString& action);
    /// Re-states a placement the window already has (relayed as PlacementPurpose::Restatement).
    void restatementGeometryRequested(const QString& windowId, int x, int y, int width, int height,
                                      const QString& zoneId, const QString& screenId);
    void fullscreenHandBackRequested(const QString& windowId); ///< a user verb with no apply: end its fullscreen

private:
    PhosphorEngine::ISnapSettings* snapSettings() const;

    /// The snap arm of PlacementEngineBase::restoreFreeSizeWhereItStands (#1106); @p desktop is the restore desktop.
    void restoreFreeSizeForUnplaced(const QString& windowId, const QString& screenId, int desktop,
                                    PhosphorEngine::RestoreReason reason, bool placedBefore);
    /// The sizes a snapped window on @p screenId can have in @p desktop's context.
    QList<QSize> managedSizesOnScreen(const QString& screenId, int desktop) const;
    /// The RouteToDesktop target of the rule matching an opening window (0 = none), for applyNoMatchFloatDefault
    /// only: the in-tree float terminals take the desktop from resolveWindowRestore's single resolve. This is a
    /// resolve of its own, so after an open pass has already resolved (and taken the routing verdict, see
    /// PlacementZonesResolver) it answers from the rules' own RouteToDesktop, not from a workspace route.
    int routedOpenDesktop(const QString& windowId, const QString& screenId) const;

    /// Canonicalize a raw windowId to its stable first-seen composite via the
    /// shared registry (passthrough when no registry is attached). The reverse map
    /// and every per-state lookup key on this, matching SnapState's own internal
    /// canonicalization.
    QString canonicalWindowId(const QString& rawWindowId) const;

    /// The owning key for a screen in the current context. Delegates to the shared
    /// ScreenContextTracker (an empty screenId yields an empty-screen key, which
    /// ensureStateForKey maps to the global holder).
    PhosphorEngine::PlacementStateKey currentKeyForScreen(const QString& screenId) const
    {
        return m_context.currentKeyForScreen(screenId);
    }

    /// Lazily create (or fetch) the SnapState for @p key. The empty-screen key
    /// resolves to the global holder; a non-empty key creates a per-screen store on
    /// first use, seeding it with the shared window registry.
    SnapState* ensureStateForKey(const PhosphorEngine::PlacementStateKey& key);

    /// Invoke @p fn once per (window, store) zone assignment across the snap
    /// stores the window is a member of (and the screenless global holder),
    /// with the window's zones, screen and recorded desktop read from that
    /// store, plus the desktop and activity the STORE is keyed under. The
    /// engine-side sibling of WindowTrackingService::forEachZoneAssignedWindow,
    /// shared by the resnap and rotation producers. A window held on several
    /// desktops is visited once per member store, and a leftover in a store it
    /// is no member of not at all. @p fn must not mutate them.
    void forEachSnapAssignment(
        const std::function<void(const QString& windowId, const QStringList& zoneIds, const QString& screenId,
                                 int desktop, int storeDesktop, const QString& storeActivity)>& fn) const;

    /// Snapping's master switch is off (settings wired and saying so).
    bool snappingSwitchedOff() const;
    /// The desktop a restored window lands on: the registry's answer, else the
    /// record's when it still names a zone there, else the screen's current.
    int restoreDesktopFor(const QString& windowId, const PhosphorEngine::WindowPlacement& rec,
                          const QString& restoreScreen) const;

    /// One window's share of a membership pass (see membership.cpp).
    struct PendingMembership;
    /// The contexts of @p screenId that hold @p windowId and that @p span does not cover.
    QList<PhosphorEngine::PlacementStateKey> staleContexts(const QString& windowId, const QString& screenId,
                                                           const PhosphorEngine::DesktopSpan& span) const;
    void collectMembershipWork(const QString& windowId, const QString& screenId,
                               const PhosphorEngine::PlacementStateKey& currentKey,
                               const PhosphorEngine::DesktopSpan& span, QList<PendingMembership>& pending) const;
    /// @p onlyWindow scopes the re-apply, the activity-carry flush and the owed
    /// float-backs to that window (a per-window reconcile); empty is a
    /// screen-wide pass. @p spanOf tells the screen-wide re-apply which windows
    /// are also shown in another context. Nothing here reads it on a
    /// per-window pass, which answers an edit of the window's own desktop set,
    /// not a stay elsewhere.
    PhosphorEngine::MembershipReconcileResult applyMembershipWork(const QString& screenId,
                                                                  const PhosphorEngine::PlacementStateKey& currentKey,
                                                                  const QList<PendingMembership>& pending,
                                                                  const QString& onlyWindow,
                                                                  const PhosphorEngine::DesktopSpanQuery& spanOf);

    /// migrateWindowToScreen onto an explicit key: a pinned commit or a
    /// cross-desktop handoff lands in exactly the context it names.
    bool migrateWindowToKey(const QString& windowId, const PhosphorEngine::PlacementStateKey& newKey);
    /// Move every store, membership, per-window desktop, parked context and pending carry through @p remap (the
    /// prunes ran first). remapDesktops and the renumber's one removal both end here (src/desktopremap.cpp).
    void applyDesktopRemap(const PhosphorEngine::DesktopRemap& remap);
    /// Forget @p windowId's pre-float home in @p state. For a window leaving the screen.
    void dropPreFloatHome(SnapState* state, const QString& windowId);
    /// Release one membership the way releaseWindowOffScreen does; @p removed
    /// collects its zones for clearGlobalLastUsedIfRemoved. True when the
    /// store's own last-used named the zone and was cleared.
    bool releaseMembership(const QString& windowId, const PhosphorEngine::PlacementStateKey& key, QStringList& removed);
    /// Clear the global representative when it names one of @p removed; true
    /// when it did. A store's own last-used clears in its unassign.
    bool clearGlobalLastUsedIfRemoved(const QStringList& removed);

    /// The store whose last-used zone should drive a placement on @p screenId: the
    /// screen's own per-key store when it has a recorded last-used, else the global
    /// holder (which carries the single representative restored from disk, screen
    /// context dropped). Keeps single-monitor auto-snap-to-last-zone behavior while
    /// scoping the live last-used to the acting screen on multi-monitor. Never null.
    const SnapState* lastUsedStateForScreen(const QString& screenId) const;

    void commitSnapImpl(const QString& windowId, const QStringList& zoneIds, const QString& screenId,
                        PhosphorEngine::SnapIntent intent, int virtualDesktop = 0, bool userVerb = false);

    /// The unfloat target screen: @p primaryScreen when it still exists (virtual ids resolved), else
    /// @p fallbackScreen resolved but not existence-tested (it is the caller's live output); empty only
    /// when neither yields one. resolveUnfloatGeometry passes (home, caller), so a restore goes home;
    /// resolveFallbackUnfloatGeometry passes (caller, tracked), so a fresh snap lands where the window is.
    QString resolveUnfloatScreen(const QString& primaryScreen, const QString& fallbackScreen) const;

    PhosphorZones::LayoutRegistry* m_layoutManager = nullptr;
    PhosphorEngine::IWindowTrackingService* m_windowTracker = nullptr;
    // Per-(screen,desktop,activity) snap stores + the current-context tracker that
    // resolves a screen to its owning key. The daemon feeds the tracker the current
    // desktop / per-output desktop (#648) / activity, so each screen resolves to a
    // real {screenId, desktop, activity} key and gets its own SnapState (created
    // lazily on first placement). m_globals holds the global user-snapped classes
    // (and the representative last-used restored from disk, plus any screenless
    // float) under the empty-screen key so whole-store iterations pick it up
    // transparently; live last-used now lives in each per-screen store.
    PhosphorEngine::PerScreenStates<SnapState> m_states;
    PhosphorEngine::ScreenContextTracker m_context;
    SnapState* m_globals = nullptr;
    PhosphorEngine::IWindowRegistry* m_windowRegistry = nullptr;
    // Stored and never read: zone lookups go through m_windowTracker and the
    // adjacency resolver. Kept because the constructor parameter and this
    // member are part of the installed class's ABI.
    PhosphorZones::IZoneDetector* m_zoneDetector = nullptr;
    PhosphorEngine::IVirtualDesktopManager* m_virtualDesktopManager = nullptr;
    QPointer<const PhosphorEngine::PlacementModeRegistry> m_modeRegistry;
    IZoneAdjacencyResolver* m_zoneAdjacencyResolver = nullptr;
    // QObject identity of m_zoneAdjacencyResolver, kept so a replacement can
    // disconnect the previous resolver's destroyed guard (a stale guard firing
    // later would null the LIVE replacement).
    QPointer<QObject> m_zoneAdjacencyResolverObj;
    PhosphorEngine::ICrossSurfaceResolver* m_crossSurfaceResolver = nullptr;
    // Typed navigation-state provider — replaces the opaque QObject* m_wta
    // back-reference. Provides read-only access to compositor-layer shadows
    // (last-active window, last-active screen, last-cursor screen, frame
    // geometry). Not owned; nulled by a QObject provider's destroyed signal.
    INavigationStateProvider* m_navState = nullptr;
    // QObject identity of m_navState — same stale-destroyed-guard rationale
    // as m_zoneAdjacencyResolverObj.
    QPointer<QObject> m_navStateObj;
    // Snap-mode navigation target resolver, built on the first navigation call.
    std::unique_ptr<SnapNavigationTargetResolver> m_targetResolver;

    // ═══════════════════════════════════════════════════════════════════════════
    // Float helpers (src/float.cpp)
    //
    // Every snap commit routes through commitSnapImpl. The writes that put a zone
    // straight into a store as memory are takePlaces, the adoption's
    // restore and a carry onto a hidden desktop (membership.cpp), and readoptParked.
    // ═══════════════════════════════════════════════════════════════════════════

    /// What is asking for the unfloat — one fact driving all three tier
    /// decisions, so callers cannot set them inconsistently (#724).
    enum class UnfloatCause {
        /// Explicit user action (Meta+F, D-Bus toggle): the SnapToZone rule
        /// tier and the opt-in fallback-zone tier apply. Used even for a
        /// window still classified as a suspension float, so a refused
        /// unminimize can never dead-end it.
        UserToggle,
        /// The minimize/unminimize round trip: no rule tier and no
        /// fallback-zone tier. It restores prior state or nothing.
        Suspension,
    };
    bool unfloatToZone(const QString& windowId, const QString& screenId, UnfloatCause cause);
    bool applyGeometryForFloat(const QString& windowId, const QString& screenId);
    /// Float-path wrapper around applyGeometryForFloat that suppresses the
    /// geometry apply for minimize-suspension floats (registry reports the
    /// window minimized): a hidden window's frame must stay put so the
    /// unminimize restore lands where the window really was.
    void applyFloatGeometryUnlessMinimized(const QString& windowId, const QString& screenId);

    /// Builds m_targetResolver on first call with its providers (neighbor tiling, landing refusal, zone
    /// occupants); nullptr without the service or layout manager. A non-empty @p action then reports
    /// navigationFeedback(false, action, "engine_unavailable", ...).
    SnapNavigationTargetResolver* ensureTargetResolver(const QString& action = QString());

    /// Move @p windowId to the next desktop in @p direction when a move reaches a layout edge with no
    /// neighbor output. It keeps the zones or the float it already has there, else lands in its own
    /// zones (a shared layout) or its first zone's position (another layout), committed there with its
    /// snap on the desktop it leaves released; with no slot only the compositor moves it. A tiling desktop takes
    /// it through the cross-mode handoff, an exclusion rule there refuses it, and a desktop where snapping is off
    /// takes it unsnapped; all of those return true. Returns false for a window on every desktop, no neighbor
    /// desktop, or a window that is not snapped.
    bool tryCrossDesktopMove(const QString& windowId, const QString& direction, const QString& screenId);

    /// A tiling neighbor OUTPUT in @p direction takes the window through the daemon cross-mode handoff
    /// (crossModeMoveRequested, or crossModeSwapRequested for @p swap). False with no neighbor or a
    /// snapping one, which falls through to the desktop axis.
    bool tryCrossModeOutput(const QString& windowId, const QString& direction, const QString& screenId, bool swap);
    /// True when @p screenId runs a tiling mode (the live resolver, else the cascade on its desktop).
    bool isTilingOutput(const QString& screenId) const;
    /// Focus across into a tiling neighbor output: its engine names the entry-edge window (F422).
    bool tryCrossModeFocus(const QString& direction, const QString& screenId);
    /// Move @p windowId out of snapping onto @p toScreen, or onto @p toDesktop of its own screen when >= 1, where
    /// snapping is off: its snap memory where it leaves goes, it is stated unsnapped and placed at its free geometry.
    void moveUnsnapped(const QString& windowId, const QString& fromScreen, const QString& toScreen, int toDesktop,
                       const QString& direction);

    /// Focus the entry window of the next snapping desktop in @p direction on @p screenId, switching KWin
    /// to it: that desktop's own store in the current activity, ordered by zone number (first stepping
    /// forward, last stepping back), floats only when no snapped window is there. Minimized windows,
    /// windows already visible here and @p focusedWindowId itself are skipped. False when none.
    bool tryCrossDesktopFocus(const QString& focusedWindowId, const QString& direction, const QString& screenId);

    /// True, after navigationFeedback(false, action, "excluded", ...) on @p screenId, when an Exclude /
    /// ExcludePlacement rule or the minimum-size thresholds exclude the window on @p screenId, the
    /// screen the verb acts on (passed as the query's hint).
    bool isWindowExcludedForAction(const QString& windowId, const QString& action, const QString& screenId);
    /// Whether a new window gets a free zone of @p layout by itself.
    bool fillsFreeZones(const PhosphorZones::Layout* layout, bool isSticky) const;
    /// The free zone of @p layout with the lowest number, or an empty id.
    QString firstFreeZone(PhosphorZones::Layout* layout, const QString& screenId, int desktop,
                          const QSet<QUuid>& reserved) const;
    /// The zones of the layout of @p context that the records give there to open windows other than @p windowId. With
    /// @p keepsZonesForLost, a window whose zone the layout does not have keeps one zone too, because the caller gives
    /// it any zone that is left.
    QSet<QUuid> zonesOfOtherRecords(const QString& windowId, const PhosphorEngine::PlacementStateKey& context,
                                    bool keepsZonesForLost) const;
    /// isWindowExcluded with the query's desktop set to @p desktop (>= 1), for a move not landed yet.
    bool isWindowExcludedAt(const QString& windowId, const QString& screenHint, int desktop) const;
    /// The query both exclusion paths judge: the provider's full attributes
    /// when wired, else the appId-only query, with the desktop set to
    /// @p desktop when it is >= 1.
    PhosphorRules::WindowQuery exclusionQueryFor(const QString& windowId, const QString& screenHint, int desktop) const;
    /// The windows snapped in @p zoneId on @p screenId in the context it shows, sorted, once each, without
    /// @p excludeWindowId (canonical compare), a float that still holds a zone (F182), and a minimized window.
    QStringList windowsInZoneInView(const QString& zoneId, const QString& screenId,
                                    const QString& excludeWindowId) const;

    /// Shared tail of both exclusion entry points: bind the lazy evaluator to
    /// the current placement-exclusion rule set (empty/null set short-circuits) and resolve
    /// @p query. Keeps the rule-set/evaluator invariant in one place.
    bool evaluateExcludeRules(const PhosphorRules::WindowQuery& query) const;

    /// Borrowed pointer to the daemon's filtered placement-exclusion rule
    /// set (Exclude ∪ ExcludePlacement). nullptr
    /// in early-init paths (before the daemon wires the store) — the
    /// `evaluateExcludeRules` fast path short-circuits to false in that case.
    ///
    /// @note Daemon-main-thread-only. Every access path runs on the
    /// daemon's main thread (rulesChanged signal delivery, navigation
    /// slot dispatch, in-thread exclusion-resolve calls). `setExcludeRuleSet`
    /// writes the raw pointer non-atomically and the paired
    /// `m_excludeEvaluator` mutates a lazy priority-order index that
    /// must be externally serialized (see RuleEvaluator.h's thread-
    /// safety note). Do not access from another thread without adding
    /// locking.
    const PhosphorRules::RuleSet* m_excludeRuleSet = nullptr;
    /// Lazily constructed evaluator bound to @ref m_excludeRuleSet. Reset
    /// in `setExcludeRuleSet` when the pointer changes; the evaluator's
    /// internal prio-sort index and resolve cache key off the bound rule
    /// set's revision counter, so an in-place rule edit through the store
    /// invalidates the evaluator's per-revision state automatically — only
    /// a different rule-set pointer needs the explicit reset.
    ///
    /// @note Same daemon-main-thread-only contract as @ref m_excludeRuleSet.
    mutable std::optional<PhosphorRules::RuleEvaluator> m_excludeEvaluator;

    /// Daemon-injected full-query provider for exclusion. Empty until the
    /// daemon wires it; while empty exclusion uses the appId-only query and the
    /// minimum-window-size thresholds are not applied. See ExclusionQueryProvider.
    ExclusionQueryProvider m_exclusionQueryProvider{};

    // Persistence delegates (the config backend stays in the adaptor layer)
    std::function<void()> m_saveFn;
    std::function<void()> m_loadFn;

    // Last-focused screen (updated by windowFocused)
    QString m_lastActiveScreenId;

    // Disabled-context placement gate. Empty until the daemon wires it; while empty
    // the engine treats every screen as active — preserving the
    // historical default that unit tests rely on. (See the
    // ShouldRestorePredicate doc above and discussion #461 item 7.)
    ShouldRestorePredicate m_shouldRestorePredicate{};

    // The gates and resolvers below are empty until the daemon wires them,
    // and each type's doc above says what an empty one means.
    RestorePositionPredicate m_restorePositionPredicate{};
    ManagedRestorePredicate m_managedRestorePredicate{};
    LoginPhasePredicate m_loginPhasePredicate{};
    LeftScreenPredicate m_leftScreenPredicate{};
    DesktopNumbersPredicate m_desktopNumbersPredicate{};
    bool m_movesFromRecord = false; ///< While moveFromRecordedPlaces() runs the move.
    bool m_isReceivingHandoff = false; ///< While handoffReceive() gives a window its zone.
    bool isLiveModeSnapping(const QString& screenId) const;
    bool isContextModeSnapping(const QString& screenId, int desktop, const QString& activity) const;

    LiveModeResolver m_liveModeResolver{};
    LiveModeIdResolver m_liveModeIdResolver{};
    FloatPredicate m_floatPredicate{};
    UnfloatFallbackPredicate m_unfloatFallbackPredicate{};
    PlacementZonesResolver m_placementZonesResolver{};

    // Appended last (installed header). Created by the first parkOutput.
    std::unique_ptr<SnapEvacueePark> m_evacueePark;
    ExclusionAdmission m_exclusionAdmission{};
    std::unique_ptr<SnapPendingCarries> m_pendingCarries; // created by the first carry left for a hidden context
    ContextModeResolver m_contextModeResolver{};
    ContextModeIdResolver m_contextModeIdResolver{};
    // Every activity setCurrentActivity has put this engine in, less the ones
    // pruneStatesForActivities removed: the only activities another engine can
    // have placed a window on every activity in while the daemon ran. The
    // membership re-apply asks them whether such a window was shown in
    // another mode's context.
    QSet<QString> m_enteredActivities;

    struct PendingOverflowMove
    {
        QString sourceScreenId;
        int sourceDesktop = 0;
        QString targetScreenId;
        int targetDesktop = 0;
        bool isDesktopMove = false;
    };
    QHash<QString, PendingOverflowMove> m_pendingOverflowMoves;
    QSet<QString> m_overflowMovedWindows;

    bool tryOverflowMove(const QString& windowId, const QString& screenId, int openDesktop, bool sticky,
                         bool hadPriorLineage, PhosphorEngine::SnapResult& directSnapOut);
    void cancelPendingOverflowMoveToFloat(const QString& windowId, const PendingOverflowMove& pending);
    void cancelPendingOverflowMovesForRemovedScreen(const QString& physicalScreenId);
    void cancelPendingOverflowMovesForDesktop(int removedDesktop);
    void remapPendingOverflowMoves(const PhosphorEngine::DesktopRemap& remap);

    bool isWindowBusyForLateReclaim(const QString& windowId) const;
    QString m_interactiveDragWindow;
};

} // namespace PhosphorSnapEngine
