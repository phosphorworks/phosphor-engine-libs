// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorengine_export.h"

#include <PhosphorEngine/EngineTypes.h>
#include <PhosphorEngine/IPlacementState.h>
#include <PhosphorEngine/WindowPlacement.h>

#include <algorithm>
#include <functional>
#include <optional>
#include <type_traits>
#include <utility>
#include <variant>

#include <QHash>
#include <QList>
#include <QLoggingCategory>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QtGlobal>

namespace PhosphorEngine {

/// Exported because this is a header-only template used from every engine
/// library, so the category has to resolve outside phosphor-engine.
Q_DECLARE_EXPORTED_LOGGING_CATEGORY(lcPerScreenStates, PHOSPHORENGINE_EXPORT)

/// The two cooperating maps a per-monitor placement engine keeps: a forward map
/// from PlacementStateKey to the owning per-screen state object (Qt-parent-owned
/// by the engine, constructed via a caller-supplied factory), and a reverse map
/// from windowId to the keys of every state holding it (its memberships, with
/// a context resolver picking the primary). The snap, autotile and scroll
/// engines manage exactly this pair; this template holds it once so the
/// lockstep bookkeeping (lazy create, membership maintenance, migration,
/// prune) is written once.
///
/// StateT must implement PhosphorEngine::IPlacementState.
///
/// Engine-specific lifecycle (algorithm hooks, retile scheduling, overflow
/// bookkeeping, state teardown) is deliberately OUT of this container: the
/// mutation and prune helpers take the engine's callbacks so the engine wraps
/// its own hooks around the pure map moves.
/// FloatSlotT is what the engine remembers of a float beside the word of the
/// user (see keepUserFloat()), such as the column that it goes back to.
template<typename StateT, typename FloatSlotT = std::monostate>
class PerScreenStates
{
    static_assert(std::is_base_of_v<IPlacementState, StateT>,
                  "PerScreenStates<StateT>: StateT must implement PhosphorEngine::IPlacementState");

public:
    /// Lazily creates the state for `key` if absent. `factory` is invoked only on
    /// a miss; if it returns nullptr (e.g. the engine rejected an unknown screen)
    /// nothing is inserted and nullptr is returned.
    StateT* forKey(const PlacementStateKey& key, const std::function<StateT*()>& factory)
    {
        auto it = m_states.find(key);
        if (it != m_states.end()) {
            return it.value();
        }
        StateT* created = factory ? factory() : nullptr;
        if (created) {
            m_states.insert(key, created);
        }
        return created;
    }

    /// The state for `key`, or nullptr if none exists (never creates).
    StateT* stateForKey(const PlacementStateKey& key) const
    {
        return m_states.value(key);
    }

    bool containsKey(const PlacementStateKey& key) const
    {
        return m_states.contains(key);
    }

    /// Insert/replace the state at `key` (caller retains ownership semantics).
    void insertState(const PlacementStateKey& key, StateT* state)
    {
        m_states.insert(key, state);
    }

    /// Remove and return the state at `key` (nullptr if absent). Does not delete.
    StateT* takeState(const PlacementStateKey& key)
    {
        return m_states.take(key);
    }

    int stateCount() const
    {
        return m_states.size();
    }

    /// Read-only view of the forward map for iteration.
    const QHash<PlacementStateKey, StateT*>& states() const
    {
        return m_states;
    }

    // ── Reverse (window -> memberships) map ──────────────────────────────────
    //
    // A window is a member of every state that holds it. Almost always that is
    // exactly one, and for those the accessors below answer precisely what the
    // single-key map they replaced answered. More than one arises when a window
    // is present on several desktops at once — sticky (on all of them), or a
    // span like {1,2} — and the engines give it a place in each, so it can be
    // tiled or snapped differently per desktop instead of existing in whichever
    // context happened to be current when it opened.

    /// Resolves the key a screen is CURRENTLY showing. The container cannot
    /// know this (the engine owns the context tracker), so the engine installs
    /// its currentKeyForScreen here and multi-membership lookups use it to pick
    /// the membership in view. Optional: without it the first membership wins,
    /// which is the right answer for every single-membership window.
    using ContextKeyResolver = std::function<PlacementStateKey(const QString& screenId)>;

