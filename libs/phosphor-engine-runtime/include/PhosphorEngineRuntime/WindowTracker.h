// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The window tracker: window-zone tracking, the compositor's reports about
// windows and screens, and the float, restore and evacuee policy built on them.
// Plain C++ and Qt signals. Transport-agnostic service exposed through
// phosphor-placement-ipc or direct in-process host calls. The transport
// layer admits the caller before forwarding to this class.

#pragma once

#include "phosphorengineruntime_export.h"
#include <PhosphorEngine/WindowRegistry.h>
#include <PhosphorPlacement/WindowTrackingService.h>
#include <PhosphorEngine/InteractiveResize.h>
#include <PhosphorEngine/PlacementEngineBase.h>
#include <PhosphorEngine/PlacementModeRegistry.h>
#include <PhosphorZones/AssignmentEntry.h>
#include <PhosphorSnapEngine/INavigationStateProvider.h>
#include <PhosphorSnapEngine/PlacementDirective.h>
#include <PhosphorProtocol/AutotileTypes.h>
#include <PhosphorProtocol/WindowTypes.h>
#include <PhosphorProtocol/ZoneTypes.h>
#include <PhosphorSnapEngine/IZoneAdjacencyResolver.h>
#include <PhosphorConfig/IBackend.h>

#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QHash>
#include <QSet>
#include <QVariantMap>
#include <QJsonObject>
#include <QQueue>
#include <QRect>
#include <QSize>
#include <QTimer>
#include <QPointer>
#include <functional>
#include <memory>
#include <optional>

namespace PhosphorContext {
class IContextResolver;
} // namespace PhosphorContext

namespace PhosphorZones {
class IZoneDetector;
class Layout;
class Zone;
class LayoutRegistry;
}

namespace PhosphorTileEngine {
class AutotileEngine;
}

namespace PhosphorSnapEngine {
class SnapEngine;
class SnapNavigationTargetResolver;
}

namespace PhosphorScrollEngine {
class ScrollEngine;
}

namespace PhosphorWorkspaces {
class VirtualDesktopManager;
class ActivityManager;
}

namespace PhosphorRules {
class RuleStore;
class RuleEvaluator;
class ResolvedActions;
struct WindowQuery;
}

namespace PhosphorEngineRuntime {

class ScreenModeRouter;

class PersistenceWorker;
class ISettings;
struct EvacueeLedger;
class WindowLifecycleRelay;

/**
 * @brief Window-zone tracking and the compositor's window reports
 *
 * Transport-agnostic service behind the WindowTracking surface. The
 * transport layer admits compositor-only reports before forwarding. A
 * direct call here is trusted from the host or after transport admission.
 */
class PHOSPHORENGINERUNTIME_EXPORT WindowTracker : public QObject, public PhosphorSnapEngine::INavigationStateProvider
{
    Q_OBJECT

public:
    explicit WindowTracker(PhosphorZones::LayoutRegistry* layoutManager, PhosphorZones::IZoneDetector* zoneDetector,
                           PhosphorScreens::ScreenManager* screenManager, ISettings* settings,
                           PhosphorWorkspaces::VirtualDesktopManager* virtualDesktopManager,
                           PhosphorWorkspaces::ActivityManager* activityManager = nullptr, QObject* parent = nullptr);
    ~WindowTracker() override;

    /// The focused window's screen, read from the engine that holds it (snap,
    /// autotile, scroll), else the last activation or crossing report
    /// (windowActivated, activeWindowScreenChanged). Window shortcuts act on it.
    QString lastActiveScreenName() const override;

    /// The cursor's screen, the fallback shortcuts use when no window has focus.
    QString lastCursorScreenName() const override
    {
        return m_lastCursorScreenId;
    }

    /**
     * @brief Get the last activated window's ID
     */
    QString lastActiveWindowId() const override
    {
        return m_lastActiveWindowId;
    }

    /// The adaptor's in-process notices, kept off the session bus: a window's
    /// close and a prune sweep for the sibling adaptors with per-window state,
    /// and the compositor's per-output-desktops mode and raw per-screen desktop
    /// reports for the dynamic-workspaces feature.
    WindowLifecycleRelay* lifecycleRelay() const
    {
        return m_lifecycleRelay;
    }

    /**
     * @brief Set the zone adjacency resolver for daemon-driven navigation (getAdjacentZone, getFirstZoneInDirection)
     * @param resolver Not owned; EngineRuntime::stop() clears it.
     *        Must be set before setEngines, which hands it to the snap engine.
     */
    void setZoneAdjacencyResolver(PhosphorSnapEngine::IZoneAdjacencyResolver* resolver);

    /**
     * @brief Wire up the compositor-facing WindowRegistry.
     *
     * The registry is populated by the kwin-effect bridge via the new
     * setWindowMetadata() D-Bus method and cleared via the existing
     * windowClosed() path. Consumers (WTS, AutotileEngine, SnapEngine) query
     * it for current appId instead of parsing composite windowId strings.
     *
     * Must be set before start. Not owned.
     *
     * Also forwards the pointer to the underlying PhosphorPlacement::WindowTrackingService and
     * subscribes to metadataChanged so we can refresh tracking that mirrors
     * the app class (e.g. last-used-zone class tag).
     */
    void setWindowRegistry(PhosphorEngine::WindowRegistry* registry);

    /**
     * @brief Bind the unified window-rule store (daemon-owned) for the
     *        per-window rule resolvers.
     *
     * Non-owning. Every per-window rule resolver here reads it: placement,
     * float, routing, restore, the scroll open parameters, tab colors and the
     * drop indicator. A lazily-built RuleEvaluator binds to the store's full
     * rule set; it self-invalidates on in-place rule edits via the set's
     * revision counter, so no rulesChanged subscription is required.
     */
    void setRuleStore(PhosphorRules::RuleStore* store);

    /**
     * @brief Set engine references for routing operations per-screen
     *
     * The adaptor routes IPlacementEngine operations to the correct engine:
     * AutotileEngine for autotile screens, ScrollEngine for scrolling
     * screens, SnapEngine for manual-zone screens. All must be set before
     * navigation/float D-Bus calls work.
     *
     * SnapService's ctor relays most snap engine signals; this wires
     * windowSnapStateChanged and windowFloatingClearedForSnap.
     *
     * @param snapEngine PlacementEngineBase for snap mode (not owned; a QPointer,
     *        and EngineRuntime::stop() rewires all three to null)
     * @param autotileEngine PlacementEngineBase for autotile mode (likewise)
     * @param scrollEngine PlacementEngineBase for scrolling mode (likewise;
     *        explicit at every call site — no default, so a production
     *        caller cannot silently drop the scroll engine)
     */
    void setEngines(PhosphorEngine::PlacementEngineBase* snapEngine,
                    PhosphorEngine::PlacementEngineBase* autotileEngine,
                    PhosphorEngine::PlacementEngineBase* scrollEngine);

    /// Disconnect every wired engine, clear engine predicates and evacuee touch
    /// watches, and release all engine and mode-registry borrows.
    void clearEngines();

    /// Inject the placement mode registry so cross-mode routing and engine
    /// queries operate across all registered modes. Pass nullptr at shutdown.
    void setModeRegistry(const PhosphorEngine::PlacementModeRegistry* registry)
    {
        m_modeRegistry = registry;
    }

    /// The frozen-snapshot resolver for the disable gates, late-bound like
    /// setEngines (it is constructed after this adaptor); nullptr at shutdown.
    void setContextResolver(PhosphorContext::IContextResolver* resolver)
    {
        m_contextResolver = resolver;
    }

    /**
     * @brief Wire the scrolling strip-structure snapshot provider, which
     * saveState() calls under DirtyScrollStrips for
     * ScrollEngine::serializeStripState's blob (late-bound like setEngines).
     * Pass {} at teardown only AFTER the final saveStateOnShutdown(): an
     * absent provider makes saveState SKIP the strips write (leaving the
     * stored blob alone), so clearing early silently drops every strip
     * mutation from the last debounce window.
     */
    void setScrollStripStateProvider(std::function<QJsonObject()> provider)
    {
        m_scrollStripStateProvider = std::move(provider);
    }

    /**
     * @brief The ScrollStrips blob read by the last loadState(), empty when
     *        the key was absent or unparsable. The daemon feeds it to
     *        ScrollEngine::restoreStripState once the engine exists.
     */
    QJsonObject loadedScrollStripState() const
    {
        return m_loadedScrollStripState;
    }

    /// The virtual desktop ids the session last saw, in position order (KnownDesktopIds). The daemon hands them to
    /// VirtualDesktopManager::setBaselineDesktopIds at start-up and sets the live list on every change.
    QStringList knownDesktopIds() const
    {
        return m_knownDesktopIds;
    }
    /// Marks DirtyKnownDesktops. A list that moves a desktop number also marks DirtyScrollStrips and
    /// DirtyWindowPlacements, so the saved strips and records use the same numbering as the saved ids. The list
    /// already held marks nothing.
    void setKnownDesktopIds(const QStringList& ids);

    /// The activity the session last saw (KnownActivity). The runtime gives it to
    /// ActivityManager::setLastKnownActivity at start-up, so the windows have their places before the activity
    /// service answers. An empty @p activity is no answer and changes nothing.
    QString knownActivity() const
    {
        return m_knownActivity;
    }
    void setKnownActivity(const QString& activity);

    /// Each monitor's size in device pixels as the compositor last reported it, keyed by the monitor's stable
    /// identifier (ScreenPixelSizes). The daemon seeds the screen manager with them at start-up, so a screen-shape
    /// rule resolves against the monitor's real size before this session's report arrives.
    QHash<QString, QSize> screenPixelSizes() const
    {
        return m_screenPixelSizes;
    }
    /// Merge @p sizes over the ones held: a monitor absent from @p sizes (unplugged now) keeps its last entry. An
    /// empty or invalid size is skipped. Marks DirtyScreenPixelSizes only when an entry changed.
    void recordScreenPixelSizes(const QHash<QString, QSize>& sizes);
    /// Move the entry held under @p oldId to @p newId, the identifier flip ScreenManager::screenIdentifierChanged
    /// reports. An entry already under @p newId is replaced. Marks DirtyScreenPixelSizes only when something moved.
    void renameScreenPixelSize(const QString& oldId, const QString& newId);

    PhosphorSnapEngine::SnapEngine* snapEngine() const;

    /**
     * @brief Wire the daemon's central ScreenModeRouter.
     *
     * Read by resolveSnapModeScreensForResnap, which keeps a resnap off the
     * screens snapping does not run on.
     *
     * @param router Not owned; EngineRuntime::stop() clears it before freeing it
     */
    void setScreenModeRouter(ScreenModeRouter* router);

    /**
     * @brief Access the underlying PhosphorPlacement::WindowTrackingService
     *
     * Used by the daemon to share the single WTS instance with other components
     * (e.g., AutotileEngine) instead of creating duplicate services.
     */
    PhosphorPlacement::WindowTrackingService* service() const
    {
        return m_service;
    }

    // The SnapNavigationTargetResolver lives on SnapEngine (ensureTargetResolver);
    // resnapForVirtualScreenReconfigure moved to SnapService.

public Q_SLOTS:
    /**
     * @brief Register or update metadata for a live window.
     *
     * Called by the kwin-effect bridge on window-added and on every mutation
     * of the window's app class (windowClassChanged / desktopFileNameChanged).
     * The @p instanceId is the compositor-supplied stable token (KWin's
     * internalId(); Hyprland's address on a future bridge). It is opaque to
     * the daemon — never parsed.
     *
     * @param instanceId     Opaque compositor handle (stable for window lifetime)
     * @param appId          Current app class (mutable)
     * @param desktopFile    Current desktop file name (mutable, may be empty)
     * @param title          Current caption (mutable, may be empty)
     * @param windowRole     X11 WM_WINDOW_ROLE (empty for Wayland-native windows)
     * @param pid            Process id (0 = unknown)
     * @param virtualDesktop 1-based x11 desktop number (0 = all desktops / unknown)
     * @param activity       Activity UUID (empty = all activities / unknown)
     * @param windowType     PhosphorProtocol::WindowType underlying value; out-of-range
     *                       values are clamped to WindowType::Unknown
     * @param extended       Extended window-property snapshot keyed by
     *                       PhosphorProtocol::Service::WindowMetadataKey (state flags,
     *                       geometry, accessory flags, captionNormal, multi-desktop
     *                       span list). A key is
     *                       present only when the value is known; absent keys leave
     *                       the corresponding WindowMetadata optional disengaged so a
     *                       window-rule predicate over it stays inert. Lets the
     *                       daemon's resolvers match the same KWin-property fields the
     *                       effect path resolves live (window_query.cpp).
     *
     * Populates the daemon's WindowRegistry (its first record and each title or app
     * change reach the bus as windowMetadataChanged); consumers subscribe to its Qt signals.
     *
     * Safe to call unconditionally on every observation — no-op if metadata
     * is unchanged.
     */
    void setWindowMetadata(const QString& instanceId, const QString& appId, const QString& desktopFile,
                           const QString& title, const QString& windowRole, int pid, int virtualDesktop,
                           const QString& activity, int windowType, const QVariantMap& extended);

    // windowSnapped, windowSnappedMultiZone, windowUnsnapped, windowsSnappedBatch,
    // recordSnapIntent moved to SnapService.

    /// A snapped window was dragged without the activation trigger and dropped
    /// on its own screen: unsnap it as a drag-out (floating, zone cleared).
    /// Compositor-only (#1155): any other bus caller is answered AccessDenied.
    void notifyDragOutUnsnap(const QString& windowId);

    /// KWin moved a window between screens no tiling engine runs: its snap memory off
    /// the new one goes (its zone, unless the daemon put it there; a float's home).
    /// A floating window is handed to the new screen's engine instead. A tiling
    /// hold kept off the new screen always goes. Unless the daemon placed the
    /// window there, the rest of every engine's memory on the monitor left goes
    /// too: the residue releaseLeftScreens drops with its leave hook, and the
    /// record's slots for that monitor (releaseSlotsLeftBehind), the arriving
    /// engine's excepted.
    void windowScreenChanged(const QString& windowId, const QString& newScreenId);
    /// KWin moved a window across screens a tiling engine runs: drop every hold off the new one.
    void windowCrossedScreens(const QString& windowId, const QString& fromScreenId, const QString& toScreenId);
    /// Whether no command of the user made the float that snapping takes over now, from any engine.
    bool isUnchosenFloat(const QString& windowId) const;
    /// Report a window moving from @p fromScreenId to @p toScreenId.
    /// Routes to windowCrossedScreens when a tiling engine manages either screen, and to windowScreenChanged otherwise.
    void reportWindowScreenCrossing(const QString& windowId, const QString& fromScreenId, const QString& toScreenId);
    /// The effect's screen-change settle report: one verdict per window (see PhosphorProtocol::OutputSettleRow).
    PhosphorProtocol::OutputSettleVerdictList reportOutputSettle(const PhosphorProtocol::OutputSettleRowList& rows);
    /**
     * Record whether a window is sticky (on all virtual desktops).
     * @param windowId Window ID from the effect
     * @param sticky True if window is on all desktops
     */
    void setWindowSticky(const QString& windowId, bool sticky);

    // windowUnsnappedForFloat moved to SnapService.

    /**
     * Get the zone to restore to when unfloating (if any).
     * @param windowId Window ID from the effect
     * @param zoneId Output: zone ID to snap to, or empty if none
     * @return true if the window had a zone before it was floated
     *
     * No in-tree caller: the effect unfloats through
     * setWindowFloatingForScreen(false). Kept as external contract
     * surface (scripting/automation query into the pre-float state),
     * same policy as TilingService::retileAllScreens.
     */
    bool getPreFloatZone(const QString& windowId, QString& zoneId);

    /**
     * Clear the saved "zone before float" after restoring on unfloat.
     * @param windowId Window ID from the effect
     *
     * No in-tree caller (see getPreFloatZone) — kept as the write half of
     * the same external contract surface. Compositor-only (#1155), like the
     * writes it undoes: any other bus caller is answered AccessDenied.
     */
    void clearPreFloatZone(const QString& windowId);

    // calculateUnfloatRestore moved to SnapService.

    /**
     * Store geometry before tiling (unified snap + autotile)
     * @param windowId Window ID
     * @param x Window X position
     * @param y Window Y position
     * @param width Window width
     * @param height Window height
     * @param screenId Screen the geometry was captured on
     * @param overwrite True when the frame is a known-fresh free position (always written); false keeps an
     *        existing entry
     */
    void storePreTileGeometry(const QString& windowId, int x, int y, int width, int height, const QString& screenId,
                              bool overwrite);

    /**
     * Check if a window has stored pre-tile geometry
     *
     * No in-tree caller (the effect restores via getValidatedPreTileGeometry
     * without a pre-check) — kept as external contract surface, same policy
     * as TilingService::retileAllScreens.
     */
    bool hasPreTileGeometry(const QString& windowId);

    /**
     * Clear stored pre-tile geometry for a window, on every screen. No in-tree
     * caller. Compositor-only (#1155), like storePreTileGeometry whose write it
     * undoes: any other bus caller is answered AccessDenied.
     */
    void clearPreTileGeometry(const QString& windowId);

    /**
     * Pre-tile geometry for every live record (appId, rect, screen, windowId).
     * The consumer applies an entry only to the window it names. An
     * effect-(re)start seed.
     */
    PhosphorProtocol::PreTileGeometryList getPreTileGeometries();

    /**
     * Clean up all tracking data for a closed window
     * @param windowId Window ID that was closed
     * @param screenId The window's authoritative current screen at close (the effect's
     *        getWindowScreenId). Threaded into the final placement capture so a
     *        window dragged cross-screen and closed records its float-back on the
     *        screen it actually closed on — by close time a cross-screen move has
     *        torn down every engine's tracking, so no capturePlacement can
     *        report the real screen. Empty when the compositor knows no
     *        screen for it; the capture then keeps the record's prior screen.
     * @note Call this when KWin reports a window has been closed to prevent memory leaks
     */
    void windowClosed(const QString& windowId, const QString& screenId);

    /**
     * Notify daemon that a window was activated/focused
     * @param windowId Window identifier from KWin
     * @param screenId Screen where the window is located
     */
    void windowActivated(const QString& windowId, const QString& screenId);

