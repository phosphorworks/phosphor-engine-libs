// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphortileengine_export.h"
#include <PhosphorEngine/EngineTypes.h>
#include <PhosphorLayoutApi/EdgeGaps.h>
#include <PhosphorEngine/IWindowRegistry.h>
#include <PhosphorEngine/IWindowTrackingService.h>
#include <PhosphorEngine/PerScreenStates.h>
#include <PhosphorEngine/PlacementEngineBase.h>
#include <PhosphorEngine/ScreenContextTracker.h>
#include <PhosphorTileEngine/IAutotileSettings.h>
#include <PhosphorTiles/SingleWindowAspect.h>
#include <PhosphorTiles/TilingState.h>
#include <QByteArray>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QRect>
#include <QSet>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <memory>
#include <optional>

#include <PhosphorTileEngine/AutotileEngineTypes.h>
#include <PhosphorTileEngine/OverflowManager.h>

namespace PhosphorZones {
class Layout;
class LayoutRegistry;
}

// The meta-object of the class below has Layout* in its signatures. moc's
// metatype for that pointer asks whether Layout is a QObject, which needs
// the definition: without it the answer is "not complete", and a later
// definition in the same translation unit contradicts it.
Q_MOC_INCLUDE("PhosphorZones/Layout.h")

namespace PhosphorTileEngine {

struct AutotileConfig;
struct TileEvacueePark;
struct TileInteractiveResizeTable;
struct TuningSettings;

class NavigationController;
class PerScreenConfigResolver;
} // namespace PhosphorTileEngine

// ScreenManager lives in libs/phosphor-screens; forward-declared here.
namespace PhosphorScreens {
class ScreenManager;
}

namespace PhosphorTiles {
class ITileAlgorithmRegistry;
class TilingAlgorithm;
class TilingState;
}

namespace PhosphorTileEngine {

/**
 * @brief Core engine for automatic window tiling.
 *
 * Coordinates per-screen PhosphorTiles::TilingState, invokes the active tiling
 * algorithm (a Luau script, via the PhosphorTiles::TilingAlgorithm interface),
 * and applies calculated zone geometries to window positions.
 * Only tiles windows on screens where autotiling is enabled.
 *
 * @see PhosphorTiles::TilingAlgorithm, PhosphorTiles::TilingState, PhosphorTiles::AlgorithmRegistry
 */
class PHOSPHORTILEENGINE_EXPORT AutotileEngine : public PhosphorEngine::PlacementEngineBase
{
    Q_OBJECT
    Q_PROPERTY(bool enabled READ isEnabled NOTIFY enabledChanged)
    Q_PROPERTY(QString algorithm READ algorithm WRITE setAlgorithm NOTIFY algorithmChanged)

    friend class NavigationController;
    friend class PerScreenConfigResolver;

public:
    explicit AutotileEngine(PhosphorZones::LayoutRegistry* layoutManager,
                            PhosphorEngine::IWindowTrackingService* windowTracker,
                            PhosphorScreens::ScreenManager* screenManager,
                            PhosphorTiles::ITileAlgorithmRegistry* algorithmRegistry, QObject* parent = nullptr);
    ~AutotileEngine() override;

    /// The injected tile-algorithm registry. Borrowed — owner outlives the engine.
    PhosphorTiles::ITileAlgorithmRegistry* algorithmRegistry() const
    {
        return m_algorithmRegistry;
    }

    /**
     * @brief Wire up the shared WindowRegistry.
     *
     * Optional — tests construct the engine without a registry and fall back to string parsing
     * (PhosphorIdentity::WindowId::extractAppId). Production daemons set this to the daemon-root registry so
     * class lookups return the latest value after an Electron/CEF app renames itself mid-session.
     *
     * Side effect: installs a live-class resolver on every PhosphorTiles::TilingAlgorithm in the
     * PhosphorTiles::AlgorithmRegistry so PhosphorTiles::LuauTileAlgorithm's lifecycle hooks see the current
     * appId on each tiled window. Future algorithm registrations (hot-reloaded Luau algorithms) pick up the
     * resolver from the algorithmRegistered signal bound inside this method.
     *
     * Must be set before start. Not owned.
     */
    void setWindowRegistry(QObject* registry) override;

    // ═══════════════════════════════════════════════════════════════════════════
    // Per-screen autotile state (derived from layout assignments)
    // ═══════════════════════════════════════════════════════════════════════════

    /**
     * @brief Check if any screen has autotile enabled
     * @return true if at least one screen uses autotile
     */
    bool isEnabled() const noexcept override;

    /**
     * @brief The virtual-desktop numbers any per-context entry names: a state,
     *        a parked context, a tuned flag, a stashed bag or a dirty memo.
     *
     * Used by the daemon's desktop-count-changed handler to find stale desktops (entries on desktop > newCount)
     * so they can be pruned via pruneStatesForDesktop(). The m_states map itself stays private; per-screen lookup
     * is available through tilingStateForScreen(screenId). (Design notes on why the older screenStates()
     * accessor was removed live above the definition in src/autotileengine/algorithm_state.cpp.)
     */
    QSet<int> desktopsWithActiveState() const override;

    /**
     * @brief Check if a specific screen uses autotile
     * @param screenId Screen to check
     * @return true if the screen has an autotile assignment
     */
    bool isAutotileScreen(const QString& screenId) const;

    /**
     * @brief Check if a window is currently tracked in any autotile state.
     *
     * Used by the drag protocol (beginDrag) to decide whether to apply an immediate free-floating-size restore
     * when a tiled window is picked up, and by the float/handoff routing in WindowTrackingAdaptor to choose
     * between this engine and the adoption handoff.
     *
     * MEMBERSHIP-VERIFIED, not a bare reverse-map lookup. The reverse
     * window→key map is not authoritative on its own: a refused insert can
     * leave a key pointing at a state that does not hold the window
     * (Discussion #1028), and every consumer of this predicate then misroutes
     * — beginDrag floats a window the engine does not hold, and the float
     * adaptor dispatches setWindowFloat into the not-tracked refusal instead
     * of the adoption handoff that would repair the state. The per-site
     * phantom-key sweeps close known producers of that mismatch; verifying
     * membership here closes the CLASS for this predicate's consumers, so a
     * producer nobody has found yet degrades into a routing decision that
     * self-corrects through adoption rather than a silent dead-end. The
     * raw-lookup accessors (keyForWindow, screenForTrackedWindow) still
     * answer from the bare reverse map and can name a phantom's screen until
     * the next dispatch sweeps it — callers needing the membership answer
     * must use this predicate or heldScreenForWindow.
     */
    bool isWindowTracked(const QString& windowId) const override
    {
        // Canonicalize like every sibling predicate (isWindowTiled,
        // screenForTrackedWindow): callers pass raw daemon/effect composite
        // ids, and a mutated-appId window must still resolve to its
        // tracked entry.
        const QString canonical = canonicalizeForLookup(windowId);
        const auto* state = m_states.forWindow(canonical);
        return state && state->containsWindow(canonical);
    }

    /**
     * @brief Check if a window is currently tiled (tracked AND not floating).
     *
     * Used by the drag protocol's Reorder mode to decide whether a dragged
     * window should enter the drag-insert preview (tiled windows reorder;
     * floating / untracked windows drag free and float on drop as before).
     */
    bool isWindowTiled(const QString& rawWindowId) const override;

    /**
     * @brief Authoritative per-window autotile float state.
     *
     * Returns true iff the window is tracked by autotile AND its owning
     * TilingState marks it floating. This is the autotile engine's half of the
     * per-engine float contract: the daemon's WTS float resolver consults this
     * for windows whose current screen mode is Autotile (the snap half is
     * SnapState::isFloating). Distinct from isModeSpecificFloated(), which
     * reports the mode-transition MARKER (autotile-originated float), not the
     * live TilingState float.
     */
    bool isWindowFloatingInAutotile(const QString& windowId) const;
    /// Whether the user made the float that isWindowFloatingInAutotile() answers for. A capture also counts the float
    /// of a window that a float rule matches as the engine's (EngineSlot::engineDecided).
    bool isUserFloat(const QString& windowId) const;

    /**
     * @brief All windows currently floating in autotile across every tracked state.
     *
     * Used by the daemon's WTS floating-windows aggregator so the engine-agnostic
     * floatingWindows() enumeration (effect float-cache seed, getAllWindowStates)
     * still sees autotile floats now that they live in TilingState rather than the
     * old shared WTS set.
     */
    QStringList allFloatingWindows() const;

    // IPlacementEngine
    bool isActiveOnScreen(const QString& screenId) const override;

    // ═══════════════════════════════════════════════════════════════════════════
    // IPlacementEngine — generic screen/window management overrides
    //
    // Each override delegates to the concrete autotile method below it.
    // AutotileAdaptor continues to call the concrete methods directly.
    // ═══════════════════════════════════════════════════════════════════════════

    QSet<QString> activeScreens() const override
    {
        return autotileScreens();
    }
    void setActiveScreens(const QSet<QString>& screens) override
    {
        setAutotileScreens(screens);
    }
    /// Capture-on-leave order: the tiled order PLUS minimize-floated windows
    /// at their windowOrder positions. A minimize-float is a suspension, not
    /// intent — dropping it here (as a bare tiledWindows() read would) makes
    /// the window's position vanish from the saved order, so a
    /// tiled→minimize→mode-round-trip loses its slot even though the seed
    /// filter deliberately keeps minimized windows as placeholders. Genuine
    /// (non-minimized) floats stay excluded.
    QStringList managedWindowOrder(const QString& screenId) const override
    {
        return capturedWindowOrder(screenId);
    }
    QStringList managedWindowOrder(const PhosphorEngine::TilingStateKey& key) const override;
    QStringList capturedWindowOrder(const QString& screenId) const;
    /// The focused window of the screen's current context. A screen that leaves
    /// autotile gives it to the incoming engine.
    QString managedFocusedWindow(const QString& screenId) const override;
    /// A mode change moves no compositor focus, so no focus report comes for the
    /// windows that arrive with it. Without this seed the state has no focused
    /// window until the user changes the focus. The seed goes to the state as
    /// soon as the state holds the window.
    void setInitialFocusedWindow(const QString& screenId, const QString& windowId) override;
    /// The desktop this engine has pinned this screen to, or 0. See the
    /// interface doc for why the gate compares the PIN and not the resolved key.
    int stickyPinnedDesktopForScreen(const QString& screenId) const override
    {
        return m_context.stickyPinnedDesktop(screenId);
    }
    bool isModeSpecificFloated(const QString& windowId) const override
    {
        return isAutotileFloated(windowId);
    }
    void clearModeSpecificFloatMarker(const QString& windowId) override
    {
        clearAutotileFloated(windowId);
    }
    bool isWindowManaged(const QString& windowId) const override
    {
        return isWindowTiled(windowId);
    }
    QString algorithmId() const override
    {
        return algorithm();
    }
    void markModeSpecificFloated(const QString& windowId) override
    {
        markAutotileFloated(windowId);
    }

    /**
     * @brief Get the set of screens currently using autotile
     * @return Set of screen names with autotile assignments
     */
    const QSet<QString>& autotileScreens() const
    {
        return m_autotileScreens;
    }

    /**
     * @brief Get the last-focused screen (updated by onWindowFocused)
     * @return Screen ID of the most recently focused screen, or empty string
     */
    QString activeScreen() const override
    {
        return m_activeScreen;
    }

    /**
     * @brief Set which screens use autotile (derived from layout assignments)
     *
     * Computes added/removed screens, retiles newly-added ones, and emits
     * enabledChanged if the overall state flips.  Only processes states for
     * the current desktop/activity — states for other desktops are preserved.
     *
     * Identical-set re-emit (discussion #219): when called for a
     * desktop/activity switch whose autotile set matches the previous
     * context's, the set comparison early-returns but the engine still
     * RE-EMITS autotileScreensChanged with the unchanged set and
     * isDesktopSwitch=true — the compositor effect's catch-scan depends on
     * that wakeup to re-add windows moved to this desktop while the user was
     * away. An empty identical set skips the re-emit (nothing to catch).
     *
     * @param screens Set of screen names that should use autotile
     */
    void setAutotileScreens(const QSet<QString>& screens);

    /**
     * @brief Set the current virtual desktop for per-desktop tiling state
     *
     * Swaps the active PhosphorTiles::TilingState set without releasing windows. Must be
     * called BEFORE updateEngineScreens() on desktop switch so the engine
     * resolves states for the correct desktop.
     *
     * @param desktop Virtual desktop number (1-based from KWin)
     */
    void setCurrentDesktop(int desktop) override;

    /**
     * @brief Set a single screen's current virtual desktop (Plasma 6.7 per-output
     *        virtual desktops, #648)
     *
     * Pure context swap: records the screen's desktop in m_context's per-output map so
     * currentKeyForScreen() resolves that screen's per-(screen, desktop) state. Does
     * NOT migrate windows between states — the other desktop's state stays put so it
     * reappears when the screen returns. Like setCurrentDesktop(), call BEFORE
     * updateEngineScreens() so the new key resolves.
     */
    void setCurrentDesktopForScreen(const QString& screenId, int desktop) override;

    /// Drop a screen's per-output desktop, reverting it to m_context's global desktop.
    void clearCurrentDesktopForScreen(const QString& screenId) override;

    /// Inject the cross-surface resolver (neighboring output / desktop lookup)
    /// used by directional navigation when it reaches a layout boundary.
    /// True while @p rawWindowId has an in-flight overflow move awaiting target arrival.
    bool hasPendingOverflowMove(const QString& rawWindowId) const;

    void setCrossSurfaceResolver(PhosphorEngine::ICrossSurfaceResolver* resolver) override
    {
        m_crossSurfaceResolver = resolver;
    }

    /**
     * @brief Set the current activity for per-activity tiling state
     *
     * Swaps the active PhosphorTiles::TilingState set without releasing windows. Must be
     * called BEFORE updateEngineScreens() on activity switch so the engine
     * resolves states for the correct activity.
     *
     * @param activity Activity ID (empty string for no activity)
     */
    void setCurrentActivity(const QString& activity) override;

    /**
     * @brief Pin screens where all autotiled windows are sticky (on all desktops)
     *
     * For screens where every tiled/floating window is sticky, pins the
     * TilingStateKey desktop to the current effective desktop so that
     * currentKeyForScreen() keeps resolving the existing state after a desktop
     * switch. Screens where not all windows are sticky are unpinned, with
     * state migrated to the screen's current desktop (its per-output desktop,
     * else the global current one) if necessary. Acquire must
     * run BEFORE setCurrentDesktop()/setCurrentActivity() and Release AFTER,
     * so the migration targets the desktop being entered rather than the one
     * being left. See PhosphorEngine::StickyPinPhase. The predicate answers
     * true when a window is on all desktops.
     */
    void updateStickyScreenPins(const PhosphorEngine::StickyPredicate&, PhosphorEngine::StickyPinPhase) override;