    void setContextKeyResolver(ContextKeyResolver resolver)
    {
        m_contextKeyResolver = std::move(resolver);
    }

    bool hasWindow(const QString& windowId) const
    {
        return m_windowMemberships.contains(windowId);
    }

    /// The PRIMARY key for `windowId`, or a default-constructed key when
    /// untracked (an empty screenId marks "not tracked", as before).
    PlacementStateKey keyForWindow(const QString& windowId) const
    {
        return primaryOf(m_windowMemberships.value(windowId));
    }

    /// The PRIMARY key for `windowId`, or nullopt when untracked.
    std::optional<PlacementStateKey> windowKey(const QString& windowId) const
    {
        auto it = m_windowMemberships.constFind(windowId);
        if (it == m_windowMemberships.constEnd()) {
            return std::nullopt;
        }
        return primaryOf(it.value());
    }

    /// Every state this window belongs to, in the order they were added.
    QList<PlacementStateKey> membershipsForWindow(const QString& windowId) const
    {
        return m_windowMemberships.value(windowId);
    }

    /// Whether `windowId` belongs to the state at `key` specifically. The
    /// question to ask instead of comparing keyForWindow() against a key: once
    /// a window can be in two states at once, "its key is not that one" stops
    /// meaning "it is not in that one".
    bool hasMembership(const QString& windowId, const PlacementStateKey& key) const
    {
        return m_windowMemberships.value(windowId).contains(key);
    }

    /// Make `key` the window's ONLY membership. This is ordinary placement:
    /// the state named by `key` owns the window outright, and any membership
    /// it held elsewhere is gone. Adopting a window into an ADDITIONAL context
    /// is addMembership.
    void setKeyForWindow(const QString& windowId, const PlacementStateKey& key)
    {
        if (hasWindow(windowId)) {
            m_userFloats.remove(windowId);
        } else {
            loadUserFloats(windowId);
        }
        m_windowMemberships.insert(windowId, {key});
    }

    /// Add `key` to the window's memberships, keeping the ones it has. No-op
    /// when it is already a member.
    void addMembership(const QString& windowId, const PlacementStateKey& key)
    {
        loadUserFloats(windowId);
        QList<PlacementStateKey>& keys = m_windowMemberships[windowId];
        if (!keys.contains(key)) {
            keys.append(key);
        }
    }

    /// Drop one membership. The window stops being tracked entirely when its
    /// last one goes, so `hasWindow` cannot answer true for a window no state
    /// holds.
    void removeMembership(const QString& windowId, const PlacementStateKey& key)
    {
        auto it = m_windowMemberships.find(windowId);
        if (it == m_windowMemberships.end()) {
            return;
        }
        it.value().removeAll(key);
        if (it.value().isEmpty()) {
            m_windowMemberships.erase(it);
            m_userFloats.remove(windowId);
        }
    }

    /// Drop EVERY membership for `windowId` (does not touch state objects).
    void removeWindow(const QString& windowId)
    {
        m_windowMemberships.remove(windowId);
        m_userFloats.remove(windowId);
    }

    /// Remove every membership and return the primary (default key when
    /// absent), mirroring QHash::take.
    PlacementStateKey takeWindow(const QString& windowId)
    {
        m_userFloats.remove(windowId);
        return primaryOf(m_windowMemberships.take(windowId));
    }

    /// Every tracked window id, once each however many states hold it.
    QStringList trackedWindowIds() const
    {
        return m_windowMemberships.keys();
    }

    /// Visit every (windowId, key) membership pair. For sweeps that have to
    /// see a multi-membership window once per state rather than once.
    void forEachMembership(const std::function<void(const QString&, const PlacementStateKey&)>& fn) const
    {
        if (!fn) {
            return;
        }
        for (auto it = m_windowMemberships.cbegin(); it != m_windowMemberships.cend(); ++it) {
            for (const PlacementStateKey& key : it.value()) {
                fn(it.key(), key);
            }
        }
    }