    /**
     * Push current frame geometry for a window into the daemon's shadow.
     *
     * Called by the compositor plugin on windowFrameGeometryChanged (throttled to one push per window per
     * 50 ms) for every window it manages, kept-above ones included, never for one an exclusion rule matches.
     * Daemon-local shortcut handlers (float toggle, etc.) read the shadow to compose pre-tile geometry
     * without a round-trip back to the effect.
     *
     * ABSENCE IS NOT LATENCY. Three effect pushes call this setter: the
     * motion-driven flush, the bulk seed on daemon (re)registration
     * (kwin-effect daemon_bringup.cpp, which states the consequence), and
     * the open-path seed the snap handler pushes immediately before
     * resolveWindowRestore; notifyWindowResized writes the shadow too at a
     * resize's end. A window that has never MOVED and is not being opened therefore has no
     * entry at all — not one that arrives 50 ms later — so callers deciding policy on an
     * invalid read must not assume a retry would populate it.
     *
     * The open-path seed exists because that assumption was made and was
     * wrong: applyOpenScreenRouting translates a bare RouteToScreen from
     * this shadow, and with only the first two pushes a freshly opened
     * window read back invalid, so the route silently never moved it while
     * still suppressing the remembered-placement fallback. The same rule
     * worked on an already-open window purely because a daemon restart had
     * bulk-seeded it.
     *
     * @param windowId Window identifier
     * @param x/y/width/height Current frame geometry in compositor coordinates
     */
    void setFrameGeometry(const QString& windowId, int x, int y, int width, int height);

    /**
     * Report a new frame of a window that did not move: its content is where it was, and only its border changed.
     *
     * A compositor whose border depends on the state of the window calls this in place of setFrameGeometry(). Else the
     * new frame of a window that just left its tile counts as a place that the user gave it. A compositor that has
     * the same border in each state needs only setFrameGeometry().
     *
     * @param windowId Window identifier
     * @param x/y/width/height Current frame geometry in compositor coordinates
     */
    void restateFrameGeometry(const QString& windowId, int x, int y, int width, int height);

    /**
     * Notify the daemon that a tiled window finished an interactive resize.
     *
     * Called by the compositor plugin from windowFinishUserMovedResized when
     * the interaction was a resize (not a move). Routes to the scroll engine when it holds the
     * window in view (the column takes the size), else to autotile, which reflows the neighbors
     * (GitHub #652). The old/new frames are supplied directly by the plugin (latched at
     * resize start / read at finish) because the throttled frame shadow updates
     * mid-drag and can't serve as a reliable baseline. No-op for a window
     * neither tiling engine holds.
     *
     * @param windowId Window identifier
     * @param oldX,oldY,oldWidth,oldHeight Frame geometry before the resize
     * @param newX,newY,newWidth,newHeight Frame geometry after the resize
     */
    void notifyWindowResized(const QString& windowId, int oldX, int oldY, int oldWidth, int oldHeight, int newX,
                             int newY, int newWidth, int newHeight);

    /// Start a live interactive resize session for @p windowId on the engine
    /// currently holding it in view (scroll, autotile, or snap). Returns a
    /// tagged generational handle, or nullopt if the window floats, is
    /// untracked, or all requested edges lie on a screen boundary.
    std::optional<PhosphorEngine::ResizeSessionHandle> beginInteractiveResize(const QString& windowId,
                                                                              PhosphorEngine::ResizeEdges edges,
                                                                              const QString& screenId = QString());

    /// Compute a pure LayoutProposal for an active session from @p totalDelta
    /// since drag start. Mutates no engine state and emits no layout signals.
    PhosphorEngine::LayoutProposal updateInteractiveResize(PhosphorEngine::ResizeSessionHandle handle,
                                                           const QPoint& totalDelta);

    /// Commit the settled frames (or the last update's proposal when
    /// @p finalFrames is empty) and invalidate @p handle.
    bool commitInteractiveResize(PhosphorEngine::ResizeSessionHandle handle,
                                 const QHash<QString, QRect>& finalFrames = {});

    /// Cancel an active interactive resize session, restoring saved ratios or
    /// strip intents and invalidating @p handle.
    void cancelInteractiveResize(PhosphorEngine::ResizeSessionHandle handle);

    /// Single-step interactive resize helper for keyboard resize binds: runs
    /// beginInteractiveResize(), updateInteractiveResize(stepDelta), and
    /// commitInteractiveResize() in one shot.
    bool resizeWindowInteractiveStep(const QString& windowId, PhosphorEngine::ResizeEdges edges,
                                     const QPoint& stepDelta, const QString& screenId = QString());

    // The effect's reports to the daemon are named for the event they report
    // (windowActivated, windowScreenChanged, cursorScreenChanged,
    // screenDesktopChanged, activeWindowScreenChanged). That is this interface's
    // convention for notices; the daemon's own requests use verbs.

    /// The cursor's screen changed: across monitors, across the virtual screens
    /// of one, or a re-send at daemon-ready. @p screenId is the effective id the
    /// effect resolved; one the daemon does not know yet is held (F81).
    void cursorScreenChanged(const QString& screenId);

    /// The focused window changed output without a new activation (a user or
    /// KWin move, or a daemon apply). Shortcuts act on the focused window's
    /// screen, otherwise refreshed only by windowActivated. Updates only that
    /// record, for the focused window, with none of an activation's effects.
    void activeWindowScreenChanged(const QString& windowId, const QString& screenId);

    /**
     * Record a screen's current virtual desktop (Plasma 6.7 per-output virtual
     * desktops). The effect calls it on desktopChanged, on a window activation
     * and in its bring-up re-sync. Forwarded to updateScreenDesktop: KWin's own
     * D-Bus interface only exposes the global current desktop.
     * @param screenId Physical screen whose desktop changed
     * @param desktop  The screen's current virtual desktop, 1-based
     */
    void screenDesktopChanged(const QString& screenId, int desktop);
    /// The desktop an output shows as it is (re)connected: a seed, not a
    /// switch (VirtualDesktopManager::seedScreenDesktop, F700).
    void seedScreenDesktop(const QString& screenId, int desktop);

    /**
     * Report the compositor's ACTUAL per-output-virtual-desktops mode
     * (dynamic workspaces' authoritative gate arm). The KWin effect reports it
     * at bring-up and again whenever KWin's mode changes at runtime; a repeat
     * of the cached value is dropped. Cached (see perOutputDesktopsMode) and
     * re-emitted in-process as
     * WindowLifecycleRelay::perOutputDesktopsModeReported for the workspace
     * gate to consult. Only the registered compositor bridge may call it.
     * @param enabled Whether KWin is running with per-output desktops on
     */
    void reportPerOutputDesktopsMode(bool enabled);

    /**
     * Report navigation feedback from KWin effect (D-Bus method)
     * @param success Whether the navigation succeeded
     * @param action Action attempted (e.g., "move", "focus", "swap")
     * @param reason Failure reason if !success
     * @param sourceZoneId Source zone ID for OSD highlighting (optional)
     * @param targetZoneId Target zone ID for OSD highlighting (optional)
     * @param screenId Screen ID where navigation occurred (for OSD placement)
     * @note This method is called by KWin effect to report navigation results.
     *       It emits the Qt navigationFeedback signal which triggers the OSD.
     */
    void reportNavigationFeedback(bool success, const QString& action, const QString& reason,
                                  const QString& sourceZoneId, const QString& targetZoneId, const QString& screenId);

    /**
     * The window's own free geometry on the screen it is tracked on (its record's screen when untracked)
     * @param windowId Window ID
     * @param x Output: X position (adjusted if off-screen)
     * @param y Output: Y position (adjusted if off-screen)
     * @param width Output: Width (adjusted if off-screen)
     * @param height Output: Height (adjusted if off-screen)
     * @return true if geometry was found and validated, false otherwise
     * @note A rect that does not lie on that screen answers false. It is moved onto a screen
     *       only when no screen manager can measure the output
     */
    bool getValidatedPreTileGeometry(const QString& windowId, int& x, int& y, int& width, int& height);

    /**
     * @brief Return the validated pre-tile geometry for @p windowId on @p screenId
     *
     * Checks @p screenId first, then sibling virtual screens on the same physical
     * monitor. When only another monitor has a stored rectangle, keeps the stored
     * size at the window's live frame origin and clamps it inside @p screenId.
     */
    bool getValidatedPreTileGeometryForScreen(const QString& windowId, const QString& screenId, int& x, int& y,
                                              int& width, int& height);

    // Window tracking queries
    QString getZoneForWindow(const QString& windowId);
    QStringList getMultiZoneForWindow(const QString& windowId);
    QStringList getWindowsInZone(const QString& zoneId);
    QStringList getSnappedWindows();

    /// Remove per-window state for windows not in the alive set. The snap side
    /// goes through the tracking service's pruneStaleAssignments: zone / screen
    /// / desktop assignments, SnapState membership, the sticky map and legacy
    /// float set. The two TILING-family engines (autotile and scrolling) prune
    /// themselves via their pruneStaleWindows overrides — TilingState / strip
    /// membership, pending orders, min-size and last-rect caches. On top of
    /// that: the registry's metadata + canonical entries, the tab-color memo,
    /// the rule evaluator's memo, the open-routing verdicts, and the adaptor's
    /// own shadow maps. Called by
    /// the effect after daemon ready. The first call per daemon also releases
    /// the engine slots of every live window that left its recorded screen
    /// while no daemon was watching.
    void pruneStaleWindows(const QStringList& aliveWindowIds);

    /// Re-drive compositor-side per-window appearance (snap border / hidden
    /// title bar, autotile border) for every window each engine manages. Called
    /// by the KWin effect once the daemon is ready: on a daemon or effect
    /// restart the compositor drops its window-chrome state, so it must be
    /// re-applied from the daemon's authoritative placement state. Delegates to
    /// IPlacementEngine::reapplyManagedWindowAppearance() on all three engines;
    /// snap re-states only the zones it places in view, so nothing moves.
    void reapplyWindowAppearance();

    /**
     * Get typed list of empty zones for Snap Assist continuation
     * @param screenId Screen id (EDID-based, or a virtual-screen id)
     * @return PhosphorProtocol::EmptyZoneList of empty zone entries with overlay-local geometry
     */
    PhosphorProtocol::EmptyZoneList getEmptyZones(const QString& screenId);

    /**
     * @brief Return Snap Assist candidate windows for @p screenId
     *
     * Selects live, visible, non-minimized, placement-eligible, unsnapped windows
     * on the same physical monitor as @p screenId (matching sibling virtual screens).
     * When @p requireSnappedWindowId is non-empty, returns an empty list unless that
     * window is currently snapped.
     */
    PhosphorProtocol::SnapAssistCandidateList
    getSnapAssistCandidates(const QString& screenId, const QString& excludeWindowId = QString(),
                            const QString& requireSnappedWindowId = QString());

    /**
     * @brief Return true when a user placement exclusion rule excludes @p windowId
     *
     * Evaluates the placement exclusion slice (Exclude and ExcludePlacement)
     * against the window's reported metadata and live screen context.
     */
    bool isWindowExcluded(const QString& windowId, const QString& screenId = QString());
    /// Evaluate placement exclusion rules against a candidate (screenId, desktop, activity)
    /// surface rather than the window's current context.
    bool isWindowExcludedAt(const QString& windowId, const QString& screenId, int desktop, const QString& activity);

    /**
     * @brief Return true when @p windowId is eligible to enter a tiling layout on @p screenId
     *
     * Evaluates structural window type and state flags, minimize state, desktop
     * and activity visibility, configured minimum window dimensions, and user
     * placement exclusion rules.
     */
    bool isWindowEligibleForTiling(const QString& windowId, const QString& screenId = QString());

    /**
     * Get the last zone a window was snapped to
     * @return PhosphorZones::Zone ID of last used zone, or empty string if none
     *
     * No in-tree caller (snap-to-last-zone moved to SnapService) — kept as
     * external contract surface, same policy as
     * TilingService::retileAllScreens.
     */
    QString getLastUsedZoneId();

    // snapToLastZone, recordSnapIntent, snapToAppRule, snapToEmptyZone and
    // resolveWindowRestore moved to SnapService.

    /**
     * The zone rect each snapped window holds in the context in view, for the
     * re-apply after a work-area settle, a resolution or virtual-screen change.
     * Entries are (windowId, x, y, width, height, screenId), applyGeometriesBatch's
     * shape. Empty while keepWindowsInZonesOnResolutionChange or snapping is off.
     */
    PhosphorProtocol::WindowGeometryList getUpdatedWindowGeometries();

    /**
     * @brief Zone rects for pending restores, one ARRAY per app, newest first:
     *        { appId: [ {x, y, width, height, screenId, windowId}, ... ], ... }
     * The effect caches these to teleport an opener to its zone without a round
     * trip, taking the newest entry on the opener's output whose instance is not
     * live, so a second window never gets the rect its open sibling still uses.
     * Empty while snapping or the zone restore is off, or while an enabled rule
     * can turn that restore off for a window, since the async restore would refuse.
     * The effect fetches it again on pendingRestoresChanged.
     */
    QString getPendingRestoreGeometries();

    // moveWindowToAdjacentZone, focusAdjacentZone, swapWindowWithAdjacentZone,
    // pushToEmptyZone, snapToZoneByNumber, cycleWindowsInZone, restoreWindowSize,
    // rotateWindowsInLayout, moveWindowToZone, swapWindowsById moved to SnapService.

    /**
     * @brief Get comprehensive state for a single window
     * @param windowId Window to query
     * @return PhosphorProtocol::WindowStateEntry with windowId, zoneId, screenId,
     *         isFloating, changeType, zoneIds (multi-zone spans), isSticky
     */
    PhosphorProtocol::WindowStateEntry getWindowState(const QString& windowId);

    /**
     * @brief The state of every window an engine holds, in any context (TUI dashboard, shell maps).
     * @return List of PhosphorProtocol::WindowStateEntry structs
     */
    PhosphorProtocol::WindowStateList getAllWindowStates();

    // ── Phosphor shell surface (placement map click/drag verbs). All four
    // read the WindowRegistry, so "tracked" here means the compositor has
    // registered the window through setWindowMetadata, which it does for
    // every window before any report naming its context (only the sticky bit
    // goes first). Bodies in shellsurface.cpp. ──

    /**
     * @brief Ask the compositor to activate (focus) a tracked window.
     *
     * Emits activateWindowRequested for @p windowId, the same signal the
     * daemon-driven focus verbs use and the effect turns into KWin's
     * activateWindow. A window the registry does not know is a silent
     * no-op: the id came from a stale model, not a user intent the daemon
     * should second-guess.
     */
    void activateWindow(const QString& windowId);

    /**
     * @brief A tracked window's identity as the compositor last reported it.
     *
     * Returns the app id, with @p title and @p desktopFile as the further
     * out-arguments. Every field is empty for an unknown window, and title
     * or desktopFile are empty when the compositor reported them so.
     */
    QString getWindowMetadata(const QString& windowId, QString& title, QString& desktopFile);

    /**
     * @brief Ask the compositor to move a tracked window to virtual desktop
     *        @p desktop (1-based).
     *
     * Emits windowWorkspaceMoveRequested with the desktop's id. The effect
     * consumes it for every daemon desktop move (windowToDesktops). Silent for an unknown window or a desktop outside
     * 1..desktopCount.
     */
    void moveWindowToDesktop(const QString& windowId, int desktop);

    /**
     * @brief Every tracked window currently demanding attention.
     *
     * The daemon keeps this set from the isDemandingAttention field of the
     * compositor's metadata pushes, which the KWin effect re-sends on every
     * demandsAttentionChanged edge, and drops a window on close.
     */
    QStringList getUrgentWindows();

    // ── Phosphor shell surface, per-desktop reads (shellsurface_desktop.cpp).
    // Both answer from the desktop / pid ledger the registry mirror keeps
    // beside the urgent set: one row per registered window, refreshed when the
    // window's registry record changes (a push repeating it does not count) and
    // dropped on close. ──

    /**
     * @brief The states of the windows on one screen and desktop.
     *
     * A window that waits for a monitor that is off has no row, see
     * setWaitingScreenResolver.
     * The rows are those of getAllWindowStates, where a float without a screen
     * gets the one of its frame, and one row with no zone for each free window: an application window that no engine
     * holds, such as a window that is open when the desktop changes from tiling to snapping. Only a snapping desktop
     * has such rows. A dialog, a transient or a window that skips the taskbar has a row only when an engine holds it,
     * and a floating window that skips the taskbar has none. A window on a different activity has none, also when an
     * engine holds it.
     *
     * @p virtualDesktop is 1-based; 0 means the screen's current desktop.
     * A window is on a desktop when its last metadata push said so
     * (virtualDesktop, or any entry of the spanned list), or when it is
     * sticky (isSticky, or virtualDesktop 0 meaning "all"), which lands it
     * on every desktop. An empty @p screenId means any screen, except that a
     * desktop of 0 then answers nothing. Windows the registry does not know
     * are left out: without a push there is no desktop to compare against.
     */
    PhosphorProtocol::WindowStateList getWindowStatesForDesktop(const QString& screenId, int virtualDesktop);

    /**
     * @brief The window closes, and an engine can release it before the registry drops it.
     *
     * Each close path calls this while the engines still hold the window. When
     * one does and getWindowStatesForDesktop can have a row for the window,
     * windowStateChanged tells "closed" at the end, also for a dialog.
     */
    void noteWindowCloses(const QString& windowId);

    /**
     * @brief The tracked window whose metadata pid is @p pid.
     *
     * When several windows share the pid (a multi-window app), the one whose
     * registry record changed last wins; a push that repeats a record does
     * not move it. Empty when no window matches or @p pid is not positive.
     */
    QString findWindowByPid(int pid);

    /**
     * @brief Whether the engine running the window's current screen mode floats it
     * @param windowId Window ID
     * @return true if window is floating
     */
    bool isWindowFloating(const QString& windowId);

    /**
     * @brief Query float state for a window (D-Bus callable for effect sync)
     * @param windowId Window ID
     * @return true if window is floating
     */
    bool queryWindowFloating(const QString& windowId);

    /// @brief The bus verb: setWindowFloatingForScreen on the window's live screen. Refused (logged) for an
    /// unregistered or screenless window, one off the desktop or activity its screen shows, or a disabled context.
    /// This is the word of the user, with or without an external caller.
    void setWindowFloating(const QString& windowId, bool floating, const QString& externalCaller = QString());

    /**
     * @brief Get all floating window IDs (for effect startup sync)
     * @return List of window IDs that are currently floating
     */
    QStringList getFloatingWindows();

    /**
     * @brief Get geometry for a specific zone ID (uses primary screen)
     * @param zoneId PhosphorZones::Zone UUID string
     * @return PhosphorProtocol::ZoneGeometryRect with x, y, width, height (all zero if not found)
     */
    PhosphorProtocol::ZoneGeometryRect getZoneGeometry(const QString& zoneId);

    /**
     * @brief Get geometry for a specific zone ID on a specific screen
     * @param zoneId PhosphorZones::Zone UUID string
     * @param screenId Screen ID. It must name a resolvable output: an empty or
     *        unknown id yields an all-zero rect rather than the zone measured
     *        against the primary monitor. Callers that mean the primary screen
     *        want the getZoneGeometry() overload, which resolves it by name.
     * @return PhosphorProtocol::ZoneGeometryRect with x, y, width, height (all zero if not found)
     */
    PhosphorProtocol::ZoneGeometryRect getZoneGeometryForScreen(const QString& zoneId, const QString& screenId);

