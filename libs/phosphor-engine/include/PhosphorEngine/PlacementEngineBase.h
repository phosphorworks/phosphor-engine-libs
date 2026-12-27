// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorEngine/EngineTypes.h>
#include <PhosphorEngine/IPlacementEngine.h>
#include "phosphorengine_export.h"

#include <QList>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QRect>
#include <QSet>
#include <QSize>
#include <QString>
#include <QStringList>

#include <functional>

namespace PhosphorEngine {

struct LayerSwitchResult;
class IWindowTrackingService;
class WindowPlacementStore;

/// Abstract base class for placement engines.
///
/// Handles the universal mechanics every engine shares: settings injection and
/// stale-window pruning. Float-back / free geometry is NOT stored here — it lives
/// in the single unified WindowPlacementStore (one record per window, shared
/// freeGeometryByScreen), reached through IWindowTrackingService. The previous
/// per-engine m_unmanagedGeometries store was removed: two parallel float-back
/// stores drifted and leaked the zone/tile rect into float restores.
///
/// Engines subclass this and implement the placement-specific hooks.
class PHOSPHORENGINE_EXPORT PlacementEngineBase : public QObject, public IPlacementEngine
{
    Q_OBJECT

public:
    /// Drop any per-engine bookkeeping for windows not in @p aliveWindowIds.
    /// The base keeps no per-window state of its own now, so it returns 0;
    /// engines override and add their own pruning (then call the base).
    virtual int pruneStaleWindows(const QSet<QString>& aliveWindowIds);

    /// The exact rect this engine last APPLIED to @p windowId while managing it
    /// (its tile rect), remembered PAST the window's transition out of the
    /// managed state. On a float toggle the engine flips its managed bit before
    /// the compositor repositions the window, so state predicates
    /// (isWindowTiled et al.) already answer "not managed" while the live frame
    /// still IS the managed rect — the capture orchestrator compares against
    /// this to refuse adopting such a frame as free/float geometry. Invalid
    /// when the engine never applied a rect (the base default: engines whose
    /// managed rects are resolvable from persisted state, like snap's zone
    /// geometry, don't need it).
    virtual QRect lastManagedRect(const QString& windowId) const
    {
        Q_UNUSED(windowId)
        return {};
    }

    /// The workspace controller is about to move @p windowId to a temporary
    /// workspace of its own (a fullscreen or maximized window),
    /// and will move it back to the desktop it is on now. An engine that places
    /// the window keeps what it needs to give the window its place back on its
    /// return to this desktop, and keeps the window's own state (its maximize)
    /// across the move. The hold ends when the window comes back, when it
    /// closes, and on dropOwnWorkspaceHold. The default keeps nothing, which is
    /// right for an engine whose placement already survives a desktop move.
    virtual void holdForOwnWorkspace(const QString& windowId)
    {
        Q_UNUSED(windowId)
    }
    /// The workspace controller is moving @p windowId back from its own
    /// workspace to the desktop it left. An engine that holds the window's
    /// place there gives it back when that desktop becomes the context in view,
    /// before the context switch lays the desktop out, and not when the
    /// compositor announces the window there one round trip later. The hold
    /// ends as holdForOwnWorkspace says. The default does nothing.
    virtual void returnFromOwnWorkspace(const QString& windowId)
    {
        Q_UNUSED(windowId)
    }
    /// The daemon is about to show @p desktop on @p screenId. An engine that
    /// places that context while it is not in view sends its layout now, so
    /// that the compositor commits the frames before the desktop shows. The
    /// default does nothing.
    virtual void prepareReveal(const QString& screenId, int desktop)
    {
        Q_UNUSED(screenId)
        Q_UNUSED(desktop)
    }
    /// Gives the windows that a layout of a desktop out of view leaves out:
    /// the ones that lose their place when their desktop shows. The engine asks
    /// once for each pass of the event loop with such a layout, and never
    /// inside queueHiddenLayout(). Tiling makes such layouts only when the
    /// host has set a provider: without one it cannot know these windows, and
    /// a tiling desktop out of view gets its layout when it shows. An empty
    /// list is an answer too. The default does nothing.
    virtual void setHiddenLeftOutProvider(std::function<QStringList()> provider)
    {
        Q_UNUSED(provider)
    }
    /// The windows to leave out changed on @p desktop of @p screenId, which is
    /// not in view. The engine sends the new layout of the desktop in the next
    /// pass of the event loop, once for all changes until then. The default
    /// does nothing.
    virtual void queueHiddenLayout(const QString& screenId, int desktop)
    {
        Q_UNUSED(screenId)
        Q_UNUSED(desktop)
    }
    /// The own workspace ended without the window coming back (it moved on, or
    /// its origin went away): forget the hold.
    virtual void dropOwnWorkspaceHold(const QString& windowId)
    {
        Q_UNUSED(windowId)
    }
    /// The hold of @p windowId as JSON, for the workspace controller's state
    /// file, so a daemon restart while the window is away keeps its place.
    /// Empty when this engine holds nothing for it.
    virtual QJsonObject ownWorkspaceHoldJson(const QString& windowId) const
    {
        Q_UNUSED(windowId)
        return {};
    }
    /// Take back a hold that ownWorkspaceHoldJson wrote in an earlier run.
    /// Ignored when the object is empty or malformed.
    virtual void restoreOwnWorkspaceHold(const QString& windowId, const QJsonObject& hold)
    {
        Q_UNUSED(windowId)
        Q_UNUSED(hold)
    }