    /// Resolve the state holding `windowId`'s PRIMARY membership (no create).
    /// When `outKey` is non-null it receives that key iff the window is
    /// tracked. A multi-membership window has other states too; see
    /// membershipsForWindow.
    StateT* forWindow(const QString& windowId, PlacementStateKey* outKey = nullptr) const
    {
        auto it = m_windowMemberships.constFind(windowId);
        if (it == m_windowMemberships.constEnd()) {
            return nullptr;
        }
        const PlacementStateKey key = primaryOf(it.value());
        if (outKey) {
            *outKey = key;
        }
        return m_states.value(key);
    }

    /// Move a window's reverse-map entry from `oldKey` to `newKey`. Only the
    /// reverse map moves; the engine wraps its own remove-from-old / add-to-new
    /// state lifecycle hooks around this call. `oldKey` is the caller's asserted
    /// current key: the reverse map is authoritative, so `oldKey` only reports a
    /// stale-caller bug rather than driving the move.
    void migrate(const QString& windowId, const PlacementStateKey& oldKey, const PlacementStateKey& newKey)
    {
        // A move onto itself is a no-op, not a merge: the merge arm below
        // would find newKey already held and remove the entry at `at`, which
        // for a single-membership window is its only one.
        if (oldKey == newKey) {
            return;
        }
        // Debug assert AND a release-build warning for the same condition: a
        // stale-caller bug silently rewrote the reverse map in release, which
        // is exactly the case that leaves a window resolving to a state that
        // does not hold it. The move still happens either way — the map is
        // authoritative and refusing here would strand the window worse — so
        // this reports rather than guards.
        auto it = m_windowMemberships.find(windowId);
        if (it != m_windowMemberships.end() && !it.value().contains(oldKey)) {
            Q_ASSERT(false);
            qCWarning(lcPerScreenStates) << "PerScreenStates::migrate: caller asserted" << windowId << "was on desktop"
                                         << oldKey.desktop << "of screen" << oldKey.screenId
                                         << "but its memberships are" << it.value().size() << "key(s) not including"
                                         << "that one — migrating the primary instead";
        }
        if (it == m_windowMemberships.end()) {
            m_windowMemberships.insert(windowId, {newKey});
            return;
        }
        // Move the asserted membership, leaving the window's OTHER contexts
        // alone: a multi-desktop window migrating on one desktop keeps its
        // place on the rest. Falls back to the primary when the asserted key
        // is not held, which is the stale-caller case warned about above.
        QList<PlacementStateKey>& keys = it.value();
        const qsizetype at = keys.indexOf(keys.contains(oldKey) ? oldKey : primaryOf(keys));
        if (at < 0) {
            keys.append(newKey);
            return;
        }
        if (keys.contains(newKey)) {
            keys.removeAt(at); // already a member there; the move is a merge
        } else {
            keys[at] = newKey;
        }
    }

    /// Rewrite every membership equal to `oldKey` to `newKey`. Used when a
    /// whole state is re-keyed (sticky-pin desktop migration).
    void rekeyWindows(const PlacementStateKey& oldKey, const PlacementStateKey& newKey)
    {
        for (auto it = m_windowMemberships.begin(); it != m_windowMemberships.end(); ++it) {
            QList<PlacementStateKey>& keys = it.value();
            const qsizetype at = keys.indexOf(oldKey);
            if (at < 0) {
                continue;
            }
            if (keys.contains(newKey)) {
                keys.removeAt(at);
            } else {
                keys[at] = newKey;
            }
        }
    }

    /// Lockstep prune of the forward map: for every state matching `pred`,
    /// invoke `onRemove` (engine-specific teardown) BEFORE dropping the entry.
    /// The reverse map is left to the caller (release paths collect released
    /// windows and clean the reverse map separately; desktop/activity prunes use
    /// removeWindowsIf()).
    void removeStatesIf(const std::function<bool(const PlacementStateKey&, StateT*)>& pred,
                        const std::function<void(const PlacementStateKey&, StateT*)>& onRemove)
    {
        for (auto it = m_states.begin(); it != m_states.end();) {
            if (pred(it.key(), it.value())) {
                if (onRemove) {
                    onRemove(it.key(), it.value());
                }
                it = m_states.erase(it);
            } else {
                ++it;
            }
        }
    }