    // handleBatchedResnap moved to SnapService.

public:
    // In-process members below. EnginePlacementTransport has an entry only for
    // setMinimizeFloatPolicy and minimizeFloatPolicyEnabled.

    // getPreTileGeometry (out-param forwarder) removed: zero callers
    // remained — getValidatedPreTileGeometry is the single read path.

    /**
     * Query the daemon's shadow for a window's last-known frame geometry
     * (INavigationStateProvider override; daemon-local shortcut handlers
     * reach it via the typed interface, never the bus).
     *
     * Returns an invalid QRect if the window has not pushed a geometry yet.
     */
    QRect frameGeometry(const QString& windowId) const override;

    /**
     * INavigationStateProvider override: whether @p frame is the frame
     * @p windowId last settled at while a zone or a tile held it in view, or
     * the late report of one that it just left (m_lastManagedFrame), or the
     * maximized or full-screen frame that it took from there. Never a drag
     * frame. The snap membership pass
     * reads it to tell where management left a window (a size-increment
     * client short of its zone, a strip or tile rect from another mode) from
     * a spot the user moved it to. The settled frame only, not
     * WindowTrackingService::isManagedFrame, which also answers for every
     * member store's zone rect that the pass already compares for itself.
     */
    bool isSettledManagedFrame(const QString& windowId, const QRect& frame) const override;

    /**
     * Every window the effect has reported a frame for, i.e. every open
     * window, as canonical shadow-store ids (safe to feed straight back to
     * captureWindowPlacement — the same contract refreshOpenWindowPlacements
     * relies on). Daemon-internal; used by the mode-exit presave to snapshot
     * ALL windows on a screen, not only the explicitly-floated set.
     */
    QStringList knownWindowIds() const;

    /// The in-process engine sync: the engine already flipped its float bit, so this writes WTS and
    /// broadcasts. Never route it through setWindowFloatingForScreen, which would toggle the engine again.
    void syncWindowFloating(const QString& windowId, bool floating);

    /// Drop what every engine holds of @p windowId off @p keepScreenId (screenleave.cpp).
    void releaseLeftScreens(const QString& windowId, const QString& keepScreenId,
                            const PhosphorEngine::IPlacementEngine* arrival);
    /// True if it handled a drop with no snap commit: off the screen snap holds it on, or plain on a tiling screen.
    bool dragEndedOnScreen(const QString& windowId, const QString& releaseScreenId, bool floatIfSnapped);
    /// Read before a tiling engine lets go of a live window: a float that the engine made stays one when the next
    /// setWindowFloatingForScreen() gives the window to an engine.
    void noteEngineFloatOnRelease(const QString& windowId);
    /// The window opens again, so the note of noteEngineFloatOnRelease() ends.
    void forgetReleasedEngineFloat(const QString& windowId);
    /// The pre-snap size a drag-out restores on @p screenId, the screen it was
    /// released on: the float-back there, else the size of the window's
    /// float-back on another monitor, bounded to this one's available area.
    /// The position stays where the window was dropped; only the size travels.
    /// Every drag-out path reads it, the activated drop and the pending and
    /// tiling-screen drops alike, so one drag lands one size.
    std::optional<QSize> preSnapSizeOn(const QString& windowId, const QString& screenId) const;
    /// The same size for a tile that is dropped on @p screenId and leaves the tiling or scrolling engine of another
    /// screen. Without a value for a window that is no such tile in view. Read it before the engine lets the tile go.
    std::optional<QSize> sizeOfLeavingTile(const QString& windowId, const QString& screenId) const;
    /// Forgets the zone or the float that a window of a tiling or scrolling engine had in snapping, before its screen
    /// got that mode. For a drop on @p releaseScreenId, another screen: the window then leaves its screen as one that
    /// snapping never had. The end of a zone is announced, and the new state of the window after the drop returns.
    void forgetSnapFromBeforeTiling(const QString& windowId, const QString& releaseScreenId);
    /// Gives a dropped window @p size at the place of the drop, after the drop returns.
    void restoreDroppedSize(const QString& windowId, const QString& screenId, const QSize& size);

    /// Internal: the QRect itself, without the D-Bus ZoneGeometryRect wrapper, for daemon-internal callers.
    QRect zoneGeometryRect(const QString& zoneId, const QString& screenId);

    /**
     * @brief Save window tracking state to disk
     *
     * Writes the fields marked dirty since the last save: the active layout id,
     * the last used zone id, the user-snapped classes, the unified placement
     * records (every open window re-captured first, see
     * refreshOpenWindowPlacements), the scrolling strips, the desktop ids the
     * session last saw (for the daemon's start-up desktop sweep) and each
     * screen's last reported pixel size. Float state is session-only and
     * never written. Called from the debounced save timer; can also be called
     * to force a save.
     */
    void saveState();

    /**
     * @brief Save now, in place of the debounced save
     *
     * Stops the debounce timer and calls saveState(). Does nothing after
     * saveStateOnShutdown(), as scheduleSaveState() does, so that the
     * shutdown save stays the last write.
     */
    void saveStateNow();

    /**
     * @brief Flush window tracking state to disk on daemon shutdown
     *
     * Stops the debounced save timer and immediately persists state.
     * Call this from EngineRuntime::stop() so snapped windows are saved before exit.
     */
    void saveStateOnShutdown();

    /**
     * @brief Schedule a debounced save of all tracked state
     *
     * Starts/restarts the 500ms debounce timer. After the timer fires,
     * saveState() is called once. Wired to WindowTrackingService::stateChanged
     * in the constructor, so every markDirty schedules it; pruneStaleWindows
     * calls it when it pruned persisted state.
     */
    void scheduleSaveState();

    /// Unified placement capture orchestrator: ask each engine for @p windowId's
    /// current placement, stamp it with the live frame geometry, and record it in
    /// the WindowPlacementStore. When NO engine manages the window, any existing
    /// record is left intact (never cleared here — records are per-mode memory,
    /// only merge-updated, consumed, or explicitly pruned); with an
    /// @p authoritativeScreen it records a floating-close placement instead.
    ///
    /// A record left unrepaired is read at the next open: the reopen claim
    /// (IPlacementEngine::claimCrossScreenReopen) takes a managed slot plus
    /// the record-level screenId as a restorable home on that output. An
    /// engine that gives a window up releases its slot (releaseEngineSlot,
    /// from handoffRelease), and downgradeMismatchedManagedSlots repairs
    /// the close paths that do run.
    /// Shadow-written in P1; the single funnel every state-change + close hook
    /// calls so the persisted record always reflects the window's live state.
    ///
    /// MINIMIZED windows (registry tri-state engaged-true, unknown-while-
    /// tracked, or a classified suspension float) are a special case unless
    /// @p fromStateChange: their live frame and engine view describe the
    /// suspension, not intent, so the capture never overwrites the record. On
    /// a live capture that is a plain no-op; on the CLOSE path the existing
    /// record is preserved with only its context refreshed (close screen from
    /// @p authoritativeScreen, desktop/activity from the window's live
    /// registry metadata) so a reopen restores the pre-minimize placement in
    /// the right place.
    ///
    /// @p authoritativeScreen (the close path passes the effect's getWindowScreenId)
    /// therefore plays TWO roles when non-empty: it marks the capture as a
    /// close-with-known-screen (enabling the minimize preserve branch above
    /// and the pure-float sibling collapse), and it is the fallback screen
    /// when no engine produces a placement, the case where a
    /// cross-screen move removed the window from the source engine's tracking
    /// and the destination never adopted it, so every capturePlacement
    /// returns nullopt and the live screen would otherwise be lost. In that
    /// case the float-back is recorded on @p authoritativeScreen via
    /// WindowTrackingService::recordFloatingClose, except where it refuses and
    /// records nothing: a frame still on its zone or tile rect (or a window a
    /// tiling engine holds tiled), and a window excluded from placement that
    /// has no record of its own. NOTE a screen-LESS call is
    /// not necessarily a live capture: TilingService::windowClosed runs the
    /// funnel screen-less while its engine still tracks the closing window,
    /// deliberately forfeiting the close-only branches above in
    /// exchange for an authoritative engine slot; the WindowTracking close
    /// then re-runs the funnel WITH the screen.
    /// @param fromStateChange Pass true when the capture is triggered by an
    ///        authoritative engine state change (snap commit/uncommit relay):
    ///        such a capture must run even for a minimized window, because the
    ///        engine now reports the NEW committed state, not the transient
    ///        minimize-suspension float the minimize guard exists to keep out
    ///        of the store.
    void captureWindowPlacement(const QString& windowId, const QString& authoritativeScreen = QString(),
                                bool fromStateChange = false);

    /// Announce that @p windowId no longer occupies a zone in the context it
    /// was released from, as an "unsnapped" windowStateChanged entry. For the
    /// releases that do not run through SnapEngine::uncommitSnap:
    /// TilingService::applyMembershipResult, for the per-window
    /// reconcileWindowMembership and for the per-screen
    /// reconcileDesktopMemberships the daemon runs after a desktop or activity
    /// switch. That pass emits no windowSnapStateChanged, whose per-window tiling float-marker
    /// clear would pull a window floating on its new desktop into the layout.
    void relayWindowReleasedFromContext(const QString& windowId, const QString& screenId);
    /// Relay a prune: "unsnapped" per window left in no zone, spans re-stated.
    void relayZonePrune(const PhosphorPlacement::WindowTrackingService::ZonePruneResult& result);
    /// A layout switch on @p screens (all when empty) minus @p excludeScreens,
    /// on @p desktop: populate, resnap silently, then prune and relay what the
    /// switch could not carry (F474, F475).
    void resnapScreensToTheirLayouts(const QSet<QString>& excludeScreens, const QSet<QString>& screens, int desktop);

    // ── Evacuee park (evacuees.cpp; see EvacueeLedger) ──────────────────────
    /// Park every engine's windows on @p physicalScreenId before the prunes,
    /// and release their record's snap slot naming it. Returns the windows.
    QStringList parkOutput(const QString& physicalScreenId);
    /// The tiling engines' record slots of the windows parked for @p physicalScreenId, after their prunes.
    void releaseParkedSlots(const QString& physicalScreenId);
    /// The daemon's retire primitive, run when a settle reports an output gone before screenRemoved did.
    void setOutputRetirer(std::function<void(const QString&)> retirer);
    /// The window an interactive drag moves (empty clears): its frames are not settled managed frames.
    void setInteractiveDragWindow(const QString& windowId);
    /// Mark the active interactive drag as canceled.
    /// Ending a canceled drag does not clear a waiting snap zone.
    void markInteractiveDragCancelled();

    /**
     * Remember the rects of a tile batch, so that a report that comes after the
     * window floats is not taken for a free position.
     */
    void noteTileRequests(const PhosphorProtocol::TileRequestList& requests);
    /// The drag subject: no placement verb acts on it until the drop (F773).
    bool isInteractiveDragWindow(const QString& windowId) const;
    /// Told (windowId, keepScreenId) at the end of every releaseLeftScreens, for the daemon's own per-screen memory.
    void setWindowLeftScreenHook(std::function<void(const QString&, const QString&)> hook);
    /// The mode a (screen, desktop, activity) context runs, hidden or not, the feature switches and the disabled gate
    /// included (EngineRuntime::runningModeForContext). Unset, the configured mode answers (F1122).
    void setContextModeResolver(
        std::function<PhosphorZones::AssignmentEntry::Mode(const QString&, int, const QString&)> resolver);
    void setContextModeIdResolver(std::function<QString(const QString&, int, const QString&)> resolver);
    /// An evacuee that could not be adopted floating when its output went away, arriving on the output it
    /// landed on in a mode that owes it the float: floated there now. Taken once on any arrival. True when floated.
    bool adoptPendingEvacueeFloat(const QString& windowId, const QString& screenId);
    /// A window announced on the output it is parked for: re-seated from the park. True when it was.
    bool readoptOnArrival(const QString& windowId, const QString& screenId);
    /// The window arrives on @p screenId, for the first time or again. Places in its record that wait for a monitor go
    /// back into the parks of the engines, and so do its places on a monitor that is away now. True when the park came
    /// from the record. The placement of the arrival is then no touch of the user, until endWaitingArrival().
    bool beginWaitingArrival(const QString& windowId, const QString& screenId);
    void endWaitingArrival(const QString& windowId);
    /// Run @p step. The user does not make the placements in it, for example those of a change of the mode, so a window
    /// keeps its places on a monitor that is away.
    void placeWithoutUser(const std::function<void()>& step);
    /// Drop the recorded places in activities that do not exist. The start leaves those of a window that the
    /// compositor did not announce yet.
    void dropPlacesOfRemovedActivities();
    /// Drop the window's parked contexts on desktops and activities @p span no longer covers.
    void dropParkedOutsideSpan(const QString& windowId, const PhosphorEngine::DesktopSpan& span);
    /// The registry-backed desktop span query the membership pass reads (TilingService wires it). Unset, every span
    /// is unknown.
    void setDesktopSpanQuery(PhosphorEngine::DesktopSpanQuery query);
    /// The window was placed again where it actually is, on @p screenId (a tiling re-announce, or a snapping
    /// screen's desktop-arrival restore). Any snap membership it still holds outside that screen and its desktop
    /// span is stale, the state a refused workspace move leaves when the snap-target handoff has already re-keyed
    /// the window into the destination's store (F581, F811): released through
    /// SnapEngine::releaseWindowOutsideSpan, with the placement re-capture and the "unsnapped" relay a membership
    /// pass drives. @p screenId is the effect's report and goes through resolveBusScreen first, so a split
    /// monitor's physical id keeps the window's membership on the virtual screen its frame is in. When no frame
    /// picks one, the virtual screen of that monitor the snap engine holds the window on is kept instead, and
    /// nothing is released when it holds the window on more than one of them.
    void releaseSnapOutsideLiveContext(const QString& windowId, const QString& screenId);

    /// Re-capture EVERY open window's live placement into the unified store
    /// at save time — engine-agnostic, not floating-only: floated windows
    /// contribute their live geometry (no per-move hook fires for drags),
    /// snapped/tiled windows their current slot state. Called before the
    /// dirty snapshot in saveState so open-window state survives a daemon
    /// restart.
    void refreshOpenWindowPlacements();

    /**
     * @brief Load window tracking state from disk
     *
     * Restores previously persisted window tracking state.
     * Called automatically on construction.
     *
     * @note Records of windows that died meanwhile are dropped by
     * pruneStaleWindows once the effect reports the live set.
     */
    void loadState();

    /// Build the per-window rule query: the screen-derived fields, Mode and the live frame
    /// stamped on top of the WindowRegistry metadata, which holds no screen and
    /// only the open-time size. @p
    /// screenIdHint names the screen the window is landing on (the open /
    /// routing paths know it before the service does), and an empty hint falls
    /// back to the service's live screen-for-window. `ActiveLayout` resolves to
    /// the layout assigned to that screen's (desktop, activity) context, the
    /// same id the windowless context cascade stamps.
    ///
    /// This is the hint-bearing helper the snap engine's exclusion-query
    /// provider uses (enginewiring.cpp, its only caller). It is NOT the
    /// enforcement point for uniform stamping — the per-window resolvers call
    /// the bare buildRuleQueryForWindow and stamp their context through
    /// stampScreenContext, which is the mechanism that actually keeps them
    /// consistent.
    ///
    /// The stamping matters because the cached resolvers share one
    /// RuleEvaluator::resolveCached entry keyed on (windowId, rule-set
    /// revision), and resolveCached returns the cached actions WITHOUT
    /// consulting the query on a hit, so whichever of them touches a window
    /// first fixes the context every later one reuses for that window's
    /// lifetime. Which resolver takes the cached path, and when, is documented
    /// with the code in rules.cpp and rules_placement.cpp.
    ///
    /// Uniform stamping is therefore necessary but NOT sufficient: the hinted
    /// and unhinted paths resolve different screens, so the ORDER matters too.
    /// The hint-bearing resolver has to seed first, and does on both open paths today (snap's,
    /// and the tiling adaptor's for autotile and scrolling): SnapEngine::resolveWindowRestore calls
    /// calculateSnapToPlacementRule (phosphor-snap-engine lifecycle.cpp) ahead of the restore, managed-restore
    /// and float predicates, and TilingService::dispatchWindowOpened calls
    /// applyOpenRoutingForTiling ahead of the tiling engine's windowOpened.
    /// Reordering either would silently revert ActiveLayout / ScreenId matching
    /// on the open path without failing a test.
    ///
    /// nullopt when no metadata is tracked for @p windowId.
    std::optional<PhosphorRules::WindowQuery> buildContextualRuleQuery(const QString& windowId,
                                                                       const QString& screenIdHint = QString()) const;

    /// Mode-neutral screen lookup for @p windowId: the snap service first (it
    /// canonicalizes the composite id), then each engine's own tracker; empty
    /// when no engine placed the window or none is wired. Used by
    /// buildContextualRuleQuery when no caller supplied a hint (the service
    /// accessor alone is snap-only).
    QString resolveScreenForWindow(const QString& windowId) const;

    /// Resolve whether a FLOATED window should have its previous position restored
    /// on open. Consulted by the restore-position predicate the daemon injects into
    /// all three engines (in-process, not via D-Bus); @p mode selects which per-engine
    /// global default applies (snapping, autotile or scrolling). A matched
    /// RestorePosition rule wins (engine-neutral); otherwise the
    /// per-engine `*RestoreFloatedWindowsOnLogin` setting decides. Builds a
    /// WindowQuery from the window registry metadata.
    ///
    /// @p useCache selects the memoized per-window verdict (the open path, where
    /// the answer is resolved once per window lifetime) or a fresh resolve. The
    /// autotile wiring passes false because its restore-position predicate also
    /// runs mid-session, from insertWindow via backfillWindows.
    ///
    /// @p screenIdHint pins the query's ScreenId / ActiveLayout to the screen the
    /// window is landing on. It is required on the uncached autotile path: an
    /// uncached resolve builds its query fresh, and a hintless
    /// resolveScreenForWindow consults the service and the snap engine before the
    /// autotile engine — stale snap state resolves the WRONG screen, and the
    /// consults reached from context seeding can run before the engine keys the
    /// window at all. Empty is legal for an already-tracked window, where
    /// resolveScreenForWindow's engine fallbacks answer.
    bool shouldRestoreFloatedPosition(const QString& windowId, PhosphorZones::AssignmentEntry::Mode mode,
                                      bool useCache = true, const QString& screenIdHint = QString());

    /// Resolve whether a SNAPPED window should be restored to its zone on login.
    /// The snapped-to-zone analogue of shouldRestoreFloatedPosition: a matched
    /// SetRestoreToZoneOnLogin rule wins, otherwise the global
    /// `restoreWindowsToZonesOnLogin` setting decides. Consulted by the
    /// managed-restore predicate the daemon injects into the SnapEngine.
    bool shouldRestoreToZoneOnLogin(const QString& windowId);

