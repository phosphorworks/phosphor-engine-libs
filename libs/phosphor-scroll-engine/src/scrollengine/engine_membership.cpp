// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// Per-desktop membership: which of a screen's desktops each window holds a
// place in, and the adopt / release pair that maintains it.
//
// A window present on several desktops at once — sticky (all of them) or a
// span such as {1,2} — used to live in exactly one, whichever context was
// current when it opened. On every other desktop it was visible but absent
// from the strip, floating over the columns rather than being one. Here it
// gets a real column in each desktop it spans, so it can be placed and sized
// independently per desktop.
//
// Its own translation unit because engine_context.cpp was at the file-size
// ceiling and this is a separate concern from context lifetime and reaping:
// it has its own entry points, its own daemon triggers (a desktop switch AND
// a change to the window's desktop set), and it ADDS memberships where every
// path in that file moves or drops them.

#include <PhosphorEngine/IWindowTrackingService.h>
#include <PhosphorEngine/WindowPlacementStore.h>
#include <PhosphorEngine/WindowRegistry.h>
#include <PhosphorScrollEngine/ScrollEngine.h>
#include <PhosphorIdentity/VirtualScreenId.h>

#include "evacueepark_p.h"
#include "scrollenginelogging.h"

#include <algorithm>

namespace PhosphorScrollEngine {

using PhosphorEngine::DesktopSpan;
using PhosphorEngine::MembershipReconcileResult;
using PhosphorEngine::PlacementStateKey;

void ScrollEngine::installContextResolver()
{
    // Teach the state container which key each screen is showing, so a window
    // holding a membership on several desktops resolves to the one in view
    // rather than to whichever it was adopted into first. Capturing `this` is
    // safe: the container is a member and cannot outlive the engine.
    m_states.setContextKeyResolver([this](const QString& screenId) {
        return currentKeyForScreen(screenId);
    });
    m_states.setUserFloatLoader([this](const QString& windowId) {
        return m_windowTracker
            ? recordedUserFloats(m_windowTracker->placementStore(), windowId, engineId(), m_context.currentActivity())
            : QHash<PlacementStateKey, bool>{};
    });
}

struct ScrollEngine::PendingMembership
{
    QString windowId;
    QList<PlacementStateKey> stale;
    bool adopt = false;
};

void ScrollEngine::collectMembershipWork(const QString& windowId, const QString& screenId,
                                         const PlacementStateKey& currentKey, const DesktopSpan& span,
                                         bool adoptAllowed, QList<PendingMembership>& pending) const
{
    // An UNKNOWN span (the registry has not stamped a desktop for the window
    // yet) adopts nothing and releases nothing: reading it as "every desktop"
    // put windows into every desktop the user visited.
    if (!span.known) {
        return;
    }
    // A window mid-drag is DETACHED from every strip while it stays tracked
    // (DETACH-ONCE); adopting it into the strip under the preview would have
    // the commit's insert refused and the window degraded to floating while
    // still tiled here. The drop or cancel re-homes it, and the next pass
    // sees it settled.
    if (m_dragInsertPreview && m_dragInsertPreview->windowId == windowId) {
        return;
    }
    // A held (own-fullscreen) window is NOT exempt: see releaseMembership.
    const QList<PlacementStateKey> held = m_states.membershipsForWindow(windowId);
    PendingMembership entry;
    entry.windowId = windowId;
    const int pinned = m_context.stickyPinnedDesktop(screenId);
    for (const PlacementStateKey& key : held) {
        // A membership under the screen's sticky pin is not evidence the
        // window left anything: the pin keys every desktop's state by the
        // pinned desktop, and the engine's own unpin migration moves it.
        if (key.screenId == screenId && key.desktop != pinned && !span.coversKey(key)) {
            entry.stale.append(key);
        }
    }
    entry.adopt = adoptAllowed && span.coversKey(currentKey) && !m_states.hasMembership(windowId, currentKey);
    if (entry.adopt || !entry.stale.isEmpty()) {
        pending.append(entry);
    }
}

MembershipReconcileResult ScrollEngine::applyMembershipWork(const QString& screenId,
                                                            const PlacementStateKey& currentKey,
                                                            const QList<PendingMembership>& pending)
{
    MembershipReconcileResult result;
    if (pending.isEmpty()) {
        return result;
    }
    bool touchedCurrent = false;
    for (const PendingMembership& entry : pending) {
        // A MOVE: the window takes the context in view and gives up every
        // context it held. What its client's commits taught answered the
        // contexts it is leaving, so it is forgotten the way windowOpened's
        // migration forgets it, and ahead of the adopt for the same reason
        // (the insert re-anchors with the floors read live). Without this the
        // floors survived a desktop move into the context in view, because
        // the adopt below runs before the release and the release then never
        // finds the window's last membership, while a move into a background
        // desktop (no adopt) lost them on that release: the outcome hung on
        // which desktop the window went to. A window that keeps any context
        // it held (a span growing or shifting) keeps them, since a strip it
        // still holds a column in reads them.
        if (entry.adopt && !entry.stale.isEmpty()) {
            const QList<PlacementStateKey> held = m_states.membershipsForWindow(entry.windowId);
            const bool leavesEveryContext = std::all_of(held.cbegin(), held.cend(), [&entry](const auto& heldKey) {
                return entry.stale.contains(heldKey);
            });
            if (leavesEveryContext) {
                forgetCommittedExtents(entry.windowId);
            }
        }
        // Adopt BEFORE releasing: adoptIntoContext reads the float, the min
        // size and the FloatRestore from the contexts the window still holds,
        // and the one it is leaving is the one that knows (F1001). The release
        // then finds it still floating where it was adopted and keeps the
        // float mirror.
        bool isSuspended = false;
        if (entry.adopt && adoptIntoContext(entry.windowId, currentKey, isSuspended)) {
            result.adopted.append({entry.windowId, currentKey});
            if (isSuspended) {
                result.suspended.append({entry.windowId, currentKey});
            }
            touchedCurrent = true;
        }
        for (const PlacementStateKey& stale : entry.stale) {
            releaseMembership(entry.windowId, stale);
            // The adoption above can record the window while it still holds the
            // context that it leaves.
            forgetRecordedUserFloats(m_windowTracker, entry.windowId, engineId(),
                                     [&stale](const PhosphorEngine::PlacementStateKey& key) {
                                         return key == stale;
                                     });
            result.released.append({entry.windowId, stale});
            touchedCurrent |= (stale == currentKey);
        }
    }
    if (touchedCurrent) {
        // The strip the user is looking at changed shape. Force the batch:
        // the adopted window's rect memory belongs to a DIFFERENT desktop's
        // strip, so the emit-on-change gate cannot be trusted to notice —
        // the same reason the unpin migration arms m_forceEmitScreens.
        m_forceEmitScreens.insert(screenId);
        scheduleRetileForScreen(screenId);
    }
    return result;
}

MembershipReconcileResult ScrollEngine::reconcileDesktopMemberships(const QString& screenId,
                                                                    const PhosphorEngine::DesktopSpanQuery& spanOf)
{
    if (!spanOf || screenId.isEmpty()) {
        return {};
    }
    // Only a screen this engine scrolls adopts (a column granted on a screen
    // in another mode is one no strip ever shows); the RELEASE arm runs
    // regardless, because a window that moved off a desktop of a screen that
    // has since left the scrolling set still has to give that column up.
    // Under RestoreOnly / IgnoreAll a sticky window is floated out of the
    // strip at insertion (see insertOpenedWindow's stickyExcluded arm), so
    // there is no column for it to hold on any desktop and granting one would
    // contradict the setting. A span window ({1,2} shrinking to {1}) is
    // tiled normally under every setting.
    const bool adoptAllowed = m_scrollingScreens.contains(screenId)
        && effectiveStickyWindowHandling(screenId) == PhosphorEngine::StickyWindowHandling::TreatAsNormal;
    const PlacementStateKey currentKey = currentKeyForScreen(screenId);

    // Snapshot first: both arms mutate the membership map, and the adopt arm
    // additionally creates states, so neither may run inside its iteration.
    QList<PendingMembership> pending;
    for (const QString& windowId : m_states.trackedWindowIds()) {
        const QList<PlacementStateKey> held = m_states.membershipsForWindow(windowId);
        const bool onThisScreen = std::any_of(held.cbegin(), held.cend(), [&screenId](const auto& key) {
            return key.screenId == screenId;
        });
        if (!onThisScreen) {
            continue;
        }
        const DesktopSpan span = spanOf(windowId);
        forgetUserFloatsOutside(windowId, span);
        // A sticky window's adopt is what the setting gates; a span window is
        // tiled under every setting on a scrolling screen.
        collectMembershipWork(windowId, screenId, currentKey, span,
                              adoptAllowed || (!span.sticky && m_scrollingScreens.contains(screenId)), pending);
    }
    const MembershipReconcileResult result = applyMembershipWork(screenId, currentKey, pending);
    syncFloatMirrorForContext(screenId, currentKey);
    return result;
}

void ScrollEngine::syncFloatMirrorForContext(const QString& screenId, const PlacementStateKey& currentKey)
{
    // Float is per desktop here and per window in the daemon's mirror, which
    // keeps what it heard last. So the desktop that the screen just entered
    // tells the state of each window that has a place on several desktops, as
    // the tile engine does. The daemon drops a repeat.
    QList<QPair<QString, bool>> held;
    if (const ScrollState* state = m_states.stateForKey(currentKey)) {
        for (const QString& windowId : state->managedWindows()) {
            // Another engine can hold it on its other desktops.
            if (isOnSeveralDesktops(windowId)) {
                held.append({windowId, state->isFloating(windowId)});
            }
        }
    }
    for (const auto& [windowId, isFloating] : std::as_const(held)) {
        Q_EMIT windowFloatingStateSynced(windowId, isFloating, screenId);
    }
}

MembershipReconcileResult ScrollEngine::reconcileWindowMemberships(const QString& rawWindowId,
                                                                   const PhosphorEngine::DesktopSpanQuery& spanOf)
{
    if (!spanOf || rawWindowId.isEmpty()) {
        return {};
    }
    const QString windowId = canonicalizeForLookup(rawWindowId);
    const DesktopSpan span = spanOf(windowId);
    forgetUserFloatsOutside(windowId, span);
    // A stash entry the window's span no longer covers is a desktop or
    // activity it LEFT, and its column there is given up, BEFORE the untracked
    // return: a window whose strip was stashed by a mode change is tracked
    // nowhere, and the stash is its only memory of that context (F696). Only
    // the contexts left: a window still on a desktop keeps its column there,
    // however many others it spans (F714). A key under its screen's sticky pin
    // is the pin's, as in collectMembershipWork.
    if (span.known) {
        forgetStashedWindowWhere(windowId, [this, &span](const PlacementStateKey& key) {
            return !span.coversKey(key) && key.desktop != m_context.stickyPinnedDesktop(key.screenId);
        });
    }
    // A window is on exactly one screen: every membership shares it, and the
    // first one names it. An untracked window has no context to reconcile.
    QString screenId;
    for (const PlacementStateKey& key : m_states.membershipsForWindow(windowId)) {
        if (!key.screenId.isEmpty()) {
            screenId = key.screenId;
            break;
        }
    }
    if (screenId.isEmpty()) {
        return {};
    }
    const bool adoptAllowed = m_scrollingScreens.contains(screenId)
        && (!span.sticky
            || effectiveStickyWindowHandling(screenId) == PhosphorEngine::StickyWindowHandling::TreatAsNormal);
    const PlacementStateKey currentKey = currentKeyForScreen(screenId);
    QList<PendingMembership> pending;
    collectMembershipWork(windowId, screenId, currentKey, span, adoptAllowed, pending);
    return applyMembershipWork(screenId, currentKey, pending);
}

bool ScrollEngine::adoptIntoContext(const QString& windowId, const PlacementStateKey& key, bool& isSuspended)
{
    isSuspended = false;
    ScrollState* state = stateForKey(key, true);
    if (!state) {
        return false;
    }
    m_closedFullscreenHolds.remove(windowId); // any re-entry ends the closed-hold answer
    if (state->strip().containsWindow(windowId) || state->isFloating(windowId)) {
        // The state already holds the window without a membership naming it
        // (a leftover of an earlier teardown that dropped the membership and
        // not the tile). The membership is the only thing missing; grant it
        // rather than refusing forever.
        m_states.addMembership(windowId, key);
        qCWarning(lcScrollEngine) << "reconcileDesktopMemberships:" << windowId << "was held on desktop" << key.desktop
                                  << "of" << key.screenId << "without a membership — restoring the membership only";
        return true;
    }
    // Carry the window's state across from a strip that already holds it.
    // The compositor reports the min size at open and again only when it
    // changes, and this window is not opening; and a window the user FLOATED (or minimized, which the
    // daemon models as a float) on the desktop it came from is floating
    // here too: tiling it on the new desktop would give a hidden or
    // deliberately floated window a live column, with the daemon's per-window
    // float mirror still saying "floating".
    int minWidth = 0;
    int minHeight = 0;
    // A minimized window is adopted floating whatever holds it elsewhere: only
    // the desktop where the user minimized it floats it.
    const bool isMinimized = isMinimizedOrSuspended(windowId);
    bool sourceFloating = isMinimized;
    const QList<PlacementStateKey> heldElsewhere = m_states.membershipsForWindow(windowId);
    const bool floatsElsewhere = floatsOnOtherContext(windowId, key);
    // As on this desktop before it had another mode, else as on all the other
    // desktops: a window that has a tile on one of them gets a tile here too.
    // A float that this engine made carries over when nothing tells of the
    // user.
    const std::optional<FloatRestore> keptSlot = m_states.keptFloatSlot(windowId, key);
    const std::optional<bool> userFloat = takeUserFloat(windowId, key, decltype(m_states)::Arrival::NewPlace);
    const bool carriesFloat = userFloat.value_or(floatsElsewhere);
    const bool isEngineFloat = !userFloat.value_or(false);
    sourceFloating = sourceFloating || carriesFloat;
    for (const PlacementStateKey& other : heldElsewhere) {
        const ScrollState* source = m_states.stateForKey(other);
        if (!source) {
            continue;
        }
        if (source->isFloating(windowId)) {
            const FloatRestore slot = source->floatSlot(windowId);
            minWidth = slot.minWidth;
            minHeight = slot.minHeight;
            break;
        }
        bool found = false;
        for (const Column& column : source->strip().columns()) {
            for (const Tile& tile : column.tiles) {
                if (tile.windowId == windowId) {
                    minWidth = tile.minWidth;
                    minHeight = tile.minHeight;
                    found = true;
                    break;
                }
            }
            if (found) {
                break;
            }
        }
        if (found) {
            break;
        }
    }
    // The place that the window had on this desktop before its output went
    // away says more than its float on another desktop. The insert below takes
    // a granted column. A minimized window gives the column up, and it gets one
    // when it is shown again.
    if (sourceFloating && m_evacueePark) {
        const auto granted = m_evacueePark->grants.constFind(key);
        if (!isMinimized && granted != m_evacueePark->grants.cend() && granted->contains(windowId)
            && granted->value(windowId) == ScrollEvacueePark::Seat::Tile) {
            sourceFloating = false;
        } else {
            m_evacueePark->takeGrant(key, windowId);
        }
    }
    // Membership BEFORE the insert, matching windowOpened: the insert can
    // emit windowFloatingStateSynced, and a subscriber querying back
    // synchronously must already see the window as this engine's.
    m_states.addMembership(windowId, key);
    if (sourceFloating) {
        // Floating on the desktop it came from, so floating here, with the slot
        // that it had here, else with a copy of its slot there. The mode-float
        // marker is per window and already describes it; nothing announces, because the daemon's mirror already
        // says floating. A minimized window that floats on no desktop has
        // neither, and the float keeps its minimum size.
        state->addFloating(windowId, isEngineFloat);
        isSuspended = !carriesFloat;
        if (keptSlot && keptSlot->hasColumn()) {
            state->setFloatSlot(windowId, *keptSlot);
        } else if (carriesFloat) {
            for (const PlacementStateKey& other : heldElsewhere) {
                const ScrollState* const source = m_states.stateForKey(other);
                if (source && source->isFloating(windowId)) {
                    state->setFloatSlot(windowId, source->floatSlot(windowId));
                    break;
                }
            }
        }
        state->setFloatMinimumSize(windowId, minWidth, minHeight);
        // A float takes no stashed tile, so the stash must not wait for it.
        consumeStripStashTileForFloat(state, key, windowId);
        qCInfo(lcScrollEngine) << "reconcileDesktopMemberships: adopted" << windowId << "into desktop" << key.desktop
                               << "of" << key.screenId << "as floating";
        if (!floatsElsewhere) {
            // The daemon ends the float of a minimized window when it shows again.
            m_scrollFloatedWindows.insert(windowId);
            Q_EMIT windowFloatingStateSynced(windowId, true, key.screenId);
        }
        Q_EMIT placementChanged(key.screenId);
        return true;
    }
    // The applied-geometry memos describe the OTHER desktop's strip and are
    // keyed by window alone, so they would gate this context's first batch
    // against a rect that was never on this strip. A window arriving from
    // exactly one other context has never had its memo parked (the switch
    // swap skips single-membership windows), so it is parked under that
    // context now rather than dropped, and the switch back restores it. The
    // retile the caller schedules re-derives this context's own.
    parkOtherContextMemo(windowId, key);
    m_lastAppliedRect.remove(windowId);
    m_parkedScrollEdge.remove(windowId);
    m_lastAppliedWindowedFs.remove(windowId);
    m_lastAppliedMaximizedToEdges.remove(windowId);
    ScrollOpenParams openParams;
    QString displacedTab;
    // An ADOPTION, not an open: the float arms (oversized, rule, sticky
    // handling) already ran for this window on the desktop it came from and
    // answered "tile", and its placement record is cross-session memory that
    // a live window must not consume (the same-app FIFO could hand it a dead
    // sibling's float-back and teleport it).
    if (!insertOpenedWindow(state, windowId, key.screenId, minWidth, minHeight, &openParams, /*migration=*/true,
                            &displacedTab, /*adoption=*/true)) {
        m_states.removeMembership(windowId, key);
        return false;
    }
    qCInfo(lcScrollEngine) << "reconcileDesktopMemberships: adopted" << windowId << "into desktop" << key.desktop
                           << "of" << key.screenId;
    if (floatsElsewhere && state->strip().containsWindow(windowId)) {
        // The daemon's mirror is per window and still says floating.
        Q_EMIT windowFloatingStateSynced(windowId, false, key.screenId);
    }
    Q_EMIT placementChanged(key.screenId);
    return true;
}

void ScrollEngine::releaseMembership(const QString& windowId, const PlacementStateKey& key)
{
    if (!takeFromContext(windowId, key)) {
        return;
    }
    // placementChanged is this engine's only way to mark DirtyScrollStrips
    // (the tracking service's scheduleSaveState, DirtyAll, also sets that
    // bit). A release on a background desktop mutates persisted structure just as a
    // close does, and a save landing before that desktop's next batch would
    // otherwise persist the column the window just left.
    Q_EMIT placementChanged(key.screenId);
    qCInfo(lcScrollEngine) << "reconcileDesktopMemberships: released" << windowId << "from desktop" << key.desktop
                           << "of" << key.screenId << "— its desktop span no longer covers it";
}

bool ScrollEngine::takeFromContext(const QString& windowId, const PlacementStateKey& key)
{
    bool wasFloatingHere = false;
    ScrollState* state = m_states.stateForKey(key);
    if (state) {
        state->strip().removeWindow(windowId, layoutParamsForKey(key));
        wasFloatingHere = state->isFloating(windowId);
        state->removeFloating(windowId);
    }
    m_states.removeMembership(windowId, key);
    forgetContextMemo(key, windowId);
    // The committed extents are the window's, read by every strip it holds a
    // column in, so releasing one desktop must leave them for the others. Only
    // the LAST membership going takes them: the window then holds no place in
    // any strip here, and where it turns up next is a move, not a return.
    if (!m_states.hasWindow(windowId)) {
        forgetCommittedExtents(windowId);
    }
    if (!state) {
        // A membership whose state is gone (torn down earlier in the same
        // sweep) owes no relayout and no dirty mark: there is no strip on
        // that context, and a retile scheduled for a screen that is leaving
        // the set would re-announce the strip it just released.
        return false;
    }
    const bool releasedInView = (key == currentKeyForScreen(key.screenId));
    if (releasedInView) {
        // The window-level memos describe the strip the window just left.
        // All four, the set the header keeps together. A BACKGROUND release
        // leaves them alone: they are the window's actual frame and the
        // float-back poison guard reads them (lastManagedRect), and the next
        // entry into a held context replaces them from its parked copy.
        m_lastAppliedRect.remove(windowId);
        m_parkedScrollEdge.remove(windowId);
        m_lastAppliedWindowedFs.remove(windowId);
        m_lastAppliedMaximizedToEdges.remove(windowId);
    }
    // The window's float state is per store; the daemon's mirror is per
    // window. A float that lived only on the released desktop has to be
    // withdrawn from the mirror, or the effect keeps float chrome on a window
    // that is a tile everywhere it still lives. A floating arrival the
    // membership pass adopted keeps it, because the adopt ran first and the
    // window still floats in the context it was adopted into.
    bool stillFloating = false;
    for (const PlacementStateKey& other : m_states.membershipsForWindow(windowId)) {
        if (const ScrollState* s = m_states.stateForKey(other); s && s->isFloating(windowId)) {
            stillFloating = true;
            break;
        }
    }
    if (wasFloatingHere && !stillFloating) {
        // A reconcile-only release (an activity move) orphans ANY tracked
        // window here, floating or not.
        m_scrollFloatedWindows.remove(windowId);
        Q_EMIT windowFloatingStateSynced(windowId, false, key.screenId);
    }
    if (releasedInView) {
        m_forceEmitScreens.insert(key.screenId);
        scheduleRetileForScreen(key.screenId);
    }
    return true;
}

void ScrollEngine::parkContextMemo(const PlacementStateKey& key, const QString& windowId)
{
    if (const auto rect = m_lastAppliedRect.constFind(windowId); rect != m_lastAppliedRect.constEnd()) {
        m_contextRectMemory[key].insert(windowId, *rect);
    }
    if (const auto edge = m_parkedScrollEdge.constFind(windowId); edge != m_parkedScrollEdge.constEnd()) {
        m_contextParkedEdge[key].insert(windowId, *edge);
    }
}

void ScrollEngine::parkOtherContextMemo(const QString& windowId, const PlacementStateKey& key)
{
    const QList<PlacementStateKey> held = m_states.membershipsForWindow(windowId);
    if (held.size() == 2 && held.contains(key)) {
        parkContextMemo(held.first() == key ? held.last() : held.first(), windowId);
    }
}

void ScrollEngine::forgetContextMemo(const PlacementStateKey& key, const QString& windowId)
{
    // find() rather than operator[]: a release must not mint an empty inner
    // map for every context it ever touched.
    if (auto it = m_contextRectMemory.find(key); it != m_contextRectMemory.end()) {
        it->remove(windowId);
        if (it->isEmpty()) {
            m_contextRectMemory.erase(it);
        }
    }
    if (auto it = m_contextParkedEdge.find(key); it != m_contextParkedEdge.end()) {
        it->remove(windowId);
        if (it->isEmpty()) {
            m_contextParkedEdge.erase(it);
        }
    }
}

void ScrollEngine::dropFromOtherContexts(const QString& windowId, const PlacementStateKey& keepKey)
{
    // A window leaving the engine (close, handoff, prune, mode reassignment)
    // or leaving its screen (a cross-output move) leaves EVERY context it
    // held, not the one the caller happened to resolve. The callers all
    // clean the primary state themselves and then drop the memberships in
    // one go; without this the other desktops' strips kept a tile nothing
    // ever reaped — pruneStaleWindows walks tracked ids, which no longer
    // named the window, and adoptIntoContext refused to re-adopt a window
    // its strip already held.
    // The kept key's parked memo goes too. Every caller either takes the
    // window out of keepKey right after (a close, a handoff, a replace onto
    // the destination) or has just added it there from another output, where
    // no parked entry can exist; a parked entry left under it would be
    // restored onto a later re-adoption there as "on screen at the old rect".
    forgetContextMemo(keepKey, windowId);
    m_states.forgetUserFloats(windowId, [](const PlacementStateKey&) {
        return true;
    });
    dropFromContexts(windowId, [&keepKey](const PlacementStateKey& key) {
        return key != keepKey;
    });
}

void ScrollEngine::dropFromReleasedContext(const QString& windowId, const PlacementStateKey& releasedKey)
{
    dropFromContexts(windowId, [&](const PlacementStateKey& key) {
        return key == releasedKey || key.screenId != releasedKey.screenId || !m_states.stateForKey(key)
            || !isWindowOnBothContexts(windowId, releasedKey, key);
    });
}

bool ScrollEngine::isWindowOnBothContexts(const QString& windowId, const PlacementStateKey& first,
                                          const PlacementStateKey& second) const
{
    const DesktopSpan span = reportedSpan(windowId);
    return span.coversKey(first) && span.coversKey(second);
}

bool ScrollEngine::hasPlaceOnlyOnAnotherDesktop(const QString& windowId, const PlacementStateKey& key) const
{
    // The primary key is the one in view when the window has a place there.
    const auto held = m_states.windowKey(windowId);
    return held && *held != key && held->screenId == key.screenId && isWindowOnBothContexts(windowId, *held, key);
}

DesktopSpan ScrollEngine::reportedSpan(const QString& windowId) const
{
    DesktopSpan span;
    const auto reported = m_windowRegistry ? m_windowRegistry->desktopContext(windowId) : std::nullopt;
    if (!reported) {
        return span;
    }
    // The report of the service stands in for one that has no sticky value.
    span.sticky = reported->sticky ? *reported->sticky : m_windowTracker && m_windowTracker->isWindowSticky(windowId);
    span.desktops = reported->desktopSet().value_or(QSet<int>{});
    span.known = span.sticky || !span.desktops.isEmpty();
    span.activity = reported->activity;
    span.activities = reported->activities;
    return span;
}

void ScrollEngine::forgetUserFloatsOutside(const QString& windowId, const PhosphorEngine::DesktopSpan& span)
{
    if (!span.known) {
        return;
    }
    const auto isLeft = [this, &span](const PlacementStateKey& key) {
        return !span.coversKey(key) && key.desktop != m_context.stickyPinnedDesktop(key.screenId);
    };
    m_states.forgetUserFloats(windowId, isLeft);
    // Also for a window that this engine does not hold now, and for the places
    // that it had in another mode: its record gives them back.
    forgetRecordedUserFloats(m_windowTracker, windowId, QString(), isLeft);
}

std::optional<bool> ScrollEngine::userFloatIn(const QString& windowId, const PlacementStateKey& key) const
{
    const ScrollState* const state = m_states.stateForKey(key);
    if (!state || !state->containsWindow(windowId)) {
        return std::nullopt;
    }
    if (!state->isFloating(windowId)) {
        return false;
    }
    if (!state->isEngineFloat(windowId)) {
        return true;
    }
    // The float of a minimized window tells nothing about the place that the
    // window comes back to. The record has what the window was there before.
    if (m_windowTracker && isMinimizedOrSuspended(windowId)) {
        if (const auto stored = m_windowTracker->placementStore().peekExact(windowId)) {
            const auto floats = stored->slotFor(engineId()).placeByContext;
            if (const auto it = floats.constFind({key.desktop, key.activity});
                it != floats.constEnd() && stored->screenId == key.screenId) {
                return it->isFloat;
            }
        }
    }
    return std::nullopt;
}

QHash<PhosphorEngine::DesktopContext, PhosphorEngine::DesktopPlace>
ScrollEngine::userFloatsForRecord(const QString& windowId, const QString& screenId) const
{
    return m_states.userFloatsForRecord(windowId, screenId, [&](const PlacementStateKey& held) {
        return userFloatIn(windowId, held);
    });
}

std::optional<bool> ScrollEngine::takeUserFloat(const QString& windowId, const PlacementStateKey& key,
                                                ScrollStates::Arrival arrival)
{
    const bool isRemembered = m_states.remembersUserFloat(windowId, key);
    const bool isNew =
        m_windowTracker && arrival != ScrollStates::Arrival::Migration && !m_states.tellsOfUserFloat(windowId, key);
    std::optional<bool> floats = m_states.arrive(windowId, key, arrival, [&](const PlacementStateKey& held) {
        return userFloatIn(windowId, held);
    });
    if (isNew && !floats && startsAsFloatOfSnapping(m_windowTracker->placementStore(), windowId, engineId(), key)) {
        floats = true;
    }
    // The other desktops do not tell about a float that the engine made here.
    if (floats && (!*floats || !isRemembered) && m_windowTracker
        && recordsEngineFloat(m_windowTracker->placementStore(), windowId, engineId(), key)) {
        floats.reset();
    }
    if (floats.value_or(false)) {
        recordUserFloat(windowId, key);
    }
    return floats;
}

void ScrollEngine::recordUserFloat(const QString& windowId, const PlacementStateKey& key)
{
    if (!m_windowTracker) {
        return;
    }
    // The record can tell how the window is on another desktop.
    PhosphorEngine::WindowPlacement placement;
    if (const auto stored = m_windowTracker->placementStore().peekExact(windowId)) {
        placement = *stored;
    }
    placement.windowId = windowId;
    placement.appId = currentAppIdFor(windowId);
    placement.moveToScreen(key.screenId);
    placement.virtualDesktop = key.desktop;
    placement.activity = key.activity;
    PhosphorEngine::EngineSlot slot;
    slot.state = PhosphorEngine::WindowPlacement::stateFloating();
    slot.userFloat = true;
    slot.placeByContext = userFloatsForRecord(windowId, key.screenId);
    slot.placeByContext.insert({key.desktop, key.activity}, true);
    placement.engines.insert(engineId(), slot);
    m_windowTracker->recordPlacement(placement);
}

bool ScrollEngine::isOnSeveralDesktops(const QString& windowId) const
{
    if (m_states.membershipsForWindow(windowId).size() > 1) {
        return true;
    }
    const auto reported = m_windowRegistry ? m_windowRegistry->desktopContext(windowId) : std::nullopt;
    return reported && (reported->sticky.value_or(false) || reported->desktopSet().value_or(QSet<int>{}).size() > 1);
}

bool ScrollEngine::floatsOnOtherContext(const QString& windowId, const PlacementStateKey& key) const
{
    return std::ranges::any_of(m_states.membershipsForWindow(windowId), [&](const PlacementStateKey& held) {
        const ScrollState* const state = m_states.stateForKey(held);
        return held != key && state && state->isFloating(windowId);
    });
}

void ScrollEngine::dropFromContexts(const QString& windowId,
                                    const std::function<bool(const PlacementStateKey&)>& isDropped)
{
    for (const PlacementStateKey& key : m_states.membershipsForWindow(windowId)) {
        if (!isDropped(key)) {
            continue;
        }
        ScrollState* state = m_states.stateForKey(key);
        if (state) {
            state->strip().removeWindow(windowId, layoutParamsForKey(key));
            state->removeFloating(windowId);
        }
        m_states.removeMembership(windowId, key);
        forgetContextMemo(key, windowId);
        if (!state) {
            continue; // torn down already: nothing to reflow or mark
        }
        if (key == currentKeyForScreen(key.screenId)) {
            m_forceEmitScreens.insert(key.screenId);
            scheduleRetileForScreen(key.screenId);
        }
        Q_EMIT placementChanged(key.screenId);
    }
}

void ScrollEngine::swapContextRectMemory(const QString& screenId, const PlacementStateKey& oldKey,
                                         const PlacementStateKey& newKey)
{
    if (oldKey == newKey) {
        return;
    }
    // m_lastAppliedRect and m_parkedScrollEdge are keyed by window alone,
    // and applyLayout derives the park / arrive discriminator from them. A
    // window with a column in several of this screen's strips has a
    // different last-applied rect in each; comparing one desktop's relayout
    // against the rect the other desktop applied read a window parked here
    // but on screen there as ARRIVING and gave it a spurious edge slide. So
    // each context keeps its own copy: the leaving context's memo is parked
    // under its key, and the entering context's is put back (or, with none,
    // the window reads as arriving, which on its first batch there it is).
    //
    // The two arms are independent: a switch that passes THROUGH a desktop
    // the window is not on (1 → 2 → 3 for a window on {1,3}) parks on the way
    // out of 1 and restores on the way into 3, with nothing to do at 2.
    //
    // Parking COPIES; it never clears the window-level entry. That entry is
    // also the float-back poison guard: windowClosed and handoffRelease keep
    // it on purpose so the adaptor can tell a close frame still on the tile
    // rect from a genuine free position (lastManagedRect), and a window on
    // {1,3} closed from desktop 2 has no other copy in reach. The entering
    // arm replaces it when it has something to put back, so a window on
    // both keys still reads its own context's rect.
    // The push names the PHYSICAL output; a subdivided output's strips are
    // keyed by its children, so the filter is samePhysical (plain equality
    // for an unsubdivided one).
    for (const QString& windowId : m_states.trackedWindowIds()) {
        const QList<PlacementStateKey> held = m_states.membershipsForWindow(windowId);
        if (held.isEmpty() || !PhosphorIdentity::VirtualScreenId::samePhysical(held.first().screenId, screenId)) {
            continue;
        }
        if (held.size() >= 2 && held.contains(oldKey)) {
            parkContextMemo(oldKey, windowId);
        }
        if (!held.contains(newKey)) {
            continue;
        }
        // Restore the entering context's memo when one is parked. Gated on
        // the membership, not the count: a window that shrank to one
        // membership after its memo was parked still owns that memo, and
        // leaving it parked would restore a stale rect onto whatever later
        // re-adoption made the window multi-membership again.
        if (auto entering = m_contextRectMemory.find(newKey); entering != m_contextRectMemory.end()) {
            if (const auto rect = entering->constFind(windowId); rect != entering->constEnd()) {
                m_lastAppliedRect.insert(windowId, *rect);
                entering->erase(rect);
            } else if (held.size() >= 2) {
                m_lastAppliedRect.remove(windowId); // the other context's rect: arriving here
            }
            if (entering->isEmpty()) {
                m_contextRectMemory.erase(entering);
            }
        } else if (held.size() >= 2) {
            m_lastAppliedRect.remove(windowId);
        }
        if (auto entering = m_contextParkedEdge.find(newKey); entering != m_contextParkedEdge.end()) {
            if (const auto edge = entering->constFind(windowId); edge != entering->constEnd()) {
                m_parkedScrollEdge.insert(windowId, *edge);
                entering->erase(edge);
            } else if (held.size() >= 2) {
                m_parkedScrollEdge.remove(windowId);
            }
            if (entering->isEmpty()) {
                m_contextParkedEdge.erase(entering);
            }
        } else if (held.size() >= 2) {
            m_parkedScrollEdge.remove(windowId);
        }
    }
}

} // namespace PhosphorScrollEngine