    /// Drop MEMBERSHIPS matching `pred` (e.g. a vanished desktop/activity).
    /// Per membership, not per window: a window present on several desktops
    /// loses only the ones that went away, and drops out of tracking entirely
    /// when the last of them does.
    void removeWindowsIf(const std::function<bool(const QString&, const PlacementStateKey&)>& pred)
    {
        if (!pred) {
            return;
        }
        for (auto it = m_windowMemberships.begin(); it != m_windowMemberships.end();) {
            QList<PlacementStateKey>& keys = it.value();
            const QString& windowId = it.key();
            keys.removeIf([&pred, &windowId](const PlacementStateKey& key) {
                return pred(windowId, key);
            });
            forgetUserFloats(windowId, [&pred, &windowId](const PlacementStateKey& key) {
                return pred(windowId, key);
            });
            if (keys.isEmpty()) {
                m_userFloats.remove(windowId);
                it = m_windowMemberships.erase(it);
            } else {
                ++it;
            }
        }
    }

    // ── Floats of the user in a context that this engine left ────────────────
    //
    // The state of a window on a desktop goes when the desktop leaves the mode
    // of the engine. Whether the user floated the window there is kept here
    // until the desktop has the mode again. A window that no state holds has
    // no entries: its placement record has them, and the loader reads them
    // back when the engine gets the window again.

    /// How a window arrives in a context.
    enum class Arrival {
        NewPlace, ///< the window opens, gets a new desktop, or its desktop gets the mode of the engine
        Migration, ///< the window leaves another context and brings its state
    };

    using UserFloats = QHash<PlacementStateKey, bool>;
    using UserFloatLoader = std::function<UserFloats(const QString& windowId)>;
    /// Whether the user floats a window in a context that holds it. No value
    /// stands for a float that the engine made, which says neither.
    using HeldUserFloat = std::function<std::optional<bool>(const PlacementStateKey& key)>;

    void setUserFloatLoader(UserFloatLoader loader)
    {
        m_userFloatLoader = std::move(loader);
    }

    /// Remember whether the user floats `windowId` in the context `key`, whose
    /// state is gone, with the slot of the float there. No effect on a window
    /// that no state holds.
    void keepUserFloat(const QString& windowId, const PlacementStateKey& key, std::optional<bool> floats,
                       const FloatSlotT& slot = {})
    {
        if (!hasWindow(windowId)) {
            return;
        }
        if (floats) {
            m_userFloats[windowId].insert(key, {*floats, slot});
        } else {
            takeUserFloat(windowId, key);
        }
    }

    /// The slot of the entry of keepUserFloat(). Read it before the window
    /// arrives, which ends the entry. As in userFloatOnArrival(), an entry
    /// without an activity counts for each activity on its desktop.
    std::optional<FloatSlotT> keptFloatSlot(const QString& windowId, const PlacementStateKey& key) const
    {
        const KeptFloats kept = m_userFloats.value(windowId);
        auto entry = kept.constFind(key);
        if (entry == kept.constEnd()) {
            entry = kept.constFind({key.screenId, key.desktop, QString()});
        }
        return entry != kept.constEnd() ? std::optional<FloatSlotT>(entry->slot) : std::nullopt;
    }

    /// The entry of keepUserFloat() for the window and the context, which is
    /// gone after the call.
    std::optional<bool> takeUserFloat(const QString& windowId, const PlacementStateKey& key)
    {
        loadUserFloats(windowId);
        const auto it = m_userFloats.find(windowId);
        if (it == m_userFloats.end()) {
            return std::nullopt;
        }
        const auto entry = it->constFind(key);
        if (entry == it->constEnd()) {
            return std::nullopt;
        }
        const bool floats = entry->floats;
        it->erase(entry);
        if (it->isEmpty()) {
            m_userFloats.erase(it);
        }
        return floats;
    }