    /// Resolve whether a window's ORIGINAL (pre-snap) size should be restored when
    /// it is unsnapped. A matched SetRestoreSizeOnUnsnap rule wins, otherwise the
    /// global `restoreOriginalSizeOnUnsnap` setting decides. Consulted on the
    /// drag-out / drop / cursor-left-zones unsnap paths (the latter two live in
    /// DragResolver and call through here), so this is public.
    bool shouldRestoreSizeOnUnsnap(const QString& windowId);

    /// Whether a matched ExcludeOwnWorkspace rule keeps @p windowId out of the
    /// own-workspace feature. Resolved fresh at each call, with the window's
    /// screen and mode stamped, so a rule that pairs the action with a screen,
    /// a desktop or a mode reads the window's state of the moment. False when
    /// no rule store or no metadata is known.
    bool refusesOwnWorkspace(const QString& windowId);

    /// Resolve whether an unfloat with no remembered pre-float zone should
    /// fall back to a zone anyway. A matched SetUnfloatFallbackToZone rule
    /// wins, otherwise the global `snapUnfloatFallbackToZone` setting
    /// decides. Consulted by the unfloat-fallback predicate the daemon
    /// injects into the SnapEngine; @p screenId is the engine's RESOLVED
    /// restore screen, stamped for ScreenId / Mode scoped rules.
    bool shouldUnfloatFallbackToZone(const QString& windowId, const QString& screenId);

    /// Resolve whether an opening window should start FLOATING because a "Float
    /// this app" rule matched it. Consulted by the float predicate the
    /// daemon injects into all three engines (in-process, not via D-Bus). Unlike
    /// RestorePosition there is no global default — Float is purely rule-driven,
    /// so the answer is false unless a Float rule matches. The Float action's
    /// params are free-form, so the verdict is the presence of the filled slot.
    /// @p screenId is the OPENING screen; it stamps ScreenId and the derived
    /// Mode onto the query, without which a rule pairing either with Float is
    /// silently inert. Empty is tolerated (neither is stamped).
    bool shouldFloatByRule(const QString& windowId, const QString& screenId = QString());

    /// Per-window scrolling open-behavior rule slots (openColumnWidth /
    /// openWindowHeight / openTabbed / openColumnPlacement / openMaximized /
    /// openFocused / openTabGroup), returned as a loose map so the header
    /// stays free of scroll-engine types. Keys, present only when the slot
    /// matched, and spelled by the ScrollOpenKeys namespace in internal.h
    /// rather than literals: widthFraction (double), heightFraction (double),
    /// tabbed (bool), consume (bool), maximized (bool), focused (bool),
    /// tabGroup (trimmed non-empty string).
    /// Resolves UNCACHED, like shouldFloatByRule and unlike the
    /// Restore predicates: the query carries ScreenId and Mode stamps, and the
    /// evaluator cache is keyed on windowId and rule revision alone, so a hit
    /// would silently discard both. See rules.cpp.
    QVariantMap scrollOpenRuleParams(const QString& windowId, const QString& screenId);

    /// Per-window tab-color rule slots — niri's `tab-indicator` WINDOW rule,
    /// which recolors only the matched window's own tab. Returned as a loose
    /// map with the key names the KWin effect reads
    /// (PhosphorProtocol::Service::ScrollTabKey), present only when the slot
    /// matched: "activeColor", "inactiveColor", "urgentColor" (all QString).
    /// These outrank the per-context colors, which outrank the config, which
    /// falls back to the theme — niri's resolution order.
    ///
    /// Resolves once per (window, rule revision, matchable window state)
    /// through a PRIVATE memo (see m_tabColorMemo) — not the shared evaluator
    /// cache, which cannot serve this query in either direction. Unlike
    /// scrollOpenRuleParams this runs per tab the effect queries
    /// (TilingService::scrollTabColors) and per registry record change (the
    /// per-window relay) rather than once per window open, so it is kept to
    /// a slot read with no screen or mode stamping.
    QVariantMap tabColorRuleParams(const QString& windowId);

    /// Per-window drop-indicator colors for @p windowId, keyed by the QML
    /// property names the overlay slot reads. Resolved once at DRAG START from
    /// the dragged window's rules — the only per-window slice of the drop
    /// indicator with a coherent referent, since exactly one window is dragged
    /// at a time. Unmemoized, unlike tabColorRuleParams: once per drag rather
    /// than per tab per effect query.
    QVariantMap dropIndicatorRuleParams(const QString& windowId);

    /// Drop the tab-color memo because the system color scheme flipped.
    ///
    /// Only that memo, and as a determinism belt: its key already carries the
    /// scheme token. The shared evaluator memo is kept on purpose (rules.cpp):
    /// its cached verdicts are open-time answers that stand until the rule
    /// revision moves, and clearing it mid-session would let an unstamped
    /// resolver seed it first.
    ///
    /// Wired by the daemon to ISettings::systemColorSchemeChanged.
    void invalidateRuleMemosForColorSchemeChange();

private:
    /// Extract the three tab-color slots from an already-resolved verdict.
    /// Shared by the memo-hit and memo-miss paths so both produce the same map.
    static QVariantMap tabColorsFromResolved(const PhosphorRules::ResolvedActions& resolved);

    /// tabColorRuleParams' PRIVATE memo, deliberately separate from the
    /// RuleEvaluator's shared one. Seeding the shared memo would poison it (its
    /// key excludes the admit filter, and this query is unstamped) and break
    /// the stamper-first ordering invariant; reading it would miss forever for
    /// every already-open window (four seeders run only at open, two on unfloat
    /// and restore, and a rules save bumps the revision), and this runs per tab per color
    /// query plus once per window per record change. It caches the extracted
    /// COLOR MAP: the three slots are all this path reads, and the map keeps
    /// this header free of the rules-engine include.
    ///
    /// Keyed by the rule revision, the window's whole registry record and the
    /// color-scheme token. The daemon re-drives this per window on every
    /// registry record change (the metadataChanged relay) and on a scheme flip,
    /// so a verdict follows every field the effect pushes (F699). isFocused and
    /// the live geometry are as fresh as the last push, which the effect sends
    /// on state, class, caption, desktop, activity and output edges, not on
    /// focus or every move.
    struct TabColorMemoEntry
    {
        quint64 revision = 0;
        PhosphorEngine::WindowMetadata metadata;
        QString colorScheme;
        QVariantMap colors;
    };
    QHash<QString, TabColorMemoEntry> m_tabColorMemo;

public:
    /// Stamp @p screenId and the placement mode that screen resolves to onto
    /// @p query. buildRuleQueryForWindow knows neither, and without them a rule
    /// pairing ScreenId or Mode with a window action never matches — a pairing
    /// the rules editor offers. An empty @p screenId stamps nothing. The mode
    /// comes from the WINDOW's own context (WindowContext::effectiveDesktop /
    /// effectiveActivity), so an open-time verdict agrees with the daemon's
    /// live float resolver for the same window. ONLY for resolvers that skip
    /// the evaluator cache: the memo is keyed on window id and rule revision
    /// alone, so a stamped query is discarded on a hit.
    void stampScreenAndMode(PhosphorRules::WindowQuery& query, const QString& windowId, const QString& screenId) const;
    void stampScreenAndModeAt(PhosphorRules::WindowQuery& query, const QString& screenId, int desktop,
                              const QString& activity) const;

    /// Stamp the screen-derived context fields onto @p query: ScreenId, the
    /// ActiveLayout resolved for that screen's CURRENT desktop and activity
    /// (the same id the windowless context cascade stamps and the daemon
    /// publishes to the KWin effect, so the leaf means one thing everywhere),
    /// and the screen shape (ScreenOrientation, ScreenWidth, ScreenHeight,
    /// ScreenAspectRatio), each shape field left unanswered while the
    /// screen's shape is unknown. An empty @p screenId stamps nothing. Called
    /// by every resolver that pins a screen, cached and uncached alike, so the
    /// shared evaluator memo is always seeded with every screen-derived field.
    void stampScreenContext(PhosphorRules::WindowQuery& query, const QString& screenId) const;

    /// Resolve the placement directive for a window from its matched window
    /// rules, for the open path, the Meta+F unfloat's rule tier and the
    /// Snap.snapToAppRule slot: the 1-based `SnapToZone` ordinals and/or zone
    /// names to snap into (both lists empty when no SnapToZone rule matches;
    /// multiple targets across the two lists request a zone span), the target
    /// monitor and the target desktop (unset when unrouted, and only ever a
    /// 1-based desktop). The desktop steers where the zones RESOLVE, so a
    /// combined SnapToZone + route rule lands in the right zone of the
    /// destination desktop; the moves themselves are the routing pass's
    /// (emitOpenRoutingIfMatched).
    ///
    /// On an open the monitor and desktop come from that open's routing pass,
    /// which this TAKES (m_openRoutePass): a declared RouteToWorkspace decides
    /// both, over any RouteToScreen or RouteToDesktop in the cascade. With no
    /// pass published (the unfloat, the snapToAppRule slot, a restore that is
    /// no first placement) they come from the rule's own RouteToScreen and
    /// RouteToDesktop actions, so a workspace route never steers a placement
    /// outside the open it routed. Consulted by the placement resolver the
    /// daemon injects into the SnapEngine (in-process, not via D-Bus). Builds a
    /// WindowQuery from the window registry metadata and pins it to
    /// @p screenId (the screen the window is on) so a `ScreenId`-constrained
    /// rule resolves, mirroring shouldFloatByRule.
    PhosphorSnapEngine::PlacementDirective placementZonesByRule(const QString& windowId, const QString& screenId);

    /// Drop @p windowId's cached rule verdict: the next resolve reads it fresh.
    void evictRuleVerdicts(const QString& windowId);

    /// The snap channel's open routing: resolve @p windowId's rules on
    /// @p screenId and run the routing pass (emitOpenRoutingIfMatched). Called
    /// from the snap open path for first placements only. Returns whether a
    /// route MATCHED.
    bool applyOpenDesktopRouting(const QString& windowId, const QString& screenId);

    /// The tiling channel's open routing. Runs the routing pass
    /// (emitOpenRoutingIfMatched) and resolves the monitor the window belongs
    /// on: a declared workspace's owner, or else a RouteToScreen target. When
    /// that is a DIFFERENT monitor running a tiling-family mode on the
    /// destination desktop, emits windowOutputMoveExpected and returns it so
    /// the caller hands the window to that screen's claiming engine. Returns
    /// an empty string when there is no engine-owned redirect (no rule, a
    /// snap/disabled target, the same screen, a parked workspace route): the
    /// caller then uses the spawn screen. Call it only for a first placement
    /// (isFirstTilingPlacement).
    ///
    /// @p directiveMatched, when non-null, is set true whenever a routing or
    /// placement directive owns the window's monitor, including
    /// already-on-target, target-not-connected and a parked workspace route,
    /// where the return stays empty, so the caller's reopen-claim veto applies
    /// the same precedence the snap facade does. The two answers are
    /// deliberately separate; overloading the empty return let the two
    /// channels drift apart. A desktop-only route sets neither.
    QString applyOpenRoutingForTiling(const QString& windowId, const QString& screenId,
                                      bool* directiveMatched = nullptr);

    /// The host placed the window by the rules when it opened, so no announce
    /// to a tiling engine routes it to the monitor or desktop of a rule.
    /// Without this, a window that opened outside the engines, for example in
    /// fullscreen, went back to the monitor of its rule when an engine took it
    /// for the first time, also after the user moved it. The engines never
    /// call this. Call it after the first metadata of the window. It holds
    /// until the window closes, and not after a restart of the runtime.
    /// It does not change SnapService::resolveWindowRestore(), which places
    /// and routes in one step.
    void endOpenRouting(const QString& windowId);
    bool isOpenRoutingEnded(const QString& windowId) const;

    /// Whether a rule names a monitor, a workspace or a zone for the window on
    /// @p screenId. It moves nothing. A workspace that the engine does not know
    /// counts too, because a host can have workspaces of its own.
    bool hasOpenDirective(const QString& windowId, const QString& screenId);

    /// Whether the tiling channel's announce of @p entry is the window's
    /// FIRST placement, the only kind its open routing runs for: a genuine
    /// open (focusEligible), or a re-announce of a window that no tiling engine
    /// holds in any context and the placement store has no record of (one that
    /// opened while the daemon was down or not yet ready). It is false after
    /// endOpenRouting(). Read it before the open's placement claim.
    bool isFirstTilingPlacement(const PhosphorProtocol::WindowOpenedEntry& entry) const;

    /// Whether an engine ever placed @p windowId: its own placement record
    /// carries at least one engine slot. The geometry-only record that every
    /// open and every daemon bring-up writes under the live uuid does not
    /// count, because it carries no slot. Both open channels read this to tell
    /// a re-drive of a window that opened before the daemon was ready (first
    /// placement) from one of a window that this daemon or an earlier one
    /// placed (not a first placement). Read it before the open's placement
    /// claim, which writes the record.
    bool wasPlacedByAnyEngine(const QString& windowId) const;

    /// Canonical key for daemon-local per-window shadow maps, and the canonical
    /// form sibling adaptors must agree on for per-window state. Window ids
    /// reach the daemon in both a raw compositor form and the registry's
    /// canonical form for the same window (a class-mutating app renames
    /// mid-life), so any map keyed on the caller-supplied id splits into two
    /// independent entries. Returns @p windowId unchanged when no registry is
    /// wired.
    QString shadowWindowId(const QString& windowId) const;

    /// A window of getWindowStatesForDesktop.
    struct OpenWindow
    {
        PhosphorProtocol::WindowStateEntry state;
        bool free = false; ///< No engine holds it
        bool isWaiting = false; ///< It is on a monitor that is off. The state has the ID of that monitor, and no zone.
    };
    /// The rows of getWindowStatesForDesktop, with one row for each window when
    /// @p desktop is 0, which is every desktop here. An empty @p screenId is
    /// every screen.
    QList<OpenWindow> openWindows(const QString& screenId, int desktop);
    /// Set a host callback that reports the authoritative screen ID (physical or virtual) for @p windowId.
    /// Return an empty string when the host cannot identify the window's screen. The tracker then falls back to
    /// frame-center geometry. Clear the resolver before the host destroys its backing state.
    void setWindowScreenResolver(std::move_only_function<QString(const QString& windowId) const> screenOf);
    /// A monitor that is off is no screen for the engine, but the windows of a host can stay on it. @p screenOf gives
    /// the ID of that monitor for a window, and an empty text for each other window. openWindows() then has these
    /// windows in each mode, and getWindowStatesForDesktop() has none of them. It changes no place. The tracker asks
    /// at each read. A host that changes the answer without a change of the screens emits waitingWindowsChanged(), and
    /// it removes the function before it ends.
    void setWaitingScreenResolver(std::function<QString(const QString& windowId)> screenOf);

    /// Borrowed window registry populated by setWindowMetadata. It can be null in minimal tests.
    PhosphorEngine::WindowRegistry* windowRegistry() const
    {
        return m_windowRegistry.data();
    }

    /// True when @p windowId has a parked evacuee entry or pending evacuee float waiting for arrival.
    bool hasPendingEvacuee(const QString& windowId) const;

    /// Canonical composite window id for a registered @p instanceId.
    QString canonicalWindowIdForInstance(const QString& instanceId) const;

    /// Live screen from frame geometry or engine tracking, falling back to reported metadata geometry.
    QString liveScreenOrMetadataScreenForWindow(const QString& windowId) const;

    /// True when @p windowId passes structural manageability, keep-above and user placement exclusion checks.
    bool isWindowEligibleForPlacement(const QString& windowId, const QString& screenId = QString(),
                                      bool exemptFullscreen = false, bool exemptKeepAbove = false);

    /// RouteToScreen on the snap open path, reached when nothing snapped the
    /// window: move it to the rule's monitor at the same relative spot, free.
    /// On a snapping target its open float goes with it; on a tiling target the
    /// target's engine gets it as an open (a genuine one only for @p reason
    /// Open), unless the routing pass also sent it to a desktop not in view
    /// there. Stands down when the open's routing pass routed it to a declared
    /// workspace, which decides the monitor itself. No-ops when the target is
    /// unset, the spawn screen, or not connected, or when the window has pushed
    /// no geometry yet. Returns true when a route or placement directive
    /// MATCHED, moved or not.
    /// @param isNewWindow No engine placed the window before this open. The
    ///        slots of its record then come from an older window, and a move to
    ///        a tiling target drops them.
    bool applyOpenScreenRouting(const QString& windowId, const QString& screenId,
                                PhosphorEngine::RestoreReason reason = PhosphorEngine::RestoreReason::Open,
                                bool isNewWindow = false);
    /// True when any routing rule (RouteToScreen, RouteToDesktop, or RouteToWorkspace)
    /// matches @p windowId on @p screenId, so overflow moves never override an explicit
    /// placement rule.
    bool isWindowRuleRouted(const QString& windowId, const QString& screenId);
    /// How a routed open reaches a tiling target's engine (TilingService wires it).
    void setRoutedOpenDispatcher(std::function<void(const PhosphorProtocol::WindowOpenedEntry&)> dispatcher);

    /// Drops the routing verdict published for @p windowId's current pass
    /// that no placement builder took (see m_openRoutePass).
    ///
    /// Not every open reaches a builder: a window that opens on a scrolling or
    /// tiling screen defers by mode, and a window carrying a cross-screen
    /// snapped record can report a snap without the zone builder ever running.
    /// Left standing, the record would reach SnapEngine::unfloatToZone through
    /// the same reader, and a Meta+F unfloat long afterwards would resolve
    /// against the desktop and monitor that open was routed to. Called at
    /// every exit of the snap open path. The open's latched verdict is kept.
    void clearOpenWorkspaceRoute(const QString& windowId);

    /// Re-publish the latched routing verdict of @p windowId's open for the
    /// pass about to run, without moving anything. For an open's
    /// continuation that resolves its placement again (the desktop-arrival
    /// re-drive), so its builder reads the destination the open was routed
    /// to rather than the rule's positional RouteToDesktop. A no-op when this
    /// daemon routed no open for the window.
    void republishOpenRoute(const QString& windowId);

    /// The screen @p windowId's open places it on, given the screen it
    /// spawned on: the landing screen on the owner monitor of the declared
    /// workspace its open was routed to (see workspaceLandingScreen), else
    /// @p screenId. The snap open chain resolves and claims on it.
    QString openRouteLandingScreen(const QString& windowId, const QString& screenId) const;

    /// Whether the snap channel's open path (SnapService::resolveWindowRestore) already ran its first-placement
    /// pass for @p windowId's open: the landing screen, the placement claim and the RouteToScreen tail. Held until
    /// the window closes. The snap open path reads it to tell a pending sweep that IS the window's first snap
    /// placement from one re-driving a window that pass already placed. The routing latch cannot answer this:
    /// the tiling channel latches it too, and a window whose tiling announce was flushed before the snap
    /// channel's sweep still needs the snap pass.
    bool hasSnapOpenPlacement(const QString& windowId) const;
    /// Record that the snap channel's first-placement pass ran for @p windowId's open (see hasSnapOpenPlacement).
    void markSnapOpenPlacement(const QString& windowId);

