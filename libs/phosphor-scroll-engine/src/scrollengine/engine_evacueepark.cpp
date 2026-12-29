// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The scroll engine's evacuee park (see IPlacementEngine's evacuee park
// section). Each strip of an output that disconnects is stashed under its own
// key, exempt from the leave, aliveness and output sweeps while
// parked (a desktop or activity prune drops it); an untouched tile KWin brings
// back re-enters through the open path, whose exact-id stash claim rebuilds its
// column, and a window parked floating is seated floating where it stands.

#include <PhosphorScrollEngine/ScrollEngine.h>
#include <PhosphorScrollEngine/ScrollState.h>
#include <PhosphorScrollEngine/ScrollStrip.h>
#include <PhosphorIdentity/VirtualScreenId.h>
#include <PhosphorScreens/Manager.h>
#include "evacueepark_p.h"
#include "scrollenginelogging.h"

#include <algorithm>

namespace PhosphorScrollEngine {

namespace VirtualScreenId = PhosphorIdentity::VirtualScreenId;

namespace {

/// @p screenId carried onto @p returnedPhysical, on the bare output when the
/// returned output no longer has that virtual screen.
QString translateOntoOutput(const QString& screenId, const QString& returnedPhysical,
                            PhosphorScreens::ScreenManager* mgr)
{
    const QString screen = VirtualScreenId::onOutput(screenId, returnedPhysical);
    return screen == returnedPhysical || !mgr || mgr->screenGeometry(screen).isValid() ? screen : returnedPhysical;
}

} // namespace

bool ScrollEvacueePark::owes(const QString& windowId) const
{
    for (const auto& contexts : byOutput) {
        for (const Context& windows : contexts) {
            if (windows.contains(windowId)) {
                return true;
            }
        }
    }
    return false;
}

void ScrollEvacueePark::forgetUnowed(const QString& windowId)
{
    if (!owes(windowId) && !hasGrantFor(windowId)) {
        minSizes.remove(windowId);
        committed.remove(windowId);
    }
}

bool ScrollEvacueePark::hasGrantFor(const QString& windowId) const
{
    return std::any_of(grants.cbegin(), grants.cend(), [&windowId](const Context& windows) {
        return windows.contains(windowId);
    });
}

void ScrollEvacueePark::dropContextsWhere(const std::function<bool(const PhosphorEngine::PlacementStateKey&)>& gone)
{
    QSet<QString> released;
    for (auto outIt = byOutput.begin(); outIt != byOutput.end();) {
        for (auto ctxIt = outIt->begin(); ctxIt != outIt->end();) {
            if (gone(ctxIt.key())) {
                for (auto it = ctxIt->cbegin(); it != ctxIt->cend(); ++it) {
                    released.insert(it.key());
                }
                ctxIt = outIt->erase(ctxIt);
            } else {
                ++ctxIt;
            }
        }
        outIt = outIt->isEmpty() ? byOutput.erase(outIt) : std::next(outIt);
    }
    // A window still owed elsewhere keeps its minimum size: another of its
    // contexts re-seats it with the same clamp.
    for (const QString& windowId : std::as_const(released)) {
        forgetUnowed(windowId);
    }
    dropGrantsWhere(QString(), gone);
}

bool ScrollEvacueePark::owesUnder(const PhosphorEngine::PlacementStateKey& key, const QString& windowId) const
{
    for (const auto& contexts : byOutput) {
        if (const auto it = contexts.constFind(key); it != contexts.cend() && it->contains(windowId)) {
            return true;
        }
    }
    return false;
}

bool ScrollEvacueePark::hasTileGrant(const PhosphorEngine::PlacementStateKey& key) const
{
    const auto it = grants.constFind(key);
    if (it == grants.cend()) {
        return false;
    }
    return std::ranges::any_of(*it, [](Seat seat) {
        return seat == Seat::Tile;
    });
}

std::optional<ScrollEvacueePark::Seat> ScrollEvacueePark::takeGrant(const PhosphorEngine::PlacementStateKey& key,
                                                                    const QString& windowId)
{
    const auto it = grants.find(key);
    if (it == grants.end() || !it->contains(windowId)) {
        return std::nullopt;
    }
    const Seat seat = it->take(windowId);
    if (it->isEmpty()) {
        grants.erase(it);
    }
    forgetUnowed(windowId);
    return seat;
}

void ScrollEvacueePark::dropGrantsWhere(const QString& windowId,
                                        const std::function<bool(const PhosphorEngine::PlacementStateKey&)>& gone)
{
    for (auto it = grants.begin(); it != grants.end();) {
        if (gone(it.key())) {
            if (windowId.isEmpty()) {
                it->clear();
            } else {
                it->remove(windowId);
            }
        }
        it = it->isEmpty() ? grants.erase(it) : std::next(it);
    }
    if (!windowId.isEmpty()) {
        forgetUnowed(windowId);
        return;
    }
    const QStringList held = committed.keys() + minSizes.keys();
    for (const QString& id : held) {
        forgetUnowed(id);
    }
}

QStringList ScrollEngine::parkOutput(const QString& physicalScreenId)
{
    if (physicalScreenId.isEmpty()) {
        return {};
    }
    if (!m_evacueePark) {
        m_evacueePark = std::make_unique<ScrollEvacueePark>();
    }
    // Collected first: the stash resolves the axis through the injected
    // providers, which must not run inside a walk over the state map.
    QList<QPair<PhosphorEngine::PlacementStateKey, ScrollState*>> matching;
    const auto& allStates = m_states.states();
    for (auto it = allStates.constBegin(); it != allStates.constEnd(); ++it) {
        if (it.value() && !it.key().screenId.isEmpty()
            && VirtualScreenId::samePhysical(it.key().screenId, physicalScreenId)) {
            matching.append({it.key(), it.value()});
        }
    }
    using Seat = ScrollEvacueePark::Seat;
    QHash<PhosphorEngine::PlacementStateKey, ScrollEvacueePark::Context> parked;
    QStringList windows;
    for (const auto& [key, state] : std::as_const(matching)) {
        const QStringList held = state->managedWindows();
        if (held.isEmpty()) {
            continue;
        }
        stashStripStructure(key, state, stripAxisForScreen(key.screenId).axis());
        ScrollEvacueePark::Context& context = parked[key];
        for (const QString& windowId : held) {
            context.insert(windowId,
                           !state->isFloating(windowId)         ? Seat::Tile
                               : state->isEngineFloat(windowId) ? Seat::EngineFloat
                                                                : Seat::UserFloat);
            m_evacueePark->minSizes.insert(windowId, windowMinimumSize(windowId));
            // The release below forgets the window's committed extents with
            // the rest of its engine state; the park carries them back.
            if (const auto committed = m_committedExtents.constFind(windowId); committed != m_committedExtents.cend()) {
                m_evacueePark->committed.insert(windowId, *committed);
            }
            if (!windows.contains(windowId)) {
                windows.append(windowId);
            }
        }
    }
    // A place that was granted and not taken waits for the output again. The caller hears of its window like of the
    // others, so that the window has an entry for the next return.
    for (auto it = m_evacueePark->grants.begin(); it != m_evacueePark->grants.end();) {
        if (!VirtualScreenId::samePhysical(it.key().screenId, physicalScreenId)) {
            ++it;
            continue;
        }
        ScrollEvacueePark::Context& context = parked[it.key()];
        for (auto granted = it->cbegin(); granted != it->cend(); ++granted) {
            if (!context.contains(granted.key())) {
                context.insert(granted.key(), granted.value());
            }
            if (!windows.contains(granted.key())) {
                windows.append(granted.key());
            }
        }
        it = m_evacueePark->grants.erase(it);
    }
    // The daemon's retire can run twice for one removal. Once the prune has run there is nothing left to park, and the
    // first park stays as it is.
    if (!parked.isEmpty()) {
        // An older place still waits, when the window has no newer one in the same context.
        const auto before = m_evacueePark->byOutput.value(physicalScreenId);
        for (auto context = before.cbegin(); context != before.cend(); ++context) {
            ScrollEvacueePark::Context& now = parked[context.key()];
            for (auto it = context->cbegin(); it != context->cend(); ++it) {
                if (!now.contains(it.key())) {
                    now.insert(it.key(), it.value());
                }
            }
        }
        m_evacueePark->byOutput.insert(physicalScreenId, std::move(parked));
        m_evacueePark->parkNumbers.insert(physicalScreenId, ++m_evacueePark->lastParkNumber);
        qCInfo(lcScrollEngine) << "ScrollEngine::parkOutput:" << physicalScreenId << "parked" << windows.size()
                               << "window(s)";
    }
    return windows;
}

bool ScrollEngine::readoptParked(const QString& windowId, const QString& parkedPhysicalId,
                                 const QString& returnedPhysicalId)
{
    if (!m_evacueePark || windowId.isEmpty() || returnedPhysicalId.isEmpty()) {
        return false;
    }
    const auto outIt = m_evacueePark->byOutput.constFind(parkedPhysicalId);
    if (outIt == m_evacueePark->byOutput.cend()) {
        return false;
    }
    const QString canonical = canonicalizeForLookup(windowId);
    // A re-seat sends signals, and their slots can park the output again or
    // drop parked windows. So no iterator lives across one: each context is
    // looked up again, and only in the park that this call started with. A
    // newer park of the output knows the places better.
    const quint64 parkNumber = m_evacueePark->parkNumbers.value(parkedPhysicalId);
    QList<PhosphorEngine::PlacementStateKey> parkedKeys;
    for (auto it = outIt->cbegin(); it != outIt->cend(); ++it) {
        if (it->contains(canonical)) {
            parkedKeys.append(it.key());
        }
    }
    using Seat = ScrollEvacueePark::Seat;
    const auto owingContext = [&](const PhosphorEngine::PlacementStateKey& key) -> ScrollEvacueePark::Context* {
        const auto output = m_evacueePark->byOutput.find(parkedPhysicalId);
        if (output == m_evacueePark->byOutput.end()
            || m_evacueePark->parkNumbers.value(parkedPhysicalId) != parkNumber) {
            return nullptr;
        }
        const auto context = output->find(key);
        return context != output->end() && context->contains(canonical) ? &*context : nullptr;
    };
    const auto dropIfEmpty = [&](const PhosphorEngine::PlacementStateKey& key) {
        const auto output = m_evacueePark->byOutput.find(parkedPhysicalId);
        if (output == m_evacueePark->byOutput.end()) {
            return;
        }
        if (const auto context = output->find(key); context != output->end() && context->isEmpty()) {
            output->erase(context);
        }
        if (output->isEmpty()) {
            m_evacueePark->byOutput.erase(output);
        }
    };
    const QSize minSize = m_evacueePark->minSizes.value(canonical);
    bool seated = false;
    // The committed extents the park carried go back BEFORE any seat below:
    // the in-view open path lays the column out at once, and it has to read
    // the floor the client already taught. Taken back out after the walk when
    // nothing here ended up holding the window (a grant keeps the park's copy
    // for the arrival instead). A window some strip already holds keeps its
    // own live entry.
    const bool committedRestored = !isWindowTracked(canonical) && !m_committedExtents.contains(canonical)
        && m_evacueePark->committed.contains(canonical);
    if (committedRestored) {
        m_committedExtents.insert(canonical, m_evacueePark->committed.value(canonical));
    }
    // Out-of-view contexts to seat the window into once the walk is done: the
    // key they are parked under, and the one they return under.
    QList<QPair<PhosphorEngine::PlacementStateKey, PhosphorEngine::PlacementStateKey>> outOfView;
    for (const PhosphorEngine::PlacementStateKey& oldKey : std::as_const(parkedKeys)) {
        const ScrollEvacueePark::Context* const owing = owingContext(oldKey);
        if (!owing) {
            continue;
        }
        const Seat seat = owing->value(canonical);
        const QString screen = translateOntoOutput(oldKey.screenId, returnedPhysicalId, m_screenManager);
        const PhosphorEngine::PlacementStateKey key{screen, oldKey.desktop, oldKey.activity};
        // The stash follows the context onto the key it returns under, unless
        // that key already has a stash of its own. The windows the context
        // still owes follow it too: isEvacueeParkedKey is what exempts the
        // moved stash from the sweeps.
        PhosphorEngine::PlacementStateKey parkedKey = oldKey;
        if (key != oldKey && m_stripStash.contains(oldKey) && !m_stripStash.contains(key)) {
            m_stripStash.insert(key, m_stripStash.take(oldKey));
            if (m_stripStashConsumed.contains(oldKey)) {
                m_stripStashConsumed.insert(key, m_stripStashConsumed.take(oldKey));
            }
            // The output is there: owingContext() just found it.
            auto& contexts = m_evacueePark->byOutput[parkedPhysicalId];
            const ScrollEvacueePark::Context owed = contexts.take(oldKey);
            contexts[key].insert(owed);
            parkedKey = key;
        }
        const bool inView = key == currentKeyForScreen(screen);
        if (!inView && m_scrollingScreens.contains(screen)
            && (!m_scrollingModeResolver || m_scrollingModeResolver(key.screenId, key.desktop, key.activity))) {
            // Out of view on a screen this engine scrolls: seated straight into
            // that context, after the walk. Nothing announces the window again
            // when its desktop is shown (the effect tracked it at the re-adopt
            // without an announce), so a claim left to that arrival never ran
            // and the strip came back empty. The context owes the window until
            // then, so that nothing drops it.
            const auto returnsUnder = [&key](const auto& pending) {
                return pending.second == key;
            };
            if (std::ranges::none_of(outOfView, returnsUnder)) {
                outOfView.append({parkedKey, key});
                continue;
            }
        }
        if (ScrollEvacueePark::Context* const context = owingContext(parkedKey)) {
            context->remove(canonical);
        }
        if (inView && m_scrollingScreens.contains(screen)) {
            if (seat != Seat::Tile) {
                // A window parked floating is seated floating where KWin put it
                // back, like handoffReceive's floating arm. The open path would
                // give it a column first, and that column's apply moves it onto
                // the column rect before any float could leave it in place.
                ScrollState* state = stateForKey(key, true);
                if (state && !isWindowTracked(canonical)) {
                    m_closedFullscreenHolds.remove(canonical);
                    m_lastAppliedRect.remove(canonical);
                    m_parkedScrollEdge.remove(canonical);
                    state->addFloating(canonical, seat == Seat::EngineFloat);
                    state->setFloatMinimumSize(canonical, minSize.width(), minSize.height());
                    m_scrollFloatedWindows.insert(canonical);
                    m_states.setKeyForWindow(canonical, key);
                    consumePendingInitialOrder(screen, canonical);
                    announceFloat(FloatAnnounce::Passive, canonical, true, screen);
                    Q_EMIT placementChanged(screen);
                }
            } else {
                // The open path, as a re-statement: no focus. Its exact-id
                // stash claim rebuilds the column.
                const bool focusEligible = openFocusEligible();
                setOpenFocusEligible(false);
                windowOpened(canonical, screen, minSize.width(), minSize.height());
                setOpenFocusEligible(focusEligible);
            }
            seated = seated || isWindowTracked(canonical);
        } else if (m_scrollingModeResolver && !m_scrollingModeResolver(key.screenId, key.desktop, key.activity)) {
            // A context given another mode while the output was away gets
            // nothing back, as snap's re-adopt refuses a desktop no longer
            // snapping. m_scrollingScreens speaks only for the contexts in
            // view, so the mode the context runs decides, as the daemon
            // resolves it: a scrolling assignment with scrolling switched off
            // or disabled there does not scroll (F1102, F1137).
        } else if (!m_scrollingScreens.contains(screen)) {
            // The screen is not scrolling yet: the stash under that key claims
            // the window by exact id when it arrives there. It does arrive: the
            // screen's return to scrolling drops the effect's tracking of every
            // window on it and announces those in view, and the switch to an
            // out-of-view context announces the rest (F1099). A window parked
            // floating has no tile there, so its grant carries the verdict
            // instead, and the arrival seats it floating like the in-view arm
            // above. A tile's grant keeps the stash parked until the tile
            // arrives: the context entry may go below once every window is
            // granted (F1097).
            const auto stashIt = m_stripStash.constFind(key);
            if (seat != Seat::Tile || (stashIt != m_stripStash.cend() && stashIt->holdsTile(canonical))) {
                m_evacueePark->grants[key].insert(canonical, seat);
            }
            seated = true;
        }
        dropIfEmpty(parkedKey);
    }
    // After the walk, so an in-view re-seat (whose open path makes its context
    // the window's only membership) has run first, and before forgetUnowed
    // takes the clamp. A background context: no apply
    // and no focus, the desktop switch lays the strip out.
    for (const auto& [parkedKey, key] : std::as_const(outOfView)) {
        ScrollEvacueePark::Context* const context = owingContext(parkedKey);
        if (!context) {
            continue;
        }
        const Seat seat = context->take(canonical);
        dropIfEmpty(parkedKey);
        ScrollState* state = stateForKey(key, true);
        if (!state) {
            continue;
        }
        // Seated counts only a context that holds the window: forgetUnowed below
        // takes the clamp either way (F1104).
        if (state->containsWindow(canonical)) {
            seated = true;
            continue;
        }
        if (!isWindowTracked(canonical)) {
            // windowOpened's re-adoption hygiene: memories from before the park.
            m_closedFullscreenHolds.remove(canonical);
            m_lastAppliedRect.remove(canonical);
            m_parkedScrollEdge.remove(canonical);
        }
        m_states.addMembership(canonical, key);
        if (seat != Seat::Tile) {
            state->addFloating(canonical, seat == Seat::EngineFloat);
            state->setFloatMinimumSize(canonical, minSize.width(), minSize.height());
            m_scrollFloatedWindows.insert(canonical);
            announceFloat(FloatAnnounce::Passive, canonical, true, key.screenId);
        } else {
            // The exact-id stash claim rebuilds the column; with no tile left
            // to claim, the window takes a column at the strip's end.
            const ScrollLayoutParams params = layoutParamsForKey(key);
            if (!restoreFromStripStash(state, key, canonical, params, minSize.width(), minSize.height())) {
                if (!state->strip().insertWindowAt(state->strip().columnCount(), canonical, params.defaultColumnWidth,
                                                   effectiveDefaultColumnDisplay(key.screenId), params)) {
                    m_states.removeMembership(canonical, key);
                    continue;
                }
                state->strip().setWindowMinimumSize(canonical, minSize.width(), minSize.height());
            }
        }
        // A slot of the announcement can remove the window.
        state = stateForKey(key, false);
        if (!state || !state->containsWindow(canonical)) {
            continue;
        }
        seated = true;
        Q_EMIT placementChanged(key.screenId);
    }
    if (committedRestored && !isWindowTracked(canonical)) {
        m_committedExtents.remove(canonical);
    }
    m_evacueePark->forgetUnowed(canonical);
    if (seated) {
        qCInfo(lcScrollEngine) << "ScrollEngine::readoptParked:" << canonical << "re-seated from" << parkedPhysicalId
                               << "on" << returnedPhysicalId;
    }
    return seated;
}

void ScrollEngine::dropParked(const QString& windowId, const QString& physicalScreenId, int desktop,
                              const QString& activity)
{
    if (!m_evacueePark || windowId.isEmpty()) {
        return;
    }
    const QString canonical = canonicalizeForLookup(windowId);
    // The stash must never hand this window its parked slot. Only a tile is
    // marked: a window parked floating has none, and an id in the consumed set
    // that names no tile would count toward the all-consumed drop and retire
    // the stash before the tiles it still owes are claimed.
    const auto markConsumed = [this, &canonical](const PhosphorEngine::PlacementStateKey& key) {
        const auto stashIt = m_stripStash.constFind(key);
        if (stashIt != m_stripStash.cend() && stashIt->holdsTile(canonical)) {
            m_stripStashConsumed[key].insert(canonical);
        }
    };
    // A grant already handed out on the same terms goes first, a granted tile
    // marked like a parked one.
    QSet<PhosphorEngine::PlacementStateKey> released;
    for (auto it = m_evacueePark->grants.begin(); it != m_evacueePark->grants.end();) {
        const PhosphorEngine::PlacementStateKey key = it.key();
        const bool matches =
            (physicalScreenId.isEmpty() || VirtualScreenId::samePhysical(key.screenId, physicalScreenId))
            && (desktop == 0 || key.desktop == desktop) && (activity.isEmpty() || key.activity == activity);
        if (matches && it->contains(canonical) && it->take(canonical) == ScrollEvacueePark::Seat::Tile) {
            markConsumed(key);
            released.insert(key);
        }
        it = it->isEmpty() ? m_evacueePark->grants.erase(it) : std::next(it);
    }
    for (auto outIt = m_evacueePark->byOutput.begin(); outIt != m_evacueePark->byOutput.end();) {
        if (!physicalScreenId.isEmpty() && outIt.key() != physicalScreenId) {
            ++outIt;
            continue;
        }
        for (auto ctxIt = outIt->begin(); ctxIt != outIt->end();) {
            const PhosphorEngine::PlacementStateKey key = ctxIt.key();
            const bool matches =
                (desktop == 0 || key.desktop == desktop) && (activity.isEmpty() || key.activity == activity);
            if (matches && ctxIt->remove(canonical)) {
                markConsumed(key);
            }
            if (ctxIt->isEmpty()) {
                released.insert(key);
                ctxIt = outIt->erase(ctxIt);
            } else {
                ++ctxIt;
            }
        }
        outIt = outIt->isEmpty() ? m_evacueePark->byOutput.erase(outIt) : std::next(outIt);
    }
    // A stash that nothing holds any more goes too, unless a tile of another
    // window waits in it: the strip can have left its mode after the return.
    for (const PhosphorEngine::PlacementStateKey& key : std::as_const(released)) {
        const auto stashIt = m_stripStash.constFind(key);
        if (stashIt != m_stripStash.cend() && !isEvacueeParkedKey(key)
            && m_stripStashConsumed.value(key).size() >= stashIt->tileCount()) {
            m_stripStash.remove(key);
            m_stripStashConsumed.remove(key);
        }
    }
    m_evacueePark->forgetUnowed(canonical);
}

void ScrollEngine::dropGrantsOutsideMode()
{
    if (!m_evacueePark || m_evacueePark->grants.isEmpty() || !m_scrollingModeResolver) {
        return;
    }
    QStringList droppedWindows;
    for (auto it = m_evacueePark->grants.begin(); it != m_evacueePark->grants.end();) {
        const PhosphorEngine::PlacementStateKey& key = it.key();
        if (m_scrollingModeResolver(key.screenId, key.desktop, key.activity)) {
            ++it;
            continue;
        }
        if (key == currentKeyForScreen(key.screenId)) {
            droppedWindows.append(it->keys());
            it = m_evacueePark->grants.erase(it);
            continue;
        }
        // Hidden non-scrolling context: drop floating grants so a stale scroll float
        // cannot leak into snapping, while keeping tile grants so strip order survives
        // a round trip back to scrolling.
        for (auto winIt = it->begin(); winIt != it->end();) {
            if (winIt.value() != ScrollEvacueePark::Seat::Tile) {
                droppedWindows.append(winIt.key());
                winIt = it->erase(winIt);
            } else {
                ++winIt;
            }
        }
        it = it->isEmpty() ? m_evacueePark->grants.erase(it) : std::next(it);
    }
    for (const QString& windowId : std::as_const(droppedWindows)) {
        m_evacueePark->forgetUnowed(windowId);
    }
}

bool ScrollEngine::hasParked(const QString& windowId, const QString& physicalScreenId) const
{
    if (!m_evacueePark || windowId.isEmpty()) {
        return false;
    }
    const QString canonical = canonicalizeForLookup(windowId);
    for (auto outIt = m_evacueePark->byOutput.cbegin(); outIt != m_evacueePark->byOutput.cend(); ++outIt) {
        if (!physicalScreenId.isEmpty() && outIt.key() != physicalScreenId) {
            continue;
        }
        for (const ScrollEvacueePark::Context& windows : outIt.value()) {
            if (windows.contains(canonical)) {
                return true;
            }
        }
    }
    return false;
}

QList<PhosphorEngine::WaitingPlace> ScrollEngine::parkedPlaces(const QString& windowId,
                                                               const QString& physicalScreenId) const
{
    QList<PhosphorEngine::WaitingPlace> places;
    if (!m_evacueePark) {
        return places;
    }
    using Seat = ScrollEvacueePark::Seat;
    const QString canonical = canonicalizeForLookup(windowId);
    const auto add = [&](const PhosphorEngine::PlacementStateKey& key, const ScrollEvacueePark::Context& windows) {
        const auto seat = windows.constFind(canonical);
        if (seat != windows.cend() && key.desktop >= 1) {
            places.append({.screenId = key.screenId,
                           .context = {key.desktop, key.activity},
                           .place = {*seat != Seat::Tile, {}, *seat == Seat::EngineFloat}});
        }
    };
    const auto contexts = m_evacueePark->byOutput.value(physicalScreenId);
    for (auto it = contexts.cbegin(); it != contexts.cend(); ++it) {
        add(it.key(), it.value());
    }
    return places;
}

void ScrollEngine::restoreParked(const QString& windowId, const QString& physicalScreenId,
                                 const QList<PhosphorEngine::WaitingPlace>& places)
{
    if (windowId.isEmpty() || physicalScreenId.isEmpty() || places.isEmpty()) {
        return;
    }
    if (!m_evacueePark) {
        m_evacueePark = std::make_unique<ScrollEvacueePark>();
    }
    using Seat = ScrollEvacueePark::Seat;
    const QString canonical = canonicalizeForLookup(windowId);
    auto& contexts = m_evacueePark->byOutput[physicalScreenId];
    if (contexts.isEmpty()) {
        m_evacueePark->parkNumbers.insert(physicalScreenId, ++m_evacueePark->lastParkNumber);
    }
    for (const PhosphorEngine::WaitingPlace& waiting : places) {
        ScrollEvacueePark::Context& windows =
            contexts[{waiting.screenId, waiting.context.desktop, waiting.context.activity}];
        if (!windows.contains(canonical)) {
            windows.insert(canonical,
                           !waiting.place.isFloat         ? Seat::Tile
                               : waiting.place.isUnchosen ? Seat::EngineFloat
                                                          : Seat::UserFloat);
        }
    }
}

bool ScrollEngine::isEvacueeParkedKey(const PhosphorEngine::PlacementStateKey& key) const
{
    if (!m_evacueePark) {
        return false;
    }
    for (const auto& contexts : std::as_const(m_evacueePark->byOutput)) {
        if (contexts.contains(key)) {
            return true;
        }
    }
    // Still parked while a granted tile has yet to arrive: the
    // context entry is gone once every window is granted, and its stash would
    // otherwise meet the sweeps before the claims it is kept for.
    return m_evacueePark->hasTileGrant(key);
}

void ScrollEngine::forceReemit(const QString& screenId)
{
    if (screenId.isEmpty() || !m_scrollingScreens.contains(screenId)) {
        return;
    }
    m_forceEmitScreens.insert(screenId);
    scheduleRetileForScreen(screenId);
}

} // namespace PhosphorScrollEngine
