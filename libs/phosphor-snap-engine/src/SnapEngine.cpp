// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorSnapEngine/SnapEngine.h>
#include <PhosphorSnapEngine/SnapState.h>
#include <PhosphorSnapEngine/snapnavigationtargets.h>
#include <PhosphorSnapEngine/INavigationStateProvider.h>
#include <PhosphorSnapEngine/IZoneAdjacencyResolver.h>
#include <PhosphorSnapEngine/ISnapSettings.h>
#include <PhosphorEngine/PlacementModeRegistry.h>
#include <PhosphorEngine/WindowPlacement.h>
#include <PhosphorIdentity/VirtualScreenId.h>
#include <PhosphorLayoutApi/ModeId.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutUtils.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/AssignmentEntry.h>
#include "evacueepark_p.h"
#include "pendingcarries_p.h"
#include "snapenginelogging.h"

#include <QUuid>
#include <QVarLengthArray>

namespace PhosphorSnapEngine {

using PhosphorEngine::NavigationContext;

// In production (Daemon::init → initEnginesAndWiring, built by EngineFactory)
// every dependency is non-null. Headless unit tests pass nullptr to build an
// engine for peripheral classes (adaptors, bridges); the entry points those
// tests reach guard what they dereference, and float.cpp's TRACKER CONTRACT
// names the paths that do not. Do not Q_ASSERT here.
SnapEngine::SnapEngine(PhosphorZones::LayoutRegistry* layoutManager,
                       PhosphorEngine::IWindowTrackingService* windowTracker,
                       PhosphorZones::IZoneDetector* zoneDetector, PhosphorEngine::IVirtualDesktopManager* vdm,
                       QObject* parent)
    : PlacementEngineBase(parent)
    , m_layoutManager(layoutManager)
    , m_windowTracker(windowTracker)
    , m_globals(new SnapState(QString(), this))
    , m_zoneDetector(zoneDetector)
    , m_virtualDesktopManager(vdm)
{
    // The global-scalar holder lives in the per-screen map under the empty-screen
    // key so whole-store enumerations (snappedWindows / floatingWindows /
    // buildOccupiedZoneSet / the flat-map views) iterate it transparently. It
    // carries no zone/screen assignments — only the still-global last-used-zone and
    // user-snapped scalars, plus any screenless float bookkeeping.
    m_states.insertState(PhosphorEngine::PlacementStateKey{}, m_globals);
    installContextResolver();
}

void SnapEngine::setWindowRegistry(QObject* registryObject)
{
    // The interface passes a QObject carrying the registry; cast to the concrete
    // interface (IWindowRegistry is not itself a QObject, so dynamic_cast, matching
    // AutotileEngine). A null cast clears the registry, same as the old signature.
    auto* registry = dynamic_cast<PhosphorEngine::IWindowRegistry*>(registryObject);
    m_windowRegistry = registry;
    for (SnapState* state : m_states.states()) {
        if (state) {
            state->setWindowRegistry(registry);
        }
    }
}

QString SnapEngine::canonicalWindowId(const QString& rawWindowId) const
{
    return m_windowRegistry ? m_windowRegistry->canonicalizeForLookup(rawWindowId) : rawWindowId;
}

SnapState* SnapEngine::ensureStateForKey(const PhosphorEngine::PlacementStateKey& key)
{
    // The empty-screen key is the still-global-scalar holder (last-used-zone +
    // user-snapped classes, plus any screenless float bookkeeping). Every real
    // (screen, desktop, activity) key gets its own SnapState, lazily created and
    // parented to the engine, seeded with the shared window registry so its keys
    // canonicalize like every other store (issue #628).
    if (key.screenId.isEmpty()) {
        return m_globals;
    }
    return m_states.forKey(key, [this, &key]() -> SnapState* {
        auto* state = new SnapState(key.screenId, this);
        state->setWindowRegistry(m_windowRegistry);
        return state;
    });
}

SnapState* SnapEngine::stateForWindow(const QString& windowId)
{
    // The reverse map is authoritative: it names the per-screen store a window was
    // placed into on first snap/float. A window with no reverse-map entry falls back
    // to m_globals — the holder where screenless float bookkeeping lives (and the
    // store the single-store test convenience writes to). A genuinely untracked
    // window then reads empty per-window data from the holder, except a screenless
    // float parked there (isFloating and commitSnapImpl read it).
    // migrateWindowToScreen deliberately bypasses this fallback (it queries the
    // reverse map directly) so an untracked window is never "migrated" out of globals.
    if (SnapState* state = m_states.forWindow(canonicalWindowId(windowId))) {
        return state;
    }
    return m_globals;
}

const SnapState* SnapEngine::stateForWindow(const QString& windowId) const
{
    if (const SnapState* state = m_states.forWindow(canonicalWindowId(windowId))) {
        return state;
    }
    return m_globals;
}

SnapState* SnapEngine::stateForWindowOnScreen(const QString& windowId, const QString& screenId, int desktop)
{
    const QString canonical = canonicalWindowId(windowId);
    SnapState* owner = nullptr;
    if (desktop >= 1 && !screenId.isEmpty()) {
        // A PINNED desktop names the store outright: the assignment belongs
        // to that desktop's context whatever the screen is showing, and the
        // membership pass reads a store's key as the desktop its assignment
        // is for. Resolving through the primary instead wrote a RouteToDesktop
        // commit, a cross-desktop move and a background-desktop restore into
        // the VIEWED desktop's store, where the next switch released it.
        //
        // A pinned write naming a screen OTHER than the one the window is
        // tracked on is the window changing screens: a keyboard move across
        // outputs, or a drop or zone-number snap on the other monitor.
        // commitSnapImpl always pins (it falls back to the screen's current
        // desktop), so every such commit lands here. A window is on exactly
        // one screen, so it is re-homed first, the way handoffReceive does,
        // carrying its per-window state and releasing what it held on the
        // screen it left. Adding the pinned key beside the old one instead
        // left the window a member of both screens with the primary still on
        // the old one: every read answered with the zone it had left, and the
        // membership pass took the pair for a multi-desktop window and
        // re-applied the old zone, throwing the window back across monitors
        // (discussion #1124). The move lands in the pinned key itself: a
        // migrate to the screen's CURRENT key followed by this membership
        // left a pinned commit to another desktop a member of two.
        const PhosphorEngine::PlacementStateKey pinned{screenId, desktop, currentActivity()};
        if (const auto primary = m_states.windowKey(canonical); primary && primary->screenId != screenId) {
            migrateWindowToKey(windowId, pinned);
        }
        owner = ensureStateForKey(pinned);
        if (owner) {
            m_states.addMembership(canonical, pinned);
        }
    }
    // Otherwise an already-tracked window keeps its existing owning store — a
    // screen-carrying write only updates the per-window screen VALUE in place,
    // it does not re-home the window (cross-monitor re-homing is an explicit
    // migrateWindowToScreen).
    if (!owner) {
        if (const auto existing = m_states.windowKey(canonical)) {
            owner = m_states.stateForKey(*existing);
        }
    }
    if (!owner) {
        // First placement: derive the key from the screen, lazily create the
        // store, and record the reverse-map entry. A screenless call resolves to
        // the global holder and is NOT recorded in the reverse map (untracked
        // stays untracked).
        const PhosphorEngine::PlacementStateKey key = currentKeyForScreen(screenId);
        owner = ensureStateForKey(key);
        if (owner && !key.screenId.isEmpty()) {
            // ADD, not replace. Only a window with no membership reaches this
            // branch (a pinned write set an owner above, and a member resolves
            // through windowKey), so the two agree here; the add keeps it that
            // way should another path ever reach it with the window's other
            // desktops held.
            m_states.addMembership(canonical, key);
        }
    }
    // One owner PER CONTEXT: a window's zone/screen/desktop data must live only
    // in stores it is a member of. Re-keying moves only the reverse-map pointer
    // (PerScreenStates::migrate: "Only the reverse map moves"), so a store it has
    // left can retain stale data. That phantom is invisible to owner-map reads
    // (like the autotile engine's), and forEachSnapAssignment, the resnap and
    // rotation walk, skips it too, but any read that walks a store's own lists
    // without asking for membership would take the phantom's stale desktop for
    // the window's, resnapping it off its real desktop (the cross-desktop leak).
    // Since every write path resolves its store through here first, evicting
    // at resolution time keeps the phantom from ever forming.
    //
    // MEMBERSHIP is what separates a phantom from a legitimate second home. A
    // window present on several desktops holds a membership in each, and the zone
    // it occupies there is real data the user chose — evicting it would be the
    // very overwrite that made a sticky window share one zone across every
    // desktop. A store the window is NOT a member of can only hold a leftover,
    // a flag parked on the global holder for a window with no store yet
    // included, so a mark meant to outlive a commit follows it.
    // removeWindowData is a no-op where absent, so the common single-membership
    // case still costs only a handful of empty hash lookups.
    if (owner) {
        for (auto it = m_states.states().cbegin(); it != m_states.states().cend(); ++it) {
            SnapState* state = it.value();
            if (state && state != owner && !m_states.hasMembership(canonical, it.key())) {
                state->removeWindowData(canonical);
            }
        }
    }
    return owner;
}

bool SnapEngine::migrateWindowToScreen(const QString& windowId, const QString& newScreenId)
{
    if (newScreenId.isEmpty()) {
        return false;
    }
    return migrateWindowToKey(windowId, currentKeyForScreen(newScreenId));
}

bool SnapEngine::migrateWindowToKey(const QString& windowId, const PhosphorEngine::PlacementStateKey& newKey)
{
    const QString canonical = canonicalWindowId(windowId);
    PhosphorEngine::PlacementStateKey oldKey;
    SnapState* oldState = m_states.forWindow(canonical, &oldKey);
    if (!oldState) {
        // Not tracked in the per-screen stores (e.g. a window being adopted fresh
        // from another engine via handoffReceive) — nothing to migrate. A
        // membership whose store was pruned cannot reach here: every store
        // removal pairs removeWindowsIf.
        return false;
    }
    if (newKey == oldKey || newKey.screenId.isEmpty()) {
        return false; // same (screen, desktop, activity) context — nothing to move
    }
    SnapState* newState = ensureStateForKey(newKey);
    if (!newState || newState == oldState) {
        return false;
    }
    const bool crossScreen = oldKey.screenId != newKey.screenId;
    const bool hadResidence = !oldState->screenForWindow(canonical).isEmpty();
    const bool onAllDesktops = hadResidence && oldState->desktopForWindow(canonical) == 0;
    QStringList removed;
    bool lastUsedCleared = false;
    if (crossScreen) {
        // The zone stays behind, unassigned: it names a zone of the old
        // screen's layout, and carrying it let a read on the new screen answer
        // with a zone the window had left. The store's own last-used naming it
        // clears inside the unassign; the global representative follows below.
        if (oldState->isWindowSnapped(canonical)) {
            removed += oldState->zonesForWindow(canonical);
            lastUsedCleared |= oldState->unassignWindow(canonical).lastUsedZoneCleared;
        }
        if (m_windowTracker && oldKey.desktop >= 1) {
            m_windowTracker->forgetDesktopZones(canonical, engineId(), oldKey.desktop, oldKey.activity);
        }
        // A floating window moved to another monitor forgets the zone it
        // floated from, so an unfloat there never throws it back across.
        dropPreFloatHome(oldState, windowId);
    }
    oldState->migrateWindowTo(newState, canonical, newKey.screenId);
    m_states.migrate(canonical, oldKey, newKey);
    if (crossScreen) {
        takeUntold(m_pendingCarries.get(), canonical, oldKey);
    } else {
        rekeyUntold(m_pendingCarries.get(), canonical, oldKey, newKey);
    }
    // The window lives where the destination key says: its desktop is
    // re-stamped to that key's (desktop 0, on all desktops, stays 0), and a
    // residence the unassign above cleared is written back on the new screen.
    if (hadResidence) {
        newState->recordResidence(canonical, newKey.screenId, onAllDesktops ? 0 : newKey.desktop);
    }
    if (!crossScreen) {
        qCInfo(PhosphorSnapEngine::lcSnapEngine)
            << "SnapEngine::migrateWindowToKey:" << canonical << "re-keyed on" << newKey.screenId;
        return true;
    }
    // A window is on exactly one screen. The primary moved above; every OTHER
    // membership on the screen it left goes with it, or those stores keep
    // listing the window as a zone occupant there and the next membership
    // pass on that screen re-applies the leftover, dragging the window back
    // across monitors. Released rather than migrated: the destination screen
    // has its own desktops, and a zone of the old screen's layout means
    // nothing there. The persisted per-desktop map follows, since the store
    // merges it and would otherwise re-seed those zones on restore. A
    // same-screen re-key keeps them: they are the window's other desktops.
    for (const PhosphorEngine::PlacementStateKey& key : m_states.membershipsForWindow(canonical)) {
        if (key == newKey || key.screenId != oldKey.screenId) {
            continue;
        }
        lastUsedCleared |= releaseMembership(windowId, key, removed);
    }
    lastUsedCleared |= clearGlobalLastUsedIfRemoved(removed);
    if (lastUsedCleared && m_windowTracker) {
        m_windowTracker->markLastUsedZoneDirty();
    }
    qCInfo(PhosphorSnapEngine::lcSnapEngine)
        << "SnapEngine::migrateWindowToScreen:" << canonical << "from" << oldKey.screenId << "to" << newKey.screenId
        << "desktop" << newKey.desktop;
    return true;
}

void SnapEngine::setCurrentDesktop(int desktop)
{
    m_context.setCurrentDesktop(desktop);
}

void SnapEngine::setCurrentDesktopForScreen(const QString& screenId, int desktop)
{
    m_context.setCurrentDesktopForScreen(screenId, desktop);
}

void SnapEngine::setCurrentActivity(const QString& activity)
{
    const QString previous = m_context.currentActivity();
    m_context.setCurrentActivity(activity);
    if (!activity.isEmpty()) {
        m_enteredActivities.insert(activity);
    }
    // When the activity first becomes known, move live contexts recorded before
    // any activity was known onto that activity so no stale activity-less float
    // or zone remains behind after later edits.
    if (previous.isEmpty() && !activity.isEmpty()) {
        struct ActivityMigration
        {
            QString windowId;
            PhosphorEngine::PlacementStateKey oldKey;
            PhosphorEngine::PlacementStateKey newKey;
        };
        QList<ActivityMigration> migrations;
        for (const QString& windowId : m_states.trackedWindowIds()) {
            for (const PhosphorEngine::PlacementStateKey& key : m_states.membershipsForWindow(windowId)) {
                if (!key.screenId.isEmpty() && key.activity.isEmpty()) {
                    migrations.append({windowId, key, {key.screenId, key.desktop, activity}});
                }
            }
        }
        for (const ActivityMigration& m : std::as_const(migrations)) {
            SnapState* const oldState = m_states.stateForKey(m.oldKey);
            if (!oldState) {
                continue;
            }
            SnapState* const newState = ensureStateForKey(m.newKey);
            if (!newState || newState == oldState) {
                continue;
            }
            const bool hasNewMembership = m_states.hasMembership(m.windowId, m.newKey);
            const bool newHasLiveData = hasNewMembership
                && (newState->isWindowSnapped(m.windowId) || newState->isFloating(m.windowId)
                    || !newState->screenForWindow(m.windowId).isEmpty());
            if (newHasLiveData) {
                oldState->removeWindowData(m.windowId);
                m_states.removeMembership(m.windowId, m.oldKey);
                takeUntold(m_pendingCarries.get(), m.windowId, m.oldKey);
                continue;
            }
            if (!hasNewMembership) {
                newState->removeWindowData(m.windowId);
            }
            oldState->migrateWindowTo(newState, m.windowId, m.newKey.screenId);
            m_states.migrate(m.windowId, m.oldKey, m.newKey);
            rekeyUntold(m_pendingCarries.get(), m.windowId, m.oldKey, m.newKey);
        }
    }
}

void SnapEngine::syncFrozenFloats()
{
    for (const QString& windowId : m_states.trackedWindowIds()) {
        for (const PhosphorEngine::PlacementStateKey& key : m_states.membershipsForWindow(windowId)) {
            if (key.screenId.isEmpty()) {
                continue;
            }
            if (SnapState* const state = m_states.stateForKey(key); state && state->isFloating(windowId)) {
                state->setFrozenFloat(windowId, !isContextModeSnapping(key.screenId, key.desktop, key.activity));
            }
        }
    }
    const QString activity = currentActivity();
    for (const QString& windowId : m_globals->floatingWindows()) {
        QString screen = m_globals->screenForWindow(windowId);
        if (screen.isEmpty() && m_windowTracker) {
            screen = m_windowTracker->screenForWindow(windowId);
        }
        if (screen.isEmpty() && m_navState && m_windowTracker && m_windowTracker->screenManager()) {
            if (const QRect frame = m_navState->frameGeometry(windowId); frame.isValid()) {
                screen = m_windowTracker->screenManager()->effectiveScreenAt(frame.center());
            }
        }
        if (screen.isEmpty() && m_windowTracker) {
            if (const auto rec = m_windowTracker->placementStore().peekExact(windowId);
                rec && !rec->screenId.isEmpty()) {
                auto* const mgr = m_windowTracker->screenManager();
                if (!mgr || mgr->physicalScreenFor(rec->screenId).isValid()) {
                    screen = rec->screenId;
                }
            }
        }
        if (!screen.isEmpty()) {
            m_globals->setFrozenFloat(windowId,
                                      !isContextModeSnapping(screen, currentVirtualDesktopForScreen(screen), activity));
        }
    }
}

void SnapEngine::markFloatsOutsideSnapping(const QString& rawWindowId)
{
    if (rawWindowId.isEmpty()) {
        return;
    }
    const QString canonical = canonicalWindowId(rawWindowId);
    for (const PhosphorEngine::PlacementStateKey& key : m_states.membershipsForWindow(canonical)) {
        if (key.screenId.isEmpty() || isContextModeSnapping(key.screenId, key.desktop, key.activity)) {
            continue;
        }
        if (SnapState* const state = m_states.stateForKey(key); state && state->isFloating(canonical)) {
            state->setFrozenFloat(canonical, true);
        }
    }
    if (m_globals->isFloating(canonical)) {
        m_globals->setFrozenFloat(canonical, true);
    }
}

void SnapEngine::forgetWindow(const QString& windowId)
{
    const QString canonical = canonicalWindowId(windowId);
    // Every member store, not the primary alone. The WTS close path clears
    // the primary store's data before calling here; the OTHER desktops' stores
    // still list the window, and with the memberships gone nothing would ever
    // resolve those stores for it again: the eviction in stateForWindowOnScreen
    // runs only when the window is next resolved, which a closed window never
    // is. A read that walks a store's own lists without asking for membership
    // would then count the leftover as a phantom occupant of its zone on that
    // desktop.
    for (const PhosphorEngine::PlacementStateKey& key : m_states.membershipsForWindow(canonical)) {
        if (SnapState* state = m_states.stateForKey(key)) {
            state->removeWindowData(canonical);
        }
    }
    m_states.removeWindow(canonical);
    if (m_pendingCarries) {
        m_pendingCarries->owedFloatBacks.remove(canonical);
        m_pendingCarries->ownWorkspaceHolds.remove(canonical);
        m_pendingCarries->untold.remove(canonical);
    }
    if (m_interactiveDragWindow == canonical) {
        m_interactiveDragWindow.clear();
    }
}

bool SnapEngine::holdsWindowInState(const QString& windowId, const SnapState* state) const
{
    if (!state) {
        return false;
    }
    const QString canonical = canonicalWindowId(windowId);
    for (const PhosphorEngine::PlacementStateKey& key : m_states.membershipsForWindow(canonical)) {
        if (m_states.stateForKey(key) == state) {
            return true;
        }
    }
    return false;
}

std::optional<PhosphorEngine::PlacementStateKey> SnapEngine::keyForState(const SnapState* state) const
{
    if (!state) {
        return std::nullopt;
    }
    for (auto it = m_states.states().constBegin(); it != m_states.states().constEnd(); ++it) {
        if (it.value() == state && !it.key().screenId.isEmpty()) {
            return it.key();
        }
    }
    return std::nullopt;
}

QList<SnapState*> SnapEngine::allSnapStates() const
{
    QList<SnapState*> out;
    out.reserve(m_states.stateCount());
    for (SnapState* state : m_states.states()) {
        if (state) {
            out.append(state);
        }
    }
    return out;
}

bool SnapEngine::isFloating(const QString& windowId) const
{
    // stateForWindow never returns null (see setFloating), so no guard here.
    if (stateForWindow(windowId)->isFloating(windowId)) {
        return true;
    }
    // Screenless float bookkeeping falls to the global holder, which is not in the
    // reverse map; check it explicitly so isFloating stays symmetric with setFloating.
    // For a TRACKED window this reads a bit setFloatingWithResidence parked in the
    // holder before the window had a store; setFloating(false) and every commit
    // clear it. For an untracked one the check above already read m_globals
    // (stateForWindow's fallback), so this re-reads the same holder. m_globals is
    // constructed in the initializer list and never reassigned, so it needs no guard.
    return m_globals->isFloating(windowId);
}

void SnapEngine::setFloating(const QString& windowId, bool floating)
{
    // stateForWindow never returns null: a tracked window resolves to its
    // owning per-key store, an untracked one to m_globals. An unfloat also
    // clears a bit the global holder kept from before the window had a store
    // (setFloatingWithResidence's untracked arm): isFloating reads it as a
    // fallback, and nothing else would ever clear it (F331).
    SnapState* owner = stateForWindow(windowId);
    const bool isNew = floating && !owner->isFloating(windowId);
    owner->setFloating(windowId, floating);
    if (floating) {
        owner->setFrozenFloat(windowId, false);
    }
    if (isNew) {
        const auto held = heldKeyForWindow(windowId);
        const QString screen = held ? held->screenId : owner->screenForWindow(windowId);
        takeRecordedChoice(owner, windowId, held.value_or(currentKeyForScreen(screen)));
    }
    if (!floating && owner != m_globals) {
        m_globals->setFloating(windowId, false);
    }
}

void SnapEngine::takeRecordedChoice(SnapState* state, const QString& windowId,
                                    const PhosphorEngine::PlacementStateKey& key)
{
    const auto record = m_windowTracker ? m_windowTracker->placementStore().peekExact(windowId) : std::nullopt;
    const PhosphorEngine::DesktopContext context{key.desktop,
                                                 key.activity.isEmpty() && record ? record->activity : key.activity};
    if (!record || (!key.screenId.isEmpty() && record->screenId != key.screenId)
        || !record->slotFor(engineId()).isSnapFloatOfUser(context)) {
        return;
    }
    state->setUserFloat(windowId, true);
    // Without the zone, the next capture writes a record that has none.
    if (const QStringList zones = record->snapSlotIn(context).zoneIds;
        !zones.isEmpty() && state->preFloatZones(windowId).isEmpty()) {
        state->addPreFloatZone(windowId, zones);
        state->addPreFloatScreen(windowId, record->screenId);
    }
}

void SnapEngine::setFloatingWithResidence(const QString& windowId, const QString& screenId)
{
    // Only the adopted-unsnapped case records a residence: a window present
    // on several desktops whose store in view holds no screen for it (it was
    // adopted here, never snapped here). Every other float keeps the bare
    // bit the store already models — a single-desktop float is screenless in
    // this engine by design (the capture orchestrator resolves its screen
    // from the live frame), and giving it one would route its capture
    // through the mode gate for a screen it never named.
    const QList<PhosphorEngine::PlacementStateKey> held = m_states.membershipsForWindow(canonicalWindowId(windowId));
    SnapState* owner = stateForWindow(windowId);
    if (screenId.isEmpty() || held.size() < 2 || !owner->screenForWindow(windowId).isEmpty()) {
        owner->setFloating(windowId, true);
        owner->setFrozenFloat(windowId, false);
        return;
    }
    owner->setFloatingOnScreen(windowId, screenId, currentKeyForScreen(screenId).desktop);
    owner->setFrozenFloat(windowId, false);
}

QStringList SnapEngine::floatingWindows() const
{
    QStringList out;
    for (SnapState* state : m_states.states()) {
        if (state) {
            out += state->floatingWindows();
        }
    }
    return out;
}

QString SnapEngine::zoneForWindow(const QString& windowId) const
{
    // stateForWindow never returns null (see setFloating); an untracked window
    // reads an empty zone out of the global holder, which is what the old null
    // branch returned anyway.
    return stateForWindow(windowId)->zoneForWindow(windowId);
}

QSet<int> SnapEngine::desktopsWithActiveState() const
{
    QSet<int> out;
    const auto& states = m_states.states();
    for (auto it = states.constBegin(); it != states.constEnd(); ++it) {
        // Skip the global holder (empty screenId): it is not a real per-screen store
        // and would otherwise always report its key's default desktop. Mirrors
        // AutotileEngine, which has no such holder.
        if (!it.key().screenId.isEmpty()) {
            out.insert(it.key().desktop);
        }
    }
    // A parked context, a waiting carry and an owed float-back can sit on a
    // desktop with no live state, and the daemon's count prune reaches only
    // the desktops listed here (F1100).
    if (m_evacueePark) {
        for (const auto& windows : std::as_const(m_evacueePark->byOutput)) {
            for (const QVector<ParkedSnapContext>& contexts : windows) {
                for (const ParkedSnapContext& ctx : contexts) {
                    out.insert(ctx.key.desktop);
                }
            }
        }
    }
    if (m_pendingCarries) {
        for (const OwedFloatBack& owed : std::as_const(m_pendingCarries->owedFloatBacks)) {
            out.insert(owed.key.desktop);
        }
        for (const OwnWorkspaceZoneHold& hold : std::as_const(m_pendingCarries->ownWorkspaceHolds)) {
            out.insert(hold.origin.desktop);
        }
        for (const auto& keys : std::as_const(m_pendingCarries->untold)) {
            for (const PhosphorEngine::PlacementStateKey& key : keys) {
                out.insert(key.desktop);
            }
        }
    }
    for (const PendingOverflowMove& pending : std::as_const(m_pendingOverflowMoves)) {
        if (pending.targetDesktop >= 1) {
            out.insert(pending.targetDesktop);
        }
        if (pending.sourceDesktop >= 1) {
            out.insert(pending.sourceDesktop);
        }
    }
    return out;
}

// pruneStatesForDesktop and pruneStatesForActivities are implemented in
// src/leave.cpp, with what a window leaving those contexts releases;
// renumberDesktopsAfterRemoval and remapDesktops in src/desktopremap.cpp.

void SnapEngine::pruneStatesForRemovedScreen(const QString& physicalScreenId)
{
    if (physicalScreenId.isEmpty()) {
        return;
    }
    // Match every virtual sub-screen of the removed physical monitor: samePhysical
    // strips the "/vs:N" suffix before comparing. The global holder (empty screenId)
    // never matches.
    const auto matches = [&physicalScreenId](const PhosphorEngine::PlacementStateKey& key) {
        return !key.screenId.isEmpty()
            && PhosphorIdentity::VirtualScreenId::samePhysical(key.screenId, physicalScreenId);
    };
    // The windows here are ALIVE: only their output went away, and KWin moves
    // them to a surviving one. Every membership on the output is released
    // where it lives, each desktop's zone with it (F108), and not through the
    // tracking service's unassign: that clears the window's PRIMARY store,
    // which may be on a surviving output (F254). A window left with
    // no zone anywhere is announced once as moved off its screen, the entry
    // the effect drops its snapped mark on (F427); one still snapped on a
    // surviving output keeps its zone and hears nothing. A FLOATING window is
    // announced as no longer floating there, since its float bit dies with
    // the store, unless the evacuee park holds it: a float the window had in
    // view then stays, screenless in the global holder, until the daemon's
    // evacuee adoption gives it a residence where KWin put it (F639). Each
    // announcement names the STATE's screen, not physicalScreenId: `matches`
    // spans the output's virtual screens, and a subscriber keying on the
    // screen must get one the window was on.
    QStringList unsnapped;
    QList<QPair<QString, QString>> floated;
    QSet<QString> floatedSeen;
    QHash<QString, bool> keptFloating; // whether the user made the float
    QHash<QString, QString> stateScreenOf;
    QStringList removed;
    bool lastUsedCleared = false;
    const QStringList tracked = m_states.trackedWindowIds();
    QList<PhosphorEngine::PlacementStateKey> keys;
    for (auto it = m_states.states().constBegin(); it != m_states.states().constEnd(); ++it) {
        if (!matches(it.key())) {
            continue;
        }
        keys.append(it.key());
        // Read before any membership below is released: keep only non-frozen
        // floats parked with suppressFloatFalse, deriving user-float status from
        // the non-frozen store rather than a potentially frozen primary store.
        if (const SnapState* state = it.value(); state && m_evacueePark) {
            for (const QString& windowId : state->floatingWindows()) {
                if (state->isFrozenFloat(windowId) || !m_states.hasMembership(windowId, it.key())) {
                    continue;
                }
                if (m_evacueePark->suppressFloatFalse.contains(windowId)) {
                    keptFloating[windowId] = keptFloating.value(windowId, false) || state->isUserFloat(windowId);
                }
            }
        }
    }
    for (const PhosphorEngine::PlacementStateKey& key : std::as_const(keys)) {
        if (SnapState* state = m_states.stateForKey(key)) {
            for (const QString& windowId : state->snappedWindows()) {
                if (!stateScreenOf.contains(windowId)) {
                    unsnapped.append(windowId);
                    stateScreenOf.insert(windowId, key.screenId);
                }
            }
            for (const QString& windowId : state->floatingWindows()) {
                if (state->isFrozenFloat(windowId) || !m_states.hasMembership(windowId, key)) {
                    continue;
                }
                if (!floatedSeen.contains(windowId)) {
                    floatedSeen.insert(windowId);
                    floated.append({windowId, key.screenId});
                }
            }
        }
        for (const QString& windowId : tracked) {
            if (m_states.hasMembership(windowId, key)) {
                lastUsedCleared |= releaseMembership(windowId, key, removed);
            }
        }
    }
    lastUsedCleared |= clearGlobalLastUsedIfRemoved(removed);
    if (lastUsedCleared && m_windowTracker) {
        m_windowTracker->markLastUsedZoneDirty();
    }
    m_states.removeStatesIf(
        [&](const PhosphorEngine::PlacementStateKey& key, SnapState*) {
            return matches(key);
        },
        [](const PhosphorEngine::PlacementStateKey&, SnapState* state) {
            state->deleteLater();
        });
    m_states.removeWindowsIf([&](const QString&, const PhosphorEngine::PlacementStateKey& key) {
        return matches(key);
    });
    for (auto it = keptFloating.cbegin(); it != keptFloating.cend(); ++it) {
        m_globals->setFloating(it.key(), true);
        m_globals->setUserFloat(it.key(), it.value());
    }
    m_context.removeScreensIf([&physicalScreenId](const QString& screenId) {
        return PhosphorIdentity::VirtualScreenId::samePhysical(screenId, physicalScreenId);
    });
    cancelPendingOverflowMovesForRemovedScreen(physicalScreenId);
    // A float-back owed to a desktop of this output has nowhere to land.
    if (m_pendingCarries) {
        auto& owed = m_pendingCarries->owedFloatBacks;
        for (auto it = owed.begin(); it != owed.end();) {
            if (PhosphorIdentity::VirtualScreenId::samePhysical(it->key.screenId, physicalScreenId)) {
                it = owed.erase(it);
            } else {
                ++it;
            }
        }
        removeUntoldIf(m_pendingCarries.get(), [&physicalScreenId](const PhosphorEngine::PlacementStateKey& key) {
            return PhosphorIdentity::VirtualScreenId::samePhysical(key.screenId, physicalScreenId);
        });
    }
    // Announced once the stores are gone, so a subscriber reading the engine
    // back sees the prune.
    const auto snappedElsewhere = [this](const QString& windowId) {
        for (const PhosphorEngine::PlacementStateKey& key : m_states.membershipsForWindow(windowId)) {
            if (const SnapState* state = m_states.stateForKey(key); state && state->isWindowSnapped(windowId)) {
                return true;
            }
        }
        return false;
    };
    for (const QString& windowId : std::as_const(unsnapped)) {
        if (snappedElsewhere(windowId)) {
            continue;
        }
        Q_EMIT windowSnapStateChanged(
            windowId,
            PhosphorProtocol::WindowStateEntry{windowId, QString(), stateScreenOf.value(windowId), false,
                                               QStringLiteral("screen_changed"), QStringList{}, false});
    }
    // A float parked for the evacuee adoption is not announced as ending: the
    // daemon adopts the window floating where KWin put it, and until then it
    // is still snap's floating window (keptFloating above).
    for (const auto& [windowId, stateScreenId] : std::as_const(floated)) {
        if (!m_evacueePark || !m_evacueePark->suppressFloatFalse.contains(windowId)) {
            Q_EMIT windowFloatingChanged(windowId, false, stateScreenId);
        }
    }
    if (m_evacueePark) {
        m_evacueePark->suppressFloatFalse.clear();
    }
}

const SnapState* SnapEngine::lastUsedStateForScreen(const QString& screenId) const
{
    const PhosphorEngine::PlacementStateKey key = currentKeyForScreen(screenId);
    if (!key.screenId.isEmpty()) {
        if (const SnapState* state = m_states.stateForKey(key); state && !state->lastUsedZoneId().isEmpty()) {
            return state;
        }
    }
    return m_globals;
}

PhosphorEngine::ISnapSettings* SnapEngine::snapSettings() const
{
    return dynamic_cast<PhosphorEngine::ISnapSettings*>(engineSettings());
}

// Out-of-line so unique_ptr<SnapNavigationTargetResolver> can destroy the
// pimpl-style owned resolver without its full type being visible in the
// header (forward-declared in SnapEngine.h).
SnapEngine::~SnapEngine() = default;

int SnapEngine::pruneStaleWindows(const QSet<QString>& aliveWindowIds)
{
    // Called by WindowTrackingService::pruneStaleAssignments with the alive
    // set already canonicalized, after it has pruned every SnapState's own
    // per-window data. What is left for a window that died without a close
    // signal is its membership in the state index, which would otherwise
    // leak and keep every membership reconcile walking a dead id. Only the
    // membership goes: the per-desktop zones are the persisted record's,
    // nothing is announced, and the index is runtime-only, so the drops are
    // not counted (the caller marks persisted state dirty on a positive
    // return).
    const int pruned = PlacementEngineBase::pruneStaleWindows(aliveWindowIds);
    const QStringList tracked = m_states.trackedWindowIds();
    for (const QString& windowId : tracked) {
        if (!aliveWindowIds.contains(windowId)) {
            m_states.removeWindow(windowId);
        }
    }
    // A window that died away on its own workspace has no return to wait for.
    if (m_pendingCarries) {
        auto& holds = m_pendingCarries->ownWorkspaceHolds;
        for (auto it = holds.begin(); it != holds.end();) {
            it = aliveWindowIds.contains(it.key()) ? std::next(it) : holds.erase(it);
        }
        auto& untold = m_pendingCarries->untold;
        for (auto it = untold.begin(); it != untold.end();) {
            it = aliveWindowIds.contains(it.key()) ? std::next(it) : untold.erase(it);
        }
    }
    for (auto it = m_pendingOverflowMoves.begin(); it != m_pendingOverflowMoves.end();) {
        it = aliveWindowIds.contains(it.key()) ? std::next(it) : m_pendingOverflowMoves.erase(it);
    }
    for (auto it = m_overflowMovedWindows.begin(); it != m_overflowMovedWindows.end();) {
        it = aliveWindowIds.contains(*it) ? std::next(it) : m_overflowMovedWindows.erase(it);
    }
    if (!m_interactiveDragWindow.isEmpty() && !aliveWindowIds.contains(m_interactiveDragWindow)) {
        m_interactiveDragWindow.clear();
    }
    return pruned;
}

void SnapEngine::setModeRegistry(const PhosphorEngine::PlacementModeRegistry* registry)
{
    m_modeRegistry = registry;
}

bool SnapEngine::isLiveModeSnapping(const QString& screenId) const
{
    if (m_liveModeIdResolver) {
        return m_liveModeIdResolver(screenId) == PhosphorLayout::ModeId::Snapping;
    }
    if (m_liveModeResolver) {
        return m_liveModeResolver(screenId) == PhosphorZones::AssignmentEntry::Mode::Snapping;
    }
    if (m_modeRegistry) {
        for (const PhosphorEngine::PlacementEngineBase* other : m_modeRegistry->nonFallbackEngines()) {
            if (other && other != this && other->isActiveOnScreen(screenId)) {
                return false;
            }
        }
    }
    return !m_layoutManager
        || m_layoutManager
               ->assignmentEntryForScreen(screenId, currentVirtualDesktopForScreen(screenId), currentActivity())
               .effectiveModeId()
        == PhosphorLayout::ModeId::Snapping;
}

bool SnapEngine::isContextModeSnapping(const QString& screenId, int desktop, const QString& activity) const
{
    if (m_contextModeIdResolver) {
        return m_contextModeIdResolver(screenId, desktop, activity) == PhosphorLayout::ModeId::Snapping;
    }
    if (m_contextModeResolver) {
        return m_contextModeResolver(screenId, desktop, activity) == PhosphorZones::AssignmentEntry::Mode::Snapping;
    }
    return !m_layoutManager
        || m_layoutManager->assignmentEntryForScreen(screenId, desktop, activity).effectiveModeId()
        == PhosphorLayout::ModeId::Snapping;
}

void SnapEngine::setZoneAdjacencyResolver(IZoneAdjacencyResolver* resolver)
{
    // Drop the previous resolver's destroyed guard first: left connected, its
    // eventual destruction would null the LIVE replacement below. NOTE: this
    // severs EVERY destroyed-guard this engine holds on that sender, which is
    // safe only while each guarded role (adjacency resolver / nav-state
    // provider) lives on a distinct QObject, which is true for all production
    // implementors today. A future combined adaptor implementing two roles
    // must split this per-role.
    if (m_zoneAdjacencyResolverObj) {
        disconnect(m_zoneAdjacencyResolverObj, &QObject::destroyed, this, nullptr);
    }
    m_zoneAdjacencyResolverObj = dynamic_cast<QObject*>(resolver);
    m_zoneAdjacencyResolver = resolver;
    // Push the resolver into the target resolver if it exists yet.
    // The target resolver constructs lazily on first navigation call;
    // if that hasn't happened yet, ensureTargetResolver() will pick up
    // m_zoneAdjacencyResolver when it first runs.
    if (m_targetResolver) {
        m_targetResolver->setZoneAdjacencyResolver(resolver);
    }
    // Guard against out-of-order destruction: null the raw pointer if the
    // underlying QObject is destroyed before SnapEngine. The interface is
    // not a QObject, but every production implementor (ZoneDetectionAdaptor)
    // is — dynamic_cast recovers the QObject identity for the connection.
    if (auto* qobj = m_zoneAdjacencyResolverObj.data()) {
        connect(qobj, &QObject::destroyed, this, [this]() {
            m_zoneAdjacencyResolver = nullptr;
            if (m_targetResolver) {
                m_targetResolver->setZoneAdjacencyResolver(nullptr);
            }
        });
    }
}

void SnapEngine::setCrossSurfaceResolver(PhosphorEngine::ICrossSurfaceResolver* resolver)
{
    m_crossSurfaceResolver = resolver;
    // Push into the target resolver if it has been constructed; otherwise
    // ensureTargetResolver() picks it up on first navigation.
    if (m_targetResolver) {
        m_targetResolver->setCrossSurfaceResolver(resolver);
    }
}

SnapNavigationTargetResolver* SnapEngine::ensureTargetResolver(const QString& action)
{
    if (m_targetResolver) {
        return m_targetResolver.get();
    }
    if (!m_windowTracker || !m_layoutManager) {
        qCWarning(PhosphorSnapEngine::lcSnapEngine) << "ensureTargetResolver: missing deps "
                                                    << "windowTracker=" << static_cast<void*>(m_windowTracker)
                                                    << "layoutManager=" << static_cast<void*>(m_layoutManager);
        if (!action.isEmpty()) {
            // Surface a specific reason so the OSD doesn't silently swallow
            // the shortcut. engine_unavailable is the canonical tag for
            // "engine couldn't be built" — distinct from no_window /
            // invalid_direction / excluded etc.
            Q_EMIT navigationFeedback(false, action, QStringLiteral("engine_unavailable"), QString(), QString(),
                                      QString());
        }
        return nullptr;
    }
    // Feedback callback forwards into SnapEngine's own navigationFeedback
    // signal — SnapAdaptor relays that to WindowTrackingAdaptor's D-Bus
    // navigationFeedback signal, so external consumers see the same
    // wire format as when the resolver lived on WTA.
    m_targetResolver = std::make_unique<SnapNavigationTargetResolver>(
        m_windowTracker, m_layoutManager, m_zoneAdjacencyResolver,
        [this](bool success, const QString& action, const QString& reason, const QString& sourceZoneId,
               const QString& targetZoneId, const QString& screenId) {
            Q_EMIT navigationFeedback(success, action, reason, sourceZoneId, targetZoneId, screenId);
        });
    m_targetResolver->setCrossSurfaceResolver(m_crossSurfaceResolver);
    // The resolver lacks the current (desktop, activity) context needed to read a
    // neighbor output's mode; supply it so move/swap cross-output paths defer a
    // tiling neighbor to the cross-mode handoff instead of snapping onto it.
    // The question is "is the neighbor NOT snapping", not "is it autotile": with
    // three engines a Scrolling neighbor has no snap zones either, and testing
    // for Autotile alone let snap navigation move and swap windows onto a
    // scroll-owned output. The router-backed live resolver answers first when
    // wired (it carries the unclaimed-tiling-mode downgrade to Snapping, so a
    // screen no engine has claimed is correctly treated as snap); the registry
    // cascade is the fallback for the unwired case.
    m_targetResolver->setNeighbourTilingProvider([this](const QString& screenId) {
        return isTilingOutput(screenId);
    });
    // The context a move or swap lands in, asked about the window landing:
    // switched off there (the user's disabled list, the master switch) or an
    // exclusion rule there (F159, F208).
    m_targetResolver->setLandingRefusalProvider([this](const QString& windowId, const QString& screenId) {
        if (!snapsInContext(currentKeyForScreen(screenId))) {
            return QStringLiteral("disabled");
        }
        if (isWindowExcluded(windowId, screenId)) {
            return QStringLiteral("excluded");
        }
        return QString();
    });
    // Zone occupants are the windows of the context in view (F182).
    m_targetResolver->setZoneOccupantsProvider(
        [this](const QString& zoneId, const QString& screenId, const QString& excludeWindowId) {
            return windowsInZoneInView(zoneId, screenId, excludeWindowId);
        });
    return m_targetResolver.get();
}

void SnapEngine::setNavigationStateProvider(INavigationStateProvider* provider)
{
    // Same stale-destroyed-guard discipline as setZoneAdjacencyResolver.
    if (m_navStateObj) {
        disconnect(m_navStateObj, &QObject::destroyed, this, nullptr);
    }
    m_navStateObj = dynamic_cast<QObject*>(provider);
    m_navState = provider;
    // Guard against out-of-order destruction: null the raw pointer if the
    // underlying QObject is destroyed before SnapEngine.
    if (auto* qobj = m_navStateObj.data()) {
        connect(qobj, &QObject::destroyed, this, [this]() {
            m_navState = nullptr;
        });
    }
}

// ═══════════════════════════════════════════════════════════════════════════════
// IPlacementEngine — lifecycle
// ═══════════════════════════════════════════════════════════════════════════════

bool SnapEngine::isActiveOnScreen(const QString& screenId) const
{
    if (m_liveModeIdResolver) {
        return m_liveModeIdResolver(screenId) == PhosphorLayout::ModeId::Snapping;
    }
    if (m_liveModeResolver) {
        return m_liveModeResolver(screenId) == PhosphorZones::AssignmentEntry::Mode::Snapping;
    }
    if (m_modeRegistry) {
        for (const PhosphorEngine::PlacementEngineBase* other : m_modeRegistry->nonFallbackEngines()) {
            if (other && other != this && other->isActiveOnScreen(screenId)) {
                return false;
            }
        }
    }
    return true;
}

QString SnapEngine::modeId() const
{
    return QString(PhosphorLayout::ModeId::Snapping);
}

bool SnapEngine::isMasterEnabled() const
{
    return isEnabled();
}

bool SnapEngine::shouldClaimContext(const PhosphorEngine::ContextClaimQuery& query) const
{
    return isMasterEnabled() && !query.contextDisabled && query.assignedModeId == PhosphorLayout::ModeId::Snapping;
}

QString SnapEngine::formatActiveLayoutId(const QString& payload) const
{
    return payload;
}

std::optional<QString> SnapEngine::parseLayoutId(const QString& id) const
{
    if (id.isEmpty()) {
        return std::nullopt;
    }
    const QString prefix = QString(PhosphorLayout::ModeId::Snapping) + QLatin1Char(':');
    const QString unwrapped = id.startsWith(prefix) ? id.mid(prefix.size()) : id;
    if (unwrapped == PhosphorZones::NoSnappingLayout) {
        return unwrapped;
    }
    if (const QUuid uuid = QUuid::fromString(unwrapped); !uuid.isNull()) {
        return uuid.toString();
    }
    return std::nullopt;
}

QList<PhosphorEngine::PlacementModePreset> SnapEngine::availablePresets(const QString& screenId) const
{
    Q_UNUSED(screenId)
    QList<PhosphorEngine::PlacementModePreset> presets;
    if (!m_layoutManager) {
        return presets;
    }
    const auto layouts = m_layoutManager->layouts();
    presets.reserve(layouts.size() + 1);
    for (const PhosphorZones::Layout* layout : layouts) {
        if (!layout) {
            continue;
        }
        presets.append(PhosphorEngine::PlacementModePreset{
            .id = layout->id().toString(),
            .name = layout->name(),
            .description = layout->description(),
            .icon = QStringLiteral("view-grid-symbolic"),
            .isNone = false,
            .metadata = {},
        });
    }
    presets.append(PhosphorEngine::PlacementModePreset{
        .id = QString(PhosphorZones::NoSnappingLayout),
        .name = QStringLiteral("None"),
        .description = {},
        .icon = {},
        .isNone = true,
        .metadata = {},
    });
    return presets;
}

bool SnapEngine::applyPreset(const QString& screenId, const QString& presetId, bool sessionOnly)
{
    if (!m_layoutManager || screenId.isEmpty()) {
        return false;
    }
    const std::optional<QString> parsed = parseLayoutId(presetId);
    if (!parsed) {
        return false;
    }
    if (*parsed != PhosphorZones::NoSnappingLayout && !m_layoutManager->layoutById(QUuid::fromString(*parsed))) {
        return false;
    }
    const int desktop = currentVirtualDesktopForScreen(screenId);
    const QString activity = currentActivity();
    if (sessionOnly) {
        PhosphorZones::LayoutRegistry::AssignmentUpdate update;
        update.screenId = screenId;
        update.virtualDesktop = desktop;
        update.activity = activity;
        update.entry = m_layoutManager->assignmentEntryForScreen(screenId, desktop, activity);
        update.entry.setModeId(QString(PhosphorLayout::ModeId::Snapping));
        update.entry.setPayload(QString(PhosphorLayout::ModeId::Snapping), *parsed);
        m_layoutManager->setSessionAssignmentEntries({update});
        return true;
    }
    return m_layoutManager->assignLayoutById(screenId, desktop, activity, *parsed);
}

PhosphorEngine::PlacementModeDragModel SnapEngine::dragPolicyForScreen(const QString& screenId) const
{
    return isActiveOnScreen(screenId) ? PhosphorEngine::PlacementModeDragModel::ZoneOverlay
                                      : PhosphorEngine::PlacementModeDragModel::Passthrough;
}

QVariantMap SnapEngine::overlayVisualModel(const QString& screenId, const QString& role,
                                           const QVariantMap& params) const
{
    Q_UNUSED(params)
    QVariantMap result;
    result.insert(QStringLiteral("modeId"), modeId());
    result.insert(QStringLiteral("role"), role);
    if (!m_layoutManager || screenId.isEmpty()) {
        return result;
    }
    const auto* layout =
        m_layoutManager->layoutForScreen(screenId, currentVirtualDesktopForScreen(screenId), currentActivity());
    if (layout) {
        result.insert(QStringLiteral("layoutId"), layout->id().toString());
        result.insert(QStringLiteral("layoutName"), layout->name());
        result.insert(QStringLiteral("zoneCount"), layout->zoneCount());
    }
    return result;
}

QVariantMap SnapEngine::describeContextOsd(const QString& screenId, const QString& payload) const
{
    QVariantMap desc;
    desc.insert(QStringLiteral("modeId"), modeId());
    desc.insert(QStringLiteral("screenId"), screenId);
    desc.insert(QStringLiteral("kind"), QStringLiteral("layout"));
    if (m_layoutManager && payload != PhosphorZones::NoSnappingLayout) {
        const QUuid uuid = QUuid::fromString(payload);
        const PhosphorZones::Layout* layout = !uuid.isNull()
            ? m_layoutManager->layoutById(uuid)
            : m_layoutManager->layoutForScreen(screenId, currentVirtualDesktopForScreen(screenId), currentActivity());
        if (layout) {
            desc.insert(QStringLiteral("id"), layout->id().toString());
            desc.insert(QStringLiteral("title"), layout->name());
            return desc;
        }
    }
    desc.insert(QStringLiteral("id"), payload);
    desc.insert(QStringLiteral("title"), QStringLiteral("Snapping"));
    return desc;
}

bool SnapEngine::isMaximizedToEdges(const QString& windowId) const
{
    Q_UNUSED(windowId)
    return false;
}

QVariantMap SnapEngine::handoffMetadata(const QString& windowId) const
{
    return {
        {QStringLiteral("modeId"), modeId()},
        {QStringLiteral("engineId"), engineId()},
        {QStringLiteral("screenId"), screenForTrackedWindow(windowId)},
        {QStringLiteral("tracked"), isWindowTracked(windowId)},
        {QStringLiteral("floating"), isFloating(windowId)},
        {QStringLiteral("maximizedToEdges"), false},
        {QStringLiteral("sourceZoneIds"), handoffSourceZones(windowId)},
    };
}

QVariantMap SnapEngine::invokeModeAction(const QString& actionId, const QVariantMap& params)
{
    const QString screenId = params.value(QStringLiteral("screenId")).toString();
    PhosphorEngine::NavigationContext ctx;
    ctx.screenId = screenId;
    if (actionId == QLatin1String("reapplyLayout")) {
        reapplyLayout(ctx);
        return {{QStringLiteral("handled"), true}};
    }
    if (actionId == QLatin1String("snapAllWindows")) {
        snapAllWindows(ctx);
        return {{QStringLiteral("handled"), true}};
    }
    return {{QStringLiteral("handled"), false}};
}

QVariantMap SnapEngine::queryModeState(const QString& screenId) const
{
    QVariantMap state = IPlacementEngine::queryModeState(screenId);
    if (m_layoutManager && !screenId.isEmpty()) {
        const auto* layout =
            m_layoutManager->layoutForScreen(screenId, currentVirtualDesktopForScreen(screenId), currentActivity());
        if (layout) {
            state.insert(QStringLiteral("activeLayoutId"), layout->id().toString());
            state.insert(QStringLiteral("activeLayoutName"), layout->name());
        }
    }
    if (const auto* s = stateForScreen(screenId)) {
        state.insert(QStringLiteral("floatingWindowCount"), s->floatingWindows().size());
    }
    return state;
}

bool SnapEngine::isWindowFloating(const QString& windowId) const
{
    return isFloating(windowId);
}

QString SnapEngine::entryWindowForCrossing(const QString& screenId, const QString& direction) const
{
    const QString entryZone = entryZoneForCrossing(direction, screenId);
    return entryZone.isEmpty() ? QString() : windowInZoneOnScreen(entryZone, screenId);
}

QStringList SnapEngine::handoffSourceZones(const QString& windowId) const
{
    const QString zone = zoneForWindow(windowId);
    return zone.isEmpty() ? QStringList{} : QStringList{zone};
}

QStringList SnapEngine::handoffEntryZones(const QString& screenId, const QString& direction) const
{
    const QString entryZone = entryZoneForCrossing(direction, screenId);
    return entryZone.isEmpty() ? QStringList{} : QStringList{entryZone};
}

// windowOpened is implemented in src/lifecycle.cpp

void SnapEngine::windowClosed(const QString& windowId)
{
    clearOverflowTracking(windowId);
    if (!m_interactiveDragWindow.isEmpty() && m_interactiveDragWindow == canonicalWindowId(windowId)) {
        m_interactiveDragWindow.clear();
    }
}

void SnapEngine::setInteractiveDragWindow(const QString& windowId)
{
    m_interactiveDragWindow = windowId.isEmpty() ? QString() : canonicalWindowId(windowId);
}

bool SnapEngine::hasPendingOverflowMove(const QString& rawWindowId) const
{
    return m_pendingOverflowMoves.contains(canonicalWindowId(rawWindowId));
}

void SnapEngine::clearOverflowTracking(const QString& rawWindowId)
{
    const QString canonical = canonicalWindowId(rawWindowId);
    m_pendingOverflowMoves.remove(canonical);
    m_overflowMovedWindows.remove(canonical);
}

std::optional<PhosphorEngine::PlacementStateKey> SnapEngine::heldKeyForWindow(const QString& windowId) const
{
    // Not stateForWindow: that falls back to the globals holder, which has no
    // desktop identity, so its key names no context. The reverse map alone,
    // then membership in the store it names — the same two-step the tiling
    // engines use.
    const QString canonical = canonicalWindowId(windowId);
    const auto holds = [&canonical](const SnapState* state) {
        // Membership, not a bare key: a refused placement can leave the
        // reverse map pointing at a store that holds nothing for this window.
        return state
            && (state->isWindowSnapped(canonical) || state->isFloating(canonical)
                || !state->screenForWindow(canonical).isEmpty());
    };
    // The primary first (the membership in view), then the rest. A window
    // present on several desktops is adopted into the desktop in view with a
    // membership and NO data (adoption grants a store, no zone), so its primary
    // store can be empty while a background store genuinely holds it; the
    // interface promises the holding key in ANY context.
    PhosphorEngine::PlacementStateKey primary;
    if (const SnapState* state = m_states.forWindow(canonical, &primary);
        state && !primary.screenId.isEmpty() && holds(state)) {
        return primary;
    }
    for (const PhosphorEngine::PlacementStateKey& key : m_states.membershipsForWindow(canonical)) {
        if (key == primary || key.screenId.isEmpty()) {
            continue;
        }
        if (holds(m_states.stateForKey(key))) {
            return key;
        }
    }
    return std::nullopt;
}

void SnapEngine::windowFocused(const QString& windowId, const QString& screenId)
{
    m_lastActiveScreenId = screenId;
    // Arm the owning store's layer-side focus memory (the switch verb's
    // remembered targets). stateForWindow never returns null by
    // construction (m_globals is built in the ctor and is the fallback), so
    // unlike the m_globals assert-and-guard sites this call is direct — an
    // untracked window resolves to m_globals, where noteFocused finds it
    // floating only when a screenless float was parked there (harmless: the
    // switch verb reads the screen's own store).
    stateForWindow(windowId)->noteFocused(windowId);
}

// toggleWindowFloat and setWindowFloat are in src/float.cpp. The navigation
// entry points (focus, move, span, swap, moveFocusedToPosition,
// pushFocusedToEmptyZone, restoreFocusedWindow, toggleFocusedFloat,
// switchFocusBetweenFloatingAndTiling, cycleFocus, rotateWindowsInLayout) are
// in src/navigation_actions.cpp and read compositor state through
// INavigationStateProvider (m_navState). The resnap entry points
// (resnapToNewLayout, resnapCurrentAssignments, resnapFromAutotileOrder,
// calculateResnapEntriesFromAutotileOrder, emitBatchedResnap, snapAllWindows)
// are in src/navigation.cpp.

void SnapEngine::saveState()
{
    if (m_saveFn) {
        m_saveFn();
    }
}

void SnapEngine::loadState()
{
    if (m_loadFn) {
        m_loadFn();
    }
}

// ═══════════════════════════════════════════════════════════════════════════════
// IPlacementEngine — navigation overrides (thin delegates)
// ═══════════════════════════════════════════════════════════════════════════════

void SnapEngine::rotateWindows(bool clockwise, const NavigationContext& ctx)
{
    rotateWindowsInLayout(clockwise, ctx.screenId);
}

void SnapEngine::reapplyLayout(const NavigationContext& ctx)
{
    // The windows holding a zone in the context the screen shows. Replaying
    // the layout-switch buffer moved a window by a switch that had already
    // run, or by nothing (F398), and the current-assignments pass on its own
    // keeps a hidden single-membership window (F430).
    QSet<QString> inView;
    if (const SnapState* state = m_states.stateForKey(currentKeyForScreen(ctx.screenId))) {
        state->table().forEachSnapped([&inView](const QString& windowId, const QStringList& zoneIds,
                                                const QString& /*screenId*/, int /*desktop*/) {
            if (!zoneIds.isEmpty()) {
                inView.insert(windowId);
            }
        });
    }
    if (inView.isEmpty()) {
        // An empty set means every window to resnapCurrentAssignments.
        Q_EMIT navigationFeedback(false, QStringLiteral("resnap"), QStringLiteral("no_windows_to_resnap"), QString(),
                                  QString(), ctx.screenId);
        return;
    }
    resnapCurrentAssignments(ctx.screenId, inView);
}

void SnapEngine::reapplyManagedWindowAppearance()
{
    if (!m_windowTracker) {
        return;
    }
    // Re-drive the snap chrome the compositor dropped on bridge reconnect: a
    // non-empty-zoneId applyGeometryRequested goes through its snap-commit
    // path (markWindowSnapped), which re-hides the title bar and redraws the
    // snap border, and a window already in its zone does not move. No zone
    // reassignment. Only what snap places IN VIEW is re-stated: a store of a
    // desktop or activity not shown, or of a screen a tiling engine runs,
    // holds memory rather than a placement, and its zone geometry would pull
    // the window into a zone it is not in (F104). So is a leftover in a store
    // the window is not a member of.
    struct Restatement
    {
        QString windowId;
        QRect geo;
        QString primaryZoneId;
        QString screenId;
    };
    QVarLengthArray<Restatement, 32> restatements;

    const auto& allStates = m_states.states();
    for (auto it = allStates.constBegin(); it != allStates.constEnd(); ++it) {
        SnapState* state = it.value();
        const PhosphorEngine::PlacementStateKey& key = it.key();
        if (!state || key.screenId.isEmpty() || !(key == currentKeyForScreen(key.screenId))
            || !isActiveOnScreen(key.screenId)) {
            continue;
        }
        const SnapStateTable& tbl = state->table();
        for (const uint32_t slot : tbl.activeSlots()) {
            const uint16_t flags = tbl.slotFlags(slot);
            if ((flags & SnapStateTable::FlagHasZones) == 0 || (flags & SnapStateTable::FlagFloating) != 0
                || (flags & SnapStateTable::FlagHasScreen) == 0) {
                continue;
            }
            const QString& windowId = tbl.slotWindowId(slot);
            if (!holdsWindowInState(windowId, state)) {
                continue;
            }
            const QStringList& zoneIds = tbl.slotZones(slot);
            if (zoneIds.isEmpty()) {
                continue;
            }
            const QString& screenId = tbl.slotScreen(slot);
            if (screenId.isEmpty()) {
                continue;
            }
            const QRect geo = m_windowTracker->resolveZoneGeometry(zoneIds, screenId);
            if (!geo.isValid()) {
                continue;
            }
            restatements.append(Restatement{windowId, geo, zoneIds.constFirst(), screenId});
        }
    }
    for (const Restatement& item : restatements) {
        Q_EMIT restatementGeometryRequested(item.windowId, item.geo.x(), item.geo.y(), item.geo.width(),
                                            item.geo.height(), item.primaryZoneId, item.screenId);
    }
}

void SnapEngine::snapAllWindows(const NavigationContext& ctx)
{
    snapAllWindows(ctx.screenId);
}

void SnapEngine::pushToEmptyZone(const NavigationContext& ctx)
{
    pushFocusedToEmptyZone(ctx);
}

// ═══════════════════════════════════════════════════════════════════════════════
// IPlacementEngine — state access
//
// Resolves the per-(screen,desktop,activity) SnapState for a screen via the
// shared ScreenContextTracker + PerScreenStates. An empty screenId resolves to
// the global-scalar holder. The non-const overload lazily creates the store; the
// const overload never creates (returns nullptr for an as-yet-unseen screen).
// ═══════════════════════════════════════════════════════════════════════════════

PhosphorEngine::IPlacementState* SnapEngine::stateForScreen(const QString& screenId)
{
    return ensureStateForKey(currentKeyForScreen(screenId));
}

const PhosphorEngine::IPlacementState* SnapEngine::stateForScreen(const QString& screenId) const
{
    const PhosphorEngine::PlacementStateKey key = currentKeyForScreen(screenId);
    if (key.screenId.isEmpty()) {
        return m_globals;
    }
    return m_states.stateForKey(key);
}

const PhosphorEngine::IPlacementState* SnapEngine::stateForContext(const QString& screenId, int desktop,
                                                                   const QString& activity) const
{
    return m_states.stateForKey(PhosphorEngine::PlacementStateKey{screenId, desktop, activity});
}

bool SnapEngine::isMinimizeFloat(const QString& windowId) const
{
    return stateForWindow(windowId)->isMinimizeFloat(windowId);
}

void SnapEngine::setMinimizeFloat(const QString& windowId, bool isMinimizeFloat)
{
    stateForWindow(windowId)->setMinimizeFloat(windowId, isMinimizeFloat);
}

bool SnapEngine::isUserFloat(const QString& windowId) const
{
    return stateForWindow(windowId)->isUserFloat(windowId);
}

bool SnapEngine::isFrozenFloat(const QString& windowId) const
{
    return stateForWindow(windowId)->isFrozenFloat(windowId);
}

void SnapEngine::setUserFloat(const QString& windowId, bool isUserFloat)
{
    // Also without a change: the float can have been that of a minimize too, which the record does not have.
    if ((!stateForWindow(windowId)->setUserFloat(windowId, isUserFloat) && !isUserFloat) || !m_windowTracker) {
        return;
    }
    if (auto placement = capturePlacement(windowId)) {
        m_windowTracker->recordPlacement(std::move(*placement));
    }
}

bool SnapEngine::endMinimizeFloatsOutOfView(const QString& rawWindowId)
{
    const QString windowId = canonicalWindowId(rawWindowId);
    bool hadFloat = false;
    for (const PhosphorEngine::PlacementStateKey& key : m_states.membershipsForWindow(windowId)) {
        SnapState* const state = m_states.stateForKey(key);
        if (!state || key == currentKeyForScreen(key.screenId) || !state->isMinimizeFloat(windowId)) {
            continue;
        }
        hadFloat = true;
        const QStringList zones = state->preFloatZones(windowId);
        if (zones.isEmpty()
            || !PhosphorZones::LayoutUtils::contextLayoutHoldsZones(m_layoutManager, key.screenId, key.desktop,
                                                                    key.activity, zones)) {
            state->setMinimizeFloat(windowId, false);
            continue;
        }
        state->setFloating(windowId, false);
        state->clearPreFloatZone(windowId);
        state->assignWindowToZones(windowId, zones, key.screenId, key.desktop);
    }
    return hadFloat;
}

} // namespace PhosphorSnapEngine