    /// The routing pass shared by the two open channels: send @p windowId to
    /// the workspace or desktop @p resolved names, ONCE per open. The first
    /// call for an open runs routeOpenByRules and latches its verdict until
    /// the window closes; every later call (the other channel, a re-announce)
    /// moves nothing and re-publishes the latched verdict.
    ///
    /// A RouteToWorkspace is tried first through the late-bound workspace
    /// resolver: a declared workspace decides the desktop and the monitor
    /// over a RouteToDesktop or RouteToScreen in the same cascade
    /// (route_precedence), and its move carries the output leg. An undeclared
    /// one, or none while workspaces are off (no resolver), falls through to
    /// RouteToDesktop, which emits windowWorkspaceMoveRequested with the
    /// desktop's id.
    ///
    /// Returns whether a route action that applies to this open MATCHED: a
    /// declared workspace (realized, parked, or refused for a sticky window)
    /// or a RouteToDesktop, even one whose target fails the guard. An inert or
    /// undeclared RouteToWorkspace with no RouteToDesktop beside it answers
    /// false.
    bool emitOpenRoutingIfMatched(const PhosphorRules::ResolvedActions& resolved, const QString& windowId);

    /**
     * @brief Drop unified WindowPlacement records for excluded appIds.
     *
     * Single `placementStore().removeIf(...)` over the unified store, dropping any
     * record whose appId matches one of @p patterns (via
     * PhosphorIdentity::WindowId::appIdMatches), across every engine's records — there
     * is no longer a per-engine pending-restore queue to walk. Marks
     * DirtyWindowPlacements when anything was removed so the next debounced save
     * persists the pruned store.
     *
     * Not on the bus: WindowTrackingAdaptor does not forward it, and every caller is
     * in-process.
     *
     * Called from two daemon-side sites:
     *   1. EngineRuntime::init's init-prologue priming call — runs once, synchronously,
     *      before the `rulesChanged` subscription connects, pruning what loadState
     *      just deserialized into the store.
     *   2. EngineRuntime::init's `refilterExcludeRules` lambda, fired on every
     *      `RuleStore::rulesChanged` whose post-filter placement-exclusion
     *      slice (Exclude ∪ ExcludePlacement) differs
     *      from the cached one (equality-guarded). Drives live rule edits into the prune.
     * The daemon derives @p patterns from the unified Rule store via
     * `PhosphorEngineRules::ExclusionRules::applicationExcludePatternsFrom`.
     *
     * Safe to call at any time. An empty @p patterns short-circuits.
     */
    void pruneExcludedPlacements(const QStringList& patterns);

    /// Emit reapplyWindowGeometriesRequested (the daemon's timer after geometry settles); not a D-Bus method.
    void requestReapplyWindowGeometries();

    /// Install the named-workspace open-routing resolver (the daemon's
    /// workspace wiring). Null while dynamic workspaces are off, which makes
    /// the RouteToWorkspace slot an inert no-op.
    ///
    /// Called with (entryId, name, windowId, moveOutput, ownerScreenOut).
    /// @p entryId is the rule's trimmed ActionParam::TargetWorkspaceId, empty
    /// when the rule carries none; @p name is its trimmed
    /// ActionParam::TargetWorkspaceName. The resolver routes to the declared
    /// entry carrying that id (under its CURRENT name, so a renamed workspace
    /// keeps its rules), and falls back to the entry named @p name only when
    /// no entry carries the id. @p moveOutput asks for the OUTPUT leg as well
    /// as the desktop one: true unless the same rule cascade carries a
    /// RouteToScreen. The last argument receives the workspace's owner screen
    /// so the placement builders resolve against the destination monitor.
    ///
    /// It answers the REALIZED desktop number the route landed the window on
    /// (> 0), 0 when no declared workspace matches (the positional
    /// RouteToDesktop applies instead), or < 0 when one is declared but
    /// momentarily unresolvable: the route is parked and re-issued once it
    /// resolves, and no positional stand-in applies (see
    /// WorkspaceController::WorkspaceRouteVerdict).
    void setWorkspaceRouteResolver(
        std::function<int(const QString&, const QString&, const QString&, bool, QString*)> resolver)
    {
        m_workspaceRouteResolver = std::move(resolver);
    }
    /// Per-output desktop switch hook backed by WorkspaceController's SetCurrent
    /// ledger. Returns true when the controller owns the screen and queued the switch.
    void setWorkspaceDesktopSwitcher(std::function<bool(const QString& screenId, const QString& desktopId)> switcher)
    {
        m_workspaceDesktopSwitcher = std::move(switcher);
    }

    /**
     * @brief The compositor's last reported per-output-virtual-desktops mode,
     * or nullopt when the effect has not reported yet.
     *
     * The replay half of WindowLifecycleRelay::perOutputDesktopsModeReported, which is change-gated
     * and so tells a late subscriber (the workspace wiring rebuilt by a runtime
     * re-enable) nothing at all. Not a D-Bus method.
     */
    std::optional<bool> perOutputDesktopsMode() const
    {
        return m_perOutputDesktopsMode;
    }

    /// Enable or disable engine-managed minimize-to-float and unminimize-to-unfloat policy.
    /// Negative timing values clamp to 0 ms. Disabling cancels all pending minimize timers. A window
    /// that the policy floats at that time floats until it is shown again.
    void setMinimizeFloatPolicy(bool enabled, int minimizeDebounceMs = 50, int unminimizeGraceMs = 0);

    /// Apply the policy to the minimized windows that have a place on @p screenIds now. The policy skips a window that
    /// is minimized while its desktop or activity is out of view, so call this when another one comes into view.
    void suspendMinimizedInView(const QStringList& screenIds);

    /// Whether the window floats in the context @p key of a tiling engine only because it was minimized there.
    bool isSuspendedPlace(const QString& windowId, const QString& engineId,
                          const PhosphorEngine::PlacementStateKey& key) const;

    /// Return true when the engine manages minimize-to-float and unminimize-to-unfloat transitions.
    bool minimizeFloatPolicyEnabled() const;

    /// Return the configured minimize debounce duration in milliseconds.
    int minimizeFloatDebounceMs() const;

    /// Return the configured unminimize grace duration in milliseconds.
    int unminimizeUnfloatGraceMs() const;

    /// Look up the validated pre-tile geometry for @p windowId on @p screenId and emit applyGeometryRequested.
    /// Return true when the engine emits a restore request.
    bool restoreValidatedPreTileGeometry(const QString& windowId, const QString& screenId);

    /// Save the places of the floats in view on @p screenIds that are on more
    /// than one desktop or activity, before a different one comes into view. A
    /// window has one frame for all of them.
    void recordFloatsInView(const QStringList& screenIds);
    /// Give the floats in view on @p screenIds their places back, where the
    /// frame is that of a tile or a zone of the desktop or activity that was
    /// in view before. A window that is minimized or fills the screen gets it
    /// when that ends. Snapping moves its own floats.
    void placeFloatsInView(const QStringList& screenIds);

    /// Resolve a compositor-reported screen ID (connector name, EDID ID or virtual screen ID) for @p windowId.
    QString resolveScreenIdForContext(const QString& screenId, const QString& windowId = QString()) const;

    /// Outcome of tiling-open eligibility checks against reported window metadata,
    /// current screen visibility, minimum-size thresholds, and exclusion rules.
    enum class TilingEligibilityVerdict {
        Eligible,
        OffContext,
        Ineligible,
    };

    /// Check tiling eligibility without comparing the window's registry desktop/activity against the screen's context.
    bool isWindowEligibleForTilingIgnoringContext(const QString& windowId, const QString& screenId);

    /// Classify a window open for tiling, distinguishing off-context windows from
    /// windows that are ineligible in the current or every context.
    TilingEligibilityVerdict tilingEligibilityForOpen(const QString& windowId, const QString& screenId = QString());

Q_SIGNALS:
    /**
     * @brief Ask the KWin effect to switch ONE screen's current virtual
     * desktop (effects->setCurrentDesktop(desktop, output)). KWin's own D-Bus
     * VirtualDesktopManager only carries the global current, so per-screen
     * switching (the workspace focus verbs and owner-wins snap-back) rides
     * this command. Emitted by the daemon's WorkspaceController relay.
     *
     * @p desktopId names the target by VirtualDesktop::id(), which a
     * concurrent renumber cannot re-point. @p purpose is a
     * PhosphorProtocol::ScreenDesktopSwitchPurpose: a user focus verb, or a
     * correction the effect carries out without its switch transition.
     */
    void setScreenDesktopRequested(const QString& screenId, const QString& desktopId, int purpose);

    void windowZoneChanged(const QString& windowId, const QString& zoneId);

    /// @p windowId no longer parked for @p outputUuid (empty: one output no settle row read so far carried as S0).
    void parkDropped(const QString& windowId, const QString& outputUuid);
    /// @p windowId seated back on @p outputUuid; its parkDropped follows unless a context stays parked there (F1147).
    void parkReseated(const QString& windowId, const QString& outputUuid);

    /**
     * @brief A window's floating state changed from what was last broadcast.
     *
     * Emitted only through relayWindowFloatingChanged: snap's own float
     * changes and its float cleared by a snap (relayed), syncWindowFloating,
     * setWindowFloatingForScreen, a screen leave that dropped a float bit, an
     * evacuee re-seat, and the daemon's tiling batch sync. The KWin effect
     * keeps its floating cache from it.
     *
     * @param windowId The id the caller passed (the dedup keys on the canonical id)
     * @param isFloating The new floating state
     * @param screenId The screen the change was resolved on
     */
    void windowFloatingChanged(const QString& windowId, bool isFloating, const QString& screenId);

    /**
     * @brief Unified window state change stream
     * @param windowId Window whose state changed
     * @param state PhosphorProtocol::WindowStateEntry with windowId, zoneId, screenId,
     *        isFloating, changeType, zoneIds (multi-zone spans), isSticky;
     *        changeType: "snapped", "unsnapped", "floated", "unfloated", "screen_changed",
     *        "opened", "desktop_changed", "closed". "opened" and "desktop_changed" are for a free
     *        window only: an application window that no engine holds, which has no zone and does not
     *        float. "closed" is for each window that getWindowStatesForDesktop can have, so also
     *        for a dialog that an engine held.
     *        "desktop_changed" also tells of a change of its activity. A window that stops to be an
     *        application window, such as one that leaves the taskbar, tells "closed", and "opened"
     *        when it is one again. A floating window tells these two for the taskbar only, with
     *        isFloating set. The "closed" of a window that is gone comes at once and has no
     *        screenId, also for a window that an engine released first. All the others come after
     *        the engines have settled.
     *        "screen_changed" sets isFloating for a floating window, false for an unsnapped one. For a
     *        float that no engine has a screen for, it comes at once with the frame, and has no
     *        screenId when the frame is on no screen.
     *        isSticky is query-only and always false here, and zoneIds is filled
     *        only on "snapped" entries; a subscriber needing either asks getWindowState.
     */
    void windowStateChanged(const QString& windowId, const PhosphorProtocol::WindowStateEntry& state);

    /**
     * @brief Pending window restores became available. Emitted at most once per
     * session, once the placement store held a record at load or at a layout
     * change AND panel geometry has been received. The KWin effect answers with
     * resolveWindowRestore() for every visible window it has not tracked yet,
     * which closes the startup race of windows appearing before the layout.
     */
    void pendingRestoresAvailable();

    /**
     * @brief Request that the KWin effect re-apply window geometries from zone positions
     *
     * Emitted after every work-area settle, resolution or virtual-screen change
     * so the effect fetches getUpdatedWindowGeometries and moves snapped windows to
     * match the current zone rects. Fixes windows that were shifted by Plasma or by
     * an earlier wrong geometry update.
     */
    void reapplyWindowGeometriesRequested();
    /**
     * @brief Push updated zone geometries for snapped windows after a layout or geometry change
     *
     * Emitted alongside reapplyWindowGeometriesRequested when getUpdatedWindowGeometries()
     * returns a non-empty list. Compositors that subscribe to this signal apply the pushed
     * geometries directly without pulling getUpdatedWindowGeometries().
     */
    void updatedWindowGeometriesReady(const PhosphorProtocol::WindowGeometryList& geometries);

    /**
     * @brief Navigation feedback signal for UI/audio feedback
     * @param success Whether the navigation succeeded
     * @param action Action attempted (e.g., "move", "focus", "push", "restore", "float")
     * @param reason Failure reason if !success (e.g., "no_adjacent_zone", "no_empty_zone", "not_snapped")
     * @param sourceZoneId Source zone ID for OSD highlighting
     * @param targetZoneId Target zone ID for OSD highlighting
     * @param screenId Screen ID where navigation occurred (for OSD placement)
     */
    void navigationFeedback(bool success, const QString& action, const QString& reason, const QString& sourceZoneId,
                            const QString& targetZoneId, const QString& screenId);

    // Navigation signals (daemon → effect)
    /**
     * @brief Request KWin effect to collect unsnapped windows and snap them all
     * @param screenId Screen to operate on
     */
    void snapAllWindowsRequested(const QString& screenId);

    /**
     * @brief Request to move a specific window to a zone (e.g. from Snap Assist selection)
     * @param windowId Window identifier to move
     * @param zoneId Target zone UUID
     * @param x, y, width, height PhosphorZones::Zone geometry
     */
    void moveSpecificWindowToZoneRequested(const QString& windowId, const QString& zoneId, int x, int y, int width,
                                           int height);

    /**
     * @brief Daemon requests KWin to apply geometry (daemon-driven flow)
     * @param windowId Window to apply geometry to
     * @param x, y, width, height Target frame
     * @param zoneId Zone already committed daemon-side (empty for a free placement)
     * @param screenId Screen for OSD placement
     * @param sizeOnly When true, only width/height are meaningful: a drag-out keeps the window's
     *        top-left, the open path keeps its center and clamps it to the screen
     * @param purpose PhosphorProtocol::PlacementPurpose: a user verb, or a re-statement that keeps maximize
     */
    void applyGeometryRequested(const QString& windowId, int x, int y, int width, int height, const QString& zoneId,
                                const QString& screenId, bool sizeOnly, int purpose);

    /**
     * @brief Daemon requests KWin to activate (focus) a window
     * @param windowId Window to activate
     * @note Sent for the snap engine's focus, cycle and layer-switch verbs and its "Focus new windows"
     *       activation after a restore, the cross-mode focus crossing, and the shell's activateWindow verb.
     *       The daemon resolves the target; the effect calls KWin::effects->activateWindow().
     */
    void activateWindowRequested(const QString& windowId);

    /// The compositor reported @p windowId active (windowActivated). The
    /// workspace controller records it per desktop, so the end of an own
    /// workspace can focus the window last active on the origin.
    void activeWindowChanged(const QString& windowId);

    /// Every compositor move of @p windowId to another desktop or output, as
    /// ONE step: the desktop leg (named by @p desktopId, VirtualDesktop::id(),
    /// when it is non-empty, else by the 1-based number @p desktop) and the
    /// output leg (@p targetScreenId; empty keeps the window's output). The
    /// effect judges the arrival's visibility and the focus hand-off on the
    /// destination output, and a target desktop not in view parks the window
    /// for its placement on arrival. It is sent for the desktop shortcut, a
    /// RouteToDesktop rule, an engine's cross-desktop crossing, the shell's
    /// moveWindowToDesktop and the dynamic-workspaces verbs.
    ///
    /// The daemon resolves the id when it decides the move, and the effect
    /// moves by the id. A desktop can go, and the desktops after it
    /// renumber, before the effect applies the move. The number then names
    /// another desktop. Dynamic workspaces remove an empty desktop on their
    /// own, and they also renumber alongside their own moves: the move fills
    /// the destination workspace, a filled workspace makes the reconciler cut
    /// a new trailing empty, and that renumber can land before the effect
    /// applies a number. Observed live: a route to a workspace at position 2
    /// landed the window on the desktop that had just taken position 2. The
    /// number is only the fallback for a desktop with no id (no desktop
    /// manager, or a number past the list).
    void windowWorkspaceMoveRequested(const QString& windowId, const QString& desktopId, int desktop,
                                      const QString& targetScreenId);

    /// Emitted when an overflow move relocates a window without switching the
    /// user's view (desktop move with followWindow off, or screen move), so
    /// EngineRuntime can show a "Moved to ..." OSD on @p sourceScreenId.
    void overflowMoveOsdRequested(const QString& sourceScreenId, const QString& targetScreenId, int targetDesktop,
                                  bool isDesktopMove);
    /// The placement engines started (@p held true) or stopped holding the
    /// place and the maximize of @p windowId for its own workspace. A hold
    /// starts just before the window's move to its own workspace, and the
    /// strip there gives the window its maximize again. So the compositor can
    /// let the window keep its maximize through the move, where it would
    /// otherwise hand the maximize back when the window leaves the desktop in
    /// view and take it again on arrival, a visible un-maximize between the
    /// two.
    void ownWorkspaceHoldChanged(const QString& windowId, bool held);

    /// A tracked window's app id or title changed (or the window was just
    /// registered). The Phosphor shell relabels its map cell from this
    /// rather than polling getWindowMetadata.
    void windowMetadataChanged(const QString& windowId, const QString& appId, const QString& title);

    /// A tracked window started (@p urgent true) or stopped demanding
    /// attention, or closed while urgent (reported as false). Emitted once
    /// per edge, never for a push that repeats the current state.
    void windowUrgencyChanged(const QString& windowId, bool urgent);

    /// The host has another answer for setWaitingScreenResolver(). The host emits this.
    void waitingWindowsChanged();

    /// Daemon-initiated cross-output move: the daemon is moving @p windowId onto
    /// @p targetScreenId. Its placement follows on the same connection (an
    /// engine's move, open-time routing) or already ran (a cross-mode move).
    /// The window's resulting outputChanged is expected; the effect updates
    /// bookkeeping and decoration only, without re-issuing windowClosed /
    /// windowOpened. User-drag cross-output moves carry no marker.
    ///
    /// @p sourceScreenId names the screen the window is leaving, for the arm
    /// sites that know it authoritatively before the placement runs. It is
    /// empty for an engine relay, armed before the engine re-keys the window,
    /// where the compositor's own notified-screen record is still the pre-move
    /// screen and serves as the source. Open-time routing passes the spawn
    /// screen. Sites that arm AFTER placing the window must pass the
    /// source explicitly — by then the tile requests have already re-pointed
    /// the compositor's record at the destination.
    void windowOutputMoveExpected(const QString& windowId, const QString& targetScreenId,
                                  const QString& sourceScreenId);

    /**
     * @brief Daemon requests KWin to apply geometries for a batch of windows
     * @param geometries One entry per window: a non-empty screenId is the zone's screen (a snap placement), an
     *        EMPTY one a float or restore entry (the effect clears the snapped mark and skips a minimized window)
     * @param action "rotate", "resnap", "restate" or "vs_reconfigure": it picks the effect's animation profile,
     *        and only "resnap" offers Snap Assist afterwards
     * @note Daemon handles windowSnapped bookkeeping internally before emitting.
     *       Effect just applies geometry with stagger — no windowsSnappedBatch callback.
     */
    void applyGeometriesBatch(const PhosphorProtocol::WindowGeometryList& geometries, const QString& action);