    /// Whether the user floats the window in the context `key`, by its entry.
    /// A context without one is new to the window: the window floats there
    /// when it floats in each context where it is or was, and it gets a tile
    /// when it has a tile in one of them. No value when nothing tells.
    /// An entry without an activity counts for each activity on its desktop.
    std::optional<bool> userFloatOnArrival(const QString& windowId, const PlacementStateKey& key,
                                           const HeldUserFloat& held)
    {
        loadUserFloats(windowId);
        const KeptFloats kept = m_userFloats.value(windowId);
        if (const auto entry = kept.constFind(key); entry != kept.constEnd()) {
            return entry->floats;
        }
        // What the window had while no activity was known counts for each.
        const PlacementStateKey unnamed{key.screenId, key.desktop, QString()};
        if (const auto entry = kept.constFind(unnamed); entry != kept.constEnd()) {
            return entry->floats;
        }
        if (key != unnamed && hasMembership(windowId, unnamed)) {
            return held(unnamed);
        }
        std::optional<bool> result;
        const auto add = [&result](std::optional<bool> floats) {
            if (floats) {
                result = result.value_or(true) && *floats;
            }
        };
        const QList<PlacementStateKey> memberships = membershipsForWindow(windowId);
        for (const PlacementStateKey& other : memberships) {
            if (other != key && other.screenId == key.screenId) {
                add(held(other));
            }
        }
        for (auto it = kept.constBegin(); it != kept.constEnd(); ++it) {
            if (it.key().screenId == key.screenId && !memberships.contains(it.key())) {
                add(it->floats);
            }
        }
        return result;
    }

    /// Whether the user floats the window, for each context of the screen
    /// where it is or was. This is what its placement record saves.
    QHash<DesktopContext, DesktopPlace> userFloatsForRecord(const QString& windowId, const QString& screenId,
                                                            const HeldUserFloat& held) const
    {
        QHash<DesktopContext, DesktopPlace> result;
        const KeptFloats kept = m_userFloats.value(windowId);
        for (auto it = kept.constBegin(); it != kept.constEnd(); ++it) {
            if (it.key().screenId == screenId) {
                result.insert({it.key().desktop, it.key().activity}, it->floats);
            }
        }
        for (const PlacementStateKey& key : membershipsForWindow(windowId)) {
            if (key.screenId != screenId) {
                continue;
            }
            const DesktopContext context{key.desktop, key.activity};
            if (const std::optional<bool> floats = held(key)) {
                result.insert(context, *floats);
            } else {
                result.remove(context);
            }
        }
        return result;
    }

    /// userFloatOnArrival() for a window that arrives now. Its entry is gone
    /// after the call. A migration asks only for the entry.
    std::optional<bool> arrive(const QString& windowId, const PlacementStateKey& key, Arrival arrival,
                               const HeldUserFloat& held)
    {
        const std::optional<bool> floats = userFloatOnArrival(windowId, key, held);
        const bool isRemembered = takeUserFloat(windowId, key).has_value();
        return isRemembered || arrival == Arrival::NewPlace ? floats : std::nullopt;
    }

    /// The desktops of all entries, for the prune of a desktop.
    QSet<int> userFloatDesktops() const
    {
        QSet<int> desktops;
        for (const KeptFloats& floats : m_userFloats) {
            for (auto it = floats.constBegin(); it != floats.constEnd(); ++it) {
                desktops.insert(it.key().desktop);
            }
        }
        return desktops;
    }

    /// Whether the user has a window in another state on a desktop that left the
    /// mode, or that did not get it yet, than in the context `key`. That
    /// context cannot stand for all desktops of its screen then.
    bool hasOtherUserFloat(
        const PlacementStateKey& key,
        const std::function<std::optional<bool>(const QString& windowId, const PlacementStateKey& key)>& held) const
    {
        for (auto w = m_userFloats.constBegin(); w != m_userFloats.constEnd(); ++w) {
            for (auto it = w->constBegin(); it != w->constEnd(); ++it) {
                if (it.key().screenId == key.screenId && it.key().desktop != key.desktop
                    && it->floats != held(w.key(), key).value_or(false)) {
                    return true;
                }
            }
        }
        return false;
    }