    // ═══════════════════════════════════════════════════════════════════════════
    // Settings — universal pattern for all engines
    //
    // The daemon calls setEngineSettings() once at startup with a QObject*
    // that implements the engine's specific settings interface (e.g.
    // IAutotileSettings, ISnapSettings). Engines qobject_cast at point of
    // use to their interface type. No caching, no bridge, no signal wiring
    // inside the engine — the daemon handles change signals externally.
    // A nullptr is REFUSED with a warning (there is deliberately no unset
    // path); lifetime is handled by the QPointer member, so a destroyed
    // settings object reads back null without a teardown-symmetry clear.
    // ═══════════════════════════════════════════════════════════════════════════

    void setEngineSettings(QObject* settings);
    QObject* engineSettings() const
    {
        return m_engineSettings;
    }

    // Public dtor required for unique_ptr<PlacementEngineBase> in Daemon.
    ~PlacementEngineBase() override;

    void setOpenFocusEligible(bool eligible) override
    {
        m_openFocusEligible = eligible;
    }

    /// A window is held on one output, so a hold on any screen but
    /// @p keepScreenId is released whole through handoffRelease (every
    /// context plus the durable slot), which never reaches the snap engine.
    void releaseWindowOffScreen(const QString& windowId, const QString& keepScreenId) override;

    using RuleRoutedPredicate = std::function<bool(const QString& windowId, const QString& screenId)>;
    using TargetExcludedPredicate =
        std::function<bool(const QString& windowId, const QString& screenId, int desktop, const QString& activity)>;

    /// Inject predicate reporting whether @p windowId was routed by a rule
    /// (routeToScreen / routeToDesktop / routeToWorkspace / open on workspace).
    void setRuleRoutedPredicate(RuleRoutedPredicate predicate)
    {
        m_ruleRoutedPredicate = std::move(predicate);
    }

    /// Inject predicate reporting whether @p windowId is excluded on a candidate
    /// (screenId, desktop, activity) surface (disabled context or exclusion rules).
    void setTargetExcludedPredicate(TargetExcludedPredicate predicate)
    {
        m_targetExcludedPredicate = std::move(predicate);
    }

    /// Drop any pending or completed overflow-move bookkeeping for @p windowId
    /// (called on window close even when the window is not currently tracked).
    virtual void clearOverflowTracking(const QString& windowId)
    {
        Q_UNUSED(windowId);
    }

