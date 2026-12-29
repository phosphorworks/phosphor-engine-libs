// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// ═══════════════════════════════════════════════════════════════════════════════
// WindowTracker — window lifecycle
//
// Placement capture, close, metadata upserts, frame-geometry tracking, the
// interactive-resize report and drag subject, the sticky bit, the compositor's
// per-output virtual desktop mode report and the context-release relay.
// Screen changes live in screenleave.cpp, the focus and activation reports in
// activation.cpp and the stale-window prune in prune.cpp.
// ═══════════════════════════════════════════════════════════════════════════════

#include <PhosphorEngineRuntime/WindowTracker.h>
#include <PhosphorEngineRuntime/WindowLifecycleRelay.h>
#include <PhosphorEngineRuntime/WindowTrackerInternal.h>
#include <PhosphorEngineRuntime/Logging.h>
#include <PhosphorEngineRuntime/Utils.h>

#include <PhosphorIdentity/WindowId.h>
#include <PhosphorScrollEngine/ScrollEngine.h>
#include <PhosphorSnapEngine/SnapEngine.h>
#include <PhosphorSnapEngine/SnapState.h>
#include <PhosphorEngine/WindowRegistry.h>
// Complete type required for the m_ruleEvaluator->evictCached calls below.
#include <PhosphorRules/RuleEvaluator.h>
#include <PhosphorProtocol/ServiceConstants.h>

#include <cstdlib>
#include <optional>
#include <utility>