    /// Whether there is an entry of keepUserFloat() for the window and the
    /// context.
    bool remembersUserFloat(const QString& windowId, const PlacementStateKey& key)
    {
        loadUserFloats(windowId);
        const auto it = m_userFloats.constFind(windowId);
        return it != m_userFloats.constEnd() && it->contains(key);
    }

    /// Whether something tells of the window in the context itself: its entry,
    /// or what it had on that desktop while no activity was known.
    bool tellsOfUserFloat(const QString& windowId, const PlacementStateKey& key)
    {
        const PlacementStateKey unnamed{key.screenId, key.desktop, QString()};
        return remembersUserFloat(windowId, key) || remembersUserFloat(windowId, unnamed)
            || (key != unnamed && hasMembership(windowId, unnamed));
    }

    /// Drop the entries of `windowId` whose context matches `pred`.
    void forgetUserFloats(const QString& windowId, const std::function<bool(const PlacementStateKey&)>& pred)
    {
        const auto it = m_userFloats.find(windowId);
        if (it != m_userFloats.end()) {
            it->removeIf([&pred](const auto& entry) {
                return pred(entry.key());
            });
            if (it->isEmpty()) {
                m_userFloats.erase(it);
            }
        }
    }

    /// Give each entry the context that `renamed` returns, all at once. An
    /// entry without one goes.
    void rekeyUserFloats(const std::function<std::optional<PlacementStateKey>(const PlacementStateKey&)>& renamed)
    {
        for (KeptFloats& floats : m_userFloats) {
            KeptFloats moved;
            for (auto it = floats.constBegin(); it != floats.constEnd(); ++it) {
                if (const auto to = renamed(it.key())) {
                    moved.insert(*to, it.value());
                }
            }
            floats = moved;
        }
    }

private:
    struct KeptFloat
    {
        bool floats = false;
        FloatSlotT slot;
    };
    using KeptFloats = QHash<PlacementStateKey, KeptFloat>;

    /// Read the entries of a window that no state holds yet.
    void loadUserFloats(const QString& windowId)
    {
        if (!m_userFloatLoader || hasWindow(windowId) || m_userFloats.contains(windowId)) {
            return;
        }
        const UserFloats floats = m_userFloatLoader(windowId);
        for (auto it = floats.constBegin(); it != floats.constEnd(); ++it) {
            m_userFloats[windowId].insert(it.key(), {it.value(), {}});
        }
    }

    /// The membership in the context its screen is currently showing, else the
    /// first. Single-membership windows — everything but a multi-desktop one —
    /// short-circuit on the size check without consulting the resolver.
    PlacementStateKey primaryOf(const QList<PlacementStateKey>& keys) const
    {
        if (keys.isEmpty()) {
            return {};
        }
        if (keys.size() == 1 || !m_contextKeyResolver) {
            return keys.first();
        }
        for (const PlacementStateKey& key : keys) {
            if (m_contextKeyResolver(key.screenId) == key) {
                return key;
            }
        }
        // Every membership is off-context (the window is on desktops the user
        // is not looking at on any of its screens). Any of them beats none:
        // the callers that land here are asking "where is this window tracked",
        // and a null answer reads as untracked, which it is not.
        return keys.first();
    }

    QHash<PlacementStateKey, StateT*> m_states; ///< key -> owning state (Qt-parent-owned by engine)
    QHash<QString, QList<PlacementStateKey>> m_windowMemberships; ///< windowId -> every state holding it
    QHash<QString, KeptFloats> m_userFloats; ///< windowId -> entries of keepUserFloat()
    UserFloatLoader m_userFloatLoader;
    ContextKeyResolver m_contextKeyResolver;
};

} // namespace PhosphorEngine