    /// @p windowId left the screen that its record names: drop what the record
    /// tells of each desktop there, and release the slots. The slot of
    /// @p keepEngineId stays when it is not empty.
    static void releaseLeftRecord(IWindowTrackingService* tracker, const QString& windowId,
                                  const QString& keepEngineId = QString());

protected:
    explicit PlacementEngineBase(QObject* parent = nullptr);

    /// Whether the open being handled may take focus (see
    /// IPlacementEngine::setOpenFocusEligible). True unless the dispatching
    /// adaptor said this is a re-placement, so a direct windowOpened call
    /// (tests, embedders without the adaptor) keeps the setting's behavior.
    bool openFocusEligible() const
    {
        return m_openFocusEligible;
    }

    bool isWindowRuleRouted(const QString& windowId, const QString& screenId) const
    {
        return m_ruleRoutedPredicate && m_ruleRoutedPredicate(windowId, screenId);
    }

    bool isOverflowTargetExcluded(const QString& windowId, const QString& screenId, int desktop,
                                  const QString& activity) const
    {
        return m_targetExcludedPredicate && m_targetExcludedPredicate(windowId, screenId, desktop, activity);
    }

    /// Emit the activation + navigationFeedback pair for a resolved layer
    /// focus switch (resolveLayerFocusSwitch). Success: activation first,
    /// then feedback with the result's reason/source/target. Failure:
    /// feedback only, empty target. Precondition: a successful result
    /// carries a non-empty target (the resolver guarantees it; callers that
    /// mutate the result may only remap the reason token, never flip
    /// success or blank the target). Engine-specific bookkeeping that must
    /// precede the activation (the scroll engine's eager flag clear and
    /// self-activation echo queue) happens BEFORE calling this.
    void announceLayerSwitch(const LayerSwitchResult& result, const QString& action, const QString& screenId);

    /// The size-only half of a float verdict, shared by every engine (#1106).
    ///
    /// A window an engine leaves floating at open sits where the compositor
    /// placed it, at the size the client asked for. KDE apps save their window
    /// size to their own config on every resize, and a snap or a tile is a
    /// resize, so an app with a managed window opens its next window at the
    /// zone's, tile's or column's size. Nothing else undoes that: the position
    /// restore is gated and moves only a window with its own screen-local
    /// record, and a fresh second instance has no record of its own. The size
    /// comes from, in order:
    ///  1. the window's OWN record, when it carries an engine slot (a reopen
    ///     whose managed record was declined, or whose floated record
    ///     restored without a move, re-bound to the live id before this
    ///     runs). A slot-less record under the live id is the pre-tile
    ///     capture of this very open and its rect is the spawn frame, so it
    ///     is never a source;
    ///  2. the earliest-recorded LIVE SIBLING's record with a usable rect;
    ///  3. a CLOSED same-app record with a usable rect, read but never
    ///     consumed: the tiling engines re-bind only a record they consume,
    ///     and they consume floating records only, so a window that closed
    ///     tiled and reopens under a Float rule has neither an own rect nor
    ///     a live sibling, yet its old record still knows its free size.
    ///
    /// A rect on @p screenId is preferred (the containment check fails open
    /// without a screen manager, accepted for embedders and tests). With none
    /// in any record, the same order is run again for the record's rects from
    /// other screens, of which only the size is used. Either way its size,
    /// clamped as below, is not within two pixels of any of @p managedSizes (isManagedSize), the
    /// sizes a managed window on that screen can have (zones and live spans
    /// for snap, the live tile or column rects for the tiling engines): a
    /// sibling the engine placed at open carries the managed-sized spawn
    /// frame as its own "free" rect, which is the very size this exists to
    /// undo, and record order alone cannot tell such a sibling from the first
    /// instance. The compare is between FRAME sizes, so under the opt-in
    /// hide-title-bars decoration a managed frame (no title bar) and a fresh
    /// one (with) differ by the decoration height and the refusal misses;
    /// the effect then skips an apply that would leave the size unchanged.
    /// The size is clamped to the screen's available area when @p tracker
    /// can resolve one.
    ///
    /// Gated on two facts, not on the driver. @p placedBefore says the store
    /// already held a record WITH AN ENGINE SLOT under this exact uuid before
    /// the open consumed anything: a previous daemon lineage placed this
    /// window (a daemon-only restart re-announce, a mode-swap re-announce),
    /// the user has been looking at it since, and it is left alone. Every
    /// other driver, the bring-up sweeps included, can be a window's first
    /// placement (an open the readiness gate refused is placed by the
    /// daemon-restart sweep) and resizes. @p reason refuses only Unminimize,
    /// a re-drive of a window whose engine state is warm. Emits
    /// sizeRestoreRequested; the adaptor relays it as a size-only apply the
    /// effect performs as a teleport under first-frame suppression. The snap
    /// and tile callers guard against repeats with their own already-floating
    /// checks; the scroll caller's same-key early return does the same, and
    /// its migration re-entry skips the arm. No-op without @p tracker, or
    /// with an empty @p windowId or @p screenId.
    void restoreFreeSizeWhereItStands(IWindowTrackingService* tracker, const QString& windowId, const QString& screenId,
                                      RestoreReason reason, bool placedBefore, const QList<QSize>& managedSizes);