    /**
     * @brief Give a window a tile on every desktop it occupies
     *
     * Driven off the desktop SPAN, so {1,2} is handled like sticky. The other
     * sticky modes grant nothing: shouldTileWindow refuses them.
     */
    PhosphorEngine::MembershipReconcileResult
    reconcileDesktopMemberships(const QString& screenId, const PhosphorEngine::DesktopSpanQuery& spanOf) override;
    PhosphorEngine::MembershipReconcileResult
    reconcileWindowMemberships(const QString& windowId, const PhosphorEngine::DesktopSpanQuery& spanOf) override;

    /// Prune every TilingState of @p removedDesktop, releasing its windows. remapDesktops moves the rest through
    /// a change of KWin's desktop list, the renumber's one removal included (src/autotileengine/desktopremap.cpp).
    void pruneStatesForDesktop(int removedDesktop) override;
    void releaseHiddenContext(const PhosphorEngine::PlacementStateKey& key) override;
    void liftFloatInHiddenContext(const QString& windowId, const PhosphorEngine::PlacementStateKey& key) override;
    void renumberDesktopsAfterRemoval(int removedDesktop) override;
    void remapDesktops(const PhosphorEngine::DesktopRemap& remap) override;

    /**
     * @brief Prune PhosphorTiles::TilingState entries for activities not in the given set
     *
     * Removes states whose activity is non-empty and not in validActivities.
     * Called when activities change so stale entries don't accumulate.
     */
    void pruneStatesForActivities(const QStringList& validActivities) override;

    /**
     * @brief Prune PhosphorTiles::TilingState entries for a permanently removed monitor
     *
     * Prune every TilingState (all desktops/activities) whose screen is the
     * removed physical output or one of its virtual sub-screens.
     * updateEngineScreens only reaps CURRENT-context states, so without
     * this the sibling-context states of an unplugged monitor would leak
     * and resurface ghost tiles when the connector returns. Mirrors
     * SnapEngine::pruneStatesForRemovedScreen.
     */
    void pruneStatesForRemovedScreen(const QString& physicalScreenId) override;

    /**
     * @brief Let the host coordinate virtual-screen reconfiguration explicitly.
     *
     * When enabled, the engine's direct ScreenManager::virtualScreensChanged
     * handler is suppressed so orphaned virtual-screen teardown does not fire
     * before the host recalculates layouts, migrates screen assignments, and
     * runs setAutotileScreens(). The host calls pruneOrphanedVirtualScreens()
     * after setAutotileScreens() to reap any remaining hidden-desktop states
     * and metadata for removed virtual screens.
     */
    void setHostDrivenVirtualScreens(bool hostDriven) noexcept
    {
        m_hostDrivenVirtualScreens = hostDriven;
    }

    /**
     * @brief Tear down orphaned virtual-screen states and metadata for @p physicalScreenId.
     *
     * Removes any remaining TilingStates (such as hidden-desktop contexts not
     * covered by setAutotileScreens()), stashed bags, evacuee-park entries,
     * overrides, and per-screen context entries for virtual screens of
     * @p physicalScreenId that no longer exist in ScreenManager.
     */
    void pruneOrphanedVirtualScreens(const QString& physicalScreenId);

    /**
     * @brief Re-file everything keyed on the output @p oldPhysicalId (its
     *        virtual screens too) under @p newPhysicalId.
     *
     * The identifier of an output flips between its bare and its
     * connector-qualified spelling when a monitor of the same model connects
     * or leaves. The output stays connected, so every tiling state of it
     * (all desktops and activities) keeps its windows, order and tuning under
     * the new id, and nothing is released. The screen set follows too, so
     * the next setAutotileScreens with the new id is no change. The parked
     * contexts of disconnected outputs stay as they are. The daemon calls
     * this before anything resolves the new id.
     */
    void renameScreen(const QString& oldPhysicalId, const QString& newPhysicalId) override;

    /**
     * @brief Get the current virtual desktop tracked by the engine
     */
    int currentDesktop() const noexcept
    {
        return m_context.currentDesktop();
    }

    /**
     * @brief Get the current activity tracked by the engine
     */
    const QString& currentActivity() const noexcept
    {
        return m_context.currentActivity();
    }

    // ═══════════════════════════════════════════════════════════════════════════
    // Algorithm selection
    // ═══════════════════════════════════════════════════════════════════════════

    /**
     * @brief Get current algorithm ID
     * @return Algorithm identifier (e.g., "master-stack")
     */
    QString algorithm() const noexcept;

    /**
     * @brief Set the tiling algorithm
     *
     * If the algorithm ID is invalid, falls back to the default algorithm.
     *
     * @param algorithmId Algorithm identifier from PhosphorTiles::AlgorithmRegistry
     */
    void setAlgorithm(const QString& algorithmId) override;

    /**
     * @brief Get the current algorithm instance
     * @return Pointer to algorithm, or nullptr if none set
     */
    PhosphorTiles::TilingAlgorithm* currentAlgorithm() const;

    // ═══════════════════════════════════════════════════════════════════════════
    // Tiling state access
    // ═══════════════════════════════════════════════════════════════════════════

    /**
     * @brief Get the tiling state for a specific screen
     *
     * Creates the state if it doesn't exist.
     *
     * @param screenId Screen identifier
     * @return Pointer to PhosphorTiles::TilingState (owned by engine)
     */
    PhosphorTiles::TilingState* tilingStateForScreen(const QString& screenId);

    PhosphorEngine::IPlacementState* stateForScreen(const QString& screenId) override;
    const PhosphorEngine::IPlacementState* stateForScreen(const QString& screenId) const override;
    /// The windows of a screen with a sticky pin are on every desktop, so each
    /// desktop answers the pinned state.
    const PhosphorEngine::IPlacementState* stateForContext(const QString& screenId, int desktop,
                                                           const QString& activity) const override;

    /**
     * @brief Get the autotile configuration
     * @return Pointer to configuration
     */
    AutotileConfig* config() const noexcept;

    // ═══════════════════════════════════════════════════════════════════════════
    // Session Persistence
    // ═══════════════════════════════════════════════════════════════════════════

    /**
     * @brief Save tiling state via persistence delegate (IPlacementEngine contract)
     *
     * Delegates to the save function set by setPersistenceDelegate().
     * Wired by the daemon to WTA's saveState(). Per-window autotile restore state
     * is persisted by the common WindowPlacementStore (each window's tiled position
     * is captured into the store); the placementChanged → WTA::scheduleSaveState()
     * connection is what triggers that save.
     */
    void saveState() override;

    /**
     * @brief Load tiling state via persistence delegate (IPlacementEngine contract)
     *
     * Delegates to the load function set by setPersistenceDelegate().
     * Wired by the daemon to WTA's loadState(). Autotiled windows reopen at their
     * saved position from the unified WindowPlacementStore (insertWindow consumes
     * the record), not from a separate window-order key.
     */
    void loadState() override;

    /**
     * @brief Set persistence callbacks for save/load
     *
     * Persistence is owned by WindowTrackingAdaptor's session store (the engine has none).
     * These callbacks allow AutotileEngine to fulfill the IPlacementEngine persistence
     * contract with no storage dependency.
     *
     * @param saveFn Called by saveState() to persist tiling state
     * @param loadFn Called by loadState() to restore tiling state
     */
    void setPersistenceDelegate(std::function<void()> saveFn, std::function<void()> loadFn)
    {
        m_persistSaveFn = std::move(saveFn);
        m_persistLoadFn = std::move(loadFn);
    }

    /**
     * @brief Predicate consulted on reopen to decide whether a FLOATED (untiled)
     *        window should have its previous global position re-applied.
     *
     * Mirrors SnapEngine::RestorePositionPredicate: the daemon resolves the global
     * `autotileRestoreFloatedWindowsOnLogin` setting plus the per-window
     * RestorePosition rule and injects the result here, keyed by the live windowId.
     * The float STATE is always restored (the window comes back floating); only the
     * geometry MOVE is gated. When UNSET (default), the engine preserves its
     * historical behavior of always re-applying the recorded position — the path
     * unit tests rely on.
     *
     * @p screenIdHint names the screen the window is being inserted onto. The
     * daemon stamps its rule query's ScreenId / ActiveLayout context from it.
     * The hint is needed because the daemon's own resolver consults the service
     * and the snap engine BEFORE this engine, so a window carrying stale snap
     * state would resolve to the snap screen rather than the landing screen,
     * and some consults run before this engine has keyed the window at all.
     * Empty is legal and means "ask the daemon's own fallbacks" for an
     * already-tracked window.
     */
    using RestorePositionPredicate = std::function<bool(const QString& windowId, const QString& screenIdHint)>;

    /// Inject the floated-position-restore gate. Clear with `{}` before destroying
    /// any state captured by the closure (the daemon honors this on re-wire).
    void setRestorePositionPredicate(RestorePositionPredicate predicate)
    {
        m_restorePositionPredicate = std::move(predicate);
    }

    /**
     * Predicate deciding whether an opening window should start FLOATING because a
     * "Float this app" rule matched it. Daemon-injected, keyed by the live
     * windowId. The window is still inserted (so it stays managed and Meta+F can
     * re-tile it); it is just marked floating, identical to a manual float. When
     * UNSET (default) no window is rule-floated. Clear with `{}` before destroying
     * any state the closure captured.
     *
     * @p screenIdHint carries the same contract as RestorePositionPredicate's:
     * the screen the window is being inserted onto, which pins the daemon's
     * ScreenId / ActiveLayout stamp past its resolver's snap-first precedence
     * and past the consults that run before this engine keys the window.
     */
    /// Takes the OPENING SCREEN as well, so the resolver can stamp ScreenId
    /// and derive Mode — without which a rule pairing either with Float is
    /// silently inert.
    using FloatPredicate = std::function<bool(const QString& windowId, const QString& screenId)>;

    void setFloatPredicate(FloatPredicate predicate)
    {
        m_floatPredicate = std::move(predicate);
    }

    // Cross-engine handoff (see PhosphorEngine/IPlacementEngine.h for contract)
    // Layout capability (see IPlacementEngine's Layout capability section)
    /// Autotile algorithms appear as cards in the layout picker / quick
    /// slots, so this engine is a placement-layout consumer too.
    LayoutSupport layoutSupport() const override
    {
        return LayoutSupport::Placement;
    }