    /// Reserved signal that the daemon does not emit. Kept because shipped
    /// compositor bridges subscribe to it through IPlacementTransport.
    void raiseWindowsRequested(const QStringList& windowIds);
    /// A user verb on @p windowId the daemon places no geometry for: KWin ends its own fullscreen in place.
    void fullscreenHandBackRequested(const QString& windowId);
    /// getPendingRestoreGeometries may answer differently now: a layout assigned, a desktop or activity switch, a
    /// context disabled, an output added, removed or moved. One emission per burst, a short debounce (F625).
    void pendingRestoresChanged();

    // toggleFloatForWindow moved to SnapService.

public Q_SLOTS:
    /**
     * @brief Set a window's floating state explicitly (directional, not toggle).
     *
     * Routes by the (validated/recovered) screen's mode to a DEST engine, with
     * the other engine as SOURCE (autotile or scrolling adopt via the
     * cross-engine handoff; snap is handled locally). A window the destination
     * does not yet track goes through the cross-engine handoff contract first:
     * floats adopt unconditionally (releasing a tracked source); an unfloat
     * whose float bit lives in the source is adopted by a tiling destination
     * (tiling the arrival) or, for a snap destination, released from the source
     * with a not-floating broadcast. The suspension-float classification is
     * stamped before routing. Used by minimize/unminimize, drag-to-float, the
     * monocle unmaximize and the shell placement map; a tiling engine answers it passively.
     * An external caller, a bus caller other than the compositor bridge, is held to setWindowFloating's gate, and
     * refused (logged) unless it names the screen the window is on (F1108, F1123).
     *
     * Without an external caller, @p floating false says that a minimize ended. It never ends a float of the user. The
     * user ends a float through setWindowFloating or a float toggle.
     *
     * @param externalCaller The external caller's name, for that gate and its log lines. Empty for a trusted
     *        caller: the daemon itself, or the compositor bridge. The binding that serves the call decides.
     */
    void setWindowFloatingForScreen(const QString& windowId, const QString& screenId, bool floating,
                                    const QString& externalCaller = QString());

public:
    /// @p engine gave the window a place in @p key. When the window floats
    /// there only because it is minimized, that float ends with the others.
    /// @p isSuspended says that the engine made this float for the minimize,
    /// also when the window floats nowhere else. In-process only.
    void noteCopiedSuspension(const QString& windowId, PhosphorEngine::IPlacementEngine* engine,
                              const PhosphorEngine::PlacementStateKey& key, bool isSuspended);
    /// Move the contexts of the minimized windows with their desktops. In-process only.
    void remapSuspendedPlaces(const PhosphorEngine::DesktopRemap& remap);
    /// The same places follow a screen that gets a new id.
    void renameSuspendedPlaces(const QString& oldId, const QString& newId);
    /// The same places of @p engine follow a state that gets another context.
    void moveSuspendedPlaces(const PhosphorEngine::PlacementEngineBase* engine,
                             const PhosphorEngine::PlacementStateKey& oldKey,
                             const PhosphorEngine::PlacementStateKey& newKey);
    /// The windows of these places that float in the copy at @p newKey get a place there too.
    void copySuspendedPlaces(PhosphorEngine::PlacementEngineBase* engine, const PhosphorEngine::PlacementStateKey& key,
                             const PhosphorEngine::PlacementStateKey& newKey);

    // In-process only, like the pruneExcludedPlacements block above.
    /**
     * @brief Single broadcast chokepoint for engine-relayed float changes.
     *
     * Updates m_broadcastFloating and emits windowFloatingChanged, deduped
     * against the last value actually broadcast. Engine signal relays MUST
     * route through this (never signal-to-signal into windowFloatingChanged,
     * never a bare Q_EMIT): a direct emission leaves m_broadcastFloating
     * stale, and the syncWindowFloating gate then suppresses the next genuine
     * change on the engine-sync channel (e.g. a cross-mode handoff's
     * float-cleared sync after a snap-side float). Returns whether a
     * broadcast was actually emitted, so syncWindowFloating (which delegates
     * its gate here) can ride its extra side emissions on the same edge.
     */
    bool relayWindowFloatingChanged(const QString& windowId, bool floating, const QString& screenId);
    /**
     * @brief Apply the remembered float-back geometry for a window a tiling
     * engine (autotile or scrolling) floated on a user float.
     * Resolves via WindowTrackingService::validatedUnmanagedGeometry and emits
     * applyGeometryRequested when a rect is found. The stored geometry is not
     * consumed. One screen's float-back is consumed by the drag-out size
     * restores, the Restore shortcut and a batch's RestoreSentinel entry.
     * @return true if geometry was applied, false when no valid float-back resolves for @p screenId
     */
    bool applyGeometryForFloat(const QString& windowId, const QString& screenId);

    /**
     * @brief Emit moveSpecificWindowToZoneRequested — called when user selects from Snap Assist.
     * Takes a `QRect` payload; not D-Bus marshallable without a typeName annotation, so
     * keeping it off the wire entirely is the only safe shape.
     */
    void requestMoveSpecificWindowToZone(const QString& windowId, const QString& zoneId, const QRect& geometry);

private Q_SLOTS:
    /**
     * @brief Orchestrate a cross-MODE directional move handoff.
     *
     * Wired to every engine's crossModeMoveRequested. The source engine (the
     * signal sender) reached a context boundary whose target is a different
     * tiling mode and deferred here. This resolves the target mode at the
     * destination context, relinquishes the window from the source engine
     * (handoffRelease + source reflow for an autotile source), and hands it to
     * the target engine (handoffReceive): autotile inserts it per the
     * insertion-order setting; snap snaps it into the entry zone of the layout
     * it lands on. A cross-desktop crossing then asks the compositor to move the
     * real window to @p targetDesktop, where a tiling engine places it once
     * that desktop is shown.
     */
    void handleCrossModeMove(const QString& windowId, const QString& targetScreenId, int targetDesktop,
                             const QString& direction);

    /// Handles PlacementEngineBase::overflowMoveRequested from the autotile or
    /// snap engine: issues the compositor move legs, switches desktop and focuses
    /// when @p followWindow is true for a desktop move, or emits
    /// overflowMoveOsdRequested otherwise.
    void handleOverflowMove(const QString& windowId, const QString& sourceScreenId, const QString& targetScreenId,
                            int targetDesktop, bool isDesktopMove, bool followWindow);

private:
    /// How a move reaches the compositor from crossModeMoveImpl.
    /// Default-constructed for an engine's own crossing, which sends a plain
    /// desktop move; the workspace verb fills it in.
    struct WorkspaceMoveWire
    {
        /// The move is a dynamic-workspaces verb, which carries the
        /// destination desktop's id and output so the effect judges the
        /// arrival there.
        bool workspaceVerb = false;
        /// The destination desktop's stable id; empty names it by number.
        QString desktopId;
        /// The verb moves the window to the target screen's monitor.
        bool moveOutput = false;
        /// The window is the one the user's verb is about. False for a
        /// collateral rider or a daemon re-route, which keeps its own
        /// fullscreen: this gates only the fullscreen hand-back.
        bool subjectOfVerb = true;
        /// The screen the source engine holds the window on, as the verb
        /// resolved it by membership (a background desktop's holder
        /// included). Empty lets crossModeMoveImpl ask the source engine,
        /// whose reverse map can answer nothing for a window held only on a
        /// desktop no screen shows (C33).
        QString sourceScreenId;
        /// The desktop to re-home the window on when the target refuses it:
        /// the background desktop the source holds it on, or 0 for the
        /// desktop its screen shows.
        int sourceDesktop = 0;
        /// The move takes the window to its own workspace
        /// (moveWindowToOwnWorkspace), so the window keeps its own state
        /// there: a snapping destination takes it with no zone, and a tiling
        /// one maximizes it to the edges when it left maximized.
        bool ownWorkspaceTrip = false;
    };

    /// What one open's routing pass decided (see m_openRoutes).
    struct OpenRouteVerdict
    {
        /// A route action that applies to this open matched (the answer
        /// emitOpenRoutingIfMatched returns).
        bool matched = false;
        /// A declared workspace decided the route, realized, parked or
        /// refused for a sticky window: it owns both the desktop and the
        /// monitor, so neither a RouteToDesktop nor a RouteToScreen in the
        /// cascade steers this open.
        bool workspaceDeclared = false;
        /// The desktop the pass sent the window to (> 0): the realized
        /// workspace's, or the RouteToDesktop number it emitted. 0 when none.
        /// In the numbering of the pass. A latched verdict is read through
        /// liveOpenRoute, which renumbers it from desktopId.
        int desktop = 0;
        /// The stable id of @p desktop when the pass ran, empty when none or
        /// without a desktop manager. A desktop removed later renumbers the
        /// ones after it, and the verdict follows its desktop by this id.
        QString desktopId;
        /// The realized workspace's owner monitor (physical id); empty when
        /// no workspace route moved the window or its ownership was unsettled.
        QString screen;
    };

    /// The body of emitOpenRoutingIfMatched's first pass for an open: emit
    /// the moves @p resolved names for @p windowId and answer what was
    /// decided.
    OpenRouteVerdict routeOpenByRules(const PhosphorRules::ResolvedActions& resolved, const QString& windowId);
    /// Returns @p verdict with its desktop in the current numbering. A
    /// desktop with a lower number can be removed after the verdict latched.
    /// The desktop is found again by its id. A desktop removed since answers
    /// 0 (no route), because KWin moved the window to the desktop that took
    /// its place.
    OpenRouteVerdict liveOpenRoute(OpenRouteVerdict verdict) const;

    /// The mode a (screen, desktop, activity) context RUNS (the injected
    /// context-mode resolver, the feature switches and the disabled gate
    /// included), falling back to the configured mode when none is injected.
    PhosphorZones::AssignmentEntry::Mode runningModeFor(const QString& screenId, int desktop,
                                                        const QString& activity) const;
    QString runningModeIdFor(const QString& screenId, int desktop, const QString& activity) const;

    /// The screen a workspace move or route lands @p windowId on, given the
    /// workspace's owner monitor (a PHYSICAL id from the workspace map): the
    /// window's own @p currentScreenId when it is a sub-screen of that
    /// monitor, else the owner's sub-screen under the window's frame center
    /// carried onto it, else its first sub-screen, else the owner id itself
    /// (split_target). Engines key a split monitor by its virtual screens.
    QString workspaceLandingScreen(const QString& windowId, const QString& currentScreenId,
                                   const QString& ownerScreenId) const;

    /**
     * @brief Body of handleCrossModeMove with the source engine explicit.
     *
     * The slot recovers its source from sender(), which is only valid inside
     * a signal dispatch: the swap handler's no-partner degrade calls this
     * directly with the engine it already holds, so the degrade keeps working
     * from any invocation context (tests, invokeMethod), not just a nested
     * slot call where sender() happens to survive.
     *
     * @p allowSameEngine lets the workspace verb move a window within one
     * engine: a same-engine cross-desktop move onto a tiling (autotile or
     * scrolling) target takes the reactive branch (release, then the
     * desktop-return catch-scan adopts it), and onto a snap target the
     * handoff re-keys it without a release (guardedHandoff skips the release
     * when source and destination are one engine). @p wire carries how the
     * compositor legs are sent.
     */
    void crossModeMoveImpl(PhosphorEngine::PlacementEngineBase* sourceEngine, const QString& windowId,
                           const QString& targetScreenId, int targetDesktop, const QString& direction,
                           bool allowSameEngine, const WorkspaceMoveWire& wire);

    /// The body of moveWindowToWorkspaceVerb and moveWindowToOwnWorkspace.
    /// @p ownWorkspaceTrip goes into WorkspaceMoveWire::ownWorkspaceTrip.
    void moveWindowToWorkspaceImpl(const QString& rawWindowId, const QString& targetScreenId, int targetDesktop,
                                   const QString& targetDesktopId, const QString& direction, bool moveOutput,
                                   bool subjectOfVerb, bool ownWorkspaceTrip);

    /// Send the compositor legs of a move as one windowWorkspaceMoveRequested:
    /// @p desktop (> 0) or @p desktopId for the desktop leg, @p outputScreenId
    /// (non-empty) for the output leg. An empty @p desktopId is resolved from
    /// @p desktop here, in the numbering of the caller.
    void emitMoveLegs(const QString& windowId, int desktop, const QString& desktopId, const QString& outputScreenId);
    /// Ask the compositor to move @p windowId to desktop @p desktop (1-based)
    /// on the output it is on. The desktop goes out by the id it has NOW, in
    /// the numbering the caller decided in, so a renumber before the effect
    /// applies the move cannot send the window to the desktop that took the
    /// number (windowWorkspaceMoveRequested).
    void requestDesktopMove(const QString& windowId, int desktop);

public:
    /**
     * @brief Dynamic-workspaces move verb: relocate a window to a target
     * (screen, desktop). Not a D-Bus method.
     *
     * A window an engine places (tiled, or snapped into a zone) goes through
     * the SAME handoff machinery the cross-mode directional moves use
     * (crossModeMoveImpl, same-engine moves allowed), and onto a snap
     * destination keeps its zone's ordinal in the destination layout when its
     * source is snapping too. A window no engine places (untracked, a user
     * float, a free window on a snapping screen) gets no handoff: it moves
     * the way KWin's own desktop move would move it, so it stays floating or
     * free where it lands, and the engines follow the compositor's report.
     * Either way the compositor legs ride ONE windowWorkspaceMoveRequested.
     *
     * Refused, with nothing moved: a sticky (on-all-desktops) window, which
     * the effect would not move and which is already on every workspace; the
     * window an interactive drag is moving (the drop decides where it goes);
     * and a window its engine already holds on the destination screen and
     * desktop, which a release would strand with nothing to re-adopt it.
     *
     * @p rawWindowId may be a bare compositor instance id (the controller's
     * census is keyed that way); it is canonicalized to the composite id
     * every consumer is keyed on before anything else happens.
     *
     * @p targetScreenId is the workspace's owner monitor (a physical id, or
     * empty while ownership is unsettled). With @p moveOutput the window
     * moves there, onto the sub-screen workspaceLandingScreen picks for a
     * split monitor; an empty id falls back to the window's own screen. With
     * @p moveOutput false the window keeps its monitor and @p targetScreenId
     * is not read: the destination context of the handoff is the window's
     * own screen. @p targetDesktopId, when non-empty, names the destination
     * desktop on the wire instead of the number @p targetDesktop.
     * @p subjectOfVerb false marks a collateral rider or a daemon re-route,
     * whose own fullscreen the move leaves alone.
     */
    void moveWindowToWorkspaceVerb(const QString& rawWindowId, const QString& targetScreenId, int targetDesktop,
                                   const QString& targetDesktopId, const QString& direction, bool moveOutput = true,
                                   bool subjectOfVerb = true);
    /**
     * @brief The workspace controller's move of a window to its own
     * workspace (WorkspaceController, the own-workspace option), or back onto
     * it after the window left it.
     *
     * The same move as moveWindowToWorkspaceVerb with @p subjectOfVerb false,
     * so the window keeps its fullscreen.
     * The window also keeps its maximize: the engine that runs the own
     * workspace takes it as it is. A snapping destination takes it with no
     * zone, so its frame stays KWin's. A tiling destination of another
     * engine takes it maximized to the edges when its source engine had it
     * maximized (AutotileEngine::maximizeToEdgesOnArrival,
     * ScrollEngine::maximizeToEdgesOnArrival). A tiling destination also
     * takes a window that no engine has adopted yet maximized to the edges
     * when the compositor has it maximized: a window that maps maximized.
     * The source engine's own hold
     * (holdForOwnWorkspace) keeps it when that engine runs the destination.
     * Every other move drops a maximize kept for an arrival that did not
     * come (dropMaximizeOnArrival).
     */
    void moveWindowToOwnWorkspace(const QString& rawWindowId, const QString& targetScreenId, int targetDesktop,
                                  const QString& targetDesktopId, const QString& direction, bool moveOutput);
    /**
     * @brief The scroll half of move-workspace-to-monitor (ws_to_monitor).
     *
     * The verb keeps the workspace's desktop and moves its windows to the
     * owner monitor one by one, each through moveWindowToWorkspaceVerb, so a
     * scrolling strip would arrive as one column per window. This records
     * each source strip for the strip it lands on
     * (ScrollEngine::stashStripForOutputMove), so the arrivals rebuild it.
     * The riders are grouped by the strip the scroll engine holds them on
     * and the strip workspaceLandingScreen sends them to, exactly as the
     * verb will, and a group is recorded only when @p targetDesktop runs
     * scrolling on its landing strip. Sticky windows and the window being
     * dragged are left out, as the verb refuses them.
     *
     * Call it with the riders BEFORE the first moveWindowToWorkspaceVerb for
     * them: the verb releases each window synchronously, and the record
     * reads the live strip. @p rawWindowIds may be bare instance ids, like
     * the verb's.
     */
    void stashScrollStripsForWorkspaceMove(const QStringList& rawWindowIds, const QString& targetScreenId,
                                           int targetDesktop);
    /**
     * @brief The scroll half of move-column-to-workspace.
     *
     * Records the column @p windowIds form on the strip @p stripScreenId for
     * @p targetDesktop (ScrollEngine::stashColumnForDesktopMove), leaving out
     * every window moveWindowToWorkspaceVerb refuses (sticky, or the window
     * being dragged), so the record names only windows that arrive. The
     * caller checks that @p targetDesktop runs scrolling on the strip.
     *
     * Call it BEFORE the first moveWindowToWorkspaceVerb for the column, as
     * for stashScrollStripsForWorkspaceMove. Returns whether a column was
     * recorded.
     */
    bool stashScrollColumnForWorkspaceMove(const QString& stripScreenId, const QStringList& windowIds,
                                           int targetDesktop);

private:
    /// Apply a size an engine asks to restore on a reopen (sizeRestoreRequested),
    /// when @p mode's floated-restore policy allows it: the same setting and
    /// RestorePosition rules that decide the move back to the old position.
    void relaySizeRestore(PhosphorZones::AssignmentEntry::Mode mode, const QString& windowId, const QSize& size,
                          const QString& screenId);
    /// Whether @p windowId is maximized (also on one axis) or fullscreen now,
    /// which declines an engine's restore of its free spot or free size
    /// (@p what names the restore in the log).
    bool fillsOutputForRestore(const QString& windowId, const char* what) const;
    /// Whether moveWindowToWorkspaceVerb refuses @p windowId (a canonical id) outright: a sticky window or the
    /// window being dragged. The scroll stash helpers apply the same gate, so a record names only windows that move.
    bool refusesWorkspaceMove(const QString& windowId) const;
    /**
     * @brief The engine owning @p mode, or null when that engine is absent.
     *
     * Single mode→engine mapping for the three cross-mode handlers, so a
     * fourth mode (or engine) is added in one place.
     */
    PhosphorEngine::PlacementEngineBase* engineForMode(PhosphorZones::AssignmentEntry::Mode mode) const;
    PhosphorEngine::PlacementEngineBase* engineForModeId(const QString& modeId) const;
    QList<PhosphorEngine::PlacementEngineBase*> registeredEngines() const;

private Q_SLOTS:

    /**
     * @brief Orchestrate a cross-MODE directional swap handoff (two-way).
     *
     * Wired to every engine's crossModeSwapRequested. Resolves the swap partner —
     * the target surface's entry-edge window facing the source in @p direction
     * (autotile: the edge tile; snap: the entry zone's occupant). With no partner
     * the entry slot is empty, so it degrades to a plain cross-mode move. With a
     * partner it captures both landing slots, relinquishes both windows from their
     * engines, and re-places them swapped: the focused window takes the partner's
     * slot on the target, the partner takes the focused window's vacated slot on
     * the source. Emits windowOutputMoveExpected for each window that crosses
     * outputs so the effect doesn't tear the placements down.
     */
    void handleCrossModeSwap(const QString& windowId, const QString& targetScreenId, int targetDesktop,
                             const QString& direction);

    /**
     * @brief Orchestrate a cross-MODE directional FOCUS crossing.
     *
     * Wired to every engine's crossModeFocusRequested (each
     * probes its own same-mode neighbor first and defers here only for a
     * different-mode one). Resolves the target
     * mode at the destination context, asks that engine for its entry-edge
     * window facing the source in @p direction (autotile:
     * entryWindowForCrossing; scroll: focusEntryForCrossing; snap: the entry
     * zone's occupant), and activates it. No window travels and no engine state is touched — the compositor's
     * focus report updates each engine naturally.
     *
     * @p handled (nullable) is set true only when an activation was actually
     * issued. The connection is DirectConnection, so the emitting engine
     * reads the verdict on return and reports no_target for an empty entry
     * edge instead of announcing a crossing that never happened.
     */
    void handleCrossModeFocus(const QString& targetScreenId, const QString& direction, bool* handled);

    /// Active layout changed: prune and relay unless mid-removal, then restore. With @p isReload the layout is the one
    /// from before, read from its file again.
    void onLayoutChanged(bool isReload);

    /**
     * @brief Panel geometry became known (PhosphorScreens::ScreenManager).
     * Emits pendingRestoresAvailable when the placement store held records at
     * load and the signal has not been emitted yet this session.
     */
    void onPanelGeometryReady();

public:
    void forgetClosedFullscreenHold(const QString& windowId); ///< the scroll engine's closed-mid-hold memory is spent
    /// Resolve a resnap filter (empty / physical / virtual screen id) into
    /// the concrete list of snap-mode screens the resnap should touch.
    /// Keeps only the screens snapping runs on (the shared ScreenModeRouter) whose
    /// context is not disabled, and none when snapping is switched off. SnapService's
    /// resnapCurrentAssignments, reapplySnapZones, layOutAfterTiling and
    /// resnapForVirtualScreenReconfigure call it.
    QStringList resolveSnapModeScreensForResnap(const QString& screenFilter) const;

    /// The screen id for a snap: the caller's (the effect, or SnapService's gate),
    /// else detectScreenForZone, else the cursor's then the focused window's last
    /// reported screen (the raw members, not the engine-probing accessors).
    QString resolveScreenForSnap(const QString& callerScreen, const QString& zoneId) const;
    /// The effective screen a bus caller's @p reported names: a connector name
    /// maps to its id, a known effective id or another spelling of one maps to
    /// it, and a split monitor's physical id maps to the virtual screen
    /// @p windowId's frame is in, else the cursor's, else its first. Empty for a
    /// screen the daemon does not know; @p reported as is without a ScreenManager.
    /// @p guessed, when given, is set to whether the answer is one of those two
    /// fallbacks for a split monitor's physical id (no frame picked the virtual
    /// screen), and to false for every other answer.
    QString resolveBusScreen(const QString& reported, const QString& windowId = QString(),
                             bool* guessed = nullptr) const;
    int desktopCount() const; ///< virtual desktops, 0 without a VirtualDesktopManager
    /// The effective screen that the host screen resolver reports for @p windowId. When absent, it falls back to
    /// screenOfStripPlace, then the frame center, then engine tracking.
    QString liveScreenForWindow(const QString& windowId) const;
    /// The screen of the strip whose column, also a minimized one, gave @p windowId its frame. The frame itself can
    /// lie past the edge of that screen. Empty for a window that the user dropped elsewhere, or that a strip did not
    /// place. A frame that the host gives a column in view counts as its place until the strip lets go of the window.
    QString screenOfStripPlace(const QString& windowId) const;
    /// The effective screen that the host screen resolver reports for @p windowId. Returns empty when no resolver is
    /// set or the host reports no connected screen. For a split physical monitor, the strip place or frame center
    /// picks the virtual screen. Otherwise a live @p referenceScreenId on that monitor or the first virtual screen
    /// wins, setting @p guessed to true. All other answers set @p guessed to false. When @p preferReference is true, a
    /// live @p referenceScreenId on that monitor wins before frame center without setting @p guessed.
    QString hostScreenForWindow(const QString& windowId, const QString& referenceScreenId = QString(),
                                bool* guessed = nullptr, bool preferReference = false) const;
    /// The registry's desktop and activity for @p windowId; nullopt without one.
    std::optional<PhosphorEngine::WindowDesktopContext> windowDesktopContext(const QString& windowId) const;
    PhosphorZones::LayoutRegistry* layoutRegistry() const
    {
        return m_layoutManager;
    }
    /// True when the registry holds a record for @p windowId's instance.
    bool isRegistryTracked(const QString& windowId) const;

    /// This screen's current virtual desktop (Plasma 6.7 per-output virtual
    /// desktops, #648), falling back to the global current desktop; 0 without
    /// a VirtualDesktopManager.
    ///
    /// Public so TilingService can stamp managedScreensChanged with the
    /// per-screen desktop the announced set was resolved against. A pure
    /// query of the VirtualDesktopManager this adaptor borrows.
    int currentDesktopForScreen(const QString& screenId) const;

private:
    /// The screen the focused-window record should hold for @p windowId reported
    /// on @p screenId: the effect can send a physical id before the virtual-screen
    /// definitions load, so a tracked virtual screen of the same monitor wins.
    QString resolveFocusedWindowScreen(const QString& windowId, const QString& screenId) const;
    bool dragEndedOnTilingScreen(PhosphorEngine::PlacementEngineBase* engine, const QString& windowId,
                                 const QString& releaseScreenId, bool plainDrop);

    // ═══════════════════════════════════════════════════════════════════════════════
    // Helper Methods - Private
    // ═══════════════════════════════════════════════════════════════════════════════

    /// False, with a warning naming @p operation, when @p windowId is empty.
    bool validateWindowId(const QString& windowId, const QString& operation) const;

    // ── Shell-surface registry mirror (shellsurface.cpp) ──
    /// The id the shell surface speaks: the registry's canonical composite
    /// for @p instanceId, the same id the engines key their models on.
    QString shellWindowIdFor(const QString& instanceId) const;
    /// Registry subscriber: refreshes the urgent set and announces
    /// identity changes. @p previous is null on first registration.
    void onShellRegistryMetadata(const QString& instanceId, const PhosphorEngine::WindowMetadata* previous,
                                 const PhosphorEngine::WindowMetadata& current);
    /// Registry subscriber for a closed window: drops its ledger record,
    /// tells "closed" when the lists had it, and retires its urgency.
    void onShellRegistryWindowGone(const QString& instanceId);
    /// Windows currently demanding attention, keyed by shell window id.
    QSet<QString> m_urgentWindowIds;

    // ── Shell-surface desktop / pid ledger (shellsurface_desktop.cpp) ──
    /// What the window's registry record says about its desktop and process,
    /// keyed by shell window id. `seq` orders the record changes, so a pid
    /// shared by several windows resolves to the one whose record changed last.
    struct ShellWindowFacts
    {
        int pid = 0;
        int virtualDesktop = 0;
        QList<int> virtualDesktops;
        QString activity;
        QStringList activities;
        bool sticky = false;
        /// A normal window of an application: not a dialog, a transient or a
        /// notification, and in the taskbar.
        bool application = false;
        bool skipTaskbar = false;
        /// Set by noteWindowCloses().
        bool closesListed = false;
        quint64 seq = 0;
        /// `seq` of the first record, so a new title does not change the order of the windows.
        quint64 firstSeq = 0;
    };
    /// A change of a window that windowStateChanged tells after the engines have settled.
    struct FreeWindowNotice
    {
        bool wasApplication = false;
        /// The window was free before the change, or it can have been.
        bool wasFree = false;
        /// The window left the taskbar or came back to it.
        bool taskbarChanged = false;
        /// The lists had the window before the first change. It can close
        /// before the notice goes out.
        bool wasListed = false;
        /// The screen that the window went to, or empty.
        QString toScreen;
    };
    /// Registry subscriber, called from onShellRegistryMetadata: records the
    /// new record (called on every registry record change; `previous` unused).
    void recordShellWindowFacts(const QString& windowId, const PhosphorEngine::WindowMetadata& current);
    /// Subscriptions to the current WindowRegistry, severed on a swap.
    QList<QMetaObject::Connection> m_registryConnections;

    /// True when the ledger row puts the window on @p desktop (1-based).
    static bool factsOnDesktop(const ShellWindowFacts& facts, int desktop);
    /// True when the ledger row puts the window on the current activity.
    bool factsOnCurrentActivity(const ShellWindowFacts& facts) const;
    /// True for a registered application window that no engine holds.
    bool isFreeApplicationWindow(const QString& windowId) const;
    /// True for a tile, for a window in a zone, and for one that floats in any engine.
    bool isHeldByEngine(const QString& windowId) const;
    /// True when a free window is on a snapping desktop. @p desktop is from 1, and 0
    /// asks for each desktop that the window is on.
    bool isOnSnappingDesktop(const PhosphorProtocol::WindowStateEntry& window, int desktop) const;
    /// True when the current desktop of the screen is a snapping desktop.
    bool isSnappingScreen(const QString& screenId) const;
    /// The screen that shows a free window.
    QString freeWindowScreen(const QString& windowId) const;
    /// Stores the frame of a window, and tells when it puts a free window on a different screen.
    void storeFrameGeometry(const QString& shadowId, const QRect& frame);
    /// The report of a frame. @p isMoved tells that the content moved too, and not only the border changed.
    void takeFrameGeometry(const QString& windowId, const QRect& frame, bool isMoved);
    /// The row of a free window: no zone, on the screen that shows it.
    PhosphorProtocol::WindowStateEntry freeWindowRow(const QString& windowId,
                                                     const QString& changeType = QString()) const;
    /// Keeps a notice for the next flush. The first notice of a window keeps what the window was.
    void noteFreeWindowChange(const QString& windowId, const FreeWindowNotice& notice);
    /// Tells the kept notices: the engines took and released their windows by now.
    void flushFreeWindowNotices();
    QHash<QString, FreeWindowNotice> m_freeWindowNotices;
    std::function<QString(const QString&)> m_waitingScreenOf;
    /// getWindowState's row (convenience.cpp): the tiling engine's view of a window it tracks
    /// unless snap holds the window on a context that runs snapping, else snap's.
    PhosphorProtocol::WindowStateEntry stateRowFor(const QString& windowId) const;
    QHash<QString, ShellWindowFacts> m_shellWindowFacts;
    quint64 m_shellWindowFactsSeq = 0;

    /// The first screen whose layout for the desktop and activity it shows holds
    /// @p zoneId. A screen id, or empty when no screen's layout holds the zone.
    QString detectScreenForZone(const QString& zoneId) const;

    // applySnapResult moved to SnapService.

    /**
     * @brief Test whether the given (screen, virtualDesktop, activity) tuple is currently disabled.
     *
     * Routes through `PhosphorContext::IContextResolver::handleForPersisted`,
     * which resolves the screen's mode through its bound `IModeProvider`.
     * Callers: the save-time keep predicate (a disabled context's record is
     * not written), the snap restore predicate, the instant-restore cache, the
     * work-area re-apply and the resnap screen filter. Records load
     * unfiltered; only those gates filter. `false` until Daemon calls
     * `setContextResolver`, and for an empty screenId (it matches no
     * per-screen disable entry).
     *
     * The live gates (the snap restore predicate, the instant-restore cache)
     * pass the current activity; the store keep-predicate passes the record's.
     */
    bool isPersistedContextDisabled(const QString& screenId, int virtualDesktop,
                                    const QString& activity = QString()) const;

    // ═══════════════════════════════════════════════════════════════════════════════
    // Screen tracking (from KWin effect's D-Bus calls)
    // ═══════════════════════════════════════════════════════════════════════════════
    QString m_lastActiveWindowId; // From windowActivated (focused window's ID)
    QString m_lastActiveScreenId; // From windowActivated (focused window's screen)
    QString m_lastCursorScreenId; // From cursorScreenChanged (cursor's screen)
    /// Effect reports naming a screen the daemon does not know yet (KWin's output
    /// can reach the effect before the daemon's QScreen). The latest per key
    /// replays once the screen resolves (F81). Keys: "cursor", "activation"
    /// (windowActivated), "active" (activeWindowScreenChanged), and the
    /// per-window "screen:<id>" and "crossed:<id>".
    struct HeldScreenReport
    {
        QString screenId;
        std::function<void()> replay;
    };
    QHash<QString, HeldScreenReport> m_heldScreenReports;
    void holdScreenReport(const QString& key, const QString& screenId, std::function<void()> replay);
    void replayHeldScreenReports();

    // Frame-geometry shadow: populated via setFrameGeometry D-Bus pushes from
    // the compositor plugin, removed on windowClosed, read by daemon-local
    // shortcut handlers without a round trip. Keyed on CANONICAL ids, so
    // writes and reads go through shadowWindowId().
    QHash<QString, QRect> m_frameGeometry;

    // What the open path just asked the effect to apply (a float-position
    // rect, or a free-size restore's size, #1106), until the next frame
    // report, the close, or a prune. RouteToScreen reads these first.
    QHash<QString, QRect> m_pendingOpenGeometry;
    QHash<QString, QSize> m_pendingOpenSize;

    // Last floating value broadcast via windowFloatingChanged, per window: the
    // broadcast gate compares against THIS, because the owning engine flips its
    // float bit before the sync slot runs, so a re-query would suppress every
    // autotile float broadcast. An absent entry never matches, so a window's
    // first relay always broadcasts (see relayWindowFloatingChanged). Dropped on close and prune.
    QHash<QString, bool> m_broadcastFloating;

    // The last frame each window reported while managed (tiled in view, or in a
    // zone in view), or as the late answer to such a rect, not the drag
    // subject and not one of m_outputFrames: the frame it SETTLED at, which the
    // float-back refusal reads (F421). Canonical keys; dropped on close and prune.
    QHash<QString, QRect> m_lastManagedFrame;

    /// The state in which a window fills its output.
    enum class Fill {
        None,
        Maximized,
        FullScreen,
    };
    Fill fillOf(const QString& windowId) const;

    /// The rects of zones and tiles that a window got and that no report followed
    /// yet. A gap change moves the zone, and a window can float before the
    /// compositor reports, so neither the zone of now nor the state of the window
    /// tells what a late report is.
    struct AwaitedRects
    {
        QList<QRect> unanswered; ///< oldest first
        QElapsedTimer sinceNoted; ///< since the last one of @c unanswered
        QRect last; ///< the last one, also after its answer
        Fill fill = Fill::None; ///< the state that the engine gave the window with @c last
    };
    QHash<QString, AwaitedRects> m_awaitedRects; ///< canonical keys; dropped on close and prune
    /// The windows that still have the last frame of a drag and got no rect since. Canonical keys, as above.
    QSet<QString> m_droppedFrames;
    /// Remember that the compositor is to put the window at @p rect.
    void noteAwaitedRect(const QString& windowId, const QRect& rect, Fill fill = Fill::None);
    /// noteAwaitedRect() for a zone. The compositor can have the window there already.
    void noteZoneRect(const QString& windowId, const QRect& rect);
    /// Whether @p frame, reported by a window that no zone or tile holds now, is
    /// the late answer to an awaited rect: at the place of that rect, and not a
    /// position that the window had as a free one. The client can have limits
    /// for its size, so the size does not count. A compositor can leave out the
    /// report of a rect that a newer one replaced, so an answer has a time limit.
    bool isLateAnswer(const QString& shadowId, const QRect& frame) const;
    /// Whether the client can still answer a tile or a zone that it got.
    bool isAnswerDue(const QString& shadowId) const;
    /// Whether @p frame is a free position in the record of the window.
    bool isRecordedFree(const QString& shadowId, const QRect& frame) const;

    /// The last report of a window that fills its output and does not stand on
    /// its zone or tile. The frame comes after the state, so a window that just
    /// left the maximize still has it, and it is no free position.
    struct OutputFrame
    {
        QRect frame;
        bool isFromManaged = false; ///< a zone or a tile held the window
    };
    QHash<QString, OutputFrame> m_outputFrames; ///< canonical keys; dropped on close and prune

    /// Each window that stands on its managed frame, or goes back to it from a
    /// maximize or a full screen, as instance id ->
    /// [x, y, width, height]. The next start of the engine knows by it that
    /// the frame is no free position.
    QJsonObject managedFramesToSave() const;
    QHash<QString, QRect> m_restoredManagedFrames; ///< of the last session, by instance id, until the first report
    QJsonObject m_savedManagedFrames; ///< as managedFramesToSave() last gave them to the file
    QString m_interactiveDragWindow; ///< canonical id of the window being dragged

    // ═══════════════════════════════════════════════════════════════════════════════
    // Dependencies (kept for signal connections and settings access)
    // ═══════════════════════════════════════════════════════════════════════════════
    PhosphorSnapEngine::IZoneAdjacencyResolver* m_zoneAdjacencyResolver = nullptr;
    PhosphorZones::LayoutRegistry* m_layoutManager;
    ISettings* m_settings;
    /// Non-owning, late-bound via setContextResolver after Daemon constructs its resolver.
    PhosphorContext::IContextResolver* m_contextResolver = nullptr;
    /// setScrollStripStateProvider's provider, and the blob the last loadState() read for the engine once it exists.
    std::function<QJsonObject()> m_scrollStripStateProvider;
    std::function<void(const PhosphorProtocol::WindowOpenedEntry&)> m_routedOpenDispatcher;
    /// See setDesktopSpanQuery.
    PhosphorEngine::DesktopSpanQuery m_desktopSpanQuery;
    std::function<void(const QString&, const QString&)> m_windowLeftScreenHook;
    std::function<PhosphorZones::AssignmentEntry::Mode(const QString&, int, const QString&)>
        m_contextModeResolver; ///< setContextModeResolver
    std::function<QString(const QString&, int, const QString&)> m_contextModeIdResolver; ///< setContextModeIdResolver
    QJsonObject m_loadedScrollStripState;
    QStringList m_knownDesktopIds;
    QString m_knownActivity;
    QHash<QString, QSize> m_screenPixelSizes; ///< screenPixelSizes()
    PhosphorWorkspaces::VirtualDesktopManager* m_virtualDesktopManager;
    PhosphorWorkspaces::ActivityManager* m_activityManager;
    std::unique_ptr<PhosphorConfig::IBackend> m_sessionBackend; // Session state (session.json)