    /// Whether @p size is within two pixels of any entry of @p managedSizes on
    /// both axes. Within a couple of pixels, not exact: a fractional-scale
    /// round-trip or a size-increment client (terminal cells) lands the frame
    /// a pixel or two off the requested rect. Shared by the size restore above
    /// and by the engines' position-restore move branches, which must not
    /// re-apply a recorded rect of a managed size either: a window that
    /// missed its first size restore closes with the managed-sized frame as
    /// its "free" rect, and re-applying it would keep that record alive for
    /// every later reopen.
    static bool isManagedSize(const QList<QSize>& managedSizes, const QSize& size);

    /// The @p placedBefore snapshot for restoreFreeSizeWhereItStands: @p store
    /// holds a record WITH AN ENGINE SLOT under this exact uuid, so a previous
    /// daemon lineage placed the window (a daemon-only restart or mode-swap
    /// re-announce). A slot-less record is an open's own pre-tile capture.
    /// Every engine takes it BEFORE its take() or takeForReopen, which re-bind
    /// a FIFO-matched sibling record under the live id and would make a fresh
    /// window read as already placed.
    static bool placedByPreviousLineage(const WindowPlacementStore& store, const QString& windowId);

    /// Whether the own record of the window tells of a float in the context
    /// @p key that the engine made (EngineSlot::engineDecided). The record then
    /// answers for that context, and no tile on another desktop does.
    static bool recordsEngineFloat(const WindowPlacementStore& store, const QString& windowId, const QString& engineId,
                                   const PlacementStateKey& key);

    /// Whether the user floats the window, for each context that its own
    /// record names (EngineSlot::placeByContext). While no activity is known
    /// (@p activityNow is empty), the contexts of the last one get no activity.
    static QHash<PlacementStateKey, bool> recordedUserFloats(const WindowPlacementStore& store, const QString& windowId,
                                                             const QString& engineId, const QString& activityNow);

    /// The start from snapping. Each mode keeps its own state of a window. An
    /// engine whose record tells nothing of the window on any desktop starts
    /// from the state in snapping in the context @p key: a window that the user
    /// floated there starts as a float, and any other one as a tile.
    static bool startsAsFloatOfSnapping(const WindowPlacementStore& store, const QString& windowId,
                                        const QString& engineId, const PlacementStateKey& key);

