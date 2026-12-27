// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// Per-desktop placement bookkeeping: the compositor's report of a window's
// sticky (on-all-desktops) state, the dirty-marking wrappers the engines'
// per-desktop membership pass calls to keep the persisted per-desktop zones
// honest, and the membership-aware walk over every snap store's zone
// assignments that the occupancy and resnap consumers read.
//
// Its own translation unit because these are one concern: what the membership pass
// reads, what it writes back, and how a window present on several desktops
// is reported to the consumers that ask about every store at once. The
// float path's unsnap lives here too: it is the one writer that forgets a
// desktop's persisted zone outside the pass.

#include <PhosphorPlacement/WindowTrackingService.h>

#include <PhosphorEngine/WindowRegistry.h>
#include <PhosphorSnapEngine/SnapState.h>
#include <PhosphorWorkspaces/VirtualDesktopManager.h>
#include <PhosphorZones/LayoutRegistry.h>
#include "placementlogging.h"

namespace PhosphorPlacement {

void WindowTrackingService::unsnapForFloat(const QString& windowId)
{
    PhosphorSnapEngine::SnapState* snapState = snapForWindow(windowId);
    if (!snapState) {
        return;
    }

    // Read zone, screen and desktop in one generational-handle lookup BEFORE unsnapForFloat clears them.
    const auto handle = snapState->findHandle(windowId);
    const auto& tbl = snapState->table();
    if (!tbl.isSnapped(handle)) {
        return;
    }
    const QStringList zoneIds = tbl.zones(handle);
    const QString screenId = (tbl.flags(handle) & PhosphorSnapEngine::SnapStateTable::FlagHasScreen)
        ? tbl.slotScreen(handle.index)
        : QString();
    // The desktop this store's assignment belongs to, for the persisted map:
    // a window present on several desktops keeps its pre-float zones in
    // slot.zoneIds (the float-back), but its per-desktop entry has to go, or
    // a restart onto another desktop seeds the zone back as a live snap on
    // the desktop the user had floated it on.
    const int floatedDesktop = tbl.desktop(handle);

    // SnapState::unsnapForFloat saves pre-float state (windowId-keyed) and unassigns.
    auto unassignResult = snapState->unsnapForFloat(windowId);
    // The float of a minimize ends with it, so the record keeps the zone. A restart gives it back.
    if (!isSuspensionFloat(windowId)) {
        forgetZonesOf(windowId, snapState, floatedDesktop);
    }

    qCInfo(lcPlacement) << "Saved pre-float zones for" << windowId << "->" << zoneIds << "screen:" << screenId;

    // Last-used-zone coupling: unsnapForFloat already cleared this store's own
    // per-key last-used if it named the floated zone. The global holder still carries
    // the representative restored from disk, so clear it too if it named the zone.
    bool lastUsedCleared = unassignResult.lastUsedZoneCleared;
    lastUsedCleared |= clearGlobalLastUsedIfRemoved(zoneIds, snapState);

    Q_EMIT windowZoneChanged(windowId, QString());
    // One mark for every store this path touched: markDirty also kicks the
    // adaptor's debounced save through stateChanged, so splitting it just
    // restarts the same timer twice.
    markDirty(DirtyPreFloatZones | DirtyPreFloatScreens | DirtyZoneAssignments
              | (lastUsedCleared ? DirtyLastUsedZone : DirtyNone));
}

void WindowTrackingService::setWindowSticky(const QString& rawWindowId, bool sticky)
{
    // Canonicalize so sticky state survives the effect-restart-after-class-mutation
    // re-identification skew (issue #628). The daemon seeds the canonical mapping
    // in WindowTrackingAdaptor::setWindowMetadata, so canonicalizeForLookup
    // resolves to the first-seen composite without seeding here.
    //
    // Storage only. The per-desktop membership pass is driven by the daemon
    // from the registry's metadata change, which the effect pushes for the
    // same transition and which also carries the window's new desktop set;
    // a signal from here would fire BEFORE that push arrives (the effect
    // reports stickiness first) and reconcile against the old desktops.
    m_windowStickyStates[canonicalizeForLookup(rawWindowId)] = sticky;
}

bool WindowTrackingService::isWindowSticky(const QString& rawWindowId) const
{
    // The compositor's own report wins: on a live edge it reaches the daemon
    // before the metadata push (F293). A window that already existed when the
    // daemon registered never sends one, so the registry's copy of its last
    // metadata push answers instead (F610).
    if (!m_windowStickyStates.isEmpty()) {
        const auto it = m_windowStickyStates.constFind(canonicalizeForLookup(rawWindowId));
        if (it != m_windowStickyStates.constEnd()) {
            return it.value();
        }
    }
    if (m_windowRegistry) {
        if (const auto ctx = m_windowRegistry->desktopContext(rawWindowId); ctx && ctx->sticky) {
            return *ctx->sticky;
        }
    }
    return false;
}

void WindowTrackingService::forgetZonesOf(const QString& windowId, const PhosphorSnapEngine::SnapState* store,
                                          int desktop)
{
    const std::optional<PhosphorEngine::PlacementStateKey> key =
        m_snapResolver.keyFor ? m_snapResolver.keyFor(store) : std::nullopt;
    if (key && key->desktop >= 1) {
        forgetDesktopZones(windowId, PhosphorEngine::WindowPlacement::snapEngineId(), key->desktop, key->activity);
    } else {
        forgetDesktopZones(windowId, PhosphorEngine::WindowPlacement::snapEngineId(), desktop);
    }
}

void WindowTrackingService::forgetDesktopZones(const QString& windowId, const QString& engineId, int desktop,
                                               const std::optional<QString>& activity)
{
    if (windowId.isEmpty() || engineId.isEmpty() || desktop < 1) {
        return;
    }
    // A wrapper, not a direct store call from the engines, for the reason
    // releaseEngineSlot gives: the store has no dirty concept. The first cut
    // reached into the store directly and the forget never reached disk: the
    // in-memory record dropped the desktop, nothing marked the placements
    // dirty, and the next restart resurrected the window onto a desktop it
    // had left.
    if (m_placementStore.forgetDesktopZones(windowId, engineId, desktop, activity)) {
        markDirty(DirtyWindowPlacements);
    }
}

void WindowTrackingService::recordPlacement(PhosphorEngine::WindowPlacement placement)
{
    if (m_placementStore.record(std::move(placement))) {
        markDirty(DirtyWindowPlacements);
    }
}

void WindowTrackingService::recordPlace(const QString& windowId, const QString& engineId, const QString& screenId,
                                        const PhosphorEngine::DesktopContext& context,
                                        const PhosphorEngine::DesktopPlace& place)
{
    if (m_placementStore.recordPlace(windowId, engineId, screenId, context, place)) {
        markDirty(DirtyWindowPlacements);
    }
}

void WindowTrackingService::forgetUserFloats(const QString& windowId, const QString& engineId,
                                             const std::function<bool(const PhosphorEngine::DesktopContext&)>& pred)
{
    // The store marks nothing dirty, as forgetDesktopZones says.
    if (m_placementStore.forgetUserFloats(windowId, engineId, pred)) {
        markDirty(DirtyWindowPlacements);
    }
}

void WindowTrackingService::forgetUserFloatsOfOtherActivities(const QStringList& activities)
{
    if (m_placementStore.forgetUserFloatsOfOtherActivities(activities) > 0) {
        markDirty(DirtyWindowPlacements);
    }
}

void WindowTrackingService::renumberDesktopZones(int removedDesktop)
{
    if (removedDesktop < 1) {
        return;
    }
    if (m_placementStore.renumberDesktopZones(removedDesktop) > 0) {
        markDirty(DirtyWindowPlacements);
    }
    // Every structure keyed by a bare desktop number moves with the store
    // (IPlacementEngine::renumberDesktopsAfterRemoval's contract): a buffered
    // resnap queued across a mid-list removal would otherwise land one desktop
    // off. A row on the removed desktop keeps its number, as the store's
    // records do. That is the successor, where KWin moves the windows, unless
    // the removed desktop was the last. This form knows no desktop count. A
    // caller that knows the list uses remapDesktopZones. A 0 would read as the
    // screen's current desktop.
    for (PhosphorEngine::ResnapEntry& entry : m_resnapBuffer) {
        if (entry.virtualDesktop > removedDesktop) {
            --entry.virtualDesktop;
        }
    }
}

void WindowTrackingService::remapDesktopZones(const PhosphorEngine::DesktopRemap& remap)
{
    if (remap.isIdentity()) {
        return;
    }
    if (m_placementStore.remapDesktopZones(remap) > 0) {
        markDirty(DirtyWindowPlacements);
    }
    // The buffered resnap rows move the same way renumberDesktopZones moves
    // them. A row on a removed desktop takes its successor, where KWin moves
    // the window, as the store's records do. A 0 would read as the screen's
    // current desktop.
    for (PhosphorEngine::ResnapEntry& entry : m_resnapBuffer) {
        if (const int to = remap.successor(entry.virtualDesktop); to > 0) {
            entry.virtualDesktop = to;
        }
    }
}

QStringList WindowTrackingService::recordedSnapZones(const QString& windowId) const
{
    // Prefer the live, runtime assignment — it reflects this session's snaps.
    // Go through the canonicalizing point accessor (not the raw whole-map getter)
    // so a class-mutated window still resolves its live zones (issue #628).
    if (const PhosphorSnapEngine::SnapState* snapState = snapForWindow(windowId)) {
        // The store for the desktop the window's screen SHOWS, when it holds
        // the window: a multi-desktop window's primary falls back to another
        // desktop's store while the viewed desktop holds no membership, and
        // that store's zone is the wrong answer here (a return to snapping
        // would put the window in the other desktop's zone).
        const auto primaryHandle = snapState->findHandle(windowId);
        const auto& primaryTbl = snapState->table();
        const QString screenId = (primaryTbl.flags(primaryHandle) & PhosphorSnapEngine::SnapStateTable::FlagHasScreen)
            ? primaryTbl.slotScreen(primaryHandle.index)
            : QString();
        const PhosphorSnapEngine::SnapState* inView = snapForScreen(screenId);
        QStringList live;
        if (inView && inView != snapState && snapHoldsWindow(windowId, inView)) {
            snapState = inView;
            live = snapState->zonesForWindow(windowId);
        } else {
            live = primaryTbl.zones(primaryHandle);
        }
        if (!live.isEmpty() && snapState == inView) {
            return live;
        }
        // The live store is another desktop's. A window the registry places on
        // the desktop the screen shows (sticky, or one of its desktops) is
        // answered by its own record's zone for that desktop or by nothing:
        // the held count cannot tell it from a window that lives elsewhere, and
        // a sticky window snapped only on desktop 2 took desktop 2's zone on
        // desktop 1 (F964).
        const int shown = (snapState != inView && m_virtualDesktopManager && !screenId.isEmpty())
            ? m_virtualDesktopManager->currentDesktopForScreen(screenId)
            : 0;
        if (const auto ctx =
                (shown > 0 && m_windowRegistry) ? m_windowRegistry->desktopContext(windowId) : std::nullopt) {
            const auto desktops = ctx->desktopSet();
            if (ctx->sticky.value_or(false) || (desktops && desktops->contains(shown))) {
                const auto own = m_placementStore.peekExact(windowId);
                const PhosphorEngine::EngineSlot ownSlot =
                    own ? own->slotFor(PhosphorEngine::WindowPlacement::snapEngineId()) : PhosphorEngine::EngineSlot{};
                return ownSlot.state == PhosphorEngine::WindowPlacement::stateSnapped()
                    ? ownSlot.zonesIn({shown, m_layoutManager ? m_layoutManager->currentActivity() : QString()})
                    : QStringList{};
            }
        }
        // A window on one desktop the screen does not show keeps that
        // desktop's zone when it is the only one it holds.
        int held = 0;
        for (const PhosphorSnapEngine::SnapState* state : snapAllStates()) {
            held += snapHoldsWindow(windowId, state) ? 1 : 0;
        }
        if (!live.isEmpty() && held <= 1) {
            return live;
        }
    }
    // Cold cache (post-restart, or after handoffRelease cleared the live map):
    // fall back to the DURABLE snap slot in the window's OWN placement record.
    // windowId is the exact `appId|uuid`; KWin uuids are stable across a daemon
    // restart, so the exact-instance read resolves the right window. A record
    // whose snap slot is not snapped answers "no zones".
    //
    // Never a sibling's record: a window with no record of its own has no
    // zones. Another instance's zone describes where THAT window was, and
    // answering with it would resnap this window there or read it as snapped
    // on a monitor it never occupied (the reopen contract). Every open writes
    // a slot-less record under the live uuid, so the case this used to serve
    // (a relogin's fresh uuid) already reads as "no zones" after the first
    // save.
    if (const auto own = m_placementStore.peekExact(windowId)) {
        const PhosphorEngine::EngineSlot ownSlot = own->slotFor(PhosphorEngine::WindowPlacement::snapEngineId());
        return ownSlot.state == PhosphorEngine::WindowPlacement::stateSnapped() ? snapZonesOnDesktopInView(*own)
                                                                                : QStringList{};
    }
    return {};
}

QStringList WindowTrackingService::snapZonesOnDesktopInView(const PhosphorEngine::WindowPlacement& record) const
{
    const PhosphorEngine::EngineSlot slot = record.slotFor(PhosphorEngine::WindowPlacement::snapEngineId());
    const QString& screenId = record.screenId;
    // A multi-desktop record names a zone per desktop; its flat zoneIds are
    // whichever desktop was in view at the last capture. The consumers that
    // put a window back on a zone (the buffer resnap, the order resnap on a
    // return to snapping) act on the desktop the screen shows, so that is
    // the desktop whose zone answers; a desktop the map does not name is one
    // the window was unsnapped on. The same holds for its places.
    if (slot.zonesByDesktop.isEmpty() && slot.placeByContext.isEmpty()) {
        return slot.zoneIds;
    }
    const int desktop =
        m_virtualDesktopManager && !screenId.isEmpty() ? m_virtualDesktopManager->currentDesktopForScreen(screenId) : 0;
    QString activity = m_layoutManager ? m_layoutManager->currentActivity() : QString();
    if (activity.isEmpty()) {
        activity = record.activity;
    }
    return desktop > 0 ? slot.zonesIn({desktop, activity}) : slot.zoneIds;
}

void WindowTrackingService::forEachZoneAssignedWindow(
    const std::function<void(const QString&, const QStringList&, const QString&, int, const QString&,
                             PhosphorSnapEngine::SnapState*)>& fn) const
{
    // Read paths (the empty-zone queries, the drop's snap assist) reach this
    // with no snap store resolving, which walks nothing.
    if (!hasSnapState()) {
        return;
    }
    for (PhosphorSnapEngine::SnapState* state : snapAllStates()) {
        const auto& tbl = state->table();
        if (tbl.snappedWindowCount() == 0) {
            continue;
        }
        // The store's context: a window held on several desktops or
        // activities has one membership per store, and only the key says
        // which context each is (F127, F565).
        const std::optional<PhosphorEngine::PlacementStateKey> key =
            m_snapResolver.keyFor ? m_snapResolver.keyFor(state) : std::nullopt;
        const int keyDesktop = (key && key->desktop > 0) ? key->desktop : 0;
        const QString activity = key ? key->activity : QString();
        // Walk the SoA SnapStateTable directly without materializing legacy
        // QHash compatibility views or doing per-window secondary lookups.
        tbl.forEachSnapped([&](const QString& windowId, const QStringList& zones, const QString& screen, int recorded) {
            // Membership guard: a window's data is authoritative only in the
            // stores it is a MEMBER of. Re-keying a window to a new
            // per-(screen,desktop,activity) store only moves the membership —
            // it does NOT evict the window's zone/desktop data from the old
            // store (see PerScreenStates::setKeyForWindow / removeWindow, which
            // "do not touch state objects"). Iterating the raw stores therefore
            // sees a re-keyed window twice, once per store, with each store's
            // own (possibly stale) desktop value — the cross-desktop resnap
            // leak (a VD1 window read as VD2 from a leftover store, then
            // resnapped off its real desktop). A window present on several
            // desktops, on the other hand, is a member of one store per
            // desktop and each of those holds real data the user chose, so it
            // is reported from every member store with that store's desktop.
            // Kept in lockstep with SnapEngine::stateForWindowOnScreen's
            // eviction, which spares member stores for the same reason.
            // An untracked window resolves to the global holder, so only its
            // entries in that holder are reported (that store is its own
            // owner); a leftover it has in a per-screen store is a phantom and
            // is skipped like any other non-member store.
            const PhosphorSnapEngine::SnapState* owner = snapForWindow(windowId);
            if (owner && owner != state && !snapHoldsWindow(windowId, state)) {
                return;
            }
            const int desktop = (recorded != 0 && keyDesktop > 0) ? keyDesktop : recorded;
            fn(windowId, zones, screen, desktop, activity, state);
        });
    }
}

} // namespace PhosphorPlacement