    // Engine references for per-screen routing (setEngines()); QPointer nulls on destruction.
    QPointer<PhosphorEngine::PlacementEngineBase> m_snapEngine;
    QPointer<PhosphorEngine::PlacementEngineBase> m_autotileEngine;
    QPointer<PhosphorEngine::PlacementEngineBase> m_scrollEngine;
    QList<QPointer<PhosphorEngine::PlacementEngineBase>> m_wiredCustomEngines;
    QPointer<const PhosphorEngine::PlacementModeRegistry> m_modeRegistry;
    QPointer<PhosphorSnapEngine::SnapEngine> m_cachedSnapEngine;
    QPointer<PhosphorTileEngine::AutotileEngine> m_cachedAutotileEngine;
    QPointer<PhosphorScrollEngine::ScrollEngine> m_cachedScrollEngine;
    void disconnectEngines();
    bool m_layoutRemovalPending = false; ///< layoutRemoved .. layoutsChanged

    // Central dispatcher: adaptor methods route lifecycle / resnap /
    // restore calls through this instead of direct engine pointer checks.
    // Null until setScreenModeRouter is called (Daemon wires during init).
    ScreenModeRouter* m_screenModeRouter = nullptr;

    // ═══════════════════════════════════════════════════════════════════════════════
    // Business logic service
    //
    // m_service is created in the constructor as a QObject child, so it is
    // non-null for the adaptor's life; the few if (!m_service) guards are
    // belt-and-braces. The constructor qFatals on a null layout registry, zone
    // detector or settings; the screen, desktop and activity managers may be null.
    // ═══════════════════════════════════════════════════════════════════════════════
    // Owned: DaemonGeometryResolver is a plain non-QObject. WindowTrackingService
    // borrows it by raw pointer, and as a QObject child the service is deleted by
    // ~QObject after this member, so the resolver goes first. That is safe only
    // because ~WindowTrackingService does not touch the resolver.
    std::unique_ptr<PhosphorPlacement::IGeometryResolver> m_geometryResolver;
    PhosphorPlacement::WindowTrackingService* m_service = nullptr;

    // Shared registry: compositor-supplied instance id → current metadata.
    // Not owned (daemon root owns it). Populated via setWindowMetadata D-Bus calls
    // and cleared from the windowClosed path.
    QPointer<PhosphorEngine::WindowRegistry> m_windowRegistry;

    // Unified window-rule store (daemon-owned, not owned here) + a lazily-built
    // evaluator over its full rule set. One evaluator serves every per-window
    // resolver: the cacheable ones share its resolveCached memo, while the
    // rest stamp per-call context or need a per-query filter and go through
    // resolve()/resolveFiltered() on the same instance, which neither reads
    // nor seeds that memo — see rules.cpp and rules_placement.cpp for which
    // resolver takes which path (the enumeration lives with the code, not
    // here, so it cannot go stale). The evaluator self-invalidates
    // on in-place rule edits via the set revision, so it is built once on first
    // use. Reset in setRuleStore only when the store pointer actually
    // changes (a same-store rebind keeps the evaluator).
    PhosphorRules::RuleStore* m_ruleStore = nullptr;
    /// Full-store evaluator serving every per-window policy resolver,
    /// scope-narrowed to the placement-exclusion family — construction and
    /// scope both live in ensureRuleEvaluator() below.
    std::unique_ptr<PhosphorRules::RuleEvaluator> m_ruleEvaluator;

    /// Build m_ruleEvaluator on first use (no-op when already built). The one
    /// construction site for the full-store evaluator, so the terminal-action
    /// scope is set in exactly one place: this adaptor resolves PLACEMENT
    /// policy (open placement, routing, restore, scroll open params), so only
    /// the placement-exclusion family (Exclude / ExcludePlacement) may stop
    /// its walks. Without the scope, a terminal ExcludeDecorations /
    /// ExcludeAnimations action on a matching rule would cancel every
    /// lower-priority rule's placement actions — the leak the scoped actions'
    /// docs promise cannot happen. Callers must check m_ruleStore first.
    void ensureRuleEvaluator();

    // ═══════════════════════════════════════════════════════════════════════════════
    // Persistence (adaptor responsibility: session.json save/load)
    // ═══════════════════════════════════════════════════════════════════════════════
    QTimer* m_saveTimer = nullptr;
    std::unique_ptr<PersistenceWorker> m_persistenceWorker;

    // FIFO queue of dirty masks for writes currently in flight on the
    // persistence worker thread. saveState() enqueues the committed mask
    // when it hands a write off to the worker; the writeCompleted handler
    // dequeues the head in the same FIFO order the worker processes
    // requestWrite signals, so a mask survives even when saveState() is
    // called again before the previous write lands. On success the head
    // is dropped; on failure the head bits are OR'd back into the
    // service's dirty mask so the retry picks them up without stomping
    // on any newer mutations.
    QQueue<PhosphorPlacement::WindowTrackingService::DirtyMask> m_pendingWriteMasks;

    // One-shot warning latch for saveState()'s synchronous path on a backend that
    // is not a JsonBackend (none today: createSessionBackend builds one). The
    // shutdown save takes the synchronous path on purpose and logs at debug.
    bool m_syncFallbackWarned = false;

    // ═══════════════════════════════════════════════════════════════════════════════
    // Startup timing coordination
    // ═══════════════════════════════════════════════════════════════════════════════

    /**
     * @brief Try to emit pendingRestoresAvailable if conditions are met
     *
     * Conditions required:
     * 1. The placement store held records at load or at a layout change
     *    (m_hasPendingRestores)
     * 2. Panel geometry has been received by PhosphorScreens::ScreenManager
     * 3. The signal has not been emitted yet this session
     *
     * This prevents windows from restoring with incorrect geometry
     * before panel positions are known.
     */
    void tryEmitPendingRestoresAvailable();

    bool m_hasPendingRestores = false; // True once the placement store held records at load or a layout change
    bool m_pendingRestoresEmitted = false; // True if we already emitted pendingRestoresAvailable
    bool m_shutdownSaveGuard = false; // True after saveStateOnShutdown() to prevent destruction-phase saves
    /// Older settings waited for their conversion, and that ended. A session file that is still the one of the start
    /// gets the saves of this run again.
    void endWaitForSettings();
    /// Older settings wait for their conversion since the start. No save writes the session file, as with the settings.
    bool m_waitsForSettings = false;
    /// The conversion put another session in the file, with these desktop ids. It stays for the next start while the
    /// desktops have the same numbers. The rules get the numbers of now, and the next start moves them by these ids.
    std::optional<QStringList> m_leftSessionDesktops;
    bool leavesSessionFile();

    /// Effect-probed per-output-desktops mode (unset until the first report).
    std::optional<bool> m_perOutputDesktopsMode;
    /// Named-workspace open-routing hook (see setWorkspaceRouteResolver).
    std::function<int(const QString&, const QString&, const QString&, bool, QString*)> m_workspaceRouteResolver;
    /// Per-output desktop switch hook (see setWorkspaceDesktopSwitcher).
    std::function<bool(const QString&, const QString&)> m_workspaceDesktopSwitcher;
    /// What one open's routing pass decided for a window, LATCHED from the
    /// first routing pass of its open until it closes (route_once): every
    /// later routing call for the same open re-publishes it instead of moving
    /// the window again. Keyed by shadowWindowId. Dropped by windowClosed and
    /// pruneStaleWindows.
    QHash<QString, OpenRouteVerdict> m_openRoutes;
    /// The verdict published for the CURRENT routing pass, read back by that
    /// pass's placement-context builders (placementZonesByRule's directive,
    /// applyOpenRoutingForTiling's redirect), which would otherwise resolve
    /// zones and modes in the desktop and on the monitor the window is
    /// leaving.
    ///
    /// SINGLE USE. The reader TAKES it: placementZonesByRule is not
    /// open-path-only (SnapEngine::unfloatToZone drives it on a Meta+F
    /// unfloat, arbitrarily long after the open), and a value left standing
    /// would force that directive onto a desktop the window may have left
    /// hours ago. A routing pass (or republishOpenRoute) writes it, the one
    /// reader on that pass takes it, and clearOpenWorkspaceRoute drops what
    /// no reader took at the pass's exit. Keyed by shadowWindowId.
    QHash<QString, OpenRouteVerdict> m_openRoutePass;
    /// Windows whose open the snap channel already placed as a first placement (see hasSnapOpenPlacement).
    /// Keyed by shadowWindowId. Dropped by windowClosed and pruneStaleWindows with the routing latch.
    QSet<QString> m_snapOpenPlacements;
    /// Windows that endOpenRouting() names. The same keys and the same end.
    QSet<QString> m_endedOpenRoutes;
    /// Whether @p windowId is on another screen than its record names, checking the host screen resolver, strip place,
    /// and frame center. Returns false for an absent output or a window that fills its physical output.
    bool hasLeftRecordedScreen(const QString& windowId) const;
    bool m_startupLeaveSweepDone = false; // True once pruneStaleWindows ran its once-per-daemon leave release

    // Evacuee park helpers (evacuees.cpp).
    void clearEvacueeTouches();
    void wireEvacueeTouches();
    void noteEvacueeTouched(const QString& windowId, const QString& placedOnScreen);
    void dropEvacueeParks(const QString& windowId);
    /// Park the places in the record of the window that wait for a monitor, and its places on a monitor that is away
    /// now. A second call finds them parked.
    void takeWaitingPlaces(const QString& windowId);
    void writeWaitingPlaces(const QString& windowId);
    /// The user moved the window: it has nothing left on the monitors that are away, in the park and in the record.
    void leaveAbsentMonitors(const QString& windowId);
    /// The user gave @p windowId a zone in @p key, on the desktop in view. When snapping has places of the window that
    /// wait for that monitor, their wait ends: the window keeps the new zone, and gets the places of its other desktops
    /// back. The places in the tiling modes wait until their desktop shows.
    void endWaitAtSnap(const QString& windowId, const PhosphorEngine::PlacementStateKey& key);
    /// Tells of the places that the window got back, and ends its entries for @p parkedPhysicalId when no engine has a
    /// place there any more.
    void retireSeatedEntries(const QString& windowId, const QString& parkedPhysicalId, bool seated);
    bool readoptEvacuee(const QString& windowId, const QString& onScreen, const QString& parkedPhysicalId);
    /// @p userFloating says that the user floated the window on the output that went away. Every other float here is
    /// the daemon's verdict, and its record floats no other window of the app.
    void floatEvacuee(const PhosphorProtocol::OutputSettleRow& row, bool snapFloating, bool userFloating);
    enum class FloatCause {
        User, ///< The word of the user, also for a minimized window.
        Bridge, ///< The compositor bridge or the daemon: a minimize when the window is minimized.
        Verdict, ///< The float is not the word of the user.
        MinimizeEnd, ///< The window is restored. Such an unfloat ends no float of the user.
    };
    /// setWindowFloatingForScreen() with the reason of the call.
    void applyFloatForScreen(const QString& windowId, const QString& screenId, bool floating,
                             const QString& externalCaller, FloatCause cause);
    /// Mark the float that the tiling engine @p engine holds of the window as one that the user did not make, and
    /// capture it.
    void markHeldFloatAsEngine(const PhosphorEngine::PlacementEngineBase* engine, const QString& windowId);
    /// The opposite of markHeldFloatAsEngine(): the user made the float.
    void markHeldFloatAsUser(const PhosphorEngine::PlacementEngineBase* engine, const QString& windowId);
    /// Whether the tiling engine @p engine holds the window as floating by the word of the user.
    bool holdsUserFloat(const PhosphorEngine::PlacementEngineBase* engine, const QString& windowId) const;
    /// Whether the tiling engine @p engine holds the window as floating, also past the window limit.
    bool isFloatingIn(const PhosphorEngine::PlacementEngineBase* engine, const QString& windowId) const;
    /// The tiling engine that says if the window floats, or nullptr when it is on a screen that snaps. An engine can
    /// hold a window on a desktop out of view while the other one has it in view. Then only the one in view answers.
    const PhosphorEngine::PlacementEngineBase* tilingEngineOf(const QString& windowId) const;
    /// Whether the float that a tiling engine holds of the window is the engine's (true) or the user's (false).
    /// Without a value when no tiling engine floats the window.
    std::optional<bool> isHeldFloatOfEngine(const QString& windowId) const;
    QString reassertEvacuee(const PhosphorProtocol::OutputSettleRow& row, QSet<QString>& reassertedScreens);
    /// By canonical id, isHeldFloatOfEngine() of each window that floated when its engine let go of it. The note ends
    /// with the crossing: at the next float call, at an open, a drop or a close, and on a screen that snaps.
    QHash<QString, bool> m_releasedFloats;
    std::unique_ptr<EvacueeLedger> m_evacuees;
    WindowLifecycleRelay* m_lifecycleRelay = nullptr; ///< child; see lifecycleRelay()
    /// releaseLeftScreens, then the windowOutputMoveExpected marker (screenleave.cpp).
    void announceOutputMove(const QString& windowId, const QString& targetScreenId, const QString& sourceScreenId,
                            const PhosphorEngine::IPlacementEngine* arrival);

    // Engine-managed minimize-to-float and unminimize-to-unfloat policy (minimize.cpp).
    struct MinimizeSuspensionRecord
    {
        QString screenId;
        QString modeId;
    };
    QString minimizeModeForScreen(const QString& screenId) const;
    QString resolveScreenForMinimize(const QString& windowId) const;
    bool isWindowFloatingInMode(const QString& shadowId, const QString& screenId, const QString& modeId) const;
    TilingEligibilityVerdict evaluateTilingEligibility(const QString& windowId, const QString& screenId,
                                                       bool ignoreMinimized, bool ignoreContext = false);
    bool isWindowEligibleForTilingInternal(const QString& windowId, const QString& screenId, bool ignoreMinimized,
                                           bool ignoreContext = false);
    bool isWindowManagedForMinimize(const QString& windowId, const QString& screenId, const QString& modeId);
    void cancelPendingMinimizeTimer(const QString& shadowId);
    void cancelPendingUnminimizeTimer(const QString& shadowId);
    void clearMinimizeFloatState(const QString& windowId);
    void noteSuspendedPlace(const QString& windowId, PhosphorEngine::IPlacementEngine* engine,
                            const PhosphorEngine::PlacementStateKey& key);
    /// End the floats that minimizing the window made on desktops that are out
    /// of view now: the window is no longer minimized, and it was restored on
    /// another desktop. The float in view ends through
    /// setWindowFloatingForScreen, so its record stays.
    /// Returns whether there was such a float.
    bool liftSuspensionFloatsOutOfView(const QString& windowId);
    /// Whether the window floats in view on @p screenId by the word of the user, and not only for a minimize.
    bool isUserFloatInView(const QString& windowId, const QString& screenId,
                           const PhosphorEngine::PlacementEngineBase* engine) const;
    /// End the minimize of a window that the user floats in view on @p screenId: that float stays, and the ones that
    /// the minimize made elsewhere end. Changes nothing and returns false in all other cases.
    bool endMinimizeOnUserFloat(const QString& windowId, const QString& screenId);
    /// Whether the window is on no desktop and activity that @p screenId shows. An unknown context counts as shown.
    bool isWindowOffView(const QString& windowId, const QString& screenId) const;
    /// End the minimize of a window that is out of view on @p screenId: only the floats that the minimize made end.
    void endMinimizeOffView(const QString& windowId, const QString& screenId);
    /// The engine that runs @p screenId, or nullptr when none is wired.
    PhosphorEngine::PlacementEngineBase* engineOnScreen(const QString& screenId) const;
    /// Whether the tiling engine @p engine holds the window only on a desktop
    /// of @p screenId that is out of view, and the window is still on it.
    bool hasPlaceOnlyOutOfView(const PhosphorEngine::IPlacementEngine* engine, const QString& windowId,
                               const QString& screenId) const;
    void cancelPendingMinimizeTimers();
    void clearAllMinimizeFloatState();
    void pruneMinimizeFloatState(const QSet<QString>& aliveInstances);
    void commitMinimizeFloat(const QString& windowId, const QString& expectedScreenId);
    void commitUnminimizeUnfloat(const QString& windowId);
    void handleMinimizeStateChanged(const QString& windowId, bool minimized, bool atAppear);

    bool m_minimizeFloatPolicyEnabled = false;
    int m_minimizeFloatDebounceMs = 50;
    int m_unminimizeUnfloatGraceMs = 0;
    /// A minimize that waits for the debounce, and the screen of the window at its start.
    struct PendingMinimizeFloat
    {
        QPointer<QTimer> timer;
        QString screenId;
    };
    QHash<QString, PendingMinimizeFloat> m_pendingMinimizeFloats;
    QHash<QString, QPointer<QTimer>> m_pendingUnminimizeUnfloats;
    QHash<QString, MinimizeSuspensionRecord> m_minimizeSuspensionRecords;
    /// The contexts of the tiling engines where a window floats only because it was minimized there, by canonical id.
    /// Snapping keeps the mark itself (SnapState::isMinimizeFloat).
    struct SuspendedPlace
    {
        QPointer<PhosphorEngine::PlacementEngineBase> engine;
        PhosphorEngine::PlacementStateKey key;
    };
    QHash<QString, QList<SuspendedPlace>> m_suspendedPlaces;
    /// The floats that @p engine shows on @p screenId and that are on more than
    /// one desktop or activity.
    QStringList spanningFloats(const PhosphorEngine::PlacementEngineBase* engine, const QString& screenId) const;
    /// Send the float to its own place.
    void placeFloat(const QString& windowId, const QString& screenId);
    /// Save the place of a float before it is minimized or fills the screen.
    void recordFloatBeforeState(const QString& windowId);
    /// The end of a minimize or of a state that fills the screen.
    void placeOwedFloat(const QString& windowId);
    /// The screen of each float that placeFloatsInView() could not place yet.
    QHash<QString, QString> m_owedFloatPlaces;
    QRect m_interactiveDragStartFrame; ///< frame at interactive drag start
    QString m_interactiveDragStartScreen; ///< screen at interactive drag start
    bool m_interactiveDragMoved = false; ///< whether the frame moved during the active drag
    bool m_interactiveDragCancelled = false; ///< whether the active drag was canceled
    std::move_only_function<QString(const QString&) const> m_windowScreenOf;
};

} // namespace PhosphorEngineRuntime