    /// Drop the entries of @p windowId's record that @p pred names. @p tracker
    /// can be null, and an empty @p engineId stands for all engines. A slot whose
    /// state told of a dropped entry is released.
    static void forgetRecordedUserFloats(IWindowTrackingService* tracker, const QString& windowId,
                                         const QString& engineId,
                                         const std::function<bool(const PlacementStateKey&)>& pred);

Q_SIGNALS:
    void geometryRestoreRequested(const QString& windowId, const QRect& geometry, const QString& screenId);
    /// Resize @p windowId to @p size where it stands, leaving the position to
    /// the compositor. The size-only sibling of geometryRestoreRequested: a
    /// window nothing places is given back its remembered free size, not its
    /// remembered spot. Relayed to the effect as a size-only apply. Emitted
    /// by restoreFreeSizeWhereItStands from every engine's float-at-open arm
    /// and wired for all three.
    void sizeRestoreRequested(const QString& windowId, const QSize& size, const QString& screenId);

    void navigationFeedback(bool success, const QString& action, const QString& reason, const QString& sourceId,
                            const QString& targetId, const QString& screenId);
    void windowFloatingChanged(const QString& windowId, bool floating, const QString& screenId);
    /// The engine's maximize to edges of @p windowId changed, as the batch it
    /// is building applies it (the scrolling column's, the tiling override).
    /// Emitted from inside the layout pass, before the compositor has written
    /// the maximize bit, so a consumer that acts on it connects queued. The
    /// workspace controller re-reads the window's state on it: the maximize
    /// edge KWin reports reaches the daemon before the engine has taken the
    /// request.
    void windowMaximizedToEdgesChanged(const QString& windowId, bool maximized);
    void activateWindowRequested(const QString& windowId);

    /// Emitted when directional navigation moves a window across virtual
    /// desktops: the engine has already re-keyed its own tiling state, and the
    /// compositor must move the real window to @p desktop (1-based). The
    /// number is the one the engine decided in. The relay resolves the
    /// desktop's stable id in the same call (connect it directly), so a
    /// renumber before the compositor applies the move cannot send the window
    /// to the desktop that took the number.
    void windowDesktopMoveRequested(const QString& windowId, int desktop);

    /// Emitted when daemon-initiated directional navigation moves a window
    /// across physical outputs: the engine has already migrated its own tiling
    /// state (removed from the source key, re-added on @p targetScreenId) and
    /// scheduled both reflows. The compositor's resulting KWin::Window::
    /// outputChanged for this window is therefore EXPECTED and must NOT be
    /// re-processed as a fresh close/open — doing so re-resolves the window to
    /// the already-updated destination key and tears down the daemon's
    /// placement (the source monitor's gap then never reflows). The effect
    /// records this one-shot and, on the matching outputChanged, only refreshes
    /// its bookkeeping + moves the decoration claim. Genuine USER-DRAG
    /// cross-output moves carry no such marker and still drive close/open.
    void windowOutputMoveExpected(const QString& windowId, const QString& targetScreenId);

    /// Emitted when a directional MOVE reaches a context boundary whose target
    /// is a DIFFERENT tiling mode than the source — the source engine cannot
    /// place the window itself (it has no state for the other mode), so it defers
    /// to the daemon. The daemon resolves the target mode, relinquishes the
    /// window from this engine (handoffRelease) and hands it to the target engine
    /// (handoffReceive): autotile inserts it into the stack, snap snaps it into
    /// the entry zone (monitor crossing) or equivalent zone (desktop crossing).
    /// @p targetDesktop is 0 for a same-desktop monitor crossing, or the 1-based
    /// destination desktop for a virtual-desktop crossing. @p direction is the
    /// move direction ("left"/"right"/"up"/"down").
    void crossModeMoveRequested(const QString& windowId, const QString& targetScreenId, int targetDesktop,
                                const QString& direction);