    QString engineId() const override
    {
        return PhosphorEngine::WindowPlacement::autotileEngineId();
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
    QVariantMap handoffMetadata(const QString& windowId) const override;
    QVariantMap invokeModeAction(const QString& actionId, const QVariantMap& params) override;
    QVariantMap queryModeState(const QString& screenId) const override;
    bool isWindowFloating(const QString& windowId) const override;
    QStringList floatingWindows() const override;
    int handoffSlotIndex(const QString& screenId, const QString& windowId) const override;
    void handoffReceive(const HandoffContext& ctx) override;
    void handoffRelease(const QString& windowId) override;
    QString screenForTrackedWindow(const QString& windowId) const override
    {
        return m_states.keyForWindow(canonicalizeForLookup(windowId)).screenId;
    }

    /**
     * @brief Reflow neighbors after a window was interactively resized.
     *
     * Entry point for the "drag an edge, neighbors fill the gap" behavior
     * (GitHub #652). Called by the daemon's WindowTracking adaptor when the
     * compositor reports an interactive resize of a tiled window has finished.
     *
     * For tree/memory algorithms the moved edge(s) are mapped to the owning
     * @ref PhosphorTiles::SplitTree split(s), whose ratio is adjusted so the
     * neighbor subtree absorbs the change, then the screen is retiled
     * gap-free. Floating windows, single-window screens, cross-output drags,
     * and algorithms without a reflow model are no-ops.
     *
     * @param rawWindowId The interactively-resized window (raw instance id;
     *                    canonicalized internally to match the state/tree keys)
     * @param oldFrame The window's frame geometry before the resize (drag baseline)
     * @param newFrame The window's frame geometry after the resize
     * @param screenId Screen the daemon resolved the window to (authoritative)
     */
    void onWindowResized(const QString& rawWindowId, const QRect& oldFrame, const QRect& newFrame,
                         const QString& screenId) override;

    std::optional<PhosphorEngine::ResizeSessionHandle> beginInteractiveResize(const QString& rawWindowId,
                                                                              PhosphorEngine::ResizeEdges edges,
                                                                              const QString& screenId) override;
    PhosphorEngine::LayoutProposal updateInteractiveResize(PhosphorEngine::ResizeSessionHandle handle,
                                                           const QPoint& totalDelta) override;
    bool commitInteractiveResize(PhosphorEngine::ResizeSessionHandle handle,
                                 const QHash<QString, QRect>& finalFrames = {}) override;
    void cancelInteractiveResize(PhosphorEngine::ResizeSessionHandle handle) override;
    // ═══════════════════════════════════════════════════════════════════════════
    // Settings synchronization
    // ═══════════════════════════════════════════════════════════════════════════

    PhosphorEngine::IAutotileSettings* autotileSettings() const;
    /// Write the saved values of the algorithms to the settings, and set the global ones back to their defaults. The
    /// values of the global algorithm are never in the global ones: these would stay behind when the algorithm changes.
    void writeBackTuning();
    void refreshConfigFromSettings() override;

    // Per-screen config — forwarded to PerScreenConfigResolver (IPlacementEngine overrides)
    void applyPerScreenConfig(const QString& screenId, const QVariantMap& overrides) override;
    void clearPerScreenConfig(const QString& screenId) override;
    QVariantMap perScreenOverrides(const QString& screenId) const override;
    bool hasPerScreenOverride(const QString& screenId, const QString& key) const;
    void updatePerScreenOverride(const QString& screenId, const QString& key, const QVariant& value);

    // Inject the per-context (window-rule) gap-override provider, forwarded to PerScreenConfigResolver. The daemon
    // supplies the screen's current-context gap overrides so tiled windows honor context gap rules like snapping does.
    void setContextGapProvider(std::function<QVariantMap(const QString& screenId)> provider);

    /// Whether a (screenId, desktop, activity) context tiles, as the daemon resolves it (feature switch, disabled
    /// cascade, autotile:none). Read through contextRunsAutotile for a context its screen does not show, where
    /// isAutotileScreen cannot answer: readoptParked seats or grants a parked context only when it does (F1137), and
    /// handoffReceive takes an arrival for a background context (a refused handoff's re-home) only when it does
    /// (C101). Unset, the raw assignment decides, and with no layout manager either, every context tiles. A bool
    /// keeps the zones-layer mode type out of this header. Clear with {} at teardown.
    using ContextTilesResolver = std::function<bool(const QString& screenId, int desktop, const QString& activity)>;
    void setContextModeResolver(ContextTilesResolver resolver)
    {
        m_contextModeResolver = std::move(resolver);
    }

    // Mark the active (screen, desktop, activity) state's split ratio / master
    // count as user-tuned, so a settings refresh with no new value leaves it
    // alone — the adjustment stays local to that desktop instead of bleeding into
    // the global config. Called by NavigationController after a shortcut/resize
    // adjustment in the no-per-screen-override case.
    void noteSplitRatioUserTuned(const QString& screenId);
    void noteMasterCountUserTuned(const QString& screenId);

    // Effective per-screen values — forwarded to PerScreenConfigResolver
    int effectiveInnerGap(const QString& screenId) const;
    ::PhosphorLayout::EdgeGaps effectiveOuterGaps(const QString& screenId) const;
    bool effectiveSmartGaps(const QString& screenId) const;
    PhosphorTiles::AutotileSingleWindowAspect effectiveSingleWindowAspect(const QString& screenId) const;
    bool effectiveRespectMinimumSize(const QString& screenId) const;
    int effectiveMaxWindows(const QString& screenId) const;
    PhosphorTiles::AutotileInsertPosition effectiveInsertPosition(const QString& screenId) const;
    qreal effectiveSplitRatioStep(const QString& screenId) const override;
    int runtimeMaxWindows() const override;
    /**
     * @brief The user's saved per-algorithm max-windows tuning, if any
     *
     * Consulted by the mixed-algorithm cap paths (PerScreenConfigResolver
     * step 3 and the daemon's per-screen MaxWindows injection): when a
     * screen's assigned algorithm differs from the engine's global one, the
     * saved slot is the user's explicit tuning for that algorithm and must
     * win over the algorithm's built-in default. std::nullopt when the
     * algorithm has no saved slot.
     */
    std::optional<int> savedMaxWindowsForAlgorithm(const QString& algorithmId) const override;
    QString effectiveAlgorithmId(const QString& screenId) const;
    PhosphorTiles::TilingAlgorithm* effectiveAlgorithm(const QString& screenId) const;

    /**
     * @brief Drop every per-screen SCHEDULING entry for @p screenId: pending
     * retiles, retile retry state, and the deferred post-retile focus.
     * Shared by the toggle-off removal loop and the orphaned-virtual-screen
     * teardown — a stale entry keyed to a vs:N id would fire against the
     * RECREATED id of a later re-subdivision.
     */
    void clearScreenScheduling(const QString& screenId);

    /// Drop a screen's initial seeds: the focus, and the order with its
    /// generation counter and its strict marker, which only ever live or die
    /// together.
    ///
    /// The seed is keyed by bare screen id but probed and consumed against the
    /// screen's CONTEXT, so anything that moves the context invalidates it —
    /// otherwise one desktop's saved order is applied to another's layout.
    void clearPendingInitialOrder(const QString& screenId);

    /// Give @p state the focus seed of @p screenId when the seed names
    /// @p windowId, which the state holds. The seed is then used up. Returns
    /// whether the focused window of the state changed.
    bool applyInitialFocus(PhosphorTiles::TilingState* state, const QString& screenId, const QString& windowId);

    /**
     * @brief Purge @p windowId from every pending initial order, with full
     * bookkeeping: empty orders drop their generation/strict entries, and
     * surviving orders are re-checked for resolution. The single purge used
     * by close, cap-rejection, and any other per-window drop — a bare
     * removeAll leaves an empty order's timeout re-arm chain alive.
     */
    void purgeFromPendingOrders(const QString& windowId);

    /**
     * @brief Run the algorithm's onWindowAdded lifecycle hook for a just-inserted window
     *
     * Shared by every insert site (onWindowAdded, handoffReceive, the
     * strict-initial-order seed in setAutotileScreens) so a memory algorithm's
     * bookkeeping (e.g. dwindle-memory's split tree) sees every arrival.
     * Floating arrivals are not in tiledWindows(), so indexOf misses and the
     * hook is correctly skipped.
     */
    void notifyAlgorithmWindowAdded(PhosphorTiles::TilingState* state, const QString& screenId,
                                    const QString& windowId);

    /**
     * @brief Request that a window is activated after the given screen's next applyTiling
     *
     * Stored in m_pendingFocusByScreen and emitted as activateWindowRequested
     * AFTER windowsTiled, so the KWin effect's post-tile raise loop runs first
     * and the activation lands on top of it. Keyed by screen so a request that
     * outlives a no-op retile (early return before applyTiling) can only fire
     * on ITS screen's next retile, never on another screen's. Used by
     * operations that change which window should be frontmost (e.g. rotating
     * an overlap layout).
     */
    void requestPostRetileFocus(const QString& screenId, const QString& windowId);

    // ═══════════════════════════════════════════════════════════════════════════
    // Manual tiling operations
    // ═══════════════════════════════════════════════════════════════════════════

    void setInnerGap(int gap);
    void setOuterGap(int gap);
    void setSmartGaps(bool enabled);
    void setFocusNewWindows(bool enabled);

    /// Whether the host reports each change of a window's minimum size at
    /// once (windowMinSizeUpdated()), also while the window floats. When
    /// true, a window that returns to the tiles keeps the minimum the engine
    /// holds, so the first layout after the return respects it. When false
    /// (the default), the return drops the minimum, because it can be stale,
    /// and the host reports it again when the window cannot fill its tile.
    void setLiveMinSizeReports(bool live) noexcept
    {
        m_liveMinSizeReports = live;
    }
    [[nodiscard]] bool liveMinSizeReports() const noexcept
    {
        return m_liveMinSizeReports;
    }
    /**
     * @brief Force retiling of windows
     *
     * Recalculates and applies tiling for the specified screen,
     * or all screens if screenId is empty.
     *
     * @param screenId Screen to retile, or empty for all screens
     */
    Q_INVOKABLE void retile(const QString& screenId = QString()) override;

    /**
     * @brief Swap positions of two tiled windows
     *
     * @param windowId1 First window ID
     * @param windowId2 Second window ID
     */
    Q_INVOKABLE void swapWindows(const QString& windowId1, const QString& windowId2);

    /**
     * @brief Promote a window to the master area
     *
     * For algorithms with a master concept, moves the window to the
     * master position. For other algorithms, moves to the first position.
     *
     * @param windowId Window to promote
     */
    Q_INVOKABLE void promoteToMaster(const QString& windowId);

    /**
     * @brief Demote a window from the master area
     *
     * Moves the window from master to the stack area.
     *
     * @param windowId Window to demote
     */
    Q_INVOKABLE void demoteFromMaster(const QString& windowId);

    /**
     * @brief Toggle a tiled window's maximize-to-edges state
     *
     * The tiling counterpart of ScrollEngine::toggleMaximizeToEdges. A
     * maximized window keeps its tile and its place in the window order, so
     * the algorithm lays out the stack as before. Only the window's own entry
     * in the batch changes: it gets the screen's available area, with no
     * gaps, and the maximizedToEdges flag that the compositor mirrors onto
     * the window's maximize bit. Every algorithm gets this behavior, because
     * the engine applies it after the algorithm has run.
     *
     * An empty @p windowId names the focused window of @p screenId's current
     * context. A named window is resolved to its own tracked state, like
     * every other window verb here.
     *
     * Refused (false, nothing changed) for an untracked or floating window,
     * and for a window whose stack the algorithm already lays out as a
     * monocle stack: that stack already maximizes every window in it.
     *
     * The state ends when the window closes, leaves this engine, joins a
     * monocle stack, or moves to another desktop or screen (the move hands
     * the window off). A float sets it aside, and the window's return to the
     * tiles takes it back. A trip to an own workspace keeps it
     * (holdForOwnWorkspace).
     *
     * @return true when the state changed and a retile was issued
     */
    bool toggleMaximizeToEdges(const QString& screenId, const QString& windowId);

    /// Whether the window is maximized to the edges (see toggleMaximizeToEdges). Also true for a tile whose maximize
    /// comes back with the next layout in view, after a float that ended out of view.
    bool isMaximizedToEdges(const QString& windowId) const override;

    /// Take @p windowId maximized to the edges when a tiling state of this
    /// engine next takes it in. For a window that another engine had
    /// maximized, or that no engine has adopted yet, and that comes here
    /// with its maximize kept: a maximized window on its way to its own
    /// workspace
    /// (WindowTracker::moveWindowToOwnWorkspace). From then on the state ends
    /// as toggleMaximizeToEdges says.
    void maximizeToEdgesOnArrival(const QString& windowId) override;
    /// Drop the maximize that maximizeToEdgesOnArrival kept for @p windowId
    /// while no state of this engine holds the window. A window that this
    /// engine tracks, or that is away from it on its own workspace
    /// (holdForOwnWorkspace), keeps its maximize.
    void dropMaximizeOnArrival(const QString& windowId) override;

    /// PlacementEngineBase: hold the window's place in its tiling order and its
    /// maximize to edges across a trip to an own workspace. The window's
    /// maximize survives the handoff on the way out, so it arrives maximized,
    /// and its return to the origin context inserts it where it was among the
    /// windows still there.
    void holdForOwnWorkspace(const QString& windowId) override;
    /// The window is on its way back. The switch to its origin context puts it
    /// back among the windows there, with the focus, before that context is
    /// retiled, instead of its later announce there.
    void returnFromOwnWorkspace(const QString& windowId) override;
    void setHiddenLeftOutProvider(std::function<QStringList()> provider) override;
    void queueHiddenLayout(const QString& screenId, int desktop) override;
    void dropOwnWorkspaceHold(const QString& windowId) override;
    QJsonObject ownWorkspaceHoldJson(const QString& windowId) const override;
    void restoreOwnWorkspaceHold(const QString& windowId, const QJsonObject& hold) override;

    /**
     * @brief Swap the currently focused window with the master window
     *
     * Convenience method that promotes the focused window to master position.
     * If the focused window is already master, this is a no-op.
     */
    Q_INVOKABLE void swapFocusedWithMaster() override;

    // ═══════════════════════════════════════════════════════════════════════════
    // Focus/window cycling
    // ═══════════════════════════════════════════════════════════════════════════

    /**
     * @brief Focus the next tiled window
     *
     * Cycles forward through the tiled window list.
     */
    Q_INVOKABLE void focusNext();

    /**
     * @brief Focus the previous tiled window
     *
     * Cycles backward through the tiled window list.
     */
    Q_INVOKABLE void focusPrevious();

    /**
     * @brief Focus the master window
     *
     * For algorithms with a master concept, focuses the master window.
     */
    Q_INVOKABLE void focusMaster() override;

    /**
     * @brief Notify the engine that a window has been focused
     *
     * Called by D-Bus adaptor when KWin reports a window focus change.
     * Updates the focused window in the appropriate PhosphorTiles::TilingState.
     *
     * @param windowId Window ID that gained focus
     */
    void setFocusedWindow(const QString& windowId);

    /**
     * @brief Set the active screen hint for keyboard shortcut handlers.
     *
     * Called before parameterless engine methods (focusMaster, increaseMasterCount, etc.)
     * to ensure the engine operates on the correct virtual screen when no focused window
     * has been tracked yet on that screen.
     *
     * @param screenId Resolved screen ID (virtual or physical)
     */
    void setActiveScreenHint(const QString& screenId) override;

    // ═══════════════════════════════════════════════════════════════════════════
    // Split ratio adjustment
    // ═══════════════════════════════════════════════════════════════════════════

    /**
     * @brief Increase the master area ratio
     *
     * Makes the master area larger by the specified delta.
     *
     * @param delta Amount to increase (default 0.05 = 5%)
     */
    Q_INVOKABLE void increaseMasterRatio(qreal delta = kDefaultSplitRatioStep) override;

    /**
     * @brief Decrease the master area ratio
     *
     * Makes the master area smaller by the specified delta.
     *
     * @param delta Amount to decrease (default 0.05 = 5%)
     */
    Q_INVOKABLE void decreaseMasterRatio(qreal delta = kDefaultSplitRatioStep) override;

    /**
     * @brief Set master ratio globally (config + every state, every desktop)
     *
     * Used by the D-Bus adaptor to set the ratio as an absolute value. This is
     * the ABSOLUTE setter, so it means what it says: it writes the global config
     * and every existing state on every desktop and activity, and it discards
     * every per-desktop tuning recorded by increaseMasterRatio. A screen carrying
     * an explicit per-screen SplitRatio override is the one exception and keeps
     * it.
     *
     * Contrast increaseMasterRatio, which is the RELATIVE nudge and stays local
     * to one screen+desktop+activity.
     *
     * @param ratio New split ratio (clamped to valid range)
     */
    void setGlobalSplitRatio(qreal ratio);

    /**
     * @brief Set master count globally (config + every state, every desktop)
     *
     * The master-count twin of setGlobalSplitRatio, with the same scope: global
     * config plus every state on every desktop and activity, every per-desktop
     * tuning dropped, and screens with an explicit per-screen MasterCount
     * override left alone.
     *
     * @param count New master count (clamped to valid range)
     */
    void setGlobalMasterCount(int count);

    // ═══════════════════════════════════════════════════════════════════════════
    // Master count adjustment
    // ═══════════════════════════════════════════════════════════════════════════

    /**
     * @brief Increase the number of master windows
     */
    Q_INVOKABLE void increaseMasterCount() override;

    /**
     * @brief Decrease the number of master windows
     */
    Q_INVOKABLE void decreaseMasterCount() override;

    // ═══════════════════════════════════════════════════════════════════════════
    // Window rotation and floating (context-aware shortcuts support)
    // ═══════════════════════════════════════════════════════════════════════════

    /**
     * @brief Rotate all tiled windows by one position
     *
     * Shifts all windows in the tiling order. Clockwise moves each window
     * to the next position (first becomes last), counterclockwise moves
     * each to the previous position (last becomes first).
     *
     * @param clockwise Direction of rotation
     */
    Q_INVOKABLE void rotateWindowOrder(bool clockwise = true);

    /**
     * @brief Toggle the focused window between tiled and floating states
     *
     * When the window is tiled, it becomes floating and is excluded from
     * automatic tiling. When floating, it re-enters the tiling layout.
     *
     * @note Prefer toggleWindowFloat() which takes explicit IDs and avoids
     *       focus-tracking desync issues.
     */
    Q_INVOKABLE void toggleFocusedWindowFloat();

    /**
     * @brief Jump focus between the float layer and the tiled layout
     *
     * niri's switch-focus-between-floating-and-tiling: activates the last
     * focused window on the OTHER layer, falling back to a scan when the
     * memory is stale. Windows the compositor has reported minimized are
     * skipped (an unreported state is treated as visible — a focus verb
     * must not refuse a window merely because its state is unknown). Built
     * on the shared resolver (PhosphorEngine::resolveLayerFocusSwitch) so
     * all engines answer identically; refusals report action "float",
     * reason "no_target" when a layer has no eligible window and
     * "no_windows" when no state resolves.
     *
     * @param screenId Target screen; empty resolves the focused screen
     */
    Q_INVOKABLE void switchFocusBetweenFloatingAndTiling(const QString& screenId) override;

    /**
     * @brief Toggle a specific window between tiled and floating states
     *
     * Bypasses internal focus tracking by using the caller-supplied windowId
     * and screenId directly. This avoids silent no-ops caused by
     * m_activeScreen or focusedWindow() desyncing from KWin's actual state
     * after rapid repeated toggles.
     *
     * @param windowId Window identifier from KWin
     * @param screenId Screen where the window is located
     */
    Q_INVOKABLE void toggleWindowFloat(const QString& windowId, const QString& screenId) override;

    /**
     * @brief Swap the focused window with the adjacent window in tiling order
     *
     * Maps directional keyboard shortcuts (move/swap window left/right/up/down)
     * to autotile's linear tiling order. Forward swaps with the next window,
     * backward swaps with the previous.
     *
     * @param direction Direction string ("left", "right", "up", "down")
     * @param action OSD action label — "move" or "swap" (defaults to "move")
     */
    Q_INVOKABLE void swapFocusedInDirection(const QString& direction, const QString& action = QStringLiteral("move"));

    /**
     * @brief Focus the adjacent window in tiling order with OSD feedback
     *
     * Maps directional focus/cycle shortcuts to autotile's linear order.
     *
     * @param direction Direction string ("left", "right", "up", "down")
     * @param action OSD action label — "focus" or "cycle" (defaults to "focus")
     */
    Q_INVOKABLE void focusInDirection(const QString& direction, const QString& action = QStringLiteral("focus"));

    /**
     * @brief Move the focused window to a specific position in the tiling order
     *
     * Maps "snap to zone N" shortcuts to autotile positions.
     *
     * @param position Target position (1-based, clamped to valid range)
     */
    Q_INVOKABLE void moveFocusedToPosition(int position);

    // ═══════════════════════════════════════════════════════════════════════════
    // IPlacementEngine — navigation overrides
    //
    // Each override absorbs what AutotileNavigationAdapter did: translate
    // the user-intent-shaped IPlacementEngine call into the existing
    // concrete AutotileEngine method with the right parameters.
    // ═══════════════════════════════════════════════════════════════════════════

    void focusInDirection(const QString& direction, const PhosphorEngine::NavigationContext& ctx) override;
    void moveFocusedInDirection(const QString& direction, const PhosphorEngine::NavigationContext& ctx) override;
    void spanFocusedInDirection(const QString& direction, const PhosphorEngine::NavigationContext& ctx) override;
    void swapFocusedInDirection(const QString& direction, const PhosphorEngine::NavigationContext& ctx) override;
    void moveFocusedToPosition(int position, const PhosphorEngine::NavigationContext& ctx) override;
    void rotateWindows(bool clockwise, const PhosphorEngine::NavigationContext& ctx) override;

    /// Cross-mode swap support (queried by the daemon when THIS engine is the
    /// target): the tiled window at @p screenId's entry edge facing the source
    /// for a crossing arriving in @p direction — the swap partner. Empty when
    /// the screen has no tiled windows.
    QString entryWindowForCrossing(const QString& screenId, const QString& direction) const override;
    /// The RAW window-order index of @p windowId on @p screenId (current desktop;
    /// counts floats, matching TilingState::addWindow), or -1 when not present —
    /// lets the daemon land a swap counterpart in the same slot the departing
    /// window held when re-inserted via HandoffContext.insertIndex.
    int windowOrderIndexForWindow(const QString& screenId, const QString& windowId) const;
    void reapplyLayout(const PhosphorEngine::NavigationContext& ctx) override;
    void reapplyManagedWindowAppearance() override;
    std::optional<PhosphorEngine::WindowPlacement> capturePlacement(const QString& windowId) const override;
    /// capturePlacement against ONE of the window's contexts rather than its
    /// primary. The teardown paths capture the state they are tearing down,
    /// which for a window present on several desktops is not necessarily the
    /// primary — and the primary's state can already be gone earlier in the
    /// same sweep.
    std::optional<PhosphorEngine::WindowPlacement>
    capturePlacementForKey(const QString& windowId, const PhosphorEngine::TilingStateKey& key) const;
    void snapAllWindows(const PhosphorEngine::NavigationContext& ctx) override;
    void toggleFocusedFloat(const PhosphorEngine::NavigationContext& ctx) override;
    void cycleFocus(bool forward, const PhosphorEngine::NavigationContext& ctx) override;
    void pushToEmptyZone(const PhosphorEngine::NavigationContext& ctx) override;
    void restoreFocusedWindow(const PhosphorEngine::NavigationContext& ctx) override;

    // Autotile-specific navigation, callable on the concrete engine.
    void rotateWindows(bool clockwise, const QString& screenId);

    /**
     * @brief Set the floating state of a specific window
     *
     * When shouldFloat is true, marks the window as floating (excluded from
     * automatic tiling) and retiles the remaining windows. When false,
     * removes the floating flag and re-inserts the window into the tiling layout.
     *
     * @param windowId Window identifier from KWin
     * @param shouldFloat True to float, false to unfloat
     * @param screenId The caller's live screen. An ordinary float/unfloat
     *        resolves the screen from the window's own tracking, which the
     *        focus-driven migration keeps current (see float_handoff.cpp's
     *        setWindowFloat). An unfloat for a window that holds no place in
     *        the desktop this screen shows adopts it into that context; a
     *        refused dispatch for a window with no tracked screen names this
     *        screen in its windowFloatingStateSynced(false) announcement.
     */
    Q_INVOKABLE void setWindowFloat(const QString& windowId, bool shouldFloat,
                                    const QString& screenId = QString()) override;

    /**
     * @brief Float a specific window by its ID (convenience forwarder).
     *
     * No production D-Bus adaptor routes here (the tiling adaptor's
     * floatWindow/unfloatWindow verbs were removed); the forwarders serve
     * the engine's test suite and scripted invocation. They pass no caller
     * screen, so a refusal's windowFloatingStateSynced(false) names an
     * empty screen — a production caller must use setWindowFloat with the
     * caller's screen instead.
     */
    Q_INVOKABLE void floatWindow(const QString& windowId);

    /**
     * @brief Unfloat a specific window by its ID (convenience forwarder).
     *
     * Same audience and empty-screen caveat as floatWindow above.
     */
    Q_INVOKABLE void unfloatWindow(const QString& windowId);

    // ═══════════════════════════════════════════════════════════════════════════
    // PhosphorZones::Zone-ordered window transitions (snapping ↔ autotile)
    // ═══════════════════════════════════════════════════════════════════════════

    /**
     * @brief Pre-seed initial window order for deterministic snapping → autotile transitions
     *
     * When toggling from manual snapping to autotile, windows arrive in KWin stacking
     * order (focus-based). This method stores a zone-ordered list so that insertWindow()
     * can place windows in the correct autotile positions (zone 1 → master, etc.).
     *
     * Only takes effect when the screen's PhosphorTiles::TilingState is empty (no prior windows from
     * session restore). The pending order is consumed as windows are inserted.
     *
     * @param screenId Screen to set initial order for
     * @param windowIds Window IDs in desired order (zone-number ascending)
     */
    void setInitialWindowOrder(const QString& screenId, const QStringList& windowIds) override;

    /**
     * @brief Get the current tiled window order for a screen
     *
     * Returns the autotile engine's tiled window list for deterministic
     * autotile → snapping transitions. Call BEFORE switching layouts so
     * the PhosphorTiles::TilingState still exists.
     *
     * @param screenId Screen to query
     * @return Ordered list of tiled window IDs (master first), or empty if no state
     */
    QStringList tiledWindowOrder(const QString& screenId) const;

    // ═══════════════════════════════════════════════════════════════════════════
    // Window event handlers (public API for external notification)
    // ═══════════════════════════════════════════════════════════════════════════

    /// A window KWin reported (minimum size 0 when unconstrained): retiles
    /// when autotile is on and the window is tileable. A no-op on a screen this
    /// engine does not own; the claiming engine handles that open.
    using IPlacementEngine::windowOpened;
    void windowOpened(const QString& windowId, const QString& screenId, int minWidth, int minHeight) override;
    /// The reopen claim (see IPlacementEngine for the contract): only a FIFO
    /// record on another virtual screen of the opening output, in autotile
    /// mode, for a window opening on an autotile screen; never a record on
    /// another monitor and never the window's own. This implementation:
    /// first-observation gate by TilingState MEMBERSHIP; a shouldTileWindow
    /// precondition (the open path REFUSES untileable windows after keying);
    /// the store's claim-honoring, live-excluding peekForReclaim; the home in
    /// the LIVE autotile set, a matching home context and a home open that
    /// would TILE the window; returns the REAL adoption outcome.
    bool claimCrossScreenReopen(const QString& windowId, const QString& openingScreenId, int minWidth,
                                int minHeight) override;
    QString heldScreenForWindow(const QString& windowId) const override;
    std::optional<PhosphorEngine::PlacementStateKey> heldKeyForWindow(const QString& windowId) const override;

    // Evacuee park (src/autotileengine/evacueepark.cpp; IPlacementEngine's contract). A context out of view is
    // seated at once on a screen this engine tiles, else granted for insertWindow to seat on the window's arrival.
    QStringList parkOutput(const QString& physicalScreenId) override;
    bool readoptParked(const QString& windowId, const QString& parkedPhysicalId,
                       const QString& returnedPhysicalId) override;
    void dropParked(const QString& windowId, const QString& physicalScreenId, int desktop,
                    const QString& activity) override;
    bool hasParked(const QString& windowId, const QString& physicalScreenId) const override;
    QList<PhosphorEngine::WaitingPlace> parkedPlaces(const QString& windowId,
                                                     const QString& physicalScreenId) const override;
    void restoreParked(const QString& windowId, const QString& physicalScreenId,
                       const QList<PhosphorEngine::WaitingPlace>& places) override;
    /// Drops granted places on contexts that no longer run autotile. An in-view
    /// context stashes its order and tuning first. A hidden context drops only
    /// floating grants so tile order survives a round trip back to autotile.
    void dropGrantsOutsideMode();

    /// A window's minimum size changed after windowOpened (0 when
    /// unconstrained): retiles when it differs from the stored value.
    void windowMinSizeUpdated(const QString& windowId, int minWidth, int minHeight) override;
    QSize windowMinimumSize(const QString& windowId) const override;

    /// The overflow marks: which window floats as overflow in which context.
    /// Read only, to inspect the marks.
    const OverflowManager& overflowMarks() const noexcept
    {
        return m_overflow;
    }

    /**
     * @brief Notify the engine that a window was closed
     *
     * Called by Daemon when KWin reports a window closed. Triggers retiling
     * to fill the gap left by the closed window.
     *
     * @param windowId Window identifier from KWin
     */
    void windowClosed(const QString& windowId) override;

    /**
     * @brief Notify the engine that a window was focused
     *
     * Called by Daemon when KWin reports window activation. Updates focus
     * tracking for tiling operations.
     *
     * @param windowId Window identifier from KWin
     * @param screenId Screen where the window is located
     */
    void windowFocused(const QString& windowId, const QString& screenId) override;
    void focusReported(const QString& windowId) override;

    // ═══════════════════════════════════════════════════════════════════════════
    // Retile helpers (public — used by extracted classes)
    // ═══════════════════════════════════════════════════════════════════════════

    /**
     * @brief Schedule a deferred retile for a screen
     *
     * Adds the screen to the pending set and posts a QueuedConnection call
     * to processPendingRetiles(). Multiple calls in the same event loop pass
     * are coalesced — only one retile fires per screen.
     */
    void scheduleRetileForScreen(const QString& screenId) override;

    // ═══════════════════════════════════════════════════════════════════════════
    // Drag-insert preview (trigger-held window drag reorders autotile stack)
    // ═══════════════════════════════════════════════════════════════════════════

    /**
     * @brief Begin a drag-insert preview on @p screenId, ADOPTING the window
     * when necessary.
     *
     * Handles four entry modes, not just "already tiled here": a window
     * tracked on a DIFFERENT screen is migrated in (its prior state is
     * cleaned and the source screen retiled), a FLOATING window on the same
     * screen is unfloated in place (overflow mark cleared), and a wholly
     * UNTRACKED window is adopted fresh. When adoption pushes past
     * effectiveMaxWindows, the last tiled neighbor is EVICTED by floating
     * (commit reports it via windowsBatchFloated). Callers that must not
     * adopt (e.g. "floating windows drag free") gate on isWindowTiled
     * themselves — the daemon's reorder seed does exactly that.
     *
     * Captures the window's prior position so cancel can restore it. While
     * a preview is active, applyTiling() skips emitting geometry for the
     * dragged window — KWin's interactive move remains in control — but
     * still animates the other windows shifting to leave a gap at the
     * preview index.
     *
     * @return true when a preview started (all adoption modes included);
     * false on an empty id, a non-autotile screen, a missing state, or the
     * post-setup tiledWindowIndex < 0 rollback.
     */
    bool beginDragInsertPreview(const QString& rawWindowId, const QString& screenId) override;

    /**
     * @brief Update the target insert index for the active drag preview.
     *
     * Moves the dragged window within PhosphorTiles::TilingState to the new index (clamped
     * to [0, tiledWindowCount()-1]) and retiles. No-op if the index hasn't
     * changed from the last update.
     *
     * Engine-local int form — autotile's native slot vocabulary IS a flat
     * tiled-only index, so internal callers and tests keep the honest unit.
     * The IPlacementEngine struct override below delegates here.
     */
    void updateDragInsertPreview(int insertIndex);

    /**
     * @brief IPlacementEngine drop-target form: `primary` is the tiled-only
     * insert index; `secondary`/`newSlot` are meaningless for a flat stack
     * and ignored. An INVALID target is ignored outright — NOT clamped the
     * way the int form clamps a negative index; a caller crossing the
     * polymorphic seam must not rely on the int form's clamping contract.
     */
    void updateDragInsertPreview(const DragInsertTarget& target) override;

    /**
     * @brief Commit the active drag-insert preview.
     *
     * Clears preview state and retiles normally so the dragged window's
     * geometry is applied (KWin is finishing the interactive move and will
     * accept the geometry set).
     */
    void commitDragInsertPreview() override;

    /**
     * @brief Cancel the active drag-insert preview, restoring the original order.
     *
     * @p dragStillActive carries the base-interface contract (the previewed
     * window is still under an interactive move, so the cancel's own retiles
     * must keep skipping its geometry). Ignored when the daemon-set
     * interactive-drag mark names a DIFFERENT window than the preview: the
     * preview is then stale residue from an earlier drag, nobody is holding
     * its window, and suppressing its snap-back would park it at the
     * previewed rect until an unrelated retile.
     */
    void cancelDragInsertPreview(bool dragStillActive = false) override;

    /**
     * @brief Mark @p windowId as under a compositor interactive move
     * (IPlacementEngine contract). Empty clears.
     *
     * While set, applyTiling never emits this window's geometry: autotile
     * keeps a dragged window modeled as a tile, so any retile that runs
     * during the drag — a deferred geometry-retry, a window opening or
     * closing on the screen, a settings retile, an engine-internal preview
     * self-cancel — would otherwise apply the tile rect to the window in the
     * user's hand (discussion #1028). The preview filter and the cancel
     * filter cover only the preview's own lifecycle; this covers the whole
     * drag. Clearing does NOT retile — every drop path finalizes on its own
     * (commit re-applies, ApplyFloat floats the window out, a canceled move
     * has KWin restore the frame).
     */
    void setInteractiveDragWindow(const QString& windowId) override;

    std::optional<HeldTile> heldTile(const QString& screenId) const override;

    /**
     * @brief Compute the insert index for a cursor position on an autotile screen.
     *
     * Walks the screen's current calculated zones and returns the index of the
     * first zone that contains the cursor. When the cursor is beyond all
     * zones: holds at the active preview's lastInsertIndex if a preview is
     * live (the normal call context — keeps the slot stable while the cursor
     * crosses gaps), otherwise falls back to the last tiled index. Returns 0
     * when the state exists but has no zones yet, and -1 if the screen has no
     * tiling state. updateDragInsertPreview() clamps to
     * [0, tiledWindowCount()-1], so returning the last slot is equivalent to
     * "append".
     *
     * The dragged window's zone is intentionally NOT excluded from the hit
     * test: cursor-over-own-zone returns its current index (stable identity),
     * preventing an oscillating shuffle where moving to a neighbor slot
     * immediately re-matches under the cursor every dragMoved tick.
     *
     * Engine-local int form (see updateDragInsertPreview); the struct
     * override below wraps it for IPlacementEngine callers.
     */
    int computeDragInsertIndexAtPoint(const QString& screenId, const QPoint& cursorPos) const;

    /**
     * @brief IPlacementEngine drop-target form: wraps the flat index into
     * DragInsertTarget::primary (invalid when the screen has no state).
     */
    DragInsertTarget computeDragInsertTargetAtPoint(const QString& screenId, const QPoint& cursorPos) const override;
    DragInsertTarget computeDragInsertTargetForProxyCell(const QString& screenId, const QString& cellId,
                                                         const QString& draggedWindowId, bool asTab) const override;

    /**
     * @brief Query whether a drag-insert preview is currently active.
     */
    bool hasDragInsertPreview() const override
    {
        return m_dragInsertPreview.has_value();
    }

    /**
     * @brief Get the window ID of the active drag-insert preview, or empty.
     * Test seam — no production caller; the daemon compares against its own
     * dragged-window id instead (ScrollEngine's twin carries the same note).
     */
    QString dragInsertPreviewWindowId() const
    {
        return m_dragInsertPreview ? m_dragInsertPreview->windowId : QString();
    }

    /**
     * @brief Get the target screen ID of the active drag-insert preview, or empty.
     */
    QString dragInsertPreviewScreenId() const override
    {
        return m_dragInsertPreview ? m_dragInsertPreview->targetScreenId : QString();
    }

    /**
     * @brief The screen the previewed window sat on before begin adopted it.
     *
     * Empty without a preview, and empty when begin took the window from
     * untracked (hadPriorState false), in which case there is nothing to
     * restore it to and no prior screen to speak of.
     */
    QString dragInsertPreviewPriorScreenId() const override
    {
        return m_dragInsertPreview && m_dragInsertPreview->hadPriorState ? m_dragInsertPreview->priorKey.screenId
                                                                         : QString();
    }

    /**
     * @brief Helper to retile a screen after a window operation
     *
     * Recalculates layout and applies tiling if enabled, then emits placementChanged.
     * Only emits signal if operationSucceeded is true.
     *
     * @param screenId Screen to retile
     * @param operationSucceeded Whether the triggering operation actually changed something
     */
    void retileAfterOperation(const QString& screenId, bool operationSucceeded);

Q_SIGNALS:
    /**
     * @brief Emitted when the enabled state changes
     * @param enabled New enabled state
     */
    void enabledChanged(bool enabled);

    /**
     * @brief Emitted when the set of autotile screens changes
     *
     * Also RE-EMITTED with an unchanged set on a desktop/activity switch
     * between two contexts whose autotile sets are identical (with
     * isDesktopSwitch=true, discussion #219) — a wire-contract wakeup for
     * the compositor effect's catch-scan, not a set change. Receivers must
     * be idempotent for the same-set case.
     *
     * @param screenIds List of screen IDs using autotile
     * @param isDesktopSwitch True if caused by desktop/activity switch (not user toggle)
     */
    void autotileScreensChanged(const QStringList& screenIds, bool isDesktopSwitch);

    // algorithmChanged(const QString&) — inherited from PlacementEngineBase.
    // placementChanged(const QString&) — inherited from PlacementEngineBase.
    //   Replaces the former tilingChanged signal; all internal emitters now
    //   emit placementChanged, and callers connect to the base-class signal.
    // windowsReleased(const QStringList&, const QSet<QString>&) — inherited
    //   from PlacementEngineBase. Replaces windowsReleasedFromTiling.

    // windowFloatingChanged (emitted from performToggleFloat and
    // setWindowFloat with user-intent semantics: the downstream handler
    // restores pre-tile geometry, shows the navigation OSD, etc.),
    // activateWindowRequested, and navigationFeedback are inherited from
    // PlacementEngineBase. Plain comments, not a doxygen block — this class
    // declares no signal of those names for a doc block to attach to.

    // windowFloatingStateSynced and windowsBatchFloated are inherited from
    // PlacementEngineBase. Autotile-specific documentation: windowFloatingStateSynced
    // is emitted when the engine floats a window on its own initiative (a Float
    // rule or a restored float at insert) and the daemon must mirror it. The
    // downstream handler updates WTS bookkeeping without geometry restore.
    // windowsBatchFloated is emitted when overflow windows are batch-floated
    // during applyTiling; the daemon handler updates WTS state directly.

    /**
     * @brief Emitted when windows are tiled to new geometries (batch)
     *
     * JSON array of objects with windowId, x, y, width, height.
     * The adaptor forwards to KWin effect.
     *
     * @param tileRequestsJson JSON array of {windowId,x,y,width,height}
     */
    void windowsTiled(const QString& tileRequestsJson);
    /// The layout of a desktop that changed while it is not in view, in the
    /// form of windowsTiled. It has the tiles only, and no window that is also
    /// in view. The state does not change, and the desktop is laid out again
    /// when it shows.
    void hiddenWindowsTiled(const QString& tileRequestsJson);

public:
    // ═══════════════════════════════════════════════════════════════════════════
    // Autotile-float origin tracking (ephemeral, not persisted)
    // ═══════════════════════════════════════════════════════════════════════════

    void markAutotileFloated(const QString& rawWindowId);
    /// Say that the window floats by a verdict of an engine or the host, and
    /// not by the word of the user (EngineSlot::engineDecided). For a float
    /// that comes from outside this engine, such as one of a window whose
    /// output went away. The state of the window's primary context keeps the
    /// mark, and it ends with the float (TilingState::markEngineFloat).
    void markEngineFloat(const QString& rawWindowId);
    /// End the mark of markEngineFloat(): the float is the user's from now on.
    void markUserFloat(const QString& rawWindowId);
    void clearAutotileFloated(const QString& rawWindowId);
    bool isAutotileFloated(const QString& rawWindowId) const;

    int pruneStaleWindows(const QSet<QString>& aliveWindowIds) override;

    /// The tile rect this engine last emitted for @p rawWindowId via applyTiling,
    /// remembered PAST the window's transition out of the tiled state (see the
    /// base doc: on a float toggle the tiled bit clears before the compositor
    /// repositions the window, and the capture orchestrator needs this rect to
    /// recognize the still-tiled live frame). Invalid when the window was never
    /// tiled here (or has closed).
    QRect lastManagedRect(const QString& rawWindowId) const override;

private Q_SLOTS:
    void onWindowAdded(const QString& windowId);
    void onWindowRemoved(const QString& windowId);
    void onWindowFocused(const QString& windowId, const QString& screenId = QString());
    void onScreenGeometryChanged(const QString& screenId);
    void onLayoutChanged(PhosphorZones::Layout* layout);

private:
    /// The user minimized the window, or the float of its minimize still lasts.
    bool isMinimizedOrSuspended(const QString& windowId) const;

    void connectSignals();
    bool insertWindow(const QString& windowId, const QString& screenId);
    /// The sizes a tiled window on @p screenId can have, every context (PlacementEngineBase::isManagedSize).
    QList<QSize> managedSizesOnScreen(const QString& screenId) const;
    // Passive float-state sync after insertWindow() places a window FLOATING
    // (matched Float rule / restored saved float); a tiled placement announces
    // nothing. Shared by onWindowAdded and backfillWindows so the two cannot
    // diverge.
    void emitInsertFloatStateSync(const QString& windowId, const QString& screenId);
    /// Add @p windowId to @p state at the position dictated by the
    /// insertion-order setting (End / AfterFocused / AsMaster). Shared by
    /// insertWindow's new-window path and handoffReceive's cross-engine adopt.
    void insertWindowByConfigOrder(PhosphorTiles::TilingState* state, const QString& windowId, const QString& screenId);
    /// Per-desktop membership; see src/autotileengine/membership.cpp.
    void installContextResolver();
    struct PendingMembership;
    void collectMembershipWork(const QString& windowId, const QString& screenId,
                               const PhosphorEngine::TilingStateKey& currentKey,
                               const PhosphorEngine::DesktopSpan& span, bool adoptAllowed,
                               QList<PendingMembership>& pending) const;
    PhosphorEngine::MembershipReconcileResult applyMembershipWork(const QString& screenId,
                                                                  const PhosphorEngine::TilingStateKey& currentKey,
                                                                  const QList<PendingMembership>& pending);
    /// Re-announce the float bit of every multi-desktop window on the context
    /// @p screenId just entered, so the daemon's per-window mirror describes
    /// the desktop in view.
    void syncFloatMirrorForContext(const QString& screenId, const PhosphorEngine::TilingStateKey& currentKey);
    bool adoptIntoContext(const QString& windowId, const PhosphorEngine::TilingStateKey& key);
    void releaseMembership(const QString& windowId, const PhosphorEngine::TilingStateKey& key);
    /// Drop @p windowId from every context but @p keepKey (a default key keeps
    /// none), with the algorithm's remove hook per state. For the paths on
    /// which the window leaves the engine or its screen.
    void dropFromOtherContexts(const QString& windowId, const PhosphorEngine::TilingStateKey& keepKey);
    /// Drop @p windowId from @p key, whose state is gone, and from each other context where it does not stay. It stays
    /// on the other desktops of the screen when the registry says that it is on them too.
    void dropFromReleasedContext(const QString& windowId, const PhosphorEngine::TilingStateKey& key);
    /// Whether the user floats the window in the context @p key, which holds it. No value for a float that this engine
    /// made and for a window that the context does not hold.
    std::optional<bool> userFloatIn(const QString& windowId, const PhosphorEngine::TilingStateKey& key) const;
    /// Whether the window arrives in the context @p key as a float of the user: as it was there before the context left
    /// this mode, else as on all its other desktops (PerScreenStates::userFloatOnArrival).
    std::optional<bool> userFloatOnArrival(const QString& windowId, const PhosphorEngine::TilingStateKey& key);
    /// The floats of the user for the placement record of the window.
    QHash<PhosphorEngine::DesktopContext, PhosphorEngine::DesktopPlace>
    userFloatsForRecord(const QString& windowId, const QString& screenId) const;
    /// Whether the window that arrives now is a float of the user there (PerScreenStates::arrive). The placement record
    /// then tells the float, so the open restores it.
    std::optional<bool> takeUserFloat(const QString& windowId, const PhosphorEngine::TilingStateKey& key,
                                      PhosphorEngine::PerScreenStates<PhosphorTiles::TilingState>::Arrival arrival);
    /// Write the float of the user in the context @p key into the placement record of the window.
    void recordUserFloat(const QString& windowId, const PhosphorEngine::TilingStateKey& key);
    /// Forget the floats of takeUserFloat() on the desktops that the window left.
    void forgetUserFloatsOutside(const QString& windowId, const PhosphorEngine::DesktopSpan& span);
    /// The windows that the user floats in the context @p key.
    QStringList userFloatsIn(const PhosphorEngine::TilingStateKey& key) const;
    /// userFloatIn() of each window of the context @p key.
    QHash<QString, std::optional<bool>> userFloatsOfContext(const PhosphorEngine::TilingStateKey& key) const;
    /// Whether the window has a place on several desktops, in this engine or by its report in the registry.
    bool isOnSeveralDesktops(const QString& windowId) const;
    /// Whether the window floats in a context other than @p key.
    bool floatsOnOtherContext(const QString& windowId, const PhosphorEngine::TilingStateKey& key) const;
    /// Whether the registry says that the window is on the desktop and the activity of each key.
    bool isWindowOnContexts(const QString& windowId, std::initializer_list<PhosphorEngine::TilingStateKey> keys) const;
    /// Whether the window is on the desktop of @p key without a place there, and stays on the desktop of its place. A
    /// drag or a float on @p key then takes nothing from the other desktop.
    bool hasPlaceOnlyOnAnotherDesktop(const QString& windowId, const PhosphorEngine::TilingStateKey& key) const;
    /// Give the window a float in the context in view @p key, beside its places on the other desktops.
    void addFloatInView(const QString& windowId, const PhosphorEngine::TilingStateKey& key);
    /// The desktops and activities of the window in the registry. Not known without a report.
    PhosphorEngine::DesktopSpan reportedSpan(const QString& windowId) const;
    /// The tiles of @p key changed while it is not on screen. Its next return
    /// retiles it, and placementChanged tells of the change now, because a rule
    /// can depend on the number of tiles there.
    void noteBackgroundChange(const PhosphorEngine::TilingStateKey& key);
    /// The minimum size of @p windowId changed: each desktop that holds it needs a new layout, also one out of view.
    void layOutAfterNewMinSize(const QString& windowId);
    void queueHiddenLayout(const PhosphorEngine::TilingStateKey& key);
    void sendHiddenLayouts();
    /// Lay out a copy of the state of @p key without the windows of @p leftOut,
    /// with the settings of its last layout, and send the tiles.
    void sendHiddenLayout(const PhosphorEngine::TilingStateKey& key, const QStringList& leftOut);
    /// Queues placementChanged, because the callers are in the middle of a
    /// change. One signal for each screen follows a burst.
    void queuePlacementChanged(const QString& screenId);
    void announceBackgroundChanges();
    /// The contexts on screen that wait for a retile. A switch away from one
    /// before that retile leaves it with a change that nothing told of.
    QList<PhosphorEngine::TilingStateKey> contextsWithPendingRetile() const;
    void noteLeftWithPendingRetile(const QList<PhosphorEngine::TilingStateKey>& contexts);
    /// Retiles @p key when it is on screen, and else notes its change.
    void retileContextAfterChange(const PhosphorEngine::TilingStateKey& key);
    /// Retile @p screenId if its current context was mutated while in the
    /// background (see m_dirtyBackgroundContexts).
    void retileIfDirtyBackground(const QString& screenId);
    /// Whether the context @p key runs autotile, as the daemon resolves it
    /// (m_contextModeResolver), else by the raw assignment, and with neither
    /// wired, yes. isAutotileScreen speaks only for the context a screen
    /// shows; this is the answer for a context it does not.
    bool contextRunsAutotile(const PhosphorEngine::TilingStateKey& key) const;
    void removeWindow(const QString& windowId);

    /// Algorithm lifecycle REMOVE hook + state removal for a tracked window,
    /// WITHOUT the per-window immediate retile that onWindowRemoved performs.
    /// Returns the affected screen id (empty if the window was untracked) so
    /// batch callers (pruneStaleWindows) can retile each affected screen once
    /// instead of N times. onWindowRemoved is this + an immediate retile.
    QString removeTrackedWindowNoRetile(const QString& windowId);

    /// If @p windowId is the active drag-insert preview's dragged window or
    /// evicted neighbor, drop it from the preview so a later commit/cancel
    /// never operates on a now-dead id. Shared by windowClosed and the
    /// pruneStaleWindows dead-window sweep.
    void dropClosedWindowFromDragPreview(const QString& windowId);
    bool storeWindowMinSize(const QString& windowId, int minWidth, int minHeight);
    /// Write @p minSize into each parked context that still holds @p windowId.
    void updateParkedMinSize(const QString& windowId, const QSize& minSize);
    bool recalculateLayout(const QString& screenId);
    /// The settings that the context in view of @p screenId gives a layout.
    PhosphorTiles::LayoutSettings layoutSettingsFor(const QString& screenId) const;
    /// Calculate the zones of the first @p cappedCount tiles of @p state in
    /// @p screen, and store them there. @p held is the window of a drag-insert
    /// preview, which never overflows. The answer is the number of tiles that
    /// the minimum sizes allow, or nothing when the algorithm fails.
    std::optional<int> calculateLayout(PhosphorTiles::TilingState& state, const QRect& screen,
                                       const PhosphorTiles::LayoutSettings& settings, int cappedCount,
                                       const QString& held);
    /// The settings of a screen that decide how many windows the minimum
    /// sizes let it tile (see minFitInputs()), resolved once.
    struct MinFitSettings
    {
        QRect screen;
        QString algorithmId;
        QVariantMap customParams;
        int innerGap = 0;
        int outerTop = 0;
        int outerBottom = 0;
        int outerLeft = 0;
        int outerRight = 0;
        bool smartGaps = false;
        bool enforcesMinSizes = false;
        int maxWindows = 0;
    };
    MinFitSettings minFitSettings(const QString& screenId) const;
    MinFitSettings minFitSettings(const QRect& screen, const PhosphorTiles::LayoutSettings& settings) const;
    /**
     * @brief How many windows the minimum sizes let a tiling state hold
     *        depends on these inputs, as one comparable value.
     *
     * The settings (the screen rect, the algorithm and its parameters, the
     * gaps, whether the min-size pass runs, the window cap), the master count,
     * and each window of @p state in order that is tiled or overflowed, with
     * its minimum size. The split ratios and the focus are not in it, so that
     * a resize or a focus change does not return an overflowed window, which
     * rebuilds the split tree. An algorithm whose layout follows the ratios or
     * the focus can fit more windows after such a change, and recovery then
     * waits for the next change of these inputs.
     */
    QByteArray minFitInputs(const PhosphorEngine::TilingStateKey& key, const PhosphorTiles::TilingState& state,
                            const MinFitSettings& settings) const;
    /// The window of the drag-insert preview on @p screenId, which the
    /// minimum sizes never overflow. Empty when there is none. A plain move
    /// holds no window: the minimums overflow the tail of the order, as they
    /// do without a move, and the order does not change. A commit needs no
    /// hold either: its retile sees the order and the count that the last
    /// preview retile settled.
    QString dragHeldWindow(const QString& screenId) const;
    /**
     * @brief Emit the tiles of @p screenId and float the windows past the tile count.
     *
     * @param recovered Windows the caller unfloated from the overflow set just
     *        before this pass. One that the overflow pass floats again was
     *        floating before the pass and is floating after it, so its float
     *        is not announced, and it goes to @p refloated.
     * @param refloated Receives those windows, so the caller drops their
     *        unfloat announcement too. May be null when @p recovered is empty.
     */
    void applyTiling(const QString& screenId, const QStringList& recovered = {}, QStringList* refloated = nullptr);

    /**
     * @brief Tier-A interactive-resize reflow for tree/memory algorithms.
     *
     * Maps the moved edge(s) of @p windowId to the owning SplitTree split(s)
     * and adjusts their ratios so neighbors absorb the resize. Returns true if
     * at least one split ratio actually changed (caller should retile). The
     * split's extent is read from the currently rendered zones so the math
     * stays in the same coordinate space as @p newFrame.
     */
    bool applyTreeResizeReflow(PhosphorTiles::TilingState* state, const QString& windowId, const QRect& oldFrame,
                               const QRect& newFrame, const QString& screenId);
    bool shouldTileWindow(const QString& windowId) const;
    QString screenForWindow(const QString& windowId) const;
    QRect screenGeometry(const QString& screenId) const;

    /// Check if a screen ID refers to a known (connected) screen.
    /// Virtual screen IDs are validated via PhosphorScreens::ScreenManager geometry;
    /// physical IDs via QScreen lookup.
    bool isKnownScreen(const QString& screenId) const;

    /// Drop the minimum size of a window that left the engine, and its maximize when it was a tile.
    void forgetReleasedWindowValues(const QString& windowId, bool wasTile);

    /**
     * @brief Shared per-state teardown body for screen removal.
     *
     * Captures every window's placement into the unified record, appends the
     * released windows, drops their min-size entries (they are screen-capped,
     * so a stale entry would lay a returning window out against the cap of
     * the screen it left), clears the pending-order bookkeeping, and
     * deleteLater()s the state. Callers own the divergent parts: removing
     * the state from m_states (they iterate it), dropping the overflow marks
     * of the states that are gone (AFTER all captures, which need them, and
     * not those of a context that survives), and the per-path
     * override policy — toggle-off drops only the resolver's in-memory
     * overrides, the orphaned-VS teardown purges persisted settings too.
     *
     * @param clearScreenOrderMaps Whether to drop the three SCREEN-keyed seed
     *        bookkeeping maps (pending order, generation, strict flag). True
     *        is right when the whole screen is going away. Pass false for a
     *        context-scoped prune on a surviving screen, or deleting one
     *        virtual desktop would destroy an in-flight strict seed order for
     *        that screen on the CURRENT desktop and its windows would be
     *        inserted in arbitrary order.
     * @return Whether the state released any managed windows.
     */
    bool releaseScreenStateForTeardown(const PhosphorEngine::TilingStateKey& key, PhosphorTiles::TilingState* state,
                                       QStringList& releasedWindows, bool clearScreenOrderMaps = true);

    /**
     * @brief Move a whole TilingState from one context key to another, with
     *        everything else keyed alongside it.
     *
     * The shared body of the sticky-unpin migration and the post-removal
     * desktop renumber. Both move a state between keys on the SAME screen and
     * must carry the same set: the per-key user-tuned split ratio and master
     * count, the stashed script bag, and every reverse-map entry. A partial
     * move parts a layout from its script state, and restore never consumes a
     * stranded bag, so the old key would keep one ready to hand to whatever
     * state is built there next.
     *
     * A state already sitting at @p newKey is displaced. If it holds windows
     * they go through the full teardown and are reported through
     * windowsReleased, so the daemon's restore consumers can re-home them —
     * a bare delete would strand their reverse-map entries pointing at a key
     * that now resolves to the migrated state, which does not contain them.
     *
     * With @p displaced, the released windows are appended there and not
     * reported, so that a caller can report them once its own bookkeeping
     * is done.
     *
     * @return Whether a state existed at @p oldKey and was moved.
     */
    bool migrateStateKey(const PhosphorEngine::PlacementStateKey& oldKey,
                         const PhosphorEngine::PlacementStateKey& newKey, QStringList* displaced = nullptr);
    /// A pin that ended leaves in @p key the windows that opened on other desktops under it. Gives each of these
    /// desktops a copy of the state with the windows that are there, and takes the windows that are not on the desktop
    /// of @p key out of it.
    void copyPinnedStateToOwnDesktops(const PhosphorEngine::PlacementStateKey& key);
    /// Give @p newKey the marks of the user's tuning and the fit cap of @p key.
    void copyContextTuning(const PhosphorEngine::PlacementStateKey& key,
                           const PhosphorEngine::PlacementStateKey& newKey);
    /// Move every state, stash, tuned flag, dirty mark and parked context through @p remap (the prunes ran first).
    void applyDesktopRemap(const PhosphorEngine::DesktopRemap& remap);

    /**
     * @brief Shared key-migration body for focus-driven window moves.
     *
     * Removes @p windowId from @p oldKey's TilingState (running the
     * algorithm lifecycle hook), migrates overflow tracking, retiles the
     * source screen, and re-adds via onWindowAdded() when @p newScreenId is
     * an autotile screen. The caller updates/removes the
     * m_states entry FIRST. No-op when the old state doesn't
     * contain the window.
     */
    void migrateWindowBetweenKeys(const QString& windowId, const PhosphorEngine::TilingStateKey& oldKey,
                                  const QString& newScreenId);

    /**
     * @brief Deferred re-check for context-only (desktop/activity) key
     *        deltas detected by windowFocused().
     *
     * Queued one event-loop pass after the focus event so an in-flight
     * setCurrentDesktop/setCurrentActivity push can land first; migrates
     * only if the key mismatch persists (the window genuinely moved
     * context). Prevents the focus-outran-the-push race from yanking a
     * correctly-tiled window into the wrong desktop's state.
     */
    void revalidateWindowContext(const QString& windowId, const QString& screenId);

    /**
     * @brief Construct a TilingStateKey for the current desktop/activity
     *
     * Respects per-screen desktop overrides for screens where all autotiled
     * windows are sticky (on all desktops). This prevents desktop switches
     * from creating orphan TilingStates when the KWin script
     * "virtualdesktopsonlyonprimary" pins secondary-screen windows.
     */
    PhosphorEngine::TilingStateKey currentKeyForScreen(const QString& screenId) const
    {
        // Precedence and the sticky-pin / per-output subtleties live in the
        // shared ScreenContextTracker (sticky-pin override > per-output desktop >
        // global desktop; activity = current activity).
        return m_context.currentKeyForScreen(screenId);
    }

    /**
     * @brief Give a new value to the states that run @p algorithmId, on every desktop and activity.
     *
     * A new value ends what the user tuned there, also in a state that is away. A state with a ratio or a master
     * count from an override keeps it. With @p keepsTuned, a tuned ratio stays.
     */
    void giveSplitRatio(const QString& algorithmId, qreal ratio, bool keepsTuned = false);
    void giveMasterCount(const QString& algorithmId, int count);

    /**
     * @brief Backfill windows on screens where tiledWindowCount < maxWindows
     *
     * When maxWindows increases, windows previously rejected by onWindowAdded()'s
     * gate check remain untiled. This method iterates autotile screens and inserts
     * tracked-but-untiled windows up to the per-screen effective limit.
     *
     * Note: Iteration order over m_states (QHash) is non-deterministic.
     * Backfill order may differ between runs; this is acceptable since all
     * candidates are equally valid.
     */
    void backfillWindows();

    /**
     * @brief Recover overflow windows and retile a single screen
     *
     * Encapsulates the four-step retile sequence: pre-validate screen geometry,
     * overflow recovery, recalculate layout, apply tiling, emit placementChanged.
     *
     * If screen geometry is transiently unavailable (e.g. during a virtual
     * desktop switch on Wayland), schedules a bounded retry instead of
     * silently dropping the retile.
     *
     * @param screenId Screen to retile
     */
    void retileScreen(const QString& screenId);

    /**
     * @brief Schedule a bounded retry for a screen whose geometry was transiently invalid
     *
     * Retries up to MaxRetileRetries times per screen, with RetileRetryIntervalMs
     * between attempts. The retry counter is cleared on successful retile or when
     * the screen is removed from autotile.
     *
     * @param screenId Screen to retry
     */
    void scheduleRetileRetry(const QString& screenId);

    /**
     * @brief Process all pending retile retries (fires via m_retileRetryTimer)
     */
    void processRetileRetries();

    // ═══════════════════════════════════════════════════════════════════════════════
    // Helper Methods
    // ═══════════════════════════════════════════════════════════════════════════════

    /**
     * @brief Check if all pending initial-order windows are resolved for a screen
     *
     * Returns true if every window in the pending order for the given screen
     * is already present in the screen's PhosphorTiles::TilingState. If all resolved,
     * removes the pending order entry. Used by insertWindow() and removeWindow().
     *
     * @param screenId Screen whose pending order to check
     * @return true if the pending order was fully resolved and removed
     */
    bool cleanupPendingOrderIfResolved(const QString& screenId);
    void schedulePendingOrderTimeout(const QString& screenId, uint64_t generation);

    /**
     * @brief Validate that a windowId is not empty, logging a warning if it is
     * @param windowId Window ID to validate
     * @param operation Operation name for the warning message
     * @return true if valid (non-empty), false if empty (logs warning)
     */
    bool warnIfEmptyWindowId(const QString& windowId, const char* operation) const;

    /**
     * @brief Normalize a window id received from D-Bus to the canonical key
     *        used by internal storage (m_states, PhosphorTiles::TilingState::m_windowOrder, …).
     *
     * Why this exists: KWin apps like Emby (CEF/Electron) mutate their
     * resourceClass / desktopFileName after the surface is already mapped, so
     * successive calls arrive with different "appId|uuid" composites for the
     * same underlying window. The uuid portion is stable — the canonical form
     * is the FIRST composite ever seen for a given uuid, and every subsequent
     * mention of the same window is translated back to that canonical string
     * so map lookups don't miss.
     *
     * Populates m_canonicalByInstance on first observation. Stale entries are
     * cleared by cleanupCanonical() when the window closes.
     */
    QString canonicalizeWindowId(const QString& rawWindowId);

    /**
     * @brief Release the canonical translation for a window that's going away.
     *
     * Called from removeWindow / windowClosed paths. Safe to call with an id
     * that's already canonical or unknown.
     */
    void cleanupCanonical(const QString& anyWindowId);

    /**
     * @brief Drop any pending post-retile focus naming this window.
     *
     * Every path that stops managing a window owes this, or applyTiling's
     * drain emits activateWindowRequested for a window this engine no longer
     * holds. Shared by every drop path — removeWindow, handoffRelease,
     * the insert refusal, the shared phantom sweep and the off-autotile focus
     * arm — so none of them can drift; see purgeFromPendingOrders for the
     * pending-order half of the same obligation.
     */
    void purgePendingFocusForWindow(const QString& windowId);

    /**
     * @brief Drop a phantom reverse-map key and every per-window cache that
     * follows it.
     *
     * Shared by the refusal sweeps (setWindowFloat's not-tracked branch,
     * toggleWindowFloat's not-tracked branch, handoffReceive's cap-refusal
     * branch) so they cannot drift. Deliberately NARROWER than
     * handoffRelease: no releaseEngineSlot (an ordinary close keeps the
     * durable slot, and a phantom's pre-phantom tile may still be legitimate
     * reclaim memory) and no algorithm removal hook (the state does not hold
     * the window, so the hook would no-op).
     *
     * @param windowId Canonical window id.
     */
    void sweepPhantomTracking(const QString& windowId);

    /**
     * @brief Const-safe translation for read-only methods.
     *
     * Same as canonicalizeWindowId(), but does not mutate m_canonicalByInstance:
     * unknown windows return their raw input. Use in shouldTileWindow(),
     * screenForWindow(), and other const methods.
     */
    QString canonicalizeForLookup(const QString& rawWindowId) const;

    /**
     * @brief Return the CURRENT app class for a window, not the first-seen one.
     *
     * Prefers m_windowRegistry (populated live by the kwin-effect bridge) so
     * that apps which mutate their appId mid-session (Electron/CEF — Emby)
     * hit the most recent value. Falls back to parsing the composite form
     * when no registry is attached (unit tests, legacy callers).
     *
     * Use this anywhere you'd otherwise call PhosphorIdentity::WindowId::extractAppId(windowId)
     * on the canonical form — the canonical string is frozen at first
     * observation, so parsing it returns a stale class after mutation.
     */
    QString currentAppIdFor(const QString& anyWindowId) const;

    /**
     * @brief Shared toggle-float implementation for toggleFocusedWindowFloat/toggleWindowFloat
     *
     * Flips the floating state, retiles, and emits windowFloatingChanged with
     * user-intent semantics (the downstream handler restores pre-tile
     * geometry). Two contract points a caller must know:
     *
     * - Membership is checked FIRST and a state that does not contain the
     *   window is refused with a warning and no mutation. The check cannot be
     *   dropped: toggleWindowFloatAs resolves the state through a cross-screen
     *   fallback, so the callee cannot assume containment.
     * - When the retile's overflow pass re-floats the window (an unfloat that
     *   landed at or above the tiled cap), the net change is nothing and the
     *   outcome is announced on the PASSIVE windowFloatingStateSynced channel
     *   instead, so the user's free-float position is not overwritten.
     */
    void performToggleFloat(PhosphorTiles::TilingState* state, const QString& windowId, const QString& screenId);

    /**
     * @brief toggleWindowFloat body with a caller-supplied failure action.
     *
     * The failure token is per-verb (the scroll engine keeps the same
     * convention): a "Restore" press on an untracked window must report
     * action "restore", not "float". The public toggleWindowFloat override
     * delegates with "float"; restoreFocusedWindow with "restore".
     */
    void toggleWindowFloatAs(const QString& rawWindowId, const QString& screenId, const QString& failureAction);

    /**
     * @brief Get PhosphorTiles::TilingState for a window by looking up its screen
     *
     * Consolidates the common pattern of m_states lookup + state resolution.
     *
     * @param windowId Window ID to look up
     * @param outScreenId If non-null, receives the screen ID
     * @return PhosphorTiles::TilingState pointer or nullptr if window not tracked/screen invalid
     */
    PhosphorTiles::TilingState* stateForWindow(const QString& windowId, QString* outScreenId = nullptr);

    QSet<QString> m_autotileFloatedWindows;

    /// Canonical ids of the windows maximized to the edges
    /// (toggleMaximizeToEdges). Kept per window, not per context. A floated
    /// window moves to m_maximizedBeforeFloat, and every window of a monocle
    /// stack is pruned from it, in applyTiling.
    QSet<QString> m_maximizedToEdgesWindows;
    /// The windows the last batch of their screen sent with the
    /// maximizedToEdges flag, so applyTiling announces each change once
    /// (windowMaximizedToEdgesChanged).
    QSet<QString> m_lastAppliedMaximizedToEdges;
    /// Windows that floated while maximized to the edges. Their maximize comes
    /// back when they tile again (applyTiling), and goes with them on close,
    /// a handoff and pruneStaleWindows.
    QSet<QString> m_maximizedBeforeFloat;

    /// A window away on its own workspace (holdForOwnWorkspace): the context
    /// it left and that context's window order when it left.
    struct OwnWorkspaceHold
    {
        PhosphorEngine::TilingStateKey origin;
        QStringList order;
        /// On its way back (returnFromOwnWorkspace): the switch to the origin
        /// places it.
        bool returning = false;
    };
    /// Where a window back from its own workspace goes in @p state: after as
    /// many of its old predecessors as are there now.
    static int ownWorkspaceReturnIndex(const OwnWorkspaceHold& hold, const QString& windowId,
                                       const PhosphorTiles::TilingState& state);
    /// Put every returning window whose origin is @p screenId's context in view
    /// back into that context, focused, and schedule its retile.
    void placeReturningWindows(const QString& screenId);
    /// Canonical id → hold. Taken back by insertWindow on the origin, and
    /// dropped on close, on dropOwnWorkspaceHold and by pruneStaleWindows.
    QHash<QString, OwnWorkspaceHold> m_ownWorkspaceHolds;
    /// Canonical ids this engine has inserted since it started. The first
    /// insert of a window reads its saved maximize back (a daemon restart).
    /// Pruned with the other per-window maps.
    QSet<QString> m_windowsSeenThisRun;

    PhosphorZones::LayoutRegistry* m_layoutManager = nullptr;
    PhosphorEngine::IWindowTrackingService* m_windowTracker = nullptr;
    PhosphorScreens::ScreenManager* m_screenManager = nullptr;
    /// Borrowed cross-surface resolver (neighboring output / desktop lookup);
    /// null when not injected, in which case directional navigation stops at the
    /// layout boundary instead of crossing surfaces.
    PhosphorEngine::ICrossSurfaceResolver* m_crossSurfaceResolver = nullptr;
    PhosphorEngine::IWindowRegistry* m_windowRegistry = nullptr;
    /// Handle for the algorithmRegistered → setAppIdResolver hook installed by
    /// setWindowRegistry(). Stored so a re-wire replaces the hook instead of
    /// stacking a duplicate (Qt::UniqueConnection does not apply to lambdas).
    QMetaObject::Connection m_appIdResolverHook;
    PhosphorTiles::ITileAlgorithmRegistry* m_algorithmRegistry = nullptr; ///< Borrowed; outlives engine
    std::unique_ptr<AutotileConfig> m_config;
    std::unique_ptr<PerScreenConfigResolver> m_configResolver;
    std::unique_ptr<NavigationController> m_navigation;
    QTimer m_writeBackGuardTimer;
    QTimer m_settingsRetileTimer;

    // Persistence delegates (storage stays in the WTA)
    std::function<void()> m_persistSaveFn;
    std::function<void()> m_persistLoadFn;

    // Floated-position-restore gate. Empty until the daemon wires it; while empty
    // the engine always re-applies a floated window's recorded position (historical
    // behavior). See RestorePositionPredicate doc above.
    RestorePositionPredicate m_restorePositionPredicate{};

    // Rule-driven open-floating gate; empty until the daemon wires it (see FloatPredicate).
    FloatPredicate m_floatPredicate{};

    // Alias for the type hoisted to AutotileEngineTypes.h.
    using MigrationArrival = ::PhosphorTileEngine::MigrationArrival;
    std::optional<MigrationArrival> m_migrationArrival;

    /// The float state @p windowId must be inserted with: the live state it
    /// carried across a migration, else the open-time "Float this app" rule.
    bool insertShouldFloat(const QString& windowId, const QString& screenId) const;

    QSet<QString> m_autotileScreens;
    QString m_algorithmId;
    bool m_algorithmEverSet = false; ///< True after first successful setAlgorithm() call
    /// True only while refreshConfigFromSettings() drives setAlgorithm(). In
    /// that window savedAlgorithmSettings was just reloaded from disk, so the
    /// outgoing algorithm's freshly-loaded slot is authoritative and must NOT
    /// be re-stamped from the engine's live scalars — these are older, and stamping
    /// them back destroyed per-algorithm values the settings app had just
    /// saved (discussion #853).
    bool m_refreshingFromSettings = false;
    /// The tuning settings as the engine last saw or wrote them. The live values can differ: the global setters
    /// change only those. So a refresh compares the settings with this, and a change of something else does not look
    /// like a new tuning.
    std::unique_ptr<TuningSettings> m_seenTuning;
    /// The tuning settings before a write of the engine that is not on disk yet. A reload brings them back, which no
    /// user did.
    std::unique_ptr<TuningSettings> m_tuningBeforeWrite;
    QString m_activeScreen; // Last-focused screen (updated by onWindowFocused)

    // Per-screen tiling states + the windowId→memberships reverse map (one
    // key per state holding the window, with a context resolver picking the
    // one in view). States are owned via Qt parent (this); PerScreenStates
    // holds the two maps and their lockstep bookkeeping — engine-specific
    // lifecycle stays in this class.
    PhosphorEngine::PerScreenStates<PhosphorTiles::TilingState> m_states;

    // Screen+desktop states whose split ratio / master count the user has
    // explicitly tuned (keyboard shortcut or interactive resize). The value stays
    // local to that (screen, desktop, activity) and is never written into the
    // global config. A settings refresh with no new value leaves it alone. Cleared
    // on an algorithm switch and when the user changes the value of the algorithm
    // in the settings. This is
    // within-session state only: it is not persisted, so the per-desktop tweak
    // does not survive a daemon restart (neither does the value it guards —
    // autotile persistence is per-window, not per-desktop ratio/count).
    QSet<PhosphorEngine::TilingStateKey> m_userTunedSplitRatio;
    QSet<PhosphorEngine::TilingStateKey> m_userTunedMasterCount;

    // Script-state bags rescued from TilingStates that a teardown destroys, so a
    // re-created state for the same key can pick its bag back up. See
    // StashedScriptState in AutotileEngineTypes.h for the full rationale (harvest
    // rules, the algorithm tag, split-tree carry).
    std::unordered_map<PhosphorEngine::TilingStateKey, StashedScriptState> m_scriptStateStash;

    /// Rescue @p state's script-state bag, its split tree and what the user tuned
    /// into m_scriptStateStash under @p key, with the source of the state. Takes
    /// a mutable state because the tree is MOVED out of it — the state is being
    /// destroyed, so nothing else will read it. Call before the state is
    /// destroyed and before its tuned flags go. A state with none of these
    /// erases the key's entry instead of inserting: the state is the truth for
    /// its key, so emptiness must not be shadowed by something stashed earlier.
    void stashScriptState(const PhosphorEngine::TilingStateKey& key, PhosphorTiles::TilingState* state);

    /// Hand the stashed bag and tuning to @p state for @p key, if they are held
    /// and the source of the state is the one they came from. Only what the
    /// state does not have itself. Purely read-only: the entry is left in the
    /// stash either way. A mismatch is NOT proof the entry is dead, only that
    /// the overrides may not be back yet, so it must not erase.
    void restoreStashedScriptState(const PhosphorEngine::TilingStateKey& key, PhosphorTiles::TilingState* state);

    /// Hand @p state back its stashed split tree, if one is held and it still
    /// describes @p state's tiled windows exactly.
    ///
    /// Deliberately NOT called from the state factory like the bag is. A bag is
    /// window-agnostic, so it can be handed to an empty state; a tree's leaves ARE
    /// window ids, and syncTreeInsert is not idempotent, so installing one before
    /// the windows are re-added would duplicate every leaf as they arrive. This
    /// runs at retile time instead, once the window set is whole again.
    ///
    /// The leaf-set check is the guard for everything that happened while the
    /// state was gone: a window closed, or a new one opened, leaves the tree
    /// describing a layout that no longer exists, and it is dropped rather than
    /// reconciled. Rebuilding it from window order would restore the topology
    /// while silently resetting the ratios the tree exists to carry.
    void restoreStashedSplitTree(const PhosphorEngine::TilingStateKey& key, PhosphorTiles::TilingState* state,
                                 const PhosphorTiles::TilingAlgorithm* algo);

    /// End what the stash keeps for @p key where @p now has another algorithm or another override. An entry with the
    /// same source stays.
    void settleStash(const PhosphorEngine::TilingStateKey& key, const PhosphorTiles::TuningSource& now);

    /// What the user tuned in @p state, with its source.
    KeptTuning keptTuning(const PhosphorEngine::TilingStateKey& key, const PhosphorTiles::TilingState& state) const;
    /// Give @p tuning back to @p state where the source of the value is the same and the user tuned nothing new.
    void restoreTuning(const KeptTuning& tuning, const PhosphorEngine::TilingStateKey& key,
                       PhosphorTiles::TilingState& state);
    /// Hands the tuning and script bag of a parked or granted context to @p state,
    /// once, with the first window the context takes back.
    void restoreParkedTuning(KeptTuning& tuning, QJsonObject& scriptState, const PhosphorEngine::TilingStateKey& key,
                             PhosphorTiles::TilingState& state);
    /// Saves the tiled order, tuning and script bag of a context that changed
    /// away from autotile so a return to autotile keeps them.
    void stashParkedOrderAndTuning(const QStringList& order, const QSet<QString>& floating, KeptTuning& tuning,
                                   QJsonObject& scriptState, const PhosphorEngine::TilingStateKey& key);
    /// A new value for all screens ends what the user tuned, also in a state that is away. A state with an override of
    /// the value does not take the new one, so it keeps the tuning.
    void dropAllTunedSplitRatios();
    void dropAllTunedMasterCounts();
    /// Whether @p algorithmId names a registered algorithm with split-tree memory.
    bool algorithmSupportsMemory(const QString& algorithmId) const;
    /// Whether a split tree stays when the algorithm of its state changes. Every state makes a tree, but only an
    /// algorithm with memory lays out from it and lets the user change it.
    bool canShareSplitTree(const QString& from, const QString& to) const;
    /// Expires and clears parked, granted, waiting and stashed per-window split shares for @p key
    /// after switching to an algorithm without split-tree memory.
    void noteSplitMemoryCleared(const PhosphorEngine::TilingStateKey& key);
    /// Expires and clears per-window split shares on contexts that follow the global algorithm.
    /// Runs after the global algorithm switches to one without split-tree memory.
    void noteGlobalSplitMemoryCleared();
    /// Applies any waiting per-window split share for @p windowId (or its new sibling) to the
    /// newly created split in @p state without modifying existing splits.
    void applySplitShareOnInsert(const PhosphorEngine::TilingStateKey& key, PhosphorTiles::TilingState* state,
                                 const QString& windowId);
    /// Drops a waiting per-window split share for @p windowId in @p key.
    void dropWaitingSplitShare(const PhosphorEngine::TilingStateKey& key, const QString& windowId);
    /// Drops all waiting per-window split shares in @p key, and optionally its recorded applied depths.
    void clearWaitingSplitShares(const PhosphorEngine::TilingStateKey& key, bool clearAppliedDepths = true);
    /// Drops waiting per-window split shares for @p windowId across all contexts.
    void dropWaitingSplitSharesForWindow(const QString& windowId);
    /// Moves any stashed split share for @p windowId in @p key into waitingShares when compatible.
    void stageStashedSplitShare(const PhosphorEngine::TilingStateKey& key, const QString& windowId,
                                const PhosphorTiles::TilingState& state);
    /// The source of the state of @p key that is away, or null. The state is kept from a toggle-off or a removed
    /// output.
    const PhosphorTiles::TuningSource* keptTuningSource(const PhosphorEngine::TilingStateKey& key) const;
    /// Run @p change on each tuning that waits for its state: after a toggle-off, or while an output is away.
    void forEachKeptTuning(const std::function<void(KeptTuning&)>& change);

    /// The split ratio and the master count that a screen with @p algorithmId starts with: the live ones for the
    /// global algorithm, else the saved ones of the algorithm, else its defaults.
    struct AlgorithmTuning
    {
        qreal splitRatio;
        int masterCount;
    };
    AlgorithmTuning tuningOfAlgorithm(const QString& algorithmId) const;
    /// Give the values that are new in @p now to the states and to the live configuration. @p seen is empty on the
    /// first refresh. @p switched tells that this refresh brought another global algorithm. A new global value becomes
    /// the saved value of the global algorithm.
    enum class NewTuning {
        None,
        Taken,
        /// The saved values changed, so the settings need a write.
        Saved,
    };
    NewTuning takeNewTuning(const TuningSettings& now, const TuningSettings* seen, bool switched);
    /// The window limit of an algorithm without a saved entry: the global one if the user set it, else its default.
    int maxWindowsWithoutEntry(const PhosphorTiles::TilingAlgorithm& algorithm) const;
    /// Write the saved values of the algorithms to the settings, with these global ones.
    void writeBackTuning(qreal globalSplitRatio, int globalMasterCount);

    QHash<QString, QSize> m_windowMinSizes; // windowId -> minimum size from the host
    bool m_liveMinSizeReports = false; // see setLiveMinSizeReports()
    /// Drop the minimum of @p windowId on its return to the tiles, unless the
    /// host reports minimums live (setLiveMinSizeReports()).
    void dropMinSizeOnReturnToTiles(const QString& windowId);

    // Canonical windowId → tile rect last emitted for it by applyTiling, or
    // by sendHiddenLayout for a desktop out of view.
    // Backs lastManagedRect(): deliberately NOT cleared when the window
    // leaves the tiled state (that survival is the point — see the base
    // doc). Cleared on exactly two events: a genuine cross-screen move off
    // an autotile screen (the reposition has already moved the frame off
    // the old tile rect) and stale-window pruning. Everything else KEEPS
    // the entry — windowClosed (the effect notifies autotile before
    // WindowTracking, so the orchestrator's close capture and its tile-rect
    // guard run after this engine's teardown), handoffRelease (the adopting
    // engine's capture runs right after the release), and
    // releaseScreenStateForTeardown (windows still open) — because in each
    // the live frame can still be the tile rect, exactly when the
    // orchestrator's guard needs this memory. Closed windows' entries are
    // reclaimed by pruneStaleWindows, whose sweep is independent of
    // tracking. Used solely for an exact frame comparison, so a stale rect
    // is harmless.
    QHash<QString, QRect> m_lastAppliedTileRect;

    // Instance id → first-seen canonical windowId.
    //
    // Fallback for when no shared WindowRegistry is attached (unit tests).
    // With a registry, canonicalization delegates to it instead. Production
    // daemons always take the registry path, so this map stays empty.
    //
    // The canonical form is the FIRST windowId string we saw for a given
    // instance id. Subsequent arrivals with a mutated appId (Electron/CEF
    // apps that swap WM_CLASS mid-session) resolve back to that canonical
    // form so every map/PhosphorTiles::TilingState key in the engine stays consistent.
    QHash<QString, QString> m_canonicalByInstance;

    // Current desktop/activity context — the global current desktop, per-output
    // desktop overrides (#648), the sticky-desktop pin, the current activity, and
    // the "ever set" arming flags. Used by tilingStateForScreen() to construct
    // the owning key via currentKeyForScreen(). Fed by setCurrentDesktop()/
    // setCurrentActivity()/setCurrentDesktopForScreen() BEFORE updateEngineScreens()
    // runs on a desktop/activity switch.
    PhosphorEngine::ScreenContextTracker m_context;

    // Armed by a genuine desktop/activity switch (see the setCurrent* mutators);
    // consumed by setAutotileScreens()/the desktop-switch pass. Engine-specific,
    // so it stays here rather than in the shared ScreenContextTracker.
    bool m_isDesktopContextSwitch = false;

    // Pre-seeded window order for snapping → autotile transitions.
    // Keyed by stable EDID-based screen ID (PhosphorScreens::ScreenIdentity::identifierFor).
    // Consumed by the strict seed in setAutotileScreens() (visible windows,
    // eagerly) and by insertWindow() as remaining windows arrive; purged
    // per-window via purgeFromPendingOrders on every path that stops managing
    // the window (close, insert refusal, handoff release, the off-autotile
    // focus arm, the cross-screen claim refusal, the onWindowAdded skip arm
    // and the shared phantom sweep), swept
    // by pruneStaleWindows, and reaped by the pending-order timeout — which
    // deliberately RETAINS an order holding live minimized placeholders, so
    // those entries persist until the window opens or closes.
    QHash<QString, QStringList> m_pendingInitialOrders;
    QHash<QString, uint64_t> m_pendingOrderGeneration;
    /// Engine-wide monotonic source for m_pendingOrderGeneration values. Per-screen
    /// counters restarted at 1 after their map entry was removed, so a stale
    /// timeout from a previous order epoch could match a fresh order's
    /// generation and reap it. Serials never repeat, so a stale timer can only
    /// miss.
    uint64_t m_pendingOrderSerial = 0;
    // Screens whose pendingInitialOrders entry is "strict" — saved order
    // wins even when arrival order differs. Set by setInitialWindowOrder
    // (mode transition: the daemon intentionally pre-computed an order from
    // the previous mode's zones, and that order MUST be preserved).
    // Lifetime is TIED to the pending order's own: cleared wherever the
    // order is removed (full consumption, per-window purge emptying it,
    // stale-window sweep, timeout reap, screen teardown) — an order retained
    // for a minimized placeholder keeps its strict flag with it. Entries seeded by
    // setInitialWindowOrder (mode transition) are the strict ones, and it is the
    // only producer in the tree, so every entry is strict today. Advisory
    // entries reconstructed per-window from the placement store would NOT be in
    // this set — for those the saved position is honored only when it appends at the
    // current tail, otherwise insertPosition takes over. This is the behavior
    // users expect from their "After existing" / "After focused" / "As main
    // window" preference for new windows.
    QSet<QString> m_strictInitialOrderScreens;

    // The window that had the focus when a screen entered autotile, keyed by
    // screen. See setInitialFocusedWindow. A focus report for a window of the
    // screen is newer and drops the entry.
    QHash<QString, QString> m_pendingInitialFocus;

    // Per-screen overflow tracking with O(1) reverse-index lookups.
    OverflowManager m_overflow;

    bool m_retiling = false;

    // Queued-connection retile coalescing: windowOpened D-Bus calls arriving in
    // the same event loop pass are coalesced into a single retile per screen.
    // Uses QMetaObject::invokeMethod(Qt::QueuedConnection) which fires after
    // all currently-pending events are processed — no fixed delay needed.
    QSet<QString> m_pendingRetileScreens;
    /// Contexts a window was released from while they were NOT on screen.
    /// Nothing retiles a background context, and the identical-set desktop
    /// switch deliberately retiles nothing, so the hole the release left
    /// would stay until the next insert or close there. Each entry is
    /// consumed by the context's next return (setCurrentDesktop,
    /// setCurrentDesktopForScreen or setCurrentActivity), which schedules the
    /// retile it owes. A context whose retile ran out of tries with no
    /// geometry is here too, until a retile finds one.
    QSet<PhosphorEngine::TilingStateKey> m_dirtyBackgroundContexts;
    /// The screens that announceBackgroundChanges() tells of.
    QSet<QString> m_changedBackgroundScreens;
    /// The contexts that sendHiddenLayouts() lays out.
    QSet<PhosphorEngine::TilingStateKey> m_queuedHiddenLayouts;
    std::function<QStringList()> m_hiddenLeftOutProvider;
    bool m_retilePending = false;

    // Bounded retry for transient screen geometry failures.
    // When QScreen is temporarily unavailable (e.g. during Wayland desktop switch),
    // recalculateLayout cannot compute zone geometry. Rather than silently dropping
    // the retile (leaving stale zones), we retry after a short interval.
    // Per-screen retry counts prevent infinite loops; cleared on success or screen removal.
    static constexpr int MaxRetileRetries = 3;
    static constexpr int RetileRetryIntervalMs = 150;
    QTimer m_retileRetryTimer;
    QSet<QString> m_retileRetryScreens;
    QHash<QString, int> m_retileRetryCount;

    // Deferred focus, keyed by screen: set by onWindowAdded and
    // requestPostRetileFocus, emitted after that screen's applyTiling so the
    // focus request arrives at KWin AFTER windowsTiled (whose onComplete raises
    // windows in tiling order). Without this, the raise loop buries the new
    // window. Per-screen so an entry stranded by a no-op retile cannot be
    // consumed by another screen's batch and activate the wrong window.
    QHash<QString, QString> m_pendingFocusByScreen;

    // Focus-before-track reseed: a windowFocused() can name a window not yet tracked in a TilingState, most
    // visibly on daemon restart, where the effect re-notifies the active window during bring-up and the
    // re-announce (windowsOpenedBatch) lands afterwards. onWindowFocused would drop that focus, leaving a
    // focus-driven layout (Theater) with no focused window until the user clicks around. Stash the dropped
    // report here and replay it in onWindowAdded once the window is tracked. The screen is empty when the
    // report names none.
    struct PendingFocusReseed
    {
        QString windowId;
        QString screenId;
    };
    PendingFocusReseed m_pendingFocusReseed;
    /// The window of the last focus report. The states remember one window for each desktop, not which one is current.
    QString m_lastReportedFocus;

    // The live drag-insert preview; DragInsertPreview is in AutotileEngineTypes.h.
    std::optional<DragInsertPreview> m_dragInsertPreview;

    /// Set only for the duration of cancelDragInsertPreview(dragStillActive =
    /// true)'s retiles: the window whose interactive move is still running and
    /// must keep being skipped by applyTiling's geometry emission even though
    /// m_dragInsertPreview has already been reset. Empty otherwise.
    QString m_dragCancelFilterWindowId;

    /// The window under a compositor interactive move (canonical id), set by
    /// the daemon at beginDrag and cleared on every drag exit. While set,
    /// applyTiling skips its geometry emission entirely — the drag-long
    /// counterpart to the scope-bound cancel filter above (see
    /// setInteractiveDragWindow). Empty otherwise.
    QString m_interactiveDragWindow;

    /// The place that the last layout of a screen left out for the window of a drag, with its desktop and activity.
    /// See heldTile().
    QHash<QString, std::pair<PhosphorEngine::TilingStateKey, HeldTile>> m_heldTiles;

    /// How many windows the minimum sizes let a tiling state hold, keyed by
    /// its context (screen, desktop, activity), and the inputs that count came
    /// from (minFitInputs). Overflow recovery returns no window past the count
    /// while the inputs stay the same: a return would fail and float the
    /// window again, and the round trip rebuilds the split tree, which drops
    /// the split ratios and the last tiled focus. Any change of the inputs (a
    /// minimum, a close, the screen, the gaps, the algorithm or its settings)
    /// lets recovery try again. An entry moves with its state when a desktop
    /// is renumbered (migrateStateKey). The removal of a screen, a desktop or
    /// an activity drops its entries.
    struct MinFitCap
    {
        int count = 0;
        QByteArray inputs;
    };
    QHash<PhosphorEngine::TilingStateKey, MinFitCap> m_minFitCaps;
    /// Drop the min-fit caps of every context of @p screenId.
    void dropMinFitCapsForScreen(const QString& screenId);

    /**
     * @brief Process all pending retiles (fires via QueuedConnection)
     *
     * Retiles all screens that had windows added or were newly activated
     * since the last event loop pass.
     */
    void processPendingRetiles();

    /// readoptParked's grant to @p windowId on @p key, taken once; seats its tuning.
    std::optional<GrantedPlace> takeGrantedParkedPlace(const QString& windowId,
                                                       const PhosphorEngine::TilingStateKey& key,
                                                       PhosphorTiles::TilingState* state);
    /// tilingStateForScreen's lookup for any context of a known screen, in view or not, made when missing.
    PhosphorTiles::TilingState* tilingStateForKey(const PhosphorEngine::TilingStateKey& key);

    // Appended last (installed header). Created by the first parkOutput.
    std::unique_ptr<TileEvacueePark> m_evacueePark;
    ContextTilesResolver m_contextModeResolver;
    std::unique_ptr<TileInteractiveResizeTable> m_interactiveResizeSessions;

    struct PendingOverflowMove
    {
        QString sourceScreenId;
        int sourceDesktop = 0;
        QString targetScreenId;
        int targetDesktop = 0;
        bool isDesktopMove = false;
        QSize minSize;
    };
    QHash<QString, PendingOverflowMove> m_pendingOverflowMoves;
    QSet<QString> m_overflowMovedWindows;
    /// Window orders stashed when a parked or granted context changes away from
    /// autotile, consumed in insertWindow if the context switches back.
    QHash<PhosphorEngine::TilingStateKey, QStringList> m_stashedOrders;
    bool m_hostDrivenVirtualScreens = false;

    bool tryOverflowMove(const QString& windowId, const QString& screenId);
    void cancelPendingOverflowMoveToFloat(const QString& windowId, const PendingOverflowMove& pending);
    void cancelPendingOverflowMovesForRemovedScreens(const QSet<QString>& removedScreens);
    void cancelPendingOverflowMovesForDesktop(int removedDesktop);
    void remapPendingOverflowMoves(const PhosphorEngine::DesktopRemap& remap);

public:
    void clearOverflowTracking(const QString& windowId) override;
};

} // namespace PhosphorTileEngine