namespace PhosphorEngineRuntime {

namespace {

/// Whether the close of @p windowId on @p closeScreen, which no engine tracks
/// at that moment, leaves a float of the engine's verdict
/// (EngineSlot::engineDecided). That holds on a tiling screen when @p record
/// has no engine slot at all, since no engine ever captured the window (the
/// spawn frame of a window taken out of tiling before a save). It also holds
/// when an exclude rule matches the window now. A record with a slot keeps its
/// own mark, so a user float stays the user's, also one that the user moved
/// from a snapping screen. The rule query leaves out the minimum-size floor:
/// a user float shrunk under it is still the user's.
bool closesAsEngineFloat(const PhosphorEngine::WindowPlacement& record, const QString& owningEngine,
                         PhosphorSnapEngine::SnapEngine* snapEngine, const QString& windowId,
                         const QString& closeScreen)
{
    if (owningEngine == PhosphorEngine::WindowPlacement::snapEngineId()) {
        return false;
    }
    return record.engines.isEmpty() || (snapEngine && snapEngine->isWindowExcludedByRule(windowId, closeScreen));
}

/// Mark the floating slot of @p owningEngine in @p record as the engine's.
void markEngineFloat(PhosphorEngine::WindowPlacement& record, const QString& owningEngine)
{
    const auto slot = record.engines.find(owningEngine);
    if (slot != record.engines.end() && slot->state == PhosphorEngine::WindowPlacement::stateFloating()) {
        slot->engineDecided = true;
    }
}

/// Whether @p frame is where a client goes that got @p rect but has limits for
/// its size: at the same corner, or on the same center.
bool isAtPlaceOf(const QRect& frame, const QRect& rect)
{
    return frame.topLeft() == rect.topLeft() || (frame.center() - rect.center()).manhattanLength() <= 2;
}

int sizeDifference(const QRect& frame, const QRect& rect)
{
    return std::abs(frame.width() - rect.width()) + std::abs(frame.height() - rect.height());
}

/// The index of the rect in @p rects that @p frame answers, or -1. Zones can
/// share a corner, so the one with the nearest size counts.
qsizetype answeredRect(const QList<QRect>& rects, const QRect& frame)
{
    qsizetype best = -1;
    for (qsizetype i = 0; i < rects.size(); ++i) {
        if (isAtPlaceOf(frame, rects.at(i))
            && (best < 0 || sizeDifference(frame, rects.at(i)) <= sizeDifference(frame, rects.at(best)))) {
            best = i;
        }
    }
    return best;
}

/// How long a compositor can need for the report after a rect.
constexpr qint64 AnswerTimeLimitMs = 3000;

} // namespace

void WindowTracker::captureWindowPlacement(const QString& windowId, const QString& authoritativeScreen,
                                           bool fromStateChange)
{
    if (windowId.isEmpty() || !m_service) {
        return;
    }
    // Minimize uses floating as a live suspension so the hidden window stops
    // occupying a snap zone or autotile slot. It is not placement intent, so the
    // record is preserved as it was before minimization rather than persisting
    // that float through passive, presave, periodic, close or mode-transition
    // captures. A user-floated window was captured when it floated, so preserving
    // its prior record is also correct while it is minimized.
    //
    // Tri-state, not the collapsed bool: a REGISTERED window whose minimize state
    // was never delivered cannot be proven visible, so it takes the guard too. An
    // UNREGISTERED window (already pruned, or a registry-less test service) keeps
    // the plain capture path. An authoritative ENGINE STATE CHANGE bypasses the
    // guard entirely: the engine reports the freshly committed state (a resnap
    // can re-zone a minimized window). See the fromStateChange doc.
    bool treatAsMinimized = false;
    if (m_windowRegistry) {
        // Per-capture hot path: only pay the contains() lookup when the
        // optional is actually disengaged.
        const std::optional<bool> minimized = m_windowRegistry->minimizedState(windowId);
        treatAsMinimized = minimized.has_value()
            ? *minimized
            : m_windowRegistry->contains(PhosphorIdentity::WindowId::extractInstanceId(windowId));
    }
    // The suspension-float classification outlives the live minimize bit (the
    // unfloat commits after the animation grace), so a capture landing there
    // still preserves. A scroll tile held for its OWN fullscreen is the same
    // kind of suspension: its live frame is the output rect, never free geometry
    // (m_cachedScrollEngine: isFullscreenHeld is ScrollEngine-only API).
    treatAsMinimized = treatAsMinimized || m_service->isSuspensionFloat(windowId)
        || (m_cachedScrollEngine && m_cachedScrollEngine->isFullscreenHeld(windowId));
    if (treatAsMinimized && !fromStateChange) {
        if (authoritativeScreen.isEmpty()) {
            qCDebug(lcDbusWindow) << "Skipping placement capture for minimized window" << windowId;
            return;
        }
        // AutotileEngine::capturePlacement has its own minimize-preserve branch
        // (facade.cpp) for engine-internal sweeps; the two coexist on purpose.
        // No engine fallback: with nothing to preserve, the engines could only
        // report a bare suspension float, the record this branch keeps out.
        std::optional<PhosphorEngine::WindowPlacement> preserved = m_service->placementStore().peekExact(windowId);
        if (!preserved) {
            return;
        }

        preserved->windowId = shadowWindowId(windowId);
        preserved->appId = m_service->currentAppIdFor(windowId);
        if (preserved->appId.isEmpty()) {
            // record() rejects an appId-less record, so the preserve would be
            // a silent no-op — say so instead of vanishing.
            qCDebug(lcDbusWindow) << "captureWindowPlacement: empty appId for minimized preserve of" << windowId
                                  << "— skipping";
            return;
        }
        // What is preserved is the PLACEMENT (engine slots + free geometry).
        // The CONTEXT is deliberately refreshed: authoritativeScreen is where
        // the window actually closed, and windowContext() is the window's OWN
        // desktop/activity from its live registry metadata (kept current by
        // the effect's desktopsChanged/activitiesChanged pushes) — a window
        // moved to another desktop while minimized must reopen there, not on
        // the desktop frozen into a pre-minimize record.
        // Managed slots recorded against a DIFFERENT screen must not be
        // re-filed verbatim under the close screen — the shared downgrade
        // (recordFloatingClose's rule) flips them to floating BEFORE the
        // screen stamp below erases the evidence of the mismatch.
        const QString owningEngine = m_service->owningModeEngineId(windowId, authoritativeScreen);
        const bool isUnknown = preserved->closesUnknownTo(owningEngine, authoritativeScreen);
        const QList<QPair<QString, int>> staleDesktopZones =
            PhosphorPlacement::WindowTrackingService::mismatchedDesktopZones(*preserved, preserved->screenId,
                                                                             authoritativeScreen);
        PhosphorPlacement::WindowTrackingService::downgradeMismatchedManagedSlots(*preserved, preserved->screenId,
                                                                                  authoritativeScreen);
        preserved->moveToScreen(authoritativeScreen);
        // Registry-guarded like the minimize probe at the top of this function:
        // a registry-less service is a supported state (tests call
        // setWindowRegistry(nullptr) on a live adaptor), and this branch is
        // reachable with a null registry because isSuspensionFloat above needs
        // no registry to set treatAsMinimized. Without a registry the preserve
        // keeps the record's own desktop/activity, which is the documented
        // degradation rather than a crash.
        if (m_windowRegistry) {
            const QString instanceId = PhosphorIdentity::WindowId::extractInstanceId(windowId);
            if (const auto context = m_windowRegistry->windowContext(instanceId)) {
                preserved->virtualDesktop = context->virtualDesktop;
                preserved->activity = context->activity;
            }
        }
        // Synthesize the OWNING engine's floating slot whenever the record
        // lacks one — not merely when the map is empty (recordFloatingClose's
        // convention): the tiling engines' reopen accept path reads strictly their own
        // slot, so a record carrying only FOREIGN slots would otherwise
        // preserve nothing the reopening engine can see. Also what makes
        // record()'s merge adopt the close screen for a pure-float record.
        // A window whose record holds no engine slot, or that an exclude rule
        // matches, closes minimized as the engine's float, as in the fallback
        // below.
        const bool engineFloat =
            closesAsEngineFloat(*preserved, owningEngine, m_cachedSnapEngine.data(), windowId, authoritativeScreen);
        // Same gate shape as recordFloatingClose: absent owning slot → add.
        // (An all-empty record is dropped by the hasRestorableContent gate
        // below either way — a bare floating slot is contentless residue.)
        // A close that tells the engine nothing adds none, except as the engine's float.
        if ((!isUnknown || engineFloat) && !preserved->engines.contains(owningEngine)) {
            PhosphorEngine::EngineSlot slot;
            slot.state = PhosphorEngine::WindowPlacement::stateFloating();
            preserved->engines.insert(owningEngine, slot);
        }
        if (engineFloat) {
            markEngineFloat(*preserved, owningEngine);
        }
        // Contentless residue must never enter the appId FIFO (mirrors the
        // primary capture path's gate): it would starve and evict real
        // placements.
        if (!preserved->hasRestorableContent()) {
            return;
        }
        const bool recorded = m_service->placementStore().record(*preserved);
        // The record merged the other screen's per-desktop zones back in (F282).
        for (const auto& [engineId, desktop] : staleDesktopZones) {
            m_service->forgetDesktopZones(preserved->windowId, engineId, desktop);
        }
        // Close-path-only prune (this branch requires a non-empty
        // authoritativeScreen above, which only the close path supplies) —
        // live captures must never prune siblings.
        const bool collapsed =
            !isUnknown && m_service->placementStore().collapsePureFloatSiblings(preserved->appId, preserved->windowId);
        if (recorded || collapsed) {
            m_service->markDirty(PhosphorPlacement::WindowTrackingService::DirtyWindowPlacements);
        }
        return;
    }
    // Capture from the engine that CURRENTLY OWNS this window, not merely the first
    // engine that returns a placement. The engines keep INDEPENDENT state (snap:
    // snapped / floated; autotile: tiled / floated), so a window now managed by
    // autotile can still carry stale snap state — e.g. leftover unmanaged geometry
    // from a prior snap session — which SnapEngine::capturePlacement would claim as
    // a floated record before autotile is ever asked.
    //
    // Owning engine = the engine matching the window's CURRENT screen mode:
    // WTS::isWindowInAutotileMode, which wraps the daemon's screenModeForWindow,
    // the routing the float resolver and writer also use. Using one
    // definition everywhere avoids the mid-mode-flip divergence an isWindowTracked()
    // check would introduce (it goes false at autotile teardown a beat before the
    // assignment flips). Every engine is still tried (first non-null wins), so the
    // mode pick is just ordering insurance — SnapEngine::capturePlacement is itself
    // gated to return nullopt on autotile-mode screens.
    QList<PhosphorEngine::PlacementEngineBase*> ordered;
    const QList<PhosphorEngine::PlacementEngineBase*> allEngines = registeredEngines();
    ordered.reserve(allEngines.size());
    // Prefer any non-fallback engine holding the window in view first.
    for (PhosphorEngine::PlacementEngineBase* eng : allEngines) {
        if (eng && eng != m_snapEngine.data() && !eng->heldScreenForWindow(windowId).isEmpty()) {
            ordered.append(eng);
        }
    }
    if (m_autotileEngine && m_service->isWindowInAutotileMode(windowId) && !ordered.contains(m_autotileEngine.data())) {
        ordered.append(m_autotileEngine.data());
    }
    if (m_snapEngine && !ordered.contains(m_snapEngine.data())) {
        ordered.append(m_snapEngine.data());
    }
    for (PhosphorEngine::PlacementEngineBase* eng : allEngines) {
        if (eng && !ordered.contains(eng)) {
            ordered.append(eng);
        }
    }
    for (PhosphorEngine::PlacementEngineBase* e : std::as_const(ordered)) {
        if (!e) {
            continue;
        }
        std::optional<PhosphorEngine::WindowPlacement> p = e->capturePlacement(windowId);
        if (p) {
            // The engine's capturePlacement fills ONLY its own slot (state + zone IDs
            // / tile order) — never a rectangle. This is one of the three float-back
            // writers (WindowTrackingService's float-back docs name the model), and
            // it writes ONLY when the window is floated in this engine. For a snapped/tiled window
            // the live frame IS the zone/tile rect, so writing it would poison the
            // float-back — exactly the per-mode geometry leak this model removes. By
            // gating the write on the slot state (not a fragile frame-vs-zone compare),
            // a managed rect can never become the shared free geometry. The merge in
            // record() leaves any other screen's free geometry and the other engine's
            // slot intact.
            const PhosphorEngine::EngineSlot slot = p->slotFor(e->engineId());
            // Floated windows carry a shared free-geometry rect; snapped/tiled windows
            // don't (the live frame IS the zone/tile rect). Snapping now produces only
            // snapped/floating (the `free` state is retired) and autotile produces
            // tiled/floating — so the owning-engine check is simply `floating`.
            //
            // The owning-engine slot state is NOT sufficient on its own across a
            // mode flip. The free geometry is SHARED by every engine, but
            // m_frameGeometry is just the last frame the effect reported — it is not
            // re-validated against the slot. When a window TILED by autotile flips to
            // a snapping-mode screen (or straddles screens), isWindowInAutotileMode
            // goes false, snap becomes the owning engine and reports `floating`, yet
            // m_frameGeometry still holds the autotile TILE rect (the window has not
            // been repositioned yet). Writing it would poison the float-back with a
            // tile rect — which a later snap reopen then restores as the floated
            // position (the "tiled geometry restored to floated in snapping mode"
            // bug). The other engine still owning the window as actively tiled means
            // the live frame is its managed rect, not a genuine free frame, so refuse
            // the write — exactly as recordFreeGeometry refuses tiled frames. The
            // window's prior, genuine free geometry stays intact for the float-back.
            const bool unmanagedState = (slot.state == PhosphorEngine::WindowPlacement::stateFloating())
                && !m_service->isWindowEngineTiled(windowId);
            if (unmanagedState) {
                const QRect frame = m_frameGeometry.value(shadowWindowId(windowId));
                if (frame.isValid()) {
                    // Screen key for the shared free/float geometry. The owning engine
                    // normally reports the window's screen, but a FLOATING window whose
                    // engine lost its screen assignment comes back with an empty
                    // screenId. The previous `!p->screenId.isEmpty()` gate then silently
                    // DROPPED its live float geometry, so it never persisted — and a
                    // later re-float (or logout→login) had no freeGeometry to restore,
                    // snapping the window back to a default instead of the user's last
                    // floated size/position. Fall back to the screen the live frame
                    // actually sits on (resolved from its center) so a free/floating
                    // window's geometry is ALWAYS captured. Stamp it back onto
                    // p->screenId so the merged record carries a real managed screen too
                    // (the capture's engine slot makes record() adopt p->screenId).
                    QString screenKey = p->screenId;
                    if (screenKey.isEmpty()) {
                        screenKey = Utils::effectiveScreenIdAt(m_service->screenManager(), frame.center());
                    }
                    if (!screenKey.isEmpty()) {
                        // The frame is a sample, so it takes the whole model: (P) it
                        // must lie on the screen it is filed under (a re-homed window's
                        // shadow can still be on the old screen, F365); (S) a maximized
                        // or fullscreen frame fills the output (F157); (M) a window
                        // floated off a zone or tile that has not moved yet is still on
                        // its managed frame (the float toggle clears the tiled bit
                        // before KWin applies the float-back). The next move while
                        // floating captures the real free spot.
                        const bool fillsOutput =
                            m_windowRegistry && m_windowRegistry->fillsOutputState(windowId).value_or(false);
                        if (!fillsOutput && m_service->geometryBelongsToScreen(frame, screenKey)
                            && !m_service->isManagedFrame(windowId, frame)) {
                            p->screenId = screenKey;
                            p->freeGeometryByScreen.insert(screenKey, frame);
                        }
                    }
                }
            }
            // A capture that yields no restorable content — a bare {floating} slot
            // with no frame geometry (the window has no reported frame: closing, or
            // never mapped) and no zones — carries nothing to restore. Recording it
            // would only append FIFO noise that, at MaxPerApp entries per app, starves
            // and eventually evicts (removeFirst) the window's REAL placement, silently
            // breaking float/free geometry restore on the next open. Skip it: any
            // existing record for this window keeps its last meaningful state (a genuine
            // float/free transition always captures a valid frame, so it is never
            // contentless — only a frame-less capture lands here). CONTINUE, not
            // return: a contentless capture has not "won" the first-non-null
            // ordering, and the other engine may still hold a real slot (a
            // tiled window whose mode-flip left the primary with residue).
            if (!p->hasRestorableContent()) {
                continue;
            }
            // Only mark dirty when the store actually changed. A content-identical
            // re-capture (the common case — refreshOpenWindowPlacements re-captures
            // every open window on each save) returns false, so an idle window does
            // NOT re-arm the save timer. Without this the save→refresh→record→
            // markDirty→reschedule cycle never settles (a ~2 Hz save/capture storm).
            if (m_service->placementStore().record(*p)) {
                m_service->markDirty(PhosphorPlacement::WindowTrackingService::DirtyWindowPlacements);
            }
            // Close-capture convergence (see WindowPlacementStore::collapsePureFloatSiblings).
            // Only on the close path (authoritativeScreen supplied): a window closing
            // floating supersedes stale pure-float duplicates of the same app on the
            // same screen, so a reopen restores to one consistent spot instead of
            // rotating between leftover records. Live captures (refresh / float-change)
            // pass no screen and never prune live siblings.
            if (!authoritativeScreen.isEmpty()
                && m_service->placementStore().collapsePureFloatSiblings(p->appId, p->windowId)) {
                // The prune mutated the store; flag dirty in case the record()
                // above was a content-identical no-op (then this is the only change).
                m_service->markDirty(PhosphorPlacement::WindowTrackingService::DirtyWindowPlacements);
            }
            return;
        }
    }
    // No engine actively manages the window right now → do NOT clear its records.
    // The single per-window record is per-mode MEMORY: a window on an autotile screen
    // keeps its frozen snap slot (its last snap-mode placement) and vice versa, and a
    // transient gap where neither engine tracks a just-opened window must not wipe
    // that memory. A capture miss never clears or rewrites the record; only
    // record(), take, and the explicit prunes and slot releases change it.
    // (Stale records are bounded by MaxPerApp and consumed on reopen.)
    //
    // Authoritative close-screen fallback. A window dragged cross-screen and then
    // closed reaches here with no engine tracking it: the source engine was
    // cleared when the window left its screen (onWindowRemoved) and the destination
    // engine never adopted it (a same-engine-type cross-screen move skips the
    // handoff, and a floated window is not inserted into the destination tile
    // layout). With every capturePlacement declined, the record's screen would
    // keep the stale source value and a reopen would restore to the wrong monitor.
    // The caller (windowClosed) supplies the window's true current screen from KWin;
    // record the float-back there so the next open restores to the right monitor.
    // Scoped to the engine-miss path so a normally-tracked close (an engine captured
    // above and returned) is never second-guessed.
    // No m_service re-check: the entry guard at the top of this function
    // already established it.
    if (!authoritativeScreen.isEmpty() && !m_service->isWindowEngineTiled(windowId)) {
        // This branch is the routine close capture of every free window no
        // engine tracks (any free window on a snapping screen lands here), so
        // an excluded window (under the minimum size, or matched by an exclude
        // rule) is refused only a NEW record. A window nothing ever recorded
        // would hand its record to ANOTHER instance of the app, through the
        // reopen's same-app FIFO: an app's splash screen closing just before
        // its main window opens handed the main window the splash's size and
        // spot, floating, and on a small enough splash out of tiling for good.
        // A window with a record of its own keeps it current instead, since
        // that record exists whatever this close does and refusing the update
        // only leaves it on an older frame (a window shrunk under the minimum
        // would otherwise lose its close capture). The verdict is snap's, the
        // one exclusion query this adaptor holds, and float-back memory serves
        // every mode, so it may only stop a record from being created, never
        // freeze one another mode wrote. Asked against the live frame, which is
        // still in the shadow here.
        //
        // A window with no record of its own that closes on a scrolling or an
        // autotile screen is refused too (#1387). Such an engine captures every
        // window it tracks, floating ones included, before this branch, so this
        // window closed without its engine. Typically it opened while the daemon
        // started (a login restore) and closed before the engine adopted it, as
        // Vesktop's splash does. Recorded here, it became a floating record with
        // a free frame, and the app's main window opening next took it as a
        // reopen and floated instead of taking a column or a tile. The cost is
        // only that a window which never had a record does not get one.
        const QString owningEngine = m_service->owningModeEngineId(windowId, authoritativeScreen);
        const std::optional<PhosphorEngine::WindowPlacement> own = m_service->placementStore().peekExact(windowId);
        if (!own) {
            if (owningEngine != PhosphorEngine::WindowPlacement::snapEngineId()) {
                qCDebug(lcDbusWindow) << "captureWindowPlacement: no float-back for" << windowId
                                      << "— closed on a tiling screen before its engine adopted it";
                return;
            }
            if (m_cachedSnapEngine && m_cachedSnapEngine->isWindowExcluded(windowId, authoritativeScreen)) {
                qCDebug(lcDbusWindow) << "captureWindowPlacement: no float-back for" << windowId
                                      << "— excluded from placement, with no record of its own";
                return;
            }
        }
        // A window with a record of its own that closes on a tiling screen
        // outside its engine floats no other window of its app either.
        // Take a browser pop-out that opens tiled. The compositor bridge stores
        // its spawn frame in its record. A title rule then excludes it, and the
        // bridge takes it out of tiling before a save captures its tile. Its
        // record holds no slot of the engine, so the close would add a floating
        // slot at the spawn frame for the app's next window to take. The close
        // marks that float as the engine's (closesAsEngineFloat), so the record
        // restores only this window.
        const bool engineDecided =
            own && closesAsEngineFloat(*own, owningEngine, m_cachedSnapEngine.data(), windowId, authoritativeScreen);
        const QRect frame = m_frameGeometry.value(shadowWindowId(windowId));
        // The managed-frame refusal, as in the primary capture path: a window tiled
        // by autotile, handed off, and closed
        // before ever being repositioned still sits on its tile rect —
        // recording that as the reopen float-back would restore it onto the
        // tile, not a free spot. The same holds for a tiled close on the
        // autotile screen itself: the effect's autotile-close relay has
        // already untracked the window by the time this capture runs (relay
        // before WindowTracking, in-order), so it lands here with its frame
        // still the tile rect — only the engine's retained memory (kept
        // through its windowClosed exactly for this read) lets the guard
        // refuse it. The whole call is skipped, not only the geometry, although
        // recordFloatingClose refuses a managed frame itself and records the
        // rest: that rest (the close screen adopted as the record's screen, a
        // floating slot for the owning engine, the pure-float sibling
        // collapse) states the window closed FREE, and one still on its zone
        // or tile rect did not. The record keeps its prior screen and slots,
        // and a genuine free frame at the next close records normally.
        // A free window that fills its output did close free. Only its frame is
        // refused, inside the call.
        const auto output = m_outputFrames.constFind(shadowWindowId(windowId));
        const bool isFreeOutput = output != m_outputFrames.cend() && !output->isFromManaged && output->frame == frame;
        if (frame.isValid() && (isFreeOutput || !m_service->isManagedFrame(windowId, frame))) {
            m_service->recordFloatingClose(windowId, authoritativeScreen, frame, engineDecided);
        } else if (own && !engineDecided && own->screenId == authoritativeScreen
                   && own->slotFor(owningEngine).isUserFloat()
                   && m_service->placementStore().collapsePureFloatSiblings(own->appId, windowId)) {
            // A window that the user floated and never moved closes on its
            // managed frame. Its record is the newest word of the user for the
            // app, so older floats of the app go, as after a close at a free
            // frame. Every other window on its managed frame did not close free.
            m_service->markDirty(PhosphorPlacement::WindowTrackingService::DirtyWindowPlacements);
        }
    }
}

QString WindowTracker::shadowWindowId(const QString& windowId) const
{
    return m_service ? m_service->canonicalizeForLookup(windowId) : windowId;
}

void WindowTracker::refreshOpenWindowPlacements()
{
    // Re-capture EVERY open window into the unified store at save time. This is the
    // generic, engine-agnostic snapshot: captureWindowPlacement asks each engine's
    // capturePlacement() for the window's current state (snapped float-back, floated
    // live geometry, autotiled position) and records it; when no engine manages a
    // window its existing record is left intact — never cleared there (see the
    // declaration doc). Saves are debounced and shutdown is guaranteed to run, so
    // this is the single point that makes open-window state (floating drag geometry,
    // autotile tile order) survive a daemon restart without any per-window capture
    // hook in the engines. m_frameGeometry holds every window the effect has
    // reported, i.e. every open window.
    if (!m_service) {
        return;
    }
    // Snapshot the keys before iterating: captureWindowPlacement fans out into
    // engine code and signal handlers that can reach the m_frameGeometry
    // writers, and mutating a QHash mid-iteration is undefined.
    const QList<QString> windowIds = m_frameGeometry.keys();
    for (const QString& windowId : windowIds) {
        if (m_frameGeometry.value(windowId).isValid()) {
            captureWindowPlacement(windowId);
        }
    }
}

void WindowTracker::pruneExcludedPlacements(const QStringList& patterns)
{
    if (patterns.isEmpty() || !m_service) {
        return;
    }

    // Drop unified placement records for any app the user just added an Exclude
    // rule for, across every engine's records. One store,
    // one prune — no per-engine pending-restore queue to walk.
    const int removed = m_service->placementStore().removeIf([&patterns](const PhosphorEngine::WindowPlacement& p) {
        for (const QString& pattern : patterns) {
            if (!pattern.isEmpty() && PhosphorIdentity::WindowId::appIdMatches(p.appId, pattern)) {
                return true;
            }
        }
        return false;
    });

    if (removed > 0) {
        m_service->markDirty(PhosphorPlacement::WindowTrackingService::DirtyWindowPlacements);
        qCInfo(lcDbusWindow) << "Pruned" << removed << "placement records for excluded apps";
    }
}

void WindowTracker::setWindowSticky(const QString& windowId, bool sticky)
{
    if (windowId.isEmpty()) {
        return;
    }
    // m_service is non-null post-construction (class invariant).
    m_service->setWindowSticky(windowId, sticky);
}

// ═══════════════════════════════════════════════════════════════════════════════
// Window Lifecycle - Delegate to Service
// ═══════════════════════════════════════════════════════════════════════════════

void WindowTracker::windowClosed(const QString& windowId, const QString& screenId)
{
    if (!validateWindowId(windowId, QStringLiteral("clean up closed window"))) {
        return;
    }

    // Clear active window tracking if the closed window was the active one.
    // Without this, navigation shortcuts after closing the active window would
    // operate on a stale ID, producing confusing OSD failure messages.
    const QString instanceId = PhosphorIdentity::WindowId::extractInstanceId(windowId);
    if (PhosphorIdentity::WindowId::extractInstanceId(m_lastActiveWindowId) == instanceId) {
        m_lastActiveWindowId.clear();
        // Its screen goes with it, so a shortcut falls back to the cursor's
        // screen rather than the closed window's (F291).
        m_lastActiveScreenId.clear();
    }
    // A screen report held for this window has nothing left to replay into.
    const QString closedCanonical = shadowWindowId(windowId);
    m_heldScreenReports.remove(QLatin1String("screen:") + closedCanonical);
    m_heldScreenReports.remove(QLatin1String("crossed:") + closedCanonical);
    m_heldScreenReports.remove(QLatin1String("crossing:") + closedCanonical);

    // The closed window's open claim goes with it.
    m_service->placementStore().releaseOpenClaim(windowId);
    for (PhosphorEngine::PlacementEngineBase* engine : registeredEngines()) {
        if (engine) {
            engine->clearOverflowTracking(windowId);
        }
    }
    forgetReleasedEngineFloat(windowId);
    // A closed window has nothing left to return to an output.
    dropEvacueeParks(windowId);
    // Non-snap engines can have granted it a parked place that it did not take.
    for (PhosphorEngine::PlacementEngineBase* engine : registeredEngines()) {
        if (engine && engine != m_snapEngine.data()) {
            engine->dropParked(shadowWindowId(windowId), QString(), 0, QString());
        }
    }

    // Capture the window's final live placement before teardown drops the
    // frame-geometry shadow + per-engine state below: a floated WindowPlacement at
    // its live geometry (the single source of truth a reopen restores from), or the
    // snapped state. Runs while the window is still floating (m_service->windowClosed
    // below tears that down) and before m_frameGeometry is dropped.
    //
    // Pass the effect's authoritative close screen: a cross-screen move can orphan
    // the window from every engine by close time, so every capturePlacement
    // misses and the real screen would be lost; the capture falls back to this screen
    // for the float-back. Validate it first (a stale id, from an output unplugged
    // mid-close or a virtual screen a subdivision change removed, would poison the
    // reopen screen), falling back to the live frame's center; an empty result
    // keeps the record's prior screen, which beats a dead one.
    QString closeScreen = screenId;
    if (!closeScreen.isEmpty() && m_service->screenManager()) {
        // resolveBusScreen, not physicalScreenFor: that one strips a virtual
        // screen's suffix, so one a subdivision change removed read as known.
        const QString known = resolveBusScreen(closeScreen, windowId);
        if (known.isEmpty()) {
            // No primary-screen fallback for a center on no output: that
            // would file the close on a screen the window was never on.
            const QRect closeFrame = m_frameGeometry.value(shadowWindowId(windowId));
            closeScreen = closeFrame.isValid()
                ? WindowTrackingInternal::screenContaining(m_service->screenManager(), closeFrame.center())
                : QString();
            qCDebug(lcDbusWindow) << "windowClosed: unknown close screen" << screenId << "for" << windowId
                                  << "— resolved to" << closeScreen;
        } else {
            closeScreen = known;
        }
    }
    captureWindowPlacement(windowId, closeScreen);
    // The engine kept answering the hold for this closed window so the capture
    // above classified its frame as a suspension; that answer is spent now.
    forgetClosedFullscreenHold(windowId);

    // Session-transient suspension-float classification dies with the window.
    clearMinimizeFloatState(windowId);
    m_service->clearSuspensionFloat(windowId);

    noteWindowCloses(windowId);
    m_service->windowClosed(windowId);

    // Drop the shadow maps AFTER the service teardown: windowClosed's cascade
    // can synchronously re-enter the float relay and re-insert a zombie.
    const QString shadowId = shadowWindowId(windowId);
    m_frameGeometry.remove(shadowId);
    m_lastManagedFrame.remove(shadowId);
    m_awaitedRects.remove(shadowId);
    m_droppedFrames.remove(shadowId);
    m_outputFrames.remove(shadowId);
    m_restoredManagedFrames.remove(PhosphorIdentity::WindowId::extractInstanceId(shadowId));
    m_pendingOpenGeometry.remove(shadowId);
    m_pendingOpenSize.remove(shadowId);
    m_broadcastFloating.remove(shadowId);
    // shadowId, NOT the raw windowId: shadowWindowId() IS the canonical id,
    // and tabColorRuleParams is called with ids taken from the ScrollEngine
    // tab-strip payload, which stores them canonicalized. For a WM_CLASS-
    // mutating app (Electron/CEF) the effect's current composite differs from
    // the canonical one, so removing by the raw id would miss in exactly the
    // case canonicalization exists for and leak the entry for the session.
    // Identical to windowId whenever the id never mutated.
    m_tabColorMemo.remove(shadowId);
    // The evaluator's shared memo needs the same close-time drop, and it is
    // keyed differently: resolveCachedFiltered is called with the RAW windowId
    // its callers were handed, not the canonical shadow id. Evict both — the
    // two coincide for a well-behaved app, and for a class-mutating one the
    // window can have seeded an entry under either. evictCached is a no-op for
    // a key with no entry. Without this the entry lingers until the evaluator's
    // own cap eviction or the next rules save retires its whole generation, and
    // a reused window id would read a dead window's verdict.
    if (m_ruleEvaluator) {
        m_ruleEvaluator->evictCached(shadowId);
        if (windowId != shadowId) {
            m_ruleEvaluator->evictCached(windowId);
        }
    }
    // The open's routing verdict is latched until the window closes (route
    // once per open), and the per-pass record is normally taken within the
    // open round trip. Both are keyed by the shadow id. Dropping the latch
    // here is what lets a reused window id route again on its next open.
    m_openRoutes.remove(shadowId);
    m_openRoutePass.remove(shadowId);
    m_snapOpenPlacements.remove(shadowId);
    m_endedOpenRoutes.remove(shadowId);

    // Drop registry state last: consumers subscribed to windowDisappeared may
    // rely on other WTS state still being present during their cleanup.
    // remove() emits windowDisappeared while the canonical mapping is still
    // live and retires it afterwards, so subscribers can still
    // canonicalizeForLookup on their way out.
    if (m_windowRegistry) {
        m_windowRegistry->remove(instanceId);
    }

    // DragResolver's drag teardown and TilingService::onTrackedWindowDestroyed
    // run off this in-process relay, after the teardown above so they see the
    // post-close state. A relay, not an adaptor signal, so it stays off the bus.
    Q_EMIT m_lifecycleRelay->windowClosed(windowId);

    qCDebug(lcDbusWindow) << "Cleaned up tracking data for closed window" << windowId;
}

void WindowTracker::setWindowMetadata(const QString& instanceId, const QString& appId, const QString& desktopFile,
                                      const QString& title, const QString& windowRole, int pid, int virtualDesktop,
                                      const QString& activity, int windowType, const QVariantMap& extended)
{
    if (!m_windowRegistry) {
        // Teardown or a registry-less unit test. The effect re-emits anyway.
        return;
    }
    if (instanceId.isEmpty()) {
        qCWarning(lcDbusWindow) << "setWindowMetadata: rejecting empty instance id";
        return;
    }

    PhosphorEngine::WindowMetadata meta;
    meta.appId = appId;
    meta.desktopFile = desktopFile;
    meta.title = title;
    meta.windowRole = windowRole;
    // pid / virtualDesktop crossed D-Bus as plain ints. The contract is
    // "0 = unknown" — negative values are malformed input (version skew,
    // a buggy caller) that would otherwise propagate into WindowMetadata
    // and WindowQuery. Clamp them to 0 at the boundary.
    if (pid < 0) {
        // Negative pid is now clamped to 0 at the effect-side source
        // (see window_identity.cpp pushWindowMetadata) so this path is the
        // defensive belt-and-braces for a malformed external caller — not a
        // KWin -1 leaking through. Logged at debug so the routine
        // session-restore "-1" no longer spams the warning log.
        qCDebug(lcDbusWindow) << "setWindowMetadata: negative pid" << pid << "for instance" << instanceId
                              << "— treating as 0 (unknown)";
    }
    // A desktop past the last one is as malformed as a negative one (F81).
    const int desktops = desktopCount();
    const bool desktopOutOfRange = virtualDesktop < 0 || (desktops > 0 && virtualDesktop > desktops);
    if (desktopOutOfRange) {
        qCWarning(lcDbusWindow) << "setWindowMetadata: virtualDesktop" << virtualDesktop << "out of range for instance"
                                << instanceId << "— treating as 0 (unknown)";
    }
    meta.pid = pid < 0 ? 0 : pid;
    meta.virtualDesktop = desktopOutOfRange ? 0 : virtualDesktop;
    meta.activity = activity;
    // windowType crossed D-Bus as a plain int — clamp out-of-range values
    // (version skew, a malformed caller) to Unknown rather than casting blind.
    if (!PhosphorProtocol::isValidWindowType(windowType)) {
        qCWarning(lcDbusWindow) << "setWindowMetadata: out-of-range windowType" << windowType << "for instance"
                                << instanceId << "— treating as Unknown";
    }
    meta.windowType = PhosphorProtocol::windowTypeFromInt(windowType);

    // Extended window-property snapshot (the trailing a{sv}). An EMPTY map — or
    // one carrying ONLY CaptionNormal — is a caption-only refresh (the effect
    // skips the snapshot on chatty title ticks but still sends captionNormal,
    // which derives from the caption and would otherwise stay permanently stale
    // on exactly that path): carry forward the registry's existing extended
    // fields so a per-frame title update does not wipe geometry/state, then take
    // the fresh captionNormal when present. Any other non-empty map fully
    // replaces them — each key present only when the effect could observe the
    // value, so an absent key disengages the optional (and its derived
    // WindowQuery field), mirroring the effect-side engage-only-when-known
    // contract in window_query.cpp. Lenient QVariant conversions are the
    // boundary policy here, matching the pid / windowType clamping above (a
    // malformed caller cannot corrupt placement).
    //
    // Known sentinel ambiguity, accepted: a FULL push whose optionals are all
    // disengaged would also arrive as an empty map and be read as a caption
    // refresh. Unreachable from the effect today (geometry keys are always
    // engaged for a live window), and the wire doc forbids senders using the
    // empty shape to mean "nothing known" — an explicit refresh marker would
    // be the upgrade path if a second bridge ever needs it.
    namespace Key = PhosphorProtocol::Service::WindowMetadataKey;
    const bool captionOnlyRefresh =
        extended.isEmpty() || (extended.size() == 1 && extended.contains(QString(Key::CaptionNormal)));
    if (captionOnlyRefresh) {
        if (const std::optional<PhosphorEngine::WindowMetadata> existing = m_windowRegistry->metadata(instanceId)) {
            // Carry the WHOLE existing record forward, then re-apply the
            // handful of fields THIS push is authoritative for (the plain
            // D-Bus arguments parsed above). A hand-copied per-field
            // carry-forward silently dropped every extended field later added
            // to WindowMetadata.
            const PhosphorEngine::WindowMetadata fresh = meta;
            meta = *existing;
            meta.appId = fresh.appId;
            meta.desktopFile = fresh.desktopFile;
            meta.title = fresh.title;
            meta.windowRole = fresh.windowRole;
            meta.pid = fresh.pid;
            meta.virtualDesktop = fresh.virtualDesktop;
            meta.activity = fresh.activity;
            meta.windowType = fresh.windowType;
            // The multi-desktop span is an EXTENDED field, so it is carried
            // forward rather than re-sent — but virtualDesktop above is
            // authoritative on this push, and the effect re-derives it from
            // x11DesktopNumber every time. A window that moved between the last
            // full push and this caption tick (a desktop renumber no longer
            // causes this: WindowRegistry::remapDesktops moves the span with
            // the scalar) therefore arrives with a fresh scalar beside a span
            // from before the move, which breaks WindowMetadata's stated
            // invariant that a non-empty span starts with the scalar. Compare
            // by membership, not position: KWin does not keep a window's
            // desktop list in a stable order, so a window on {1,3} can tick in
            // with 3 as its scalar without having moved (#1147). A scalar still
            // inside the span is moved to its front, which restores the
            // invariant and keeps the span. A scalar outside it means the
            // window really moved: the span describes a membership the window
            // no longer has, so it goes, and the next full push re-establishes
            // it. Consumers then read the scalar, the one field this push knows.
            if (const qsizetype at = meta.virtualDesktops.indexOf(meta.virtualDesktop); at > 0) {
                meta.virtualDesktops.move(at, 0);
            } else if (at < 0) {
                meta.virtualDesktops.clear();
            }
            // The activity span, likewise (F426).
            if (const qsizetype at = meta.activities.indexOf(meta.activity); at > 0) {
                meta.activities.move(at, 0);
            } else if (at < 0) {
                meta.activities.clear();
            }
        }
        // Fresh captionNormal from the caption tick, when the effect sent one.
        if (const auto it = extended.constFind(QString(Key::CaptionNormal)); it != extended.constEnd()) {
            meta.captionNormal = it.value().toString();
        }
    } else {
        // Single pass over the map with allocation-free QString==QLatin1String
        // comparisons. The previous per-key constFind lambdas converted every
        // QLatin1String key to a temporary QString (~23 allocations per full
        // push, and full pushes now also ride every minimize edge). Absent
        // keys leave the optionals disengaged, same as before.
        for (auto it = extended.constBegin(); it != extended.constEnd(); ++it) {
            const QString& k = it.key();
            const QVariant& v = it.value();
            if (k == Key::IsMinimized) {
                meta.isMinimized = v.toBool();
            } else if (k == Key::IsDemandingAttention) {
                meta.isDemandingAttention = v.toBool();
            } else if (k == Key::IsFullscreen) {
                meta.isFullscreen = v.toBool();
            } else if (k == Key::IsSticky) {
                meta.isSticky = v.toBool();
            } else if (k == Key::IsMaximized) {
                meta.isMaximized = v.toBool();
            } else if (k == Key::IsAxisMaximized) {
                meta.isAxisMaximized = v.toBool();
            } else if (k == Key::IsFocused) {
                meta.isFocused = v.toBool();
            } else if (k == Key::IsTransient) {
                meta.isTransient = v.toBool();
            } else if (k == Key::IsNotification) {
                meta.isNotification = v.toBool();
            } else if (k == Key::KeepAbove) {
                meta.keepAbove = v.toBool();
            } else if (k == Key::KeepBelow) {
                meta.keepBelow = v.toBool();
            } else if (k == Key::SkipTaskbar) {
                meta.skipTaskbar = v.toBool();
            } else if (k == Key::SkipPager) {
                meta.skipPager = v.toBool();
            } else if (k == Key::SkipSwitcher) {
                meta.skipSwitcher = v.toBool();
            } else if (k == Key::IsModal) {
                meta.isModal = v.toBool();
            } else if (k == Key::HasDecoration) {
                meta.hasDecoration = v.toBool();
            } else if (k == Key::IsResizable) {
                meta.isResizable = v.toBool();
            } else if (k == Key::IsMovable) {
                meta.isMovable = v.toBool();
            } else if (k == Key::IsMaximizable) {
                meta.isMaximizable = v.toBool();
            } else if (k == Key::Width) {
                // A non-positive size is unknown, not a size the min-size
                // exclusion gate may compare against.
                if (v.toInt() > 0) {
                    meta.width = v.toInt();
                }
            } else if (k == Key::Height) {
                if (v.toInt() > 0) {
                    meta.height = v.toInt();
                }
            } else if (k == Key::PositionX) {
                meta.positionX = v.toInt();
            } else if (k == Key::PositionY) {
                meta.positionY = v.toInt();
            } else if (k == Key::CaptionNormal) {
                meta.captionNormal = v.toString();
            } else if (k == Key::WindowTag) {
                meta.windowTag = v.toString();
            } else if (k == Key::VirtualDesktops) {
                // Multi-desktop span list (absent for single-desktop / sticky
                // windows, so an absent key correctly clears a previous span).
                // Over the bus it arrives as a QDBusArgument, which toList()
                // reads as empty, so WindowTracker unwraps it before
                // it gets here (F1003). A repeated
                // desktop is dropped like a repeated activity below, so a
                // malformed [1, 1] cannot pass the two-or-more span invariant.
                const QVariantList list = v.toList();
                meta.virtualDesktops.reserve(list.size());
                for (const QVariant& d : list) {
                    const int desktop = d.toInt();
                    if (desktop > 0 && (desktops <= 0 || desktop <= desktops)
                        && !meta.virtualDesktops.contains(desktop)) {
                        meta.virtualDesktops.append(desktop);
                    }
                }
            } else if (k == Key::Activities) {
                // Multi-activity list, absent unless the window is on several
                // (F426). Unwrapped by the adaptor like the desktop span.
                const QVariantList list = v.toList();
                for (const QVariant& a : list) {
                    const QString activityId = a.toString();
                    if (!activityId.isEmpty() && !meta.activities.contains(activityId)) {
                        meta.activities.append(activityId);
                    }
                }
            }
        }
    }
    // WindowMetadata's invariant on both arms: a span lists two or more
    // desktops and starts with the scalar one. Anything else (a span of one,
    // or one whose first entry was refused above) is no span (F81).
    if (meta.virtualDesktops.size() < 2 || meta.virtualDesktops.constFirst() != meta.virtualDesktop) {
        meta.virtualDesktops.clear();
    }
    // The same invariant on the activity axis (F426).
    if (meta.activities.size() < 2 || meta.activities.constFirst() != meta.activity) {
        meta.activities.clear();
    }

    // Universal canonical seed. setWindowMetadata is the per-window choke point —
    // the effect pushes it for every window it tracks, before any report naming
    // its context (only the sticky bit goes first), snap-mode included. Freezing the first-seen
    // composite (appId|instanceId) here gives EVERY window a canonical entry from
    // first contact, so the snap stores (which canonicalize their keys) resolve a
    // window even after the effect restarts and re-derives a mutated-class
    // composite for it. Idempotent: the instance id is stable, so a later push
    // carrying a mutated appId returns the original composite rather than
    // re-seeding (issue #628). That includes a first push whose appId is still
    // EMPTY: the appId-less composite is frozen like any other, because a
    // canonical that changed once the class arrived would strand the engine
    // state keyed under the earlier id. The registry's own remove() retires the
    // mapping when the window closes.
    m_windowRegistry->canonicalizeWindowId(PhosphorIdentity::WindowId::buildCompositeId(appId, instanceId));

    m_windowRegistry->upsert(instanceId, meta);
}

void WindowTracker::setFrameGeometry(const QString& windowId, int x, int y, int width, int height)
{
    takeFrameGeometry(windowId, QRect(x, y, width, height), true);
}

void WindowTracker::restateFrameGeometry(const QString& windowId, int x, int y, int width, int height)
{
    const QRect frame(x, y, width, height);
    const QString shadowId = shadowWindowId(windowId);
    const QRect before = m_frameGeometry.value(shadowId);
    if (before.isValid() && frame.isValid()) {
        // The marks tell what gave the window its place, and the place is the same.
        if (const auto managed = m_lastManagedFrame.find(shadowId);
            managed != m_lastManagedFrame.end() && *managed == before) {
            // A float that did not go to its tile yet had the border of one for a moment.
            if (m_service && isRecordedFree(shadowId, frame)) {
                m_lastManagedFrame.erase(managed);
            } else {
                *managed = frame;
            }
        }
        if (const auto output = m_outputFrames.find(shadowId);
            output != m_outputFrames.end() && output->frame == before) {
            output->frame = frame;
        }
    }
    takeFrameGeometry(windowId, frame, !before.isValid());
}

void WindowTracker::takeFrameGeometry(const QString& windowId, const QRect& frame, bool isMoved)
{
    if (windowId.isEmpty() || frame.isEmpty()) {
        return;
    }
    // Key on the CANONICAL id: a raw key would drop a class-mutating app's
    // float-back. Reads match.
    const QString shadowId = shadowWindowId(windowId);
    const bool isNewFrame = m_frameGeometry.value(shadowId) != frame;
    storeFrameGeometry(shadowId, frame);
    const bool isHeld =
        m_service && (m_service->isWindowEngineTiled(windowId) || m_service->occupiesZoneInView(windowId));
    const Fill fill = fillOf(windowId);
    const bool fillsOutput = fill != Fill::None;
    // An engine can maximize a tile itself, or make it full screen. That frame
    // is the one of the tile. So is a normal one that is exactly the rect.
    const auto awaited = m_awaitedRects.find(shadowId);
    const bool isTileFrame = awaited != m_awaitedRects.end()
        && (fillsOutput ? fill == awaited->fill && isAtPlaceOf(frame, awaited->last)
                    && (isHeld || isLateAnswer(shadowId, frame))
                        : isHeld && frame == awaited->last);
    // The state is normal again before the new frame comes.
    const bool isOutputFrame = !isTileFrame && (fillsOutput || m_outputFrames.value(shadowId).frame == frame);
    if (!isOutputFrame) {
        m_outputFrames.remove(shadowId);
    } else if (fillsOutput) {
        OutputFrame& output = m_outputFrames[shadowId];
        output.isFromManaged = isHeld || (output.isFromManaged && output.frame == frame);
        output.frame = frame;
    }
    // The window did not move since the last session.
    const auto restored = m_restoredManagedFrames.constFind(PhosphorIdentity::WindowId::extractInstanceId(shadowId));
    if (restored != m_restoredManagedFrames.cend()) {
        if (*restored == frame) {
            m_lastManagedFrame[shadowId] = frame;
        }
        // A window that fills its output goes back to it later.
        if (!isOutputFrame) {
            m_restoredManagedFrames.erase(restored);
        }
    }
    // The frame a managed window settled at, which can differ from the rect
    // the engine emitted (a size-constrained client centered in its tile, a
    // size-increment client short of its zone). Never from a drag: the drag
    // subject's frames are drop positions, a genuine float-back (F452). Never
    // the frame of a maximize or full screen by the user, because the window
    // goes back from it to the settled one, and can still answer a rect then.
    // A report can come after the window left its zone or tile. It counts too
    // when it answers that rect, because a later change of the gaps moves the zone.
    // Nor is it the one of a drop, when another change reports it again before the drop counts.
    if (shadowId == m_interactiveDragWindow) {
        m_droppedFrames.insert(shadowId);
        if (isNewFrame && isMoved) {
            m_interactiveDragMoved = true;
        }
    } else if (isNewFrame && (isMoved || (awaited != m_awaitedRects.end() && frame == awaited->last))) {
        // A new border alone is no move, so the window still stands where the user dropped it.
        m_droppedFrames.remove(shadowId);
    }
    if (shadowId != m_interactiveDragWindow && m_service && !isOutputFrame && !m_droppedFrames.contains(shadowId)) {
        if (isHeld || m_service->isManagedFrame(windowId, frame) || (isNewFrame && isLateAnswer(shadowId, frame))) {
            m_lastManagedFrame[shadowId] = frame;
        }
        if (isNewFrame && awaited != m_awaitedRects.end()) {
            const qsizetype answered = answeredRect(awaited->unanswered, frame);
            if (answered >= 0) {
                awaited->unanswered.remove(0, answered + 1);
            } else if (!isHeld && isMoved) {
                // The window moved on its own, so the next frames are free ones.
                awaited->unanswered.clear();
            }
        }
    }
    // A fresh report supersedes what the open path asked for, landed or not.
    m_pendingOpenGeometry.remove(shadowId);
    m_pendingOpenSize.remove(shadowId);
}

WindowTracker::Fill WindowTracker::fillOf(const QString& windowId) const
{
    if (!m_windowRegistry || !m_windowRegistry->fillsOutputState(windowId).value_or(false)) {
        return Fill::None;
    }
    const auto metadata = m_windowRegistry->metadata(PhosphorIdentity::WindowId::extractInstanceId(windowId));
    return metadata && metadata->isFullscreen.value_or(false) ? Fill::FullScreen : Fill::Maximized;
}

void WindowTracker::noteAwaitedRect(const QString& windowId, const QRect& rect, Fill fill)
{
    if (windowId.isEmpty() || !rect.isValid()) {
        return;
    }
    const QString shadowId = shadowWindowId(windowId);
    const QRect frame = m_frameGeometry.value(shadowId);
    AwaitedRects& awaited = m_awaitedRects[shadowId];
    // What no report followed in time gets no new time with this rect.
    if (!awaited.unanswered.isEmpty() && awaited.sinceNoted.hasExpired(AnswerTimeLimitMs)) {
        awaited.unanswered.clear();
    }
    // No report follows when the window stands there already, or as near as its
    // client can get.
    const bool isSettled = frame == rect
        || (awaited.last == rect && awaited.unanswered.isEmpty() && m_lastManagedFrame.value(shadowId) == frame);
    awaited.last = rect;
    awaited.fill = fill;
    if (frame == rect) {
        m_droppedFrames.remove(shadowId);
    }
    if (frame == rect && !isRecordedFree(shadowId, frame)) {
        m_lastManagedFrame[shadowId] = frame;
        m_outputFrames.remove(shadowId);
    }
    if (isSettled) {
        return;
    }
    // More than a compositor that lags behind can still answer.
    constexpr qsizetype MaxRects = 4;
    awaited.unanswered.removeAll(rect);
    awaited.unanswered.append(rect);
    if (awaited.unanswered.size() > MaxRects) {
        awaited.unanswered.removeFirst();
    }
    awaited.sinceNoted.start();
}

void WindowTracker::noteZoneRect(const QString& windowId, const QRect& rect)
{
    noteAwaitedRect(windowId, rect);
    // The compositor can put a window in its zone before the commit, as it does
    // for one that it restores. No report follows then, so a frame that is the
    // zone but for the steps of a client's size is the settled one.
    constexpr int MaxSizeSteps = 64;
    const QString shadowId = shadowWindowId(windowId);
    const QRect frame = m_frameGeometry.value(shadowId);
    if (frame.isValid() && rect.isValid() && isAtPlaceOf(frame, rect) && sizeDifference(frame, rect) <= MaxSizeSteps
        && !m_outputFrames.contains(shadowId) && !isRecordedFree(shadowId, frame)) {
        m_lastManagedFrame[shadowId] = frame;
    }
}

void WindowTracker::noteTileRequests(const PhosphorProtocol::TileRequestList& requests)
{
    for (const PhosphorProtocol::TileRequestEntry& entry : requests) {
        // The rect of a floating entry is a free place, or none.
        if (!entry.floating) {
            noteAwaitedRect(entry.windowId, QRect(entry.x, entry.y, entry.width, entry.height),
                            entry.windowedFullscreen                      ? Fill::FullScreen
                                : entry.monocle || entry.maximizedToEdges ? Fill::Maximized
                                                                          : Fill::None);
        }
    }
}

bool WindowTracker::isLateAnswer(const QString& shadowId, const QRect& frame) const
{
    return isAnswerDue(shadowId) && answeredRect(m_awaitedRects.value(shadowId).unanswered, frame) >= 0
        && !isRecordedFree(shadowId, frame);
}

bool WindowTracker::isAnswerDue(const QString& shadowId) const
{
    const auto awaited = m_awaitedRects.constFind(shadowId);
    return awaited != m_awaitedRects.cend() && !awaited->unanswered.isEmpty()
        && !awaited->sinceNoted.hasExpired(AnswerTimeLimitMs);
}

bool WindowTracker::isRecordedFree(const QString& shadowId, const QRect& frame) const
{
    const auto record = std::as_const(*m_service).placementStore().peekExact(shadowId);
    return record && record->freeGeometryByScreen.values().contains(frame);
}

void WindowTracker::storeFrameGeometry(const QString& shadowId, const QRect& frame)
{
    if (m_frameGeometry.value(shadowId) == frame) {
        return;
    }
    // The screen of a free window is where its frame is, and the frame can
    // come after the notice that the window went to a different screen. A drag
    // comes here for each step, so the engines are asked only when the screen
    // changes.
    const auto facts = m_shellWindowFacts.constFind(shadowId);
    if (facts == m_shellWindowFacts.cend()) {
        m_frameGeometry[shadowId] = frame;
        return;
    }
    const QString stoodOn = liveScreenForWindow(shadowId);
    const QString before = freeWindowScreen(shadowId);
    m_frameGeometry[shadowId] = frame;
    const QString now = freeWindowScreen(shadowId);
    if (now != before && isFreeApplicationWindow(shadowId)) {
        noteFreeWindowChange(shadowId, {.wasApplication = true, .wasFree = true, .toScreen = now});
    }
    // openWindows() shows a float that snapping keeps no screen for on the screen of its frame.
    if (const QString standsOn = liveScreenForWindow(shadowId); m_service && standsOn != stoodOn) {
        PhosphorProtocol::WindowStateEntry row = stateRowFor(shadowId);
        if (row.isFloating && row.screenId.isEmpty()) {
            row.screenId = standsOn;
            row.changeType = QStringLiteral("screen_changed");
            row.isSticky = false;
            Q_EMIT windowStateChanged(shadowId, row);
        }
    }
}

void WindowTracker::setInteractiveDragWindow(const QString& windowId)
{
    const QString endedDrag = m_interactiveDragWindow;
    const QRect startFrame = m_interactiveDragStartFrame;
    const QString startScreen = m_interactiveDragStartScreen;
    const bool moved = m_interactiveDragMoved;
    const bool cancelled = m_interactiveDragCancelled;

    m_interactiveDragWindow = windowId.isEmpty() ? QString() : shadowWindowId(windowId);
    m_interactiveDragStartFrame =
        m_interactiveDragWindow.isEmpty() ? QRect() : m_frameGeometry.value(m_interactiveDragWindow);
    m_interactiveDragStartScreen =
        m_interactiveDragWindow.isEmpty() ? QString() : liveScreenForWindow(m_interactiveDragWindow);
    m_interactiveDragMoved = false;
    m_interactiveDragCancelled = false;

    if (m_cachedSnapEngine) {
        m_cachedSnapEngine->setInteractiveDragWindow(windowId);
    }
    if (windowId.isEmpty() && !endedDrag.isEmpty() && !cancelled && moved && m_cachedSnapEngine) {
        const QRect endFrame = m_frameGeometry.value(endedDrag);
        if (endFrame.isValid() && endFrame != startFrame) {
            const QString endScreen = liveScreenForWindow(endedDrag);
            m_cachedSnapEngine->clearWaitingZone(endedDrag, endScreen);
            if (!startScreen.isEmpty() && startScreen != endScreen) {
                m_cachedSnapEngine->clearWaitingZone(endedDrag, startScreen);
            }
        }
    }
    // The user has the window now, so where it goes is no answer to a zone or a tile.
    if (const auto awaited = m_awaitedRects.find(m_interactiveDragWindow); awaited != m_awaitedRects.end()) {
        awaited->unanswered.clear();
    }
}

void WindowTracker::markInteractiveDragCancelled()
{
    m_interactiveDragCancelled = true;
}

void WindowTracker::reportPerOutputDesktopsMode(bool enabled)
{
    if (m_perOutputDesktopsMode.has_value() && *m_perOutputDesktopsMode == enabled) {
        return;
    }
    m_perOutputDesktopsMode = enabled;
    Q_EMIT m_lifecycleRelay->perOutputDesktopsModeReported(enabled);
}

bool WindowTracker::isInteractiveDragWindow(const QString& windowId) const
{
    return !windowId.isEmpty() && !m_interactiveDragWindow.isEmpty()
        && m_interactiveDragWindow == shadowWindowId(windowId);
}

void WindowTracker::notifyWindowResized(const QString& windowId, int oldX, int oldY, int oldWidth, int oldHeight,
                                        int newX, int newY, int newWidth, int newHeight)
{
    if (!validateWindowId(windowId, QStringLiteral("reflow after interactive resize"))) {
        return;
    }
    // Validate both frames at this untrusted D-Bus boundary. Both engines read
    // the old frame: autotile derives the resize delta from it, and the scroll
    // engine measures from it which axis the user's gesture moved. Reject a
    // non-positive one here so the boundary's contract is explicit.
    if (oldWidth <= 0 || oldHeight <= 0 || newWidth <= 0 || newHeight <= 0) {
        return;
    }

    const QRect newFrame(newX, newY, newWidth, newHeight);
    // Keep the frame shadow in sync with the committed geometry, in the
    // map's canonical key space (see setFrameGeometry).
    storeFrameGeometry(shadowWindowId(windowId), newFrame);

    const QRect oldFrame(oldX, oldY, oldWidth, oldHeight);
    // Scroll strips reconcile the interactive resize into the column's
    // stored intent; autotile reflows the tree. Route to the engine holding
    // the window IN VIEW: a hidden desktop's column of a multi-desktop window
    // would otherwise take the resize meant for the tiles in view (F361).
    for (PhosphorEngine::PlacementEngineBase* engine : registeredEngines()) {
        if (!engine || engine == m_snapEngine.data()) {
            continue;
        }
        const QString screenId = engine->heldScreenForWindow(windowId);
        if (!screenId.isEmpty()) {
            engine->onWindowResized(windowId, oldFrame, newFrame, screenId);
            return;
        }
    }
    if (oldFrame != newFrame && m_cachedSnapEngine) {
        m_cachedSnapEngine->clearWaitingZone(windowId, liveScreenForWindow(windowId));
    }
}

std::optional<PhosphorEngine::ResizeSessionHandle>
WindowTracker::beginInteractiveResize(const QString& windowId, PhosphorEngine::ResizeEdges edges,
                                      const QString& screenId)
{
    if (!validateWindowId(windowId, QStringLiteral("begin interactive resize"))
        || edges == PhosphorEngine::ResizeEdge::None) {
        return std::nullopt;
    }

    auto tryEngine = [&](PhosphorEngine::PlacementEngineBase* engine,
                         PhosphorEngine::ResizeEngineTag tag) -> std::optional<PhosphorEngine::ResizeSessionHandle> {
        if (!engine) {
            return std::nullopt;
        }
        const QString heldScreen = engine->heldScreenForWindow(windowId);
        if (heldScreen.isEmpty()) {
            return std::nullopt;
        }
        if (!screenId.isEmpty() && heldScreen != screenId) {
            return std::nullopt;
        }
        auto handle = engine->beginInteractiveResize(windowId, edges, heldScreen);
        if (handle.has_value()) {
            handle->engineTag = static_cast<uint8_t>(tag);
        }
        return handle;
    };

    if (auto h = tryEngine(m_scrollEngine, PhosphorEngine::ResizeEngineTag::Scroll)) {
        return h;
    }
    if (auto h = tryEngine(m_autotileEngine, PhosphorEngine::ResizeEngineTag::Autotile)) {
        return h;
    }
    if (auto h = tryEngine(m_snapEngine, PhosphorEngine::ResizeEngineTag::Snap)) {
        return h;
    }
    return std::nullopt;
}

PhosphorEngine::LayoutProposal WindowTracker::updateInteractiveResize(PhosphorEngine::ResizeSessionHandle handle,
                                                                      const QPoint& totalDelta)
{
    if (!handle.isValid()) {
        return {};
    }
    switch (handle.tag()) {
    case PhosphorEngine::ResizeEngineTag::Autotile:
        return m_autotileEngine ? m_autotileEngine->updateInteractiveResize(handle, totalDelta)
                                : PhosphorEngine::LayoutProposal{};
    case PhosphorEngine::ResizeEngineTag::Scroll:
        return m_scrollEngine ? m_scrollEngine->updateInteractiveResize(handle, totalDelta)
                              : PhosphorEngine::LayoutProposal{};
    case PhosphorEngine::ResizeEngineTag::Snap:
        return m_snapEngine ? m_snapEngine->updateInteractiveResize(handle, totalDelta)
                            : PhosphorEngine::LayoutProposal{};
    case PhosphorEngine::ResizeEngineTag::EngineLocal:
        return {};
    }
    return {};
}

bool WindowTracker::commitInteractiveResize(PhosphorEngine::ResizeSessionHandle handle,
                                            const QHash<QString, QRect>& finalFrames)
{
    if (!handle.isValid()) {
        return false;
    }
    for (auto it = finalFrames.constBegin(); it != finalFrames.constEnd(); ++it) {
        if (!it.key().isEmpty() && it.value().isValid()) {
            m_frameGeometry[shadowWindowId(it.key())] = it.value();
        }
    }
    switch (handle.tag()) {
    case PhosphorEngine::ResizeEngineTag::Autotile:
        return m_autotileEngine ? m_autotileEngine->commitInteractiveResize(handle, finalFrames) : false;
    case PhosphorEngine::ResizeEngineTag::Scroll:
        return m_scrollEngine ? m_scrollEngine->commitInteractiveResize(handle, finalFrames) : false;
    case PhosphorEngine::ResizeEngineTag::Snap:
        return m_snapEngine ? m_snapEngine->commitInteractiveResize(handle, finalFrames) : false;
    case PhosphorEngine::ResizeEngineTag::EngineLocal:
        return false;
    }
    return false;
}

void WindowTracker::cancelInteractiveResize(PhosphorEngine::ResizeSessionHandle handle)
{
    if (!handle.isValid()) {
        return;
    }
    switch (handle.tag()) {
    case PhosphorEngine::ResizeEngineTag::Autotile:
        if (m_autotileEngine) {
            m_autotileEngine->cancelInteractiveResize(handle);
        }
        return;
    case PhosphorEngine::ResizeEngineTag::Scroll:
        if (m_scrollEngine) {
            m_scrollEngine->cancelInteractiveResize(handle);
        }
        return;
    case PhosphorEngine::ResizeEngineTag::Snap:
        if (m_snapEngine) {
            m_snapEngine->cancelInteractiveResize(handle);
        }
        return;
    case PhosphorEngine::ResizeEngineTag::EngineLocal:
        return;
    }
}

bool WindowTracker::resizeWindowInteractiveStep(const QString& windowId, PhosphorEngine::ResizeEdges edges,
                                                const QPoint& stepDelta, const QString& screenId)
{
    auto handle = beginInteractiveResize(windowId, edges, screenId);
    if (!handle.has_value()) {
        return false;
    }
    const PhosphorEngine::LayoutProposal proposal = updateInteractiveResize(*handle, stepDelta);
    if (!proposal.valid) {
        cancelInteractiveResize(*handle);
        return false;
    }
    return commitInteractiveResize(*handle);
}

void WindowTracker::setDesktopSpanQuery(PhosphorEngine::DesktopSpanQuery query)
{
    m_desktopSpanQuery = std::move(query);
}

void WindowTracker::releaseSnapOutsideLiveContext(const QString& rawWindowId, const QString& screenId)
{
    PhosphorSnapEngine::SnapEngine* const snap = snapEngine();
    if (!snap || rawWindowId.isEmpty() || screenId.isEmpty()) {
        return;
    }
    const QString windowId = shadowWindowId(rawWindowId);
    // The bus screen, not the raw report: the effect can report a split
    // monitor's physical id, and against that every membership on one of its
    // virtual screens reads as off-screen and would be released with the rest
    // (C42). resolveBusScreen picks the virtual screen the frame is in.
    bool guessed = false;
    QString liveScreen = resolveBusScreen(screenId, windowId, &guessed);
    if (liveScreen.isEmpty()) {
        return;
    }
    // A physical id whose frame did not pick the virtual screen: with no
    // frame shadow yet (or one not on that monitor) resolveBusScreen guesses
    // one from the cursor or takes the first, and a guess can name the
    // sibling of the virtual screen the window is held on, which would
    // release its real membership (C63). The snap engine's own hold on that
    // monitor answers instead: the virtual screen whose shown context holds
    // the window, else the one its held key names. Holding it on none of
    // them, the window loses nothing there and the guess stands, so a stale
    // membership elsewhere is still released. Held on more than one of them,
    // which one it is on is unknown, and nothing is released.
    PhosphorScreens::ScreenManager* const screens = m_service->screenManager();
    if (guessed && screens) {
        const QString reportedId = PhosphorScreens::ScreenIdentity::idForName(screenId);
        QStringList holders;
        for (const QString& child : screens->virtualScreenIdsFor(reportedId)) {
            const auto* const state =
                static_cast<const PhosphorSnapEngine::SnapState*>(std::as_const(*snap).stateForScreen(child));
            if (state && (state->isWindowSnapped(windowId) || state->isFloating(windowId))) {
                holders.append(child);
            }
        }
        if (holders.isEmpty()) {
            if (const std::optional<PhosphorEngine::PlacementStateKey> held = snap->heldKeyForWindow(windowId);
                held && PhosphorScreens::ScreenIdentity::belongsToPhysicalScreen(held->screenId, reportedId)) {
                holders.append(held->screenId);
            }
        }
        if (holders.size() > 1) {
            qCDebug(lcDbusWindow) << "releaseSnapOutsideLiveContext:" << windowId << "reported on" << screenId
                                  << "is held on" << holders << "and none is known to be its own, releasing nothing";
            return;
        }
        if (!holders.isEmpty()) {
            liveScreen = holders.constFirst();
        }
    }
    const PhosphorEngine::DesktopSpan span =
        m_desktopSpanQuery ? m_desktopSpanQuery(windowId) : PhosphorEngine::DesktopSpan{};
    const PhosphorEngine::MembershipReconcileResult result = snap->releaseWindowOutsideSpan(windowId, liveScreen, span);
    if (result.released.isEmpty()) {
        return;
    }
    qCInfo(lcDbusWindow) << "placed again on" << liveScreen << ":" << windowId << "gives up" << result.released.size()
                         << "snap membership(s) it held elsewhere";
    // The bookkeeping TilingService::applyMembershipResult drives for a
    // membership pass's snap release, for the same reasons: the persisted
    // record still names the released zone, and so does the effect's zone
    // cache until it hears "unsnapped" for each context left.
    captureWindowPlacement(windowId, QString(), /*fromStateChange=*/true);
    QSet<QString> relayed;
    for (const auto& [releasedId, key] : result.released) {
        if (!relayed.contains(key.screenId)) {
            relayed.insert(key.screenId);
            relayWindowReleasedFromContext(releasedId, key.screenId);
        }
    }
}

void WindowTracker::relayWindowReleasedFromContext(const QString& windowId, const QString& screenId)
{
    if (windowId.isEmpty()) {
        return;
    }
    // Still snapped in the context in view (a multi-desktop window released
    // from another desktop): the effect's zone cache and the IsSnapped / Zone
    // rule fields follow the view, and they are right as they are.
    if (m_service && !m_service->zoneForWindow(windowId).isEmpty()) {
        return;
    }
    // "unsnapped", and an empty zoneId, which is what the effect's zone cache
    // reads as "this window occupies no zone" and removes the entry for. The
    // screen is carried so a subscriber that keys on it sees the context the
    // window was released FROM, which is the only screen this statement is
    // about. isFloating stays false: the release says the window stopped being
    // a resident there, not that it started floating, and the float domain is
    // per mode and answered elsewhere.
    Q_EMIT windowStateChanged(windowId,
                              PhosphorProtocol::WindowStateEntry{windowId, QString(), screenId, false,
                                                                 QStringLiteral("unsnapped"), QStringList{}, false});
}

} // namespace PhosphorEngineRuntime