    /// Emitted when a directional SWAP reaches a context boundary whose target is
    /// a DIFFERENT tiling mode than the source — the two-way cross-mode exchange.
    /// The daemon resolves the target's entry-edge window (the partner facing the
    /// source in @p direction) and trades the two: the focused window crosses to
    /// the partner's position on the target surface, the partner returns to the
    /// focused window's vacated position on the source. With no partner (empty
    /// entry edge) it degrades to a plain cross-mode move. Same parameter meaning
    /// as crossModeMoveRequested: @p targetDesktop is 0 for a monitor crossing,
    /// else the 1-based destination desktop; @p direction is the swap direction.
    void crossModeSwapRequested(const QString& windowId, const QString& targetScreenId, int targetDesktop,
                                const QString& direction);

    /// Emitted when a directional FOCUS reaches a monitor boundary whose
    /// neighbor context runs a DIFFERENT tiling mode — the source engine
    /// cannot name that surface's entry-edge window (it holds no state for
    /// the other mode), so it defers to the daemon, which asks the target
    /// engine for the window facing the source in @p direction and activates
    /// it. No window travels and no engine state changes; the compositor's
    /// answering focus report is what updates each engine. Monitor crossings
    /// only — a focus has no cross-desktop arm.
    ///
    /// @p handled is an OUT parameter the handler sets true only when it
    /// actually issued an activation. The connection is DirectConnection by
    /// contract (enginewiring.cpp), so the emitter reads the verdict on
    /// return and can report no_target instead of announcing a crossing that
    /// never happened — an empty neighbor output is an ordinary state for a
    /// focus, unlike a move, which always has a mover to hand over. A null
    /// pointer is permitted for callers that do not need the verdict.
    void crossModeFocusRequested(const QString& targetScreenId, const QString& direction, bool* handled);

    /// Emitted to sync floating state without restoring geometry: engine-internal
    /// divergence correction, an engine-initiated float (rules, oversize, the
    /// compositor's own-fullscreen hold), and a release-time clear, which carries
    /// an EMPTY screenId.
    void windowFloatingStateSynced(const QString& windowId, bool floating, const QString& screenId);

    /// Emitted when overflow windows are batch-floated during applyTiling.
    void windowsBatchFloated(const QStringList& windowIds, const QString& screenId);

    /// Emitted when the active tiling algorithm changes.
    void algorithmChanged(const QString& algorithmId);

    /// Emitted when the placement layout changes for a screen.
    void placementChanged(const QString& screenId);

    /// Emitted when the screen leaves the desktop that sticky windows kept it on: the state of @p oldKey, with its
    /// tiles and floats, is that of @p newKey now. A rename of a screen or a renumber of the desktops does not emit it.
    void pinnedStateMoved(const PhosphorEngine::PlacementStateKey& oldKey,
                          const PhosphorEngine::PlacementStateKey& newKey);

    /// Emitted when a pin ends and windows that opened under it are on another desktop: the context @p newKey got a
    /// copy of the state of @p key, with the tiles and floats of the windows that are on its desktop.
    void pinnedStateCopied(const PhosphorEngine::PlacementStateKey& key,
                           const PhosphorEngine::PlacementStateKey& newKey);

    /// Emitted when windows are released from engine management.
    void windowsReleased(const QStringList& windowIds, const QSet<QString>& releasedScreenIds);

    /// Emitted when an arriving window overflows a full layout and
    /// resolveOverflowTarget() picks a free target screen or desktop.
    /// @p isDesktopMove is true when moving to another desktop on @p sourceScreenId
    /// (in which case @p followWindow selects desktop switch + focus vs source OSD).
    void overflowMoveRequested(const QString& windowId, const QString& sourceScreenId, const QString& targetScreenId,
                               int targetDesktop, bool isDesktopMove, bool followWindow);

    /// Emitted when the engine writes tuning values back to the settings
    /// object and wants the daemon to persist them to disk.
    void settingsPersistRequested();

private:
    QPointer<QObject> m_engineSettings;
    /// Appended last for ABI. See openFocusEligible().
    bool m_openFocusEligible = true;
    RuleRoutedPredicate m_ruleRoutedPredicate;
    TargetExcludedPredicate m_targetExcludedPredicate;
};

} // namespace PhosphorEngine
