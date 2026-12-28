// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// Durable strip-structure snapshots. serializeStripState captures every live
// strip plus the un-consumed mode-round-trip stash as one JSON blob the
// daemon persists through the WTA's session store; restoreStripState loads a
// blob back INTO THE STASH so the existing arrival-restore path
// (restoreFromStripStash) rebuilds each strip as its windows are announced —
// there is deliberately no second restore mechanism.

#include <PhosphorScrollEngine/ScrollEngine.h>

#include <PhosphorEngine/OwnWorkspaceHoldLookup.h>

#include "enginelimits.h"
#include "evacueepark_p.h"
#include "scrollenginelogging.h"

#include <QJsonArray>
#include <QJsonObject>

#include <algorithm>
#include <utility> // std::as_const

namespace PhosphorScrollEngine {

namespace {

// JSON keys — QLatin1String per the Qt6 string rules. Schema is
// version-free by the no-ad-hoc-migration policy: absent key = empty,
// malformed entry = skipped.
inline QLatin1String kColumns()
{
    return QLatin1String("columns");
}
inline QLatin1String kFocused()
{
    return QLatin1String("focusedWindow");
}
/// The AXIS the blob was written under. ADDITIVE, and absent reads Horizontal
/// — which is correct by construction for every blob written before strips
/// could run vertically.
///
/// No schema version bump: this file's format is deliberately version-free
/// and additive (see the header note), and other keys have landed exactly
/// this way — presetFraction, windowedFullscreen, unclaimedSessions,
/// viewDetached, blueprintCursor and arrivesAsMove among them.
/// Absent-key-means-default IS the migration mechanism here, and it is not
/// the ad-hoc per-key migration the project rule forbids: that rule governs
/// Settings/ConfigDefaults keys, which this is not.
inline QLatin1String kAxis()
{
    return QLatin1String("axis");
}

/// The view anchor. Written only for an entry that carries a view
/// (StashedStrip::viewCarried), and its presence is what the reader takes as
/// that bit: every released blob wrote the key for every entry, each of which
/// carried a view, so absent reads "no view".
inline QLatin1String kViewAnchor()
{
    return QLatin1String("viewAnchor");
}
/// Whether that anchor was an explicit pan (ScrollStrip's View detachment
/// section). ADDITIVE on the same terms as kAxis above, and absent reads
/// false — which is what every pre-key blob means, since no session that
/// wrote one could detach the view in the first place.
inline QLatin1String kViewDetached()
{
    return QLatin1String("viewDetached");
}
/// How far the strip had worked through its template blueprint. ADDITIVE on
/// the same terms as kAxis above, and absent reads 0 — which is exactly what a
/// blob written before the key existed means, since the reader's floor at the
/// live column count then recovers the same lower bound it always did.
///
/// The blueprint IDENTITY the cursor counts against is deliberately NOT
/// written beside it: a state staged from this blob has no established
/// identity, so the consumption site stamps whatever blueprint is in force and
/// keeps the cursor. Persisting the value would buy the same answer and add a
/// staleness class (a template edited between sessions) for nothing. See
/// StashedStrip::blueprintIdentity.
inline QLatin1String kBlueprintCursor()
{
    return QLatin1String("blueprintCursor");
}
/// Sanity ceiling for the restored cursor, the same shape and purpose as the
/// viewAnchor bound below: wide enough for any real session, narrow enough
/// that a hand-edited INT_MAX cannot overflow the arithmetic it feeds. NOT
/// kMaxTemplateEntries — the cursor counts every column the strip has ever
/// opened, not just the ones a blueprint described, so it legitimately runs
/// past the blueprint's length and the consumption site bounds the INDEX
/// separately.
constexpr int kMaxRestoredBlueprintCursor = 100000;
inline QLatin1String kUnclaimedSessions()
{
    return QLatin1String("unclaimedSessions");
}
/// Logins an entry may be staged without a single tile being claimed before it
/// is dropped. Small on purpose: the entry only survives at all because its app
/// might come back, and three cold starts is generous evidence that it will not.
constexpr int kMaxUnclaimedSessions = 3;
inline QLatin1String kTiles()
{
    return QLatin1String("tiles");
}
inline QLatin1String kDisplay()
{
    return QLatin1String("display");
}
inline QLatin1String kHeightOwner()
{
    return QLatin1String("heightOwner");
}
inline QLatin1String kActiveWindow()
{
    return QLatin1String("activeWindow");
}
inline QLatin1String kMaximizedToEdges()
{
    return QLatin1String("maximizedToEdges");
}
/// StashedColumn::arrivesAsMove. ADDITIVE on kAxis's terms and written only
/// when set, so an older blob and a column of the context's own strip both
/// read false.
inline QLatin1String kArrivesAsMove()
{
    return QLatin1String("arrivesAsMove");
}
inline QLatin1String kLink()
{
    return QLatin1String("link");
}
inline QLatin1String kWindowId()
{
    return QLatin1String("windowId");
}
inline QLatin1String kMinimized()
{
    return QLatin1String("minimized");
}
inline QLatin1String kWindowedFullscreen()
{
    return QLatin1String("windowedFullscreen");
}
inline QLatin1String kKind()
{
    return QLatin1String("kind");
}
inline QLatin1String kProportion()
{
    return QLatin1String("proportion");
}
inline QLatin1String kWeight()
{
    return QLatin1String("weight");
}
inline QLatin1String kFixedPx()
{
    return QLatin1String("fixedPx");
}
inline QLatin1String kPresetFraction()
{
    return QLatin1String("presetFraction");
}
inline QLatin1String kWidth()
{
    return QLatin1String("width");
}
inline QLatin1String kHeight()
{
    return QLatin1String("height");
}

QJsonObject widthToJson(const ColumnWidth& w)
{
    QJsonObject obj;
    obj.insert(kKind(), static_cast<int>(w.kind));
    obj.insert(kProportion(), w.proportion);
    obj.insert(kFixedPx(), w.fixedPx);
    obj.insert(kPresetFraction(), w.presetFraction);
    return obj;
}

ColumnWidth widthFromJson(const QJsonObject& obj)
{
    // Persisted config is user-writable, so this is a system boundary: every
    // numeric field is bounded to the range its producers already enforce
    // (refreshConfigFromSettings, the open-rule override and
    // effectiveDefaultColumnWidth all clamp proportion to [0.05, 1.0]).
    // Unbounded, a hand-edited or corrupt value reaches proportionalPx, where
    // qRound() of a huge double to int is undefined, and a zero or negative
    // proportion pins the column at 1px for the rest of the session.
    ColumnWidth w;
    const int kind = obj.value(kKind()).toInt(static_cast<int>(ColumnWidth::Proportion));
    w.kind = (kind == ColumnWidth::Fixed || kind == ColumnWidth::Preset) ? static_cast<ColumnWidth::Kind>(kind)
                                                                         : ColumnWidth::Proportion;
    w.proportion = qBound<qreal>(MinColumnWidthFraction, obj.value(kProportion()).toDouble(0.5), 1.0);
    // Bounded above like every other Fixed producer (kMaxFixedExtentPx);
    // relayout clamps to the work area anyway, so this is a belt.
    w.fixedPx = qBound(0, obj.value(kFixedPx()).toInt(0), static_cast<int>(kMaxFixedExtentPx));
    w.presetFraction = qBound<qreal>(MinColumnWidthFraction, obj.value(kPresetFraction()).toDouble(0.5), 1.0);
    return w;
}

QJsonObject heightToJson(const WindowHeight& h)
{
    QJsonObject obj;
    obj.insert(kKind(), static_cast<int>(h.kind));
    obj.insert(kWeight(), h.weight);
    obj.insert(kFixedPx(), h.fixedPx);
    obj.insert(kPresetFraction(), h.presetFraction);
    return obj;
}

WindowHeight heightFromJson(const QJsonObject& obj)
{
    WindowHeight h;
    const int kind = obj.value(kKind()).toInt(static_cast<int>(WindowHeight::Auto));
    h.kind = (kind == WindowHeight::Fixed || kind == WindowHeight::Preset) ? static_cast<WindowHeight::Kind>(kind)
                                                                           : WindowHeight::Auto;
    // Same boundary hardening as widthFromJson: a non-positive weight would
    // divide the auto-height share by zero-or-negative, and a negative
    // fixedPx is out of range.
    h.weight = qBound<qreal>(0.01, obj.value(kWeight()).toDouble(1.0), 100.0);
    h.fixedPx = qBound(0, obj.value(kFixedPx()).toInt(0), static_cast<int>(kMaxFixedExtentPx));
    h.presetFraction = qBound<qreal>(MinWindowHeightFraction, obj.value(kPresetFraction()).toDouble(0.5), 1.0);
    return h;
}

QString keyToString(const PhosphorEngine::PlacementStateKey& key)
{
    return key.screenId + QLatin1Char('|') + QString::number(key.desktop) + QLatin1Char('|') + key.activity;
}

// Right-anchored parse: activity is the last '|' segment, desktop the one
// before it, the rest is the screen id (screen ids never contain '|', but
// anchoring from the right keeps this true even if one ever did). The
// ACTIVITY segment shares the assumption from the other side: an activity id
// containing '|' would shift the desktop segment and fail the numeric
// parse, dropping that key's stash. KDE activity ids are UUIDs, so none
// carries one in practice; if that ever changes the parse must left-anchor
// (screen, then desktop, then activity = remainder) instead.
bool keyFromString(const QString& s, PhosphorEngine::PlacementStateKey* out)
{
    const int actSep = s.lastIndexOf(QLatin1Char('|'));
    if (actSep < 0) {
        return false;
    }
    const int deskSep = s.lastIndexOf(QLatin1Char('|'), actSep - 1);
    if (deskSep < 0) {
        return false;
    }
    bool ok = false;
    const int desktop = s.mid(deskSep + 1, actSep - deskSep - 1).toInt(&ok);
    // Persisted config is user-writable, so this is a system boundary and the
    // desktop is bounded like every other numeric read in this file. Virtual
    // desktops are 1-based (0 means "unset" in the context tracker); a
    // negative one names a key nothing can ever resolve to, so the entry
    // would sit in the stash forever.
    if (!ok || desktop < 0 || s.left(deskSep).isEmpty()) {
        return false;
    }
    out->screenId = s.left(deskSep);
    out->desktop = desktop;
    out->activity = s.mid(actSep + 1);
    return true;
}

} // namespace

QJsonObject ScrollEngine::serializeStripState() const
{
    QJsonObject out;
    const auto stashToJson = [this](const PhosphorEngine::PlacementStateKey& key, const StashedStrip& stash) {
        QJsonArray columns;
        for (const StashedColumn& col : stash.columns) {
            QJsonArray tiles;
            for (const StashedTile& tile : col.tiles) {
                QJsonObject t;
                t.insert(kWindowId(), tile.windowId);
                t.insert(kHeight(), heightToJson(tile.height));
                t.insert(kMinimized(), tile.minimized);
                t.insert(kWindowedFullscreen(), tile.windowedFullscreen);
                // PER-TILE lease. A tile still flagged staged-from-persistence
                // has not been claimed this session, so it ages by one; a
                // claimed tile (flag cleared, count zeroed) and a fresh
                // mode-exit stash both write 0. Per tile so a returning
                // co-tenant app cannot keep a dead sibling's tile alive.
                // The park owes this tile to a live window, so it does not age.
                const bool isOwed = m_evacueePark
                    && (m_evacueePark->owesUnder(key, tile.windowId)
                        || m_evacueePark->grants.value(key).contains(tile.windowId));
                t.insert(kUnclaimedSessions(), tile.stagedFromPersistence && !isOwed ? tile.unclaimedSessions + 1 : 0);
                tiles.append(t);
            }
            QJsonObject c;
            c.insert(kTiles(), tiles);
            c.insert(kWidth(), widthToJson(col.width));
            c.insert(kDisplay(), static_cast<int>(col.display));
            // Which tab owns a tabbed column's cross extent. Persisted because
            // it is no longer inferable: the non-owning tabs keep their own
            // heights, so a restore that fell back to "the first non-Auto tab"
            // would hand the column to a different tab than the one that had
            // it. An absent key (a blob written before this field) still takes
            // that fallback, which is what it always did.
            c.insert(kHeightOwner(), col.heightOwnerId);
            c.insert(kActiveWindow(), col.activeWindowId);
            // Written only when set: the absent-key fallback below reads
            // false, so an older blob and an unflagged column encode the
            // same way.
            if (col.maximizedToEdges) {
                c.insert(kMaximizedToEdges(), true);
            }
            if (col.arrivesAsMove) {
                c.insert(kArrivesAsMove(), true);
            }
            if (col.linkId > 0) {
                c.insert(kLink(), col.linkId);
            }
            columns.append(c);
        }
        QJsonObject obj;
        obj.insert(kColumns(), columns);
        obj.insert(kFocused(), stash.focusedWindowId);
        // The pair rides only with a view to carry: a pan latch with no
        // anchor behind it means nothing (StashedStrip::viewCarried).
        if (stash.viewCarried) {
            obj.insert(kViewAnchor(), stash.viewAnchor);
            obj.insert(kViewDetached(), stash.viewDetached);
        }
        obj.insert(kAxis(), static_cast<int>(stash.axis));
        obj.insert(kBlueprintCursor(), stash.blueprintCursor);
        return obj;
    };
    // Every window id that is LIVE on some strip right now, with its screen. Writing the stash
    // first and the live strips second makes a live strip win its own KEY, but
    // a window that migrated screen or desktop after a mode exit is duplicated
    // across two DIFFERENT keys, which is not a collision and so is not
    // resolved by write order at all. restoreStripState stages both, so a stale
    // stash tile could restore the window to the slot of a screen that it left.
    // Dropping the stale copy at WRITE time removes the ambiguity entirely.
    // A window on several desktops has a column on each. The copy for another
    // desktop of the same screen is not stale while the window is on it.
    // One buildStashFromState walk per state: the snapshots feed both the
    // live-id sweep below and the output loop at the end.
    const auto& states = m_states.states();
    // The fallback axis for every screen with a state, resolved BEFORE the
    // walk below and handed in — the precondition buildStashFromState
    // documents. Its nullopt path resolves live through stripAxisForScreen,
    // which invokes the daemon-injected geometry and gap providers, and this
    // walk iterates the state map those providers must not be re-entered
    // during. setActiveScreens pre-resolves for exactly this reason.
    //
    // Two passes rather than one: the id collection touches nothing but the
    // keys, and only then does the resolve run, so no provider is called while
    // the map is being iterated. The resolve itself only LOOKS UP states (the
    // smart-gaps arm), which is safe. Per screen, not per state — the axis is
    // a screen-level verdict and several contexts share one.
    QSet<QString> screensWithState;
    for (auto it = states.cbegin(); it != states.cend(); ++it) {
        screensWithState.insert(it.key().screenId);
    }
    QHash<QString, PhosphorProtocol::ScrollAxis> fallbackAxisByScreen;
    fallbackAxisByScreen.reserve(screensWithState.size());
    for (const QString& screenId : std::as_const(screensWithState)) {
        fallbackAxisByScreen.insert(screenId, stripAxisForScreen(screenId).axis());
    }
    QHash<PhosphorEngine::PlacementStateKey, StashedStrip> liveStrips;
    liveStrips.reserve(states.size());
    QHash<QString, QString> liveWindowIds;
    for (auto it = states.cbegin(); it != states.cend(); ++it) {
        // Hold the iterator in a named local rather than binding the
        // reference straight off insert(...).value(): the returned iterator
        // is a temporary, and while the value it names lives in the hash (so
        // the reference is sound), the compiler cannot prove that and warns.
        // Every screen holding a state was resolved above, so the lookup
        // always hits; the default is unreachable and named only because
        // QHash::value demands one.
        const PhosphorProtocol::ScrollAxis fallbackAxis =
            fallbackAxisByScreen.value(it.key().screenId, PhosphorProtocol::ScrollAxis::Horizontal);
        const auto inserted = liveStrips.insert(it.key(), buildStashFromState(it.value(), fallbackAxis));
        const StashedStrip& live = inserted.value();
        for (const StashedColumn& col : live.columns) {
            for (const StashedTile& tile : col.tiles) {
                liveWindowIds.insert(tile.windowId, it.key().screenId);
            }
        }
        // FLOATING windows are live too, but buildStashFromState walks only
        // strip columns: without this a window stashed on mode exit that came
        // back FLOATING kept its stale stash tile alive across saves, and the
        // cross-session claim could hand that dead slot to an unrelated
        // same-app window at the next login.
        const QStringList floating = it.value()->floatingWindows();
        for (const QString& windowId : floating) {
            liveWindowIds.insert(windowId, it.key().screenId);
        }
    }
    // Reverse-map residue too: a window tracked in neither the strip nor
    // the floating set (the state the drag/float heal arms exist to repair)
    // is still LIVE, and a save landing while one exists would let a stale
    // stash tile naming it survive the prune and be handed to a
    // cross-session claim — the same hazard the two structural walks above
    // guard against.
    // One entry per window however many states hold it.
    for (const QString& trackedId : m_states.trackedWindowIds()) {
        if (!liveWindowIds.contains(trackedId)) {
            liveWindowIds.insert(trackedId, m_states.membershipsForWindow(trackedId).value(0).screenId);
        }
    }
    // A drag-insert preview's dragged window is DETACHED — in no strip and
    // in no stash — but it is emphatically live, and without this a save
    // landing mid-hold lets a stale stash tile naming it win the write and
    // hand its slot to a cross-session claim. (Its own slot is still absent
    // from this save; a drop that never lands because the session ends
    // mid-drag is inherently unrecoverable aim.)
    if (m_dragInsertPreview && !liveWindowIds.contains(m_dragInsertPreview->windowId)) {
        liveWindowIds.insert(m_dragInsertPreview->windowId, QString());
    }
    // Stash entries first (mode-round-trip structure not yet re-adopted),
    // live strips second so a live strip also wins its own key.
    //
    // The live sweep above only resolves stash-vs-LIVE. Two STASH entries can
    // name the same window as well — a window that left mode A on one screen
    // and later left mode A on another — and restoreStripState stages both. So
    // the stashes are walked NEWEST FIRST and a window is written at most once:
    // the entry that saw it last is the one whose structure it belongs to.
    // Here too, a window has one column for each desktop of the screen that
    // it is on. A window that is not back yet has no known desktops, so all
    // its columns on the screen stay.
    QList<PhosphorEngine::PlacementStateKey> stashKeys = m_stripStash.keys();
    std::sort(stashKeys.begin(), stashKeys.end(),
              [this](const PhosphorEngine::PlacementStateKey& a, const PhosphorEngine::PlacementStateKey& b) {
                  const quint64 seqA = m_stripStash.value(a).sequence;
                  const quint64 seqB = m_stripStash.value(b).sequence;
                  if (seqA != seqB) {
                      return seqA > seqB;
                  }
                  // Persisted entries all carry stamp 0 — break the tie by key
                  // so the written order is deterministic across runs.
                  return keyToString(a) < keyToString(b);
              });
    QHash<QString, QString> writtenWindowIds;
    const auto isLiveElsewhere = [&](const QString& windowId, const PhosphorEngine::PlacementStateKey& key) {
        const auto seen = liveWindowIds.constFind(windowId);
        if (seen == liveWindowIds.cend()) {
            return false;
        }
        // A key from before the activity was known is that of the same place.
        const bool isHere = std::ranges::any_of(m_states.membershipsForWindow(windowId), [&key](const auto& held) {
            return held.desktop == key.desktop
                && (held.activity == key.activity || held.activity.isEmpty() || key.activity.isEmpty());
        });
        return *seen != key.screenId || isHere || !reportedSpan(windowId).coversKey(key);
    };
    const auto isWrittenElsewhere = [&](const QString& windowId, const PhosphorEngine::PlacementStateKey& key) {
        const auto written = writtenWindowIds.constFind(windowId);
        if (written == writtenWindowIds.cend()) {
            return false;
        }
        const PhosphorEngine::DesktopSpan span = reportedSpan(windowId);
        return *written != key.screenId || (span.known && !span.coversKey(key));
    };
    // Staged rather than written straight to `out`: a key can hold BOTH an
    // unconsumed stash and a live strip. Three windows leave scrolling and are
    // stashed at K, two of them re-announce, restoreFromStripStash holds the
    // entry back waiting on the third, and now K has a two-window live strip
    // beside a three-tile stash. The prune above drops the two live tiles, so
    // the stash still carries the third — and the live loop below inserts at
    // the same key, which in a QJsonObject REPLACES rather than merges. That
    // window's structure would vanish from the save entirely. So the surviving
    // stash columns are folded into the live entry instead.
    QHash<PhosphorEngine::PlacementStateKey, StashedStrip> prunedStashes;
    for (const PhosphorEngine::PlacementStateKey& key : std::as_const(stashKeys)) {
        StashedStrip pruned = m_stripStash.value(key);
        // A strip that waits for its output keeps the tiles that it still owes. Their windows are live on another
        // output, so the filters below do not count for it.
        if (isEvacueeParkedKey(key)) {
            const QSet<QString> consumed = m_stripStashConsumed.value(key);
            for (StashedColumn& column : pruned.columns) {
                column.tiles.removeIf([&consumed](const StashedTile& tile) {
                    return consumed.contains(tile.windowId);
                });
            }
            pruned.columns.removeIf([](const StashedColumn& column) {
                return column.tiles.isEmpty();
            });
            if (!pruned.isEmpty()) {
                prunedStashes.insert(key, pruned);
            }
            continue;
        }
        for (auto colIt = pruned.columns.begin(); colIt != pruned.columns.end();) {
            colIt->tiles.removeIf([&](const StashedTile& tile) {
                return isLiveElsewhere(tile.windowId, key) || isWrittenElsewhere(tile.windowId, key);
            });
            colIt = colIt->tiles.isEmpty() ? pruned.columns.erase(colIt) : std::next(colIt);
        }
        if (pruned.isEmpty()) {
            continue;
        }
        for (const StashedColumn& col : std::as_const(pruned.columns)) {
            for (const StashedTile& tile : col.tiles) {
                writtenWindowIds.insert(tile.windowId, key.screenId);
            }
        }
        prunedStashes.insert(key, pruned);
    }
    for (auto it = liveStrips.cbegin(); it != liveStrips.cend(); ++it) {
        StashedStrip merged = it.value();
        // The live columns are the strip as it stands, and the stash holds
        // only windows that have not come back to it. focusedWindowId,
        // the viewAnchor/viewDetached pair and the captured axis stay the LIVE
        // ones for the same reason.
        const StashedStrip stash = prunedStashes.take(it.key());
        // They go where a second stash of the strip would put them.
        if (!stash.columns.isEmpty()) {
            QSet<QString> gone;
            const QVector<StashedColumn> older = m_stripStash.value(it.key()).columns;
            for (const StashedColumn& column : older) {
                for (const StashedTile& tile : column.tiles) {
                    if (!stash.holdsTile(tile.windowId)) {
                        gone.insert(tile.windowId);
                    }
                }
            }
            foldWaitingColumns(merged, older, gone);
        }
        // The blueprint cursor is the one field where the STASH can outrank
        // the live strip: it counts entries this context spent, and the stash
        // side holds the windows that have not come back yet, so its count can
        // be the higher of the two. Raised, never replaced — the same qMax the
        // arrival-time restore applies, for the same reason.
        merged.blueprintCursor = qMax(merged.blueprintCursor, stash.blueprintCursor);
        // Structure-less entries are not written. A context whose windows are
        // all floated has a cursor and no columns, and the reader drops a
        // column-less entry anyway; carrying one through the blob would add a
        // row per such context for a value the in-session stash already
        // preserves across the round trip that actually loses it (mode exit).
        // So a cursor survives a RESTART only alongside structure.
        if (!merged.isEmpty()) {
            out.insert(keyToString(it.key()), stashToJson(it.key(), merged));
        }
    }
    // Whatever was left keyed at a context with no live strip.
    for (auto it = prunedStashes.cbegin(); it != prunedStashes.cend(); ++it) {
        out.insert(keyToString(it.key()), stashToJson(it.key(), it.value()));
    }
    return out;
}

void ScrollEngine::restoreStripState(const QJsonObject& state)
{
    int restored = 0;
    for (auto it = state.constBegin(); it != state.constEnd(); ++it) {
        // Count cap (see enginelimits.h): the numerics below are all
        // bounded at this boundary; the counts must be too, or a corrupt
        // blob stages unbounded structure the per-open stash walk then
        // pays for until the entries age out.
        if (restored >= kMaxRestoredKeys) {
            qCWarning(lcScrollEngine) << "restoreStripState: key cap reached (" << kMaxRestoredKeys
                                      << ") — dropping remaining persisted keys";
            break;
        }
        PhosphorEngine::PlacementStateKey key;
        if (!keyFromString(it.key(), &key) || !it.value().isObject()) {
            continue;
        }
        // Additive and conservative: an existing stash entry is newer
        // in-session state, and a live populated strip means the context
        // already adopted its windows — re-staging stale structure over
        // either would re-position later unrelated opens.
        if (m_stripStash.contains(key)) {
            continue;
        }
        if (const ScrollState* live = m_states.stateForKey(key); live && live->windowCount() > 0) {
            continue;
        }
        const QJsonObject obj = it.value().toObject();
        StashedStrip stash;
        stash.focusedWindowId = obj.value(kFocused()).toString();
        // Same boundary hardening as widthFromJson. The anchor is deliberately
        // NOT clamped to the strip (restoreViewAnchor: centered anchors imply
        // out-of-range viewOffset by design), so the bound is only a sanity range
        // wide enough for any real strip — it stops a hand-edited INT_MIN/MAX
        // from overflowing the viewOffset arithmetic it later feeds.
        stash.viewCarried = obj.contains(kViewAnchor());
        if (stash.viewCarried) {
            stash.viewAnchor = qBound(-1000000, obj.value(kViewAnchor()).toInt(0), 1000000);
            stash.viewDetached = obj.value(kViewDetached()).toBool(false);
        }
        // Absent reads 0, which is what every pre-key blob means. Bounded for
        // the same boundary-hardening reason as the anchor: the cursor feeds
        // qMax against the live column count and then indexes a blueprint.
        stash.blueprintCursor = qBound(0, obj.value(kBlueprintCursor()).toInt(0), kMaxRestoredBlueprintCursor);
        // Absent reads Horizontal, and an out-of-range int degrades the same
        // way rather than inventing an axis.
        stash.axis = PhosphorProtocol::scrollAxisFromInt(obj.value(kAxis()).toInt(0));
        // A window has at most ONE tile in an entry. restoreFromStripStash
        // completes an entry when the count of distinct consumed ids reaches
        // its tile count, so a repeat makes that entry permanently
        // unconsumable (it is then re-consulted on every later open of the
        // context). A repeat in ANOTHER entry stays: a window on several
        // desktops has a column on each. A column on a screen, a desktop or
        // an activity that the window left goes when the window arrives (see
        // insertOpenedWindow).
        QSet<QString> stagedWindowIds;
        const QJsonArray columns = obj.value(kColumns()).toArray();
        for (const QJsonValue& colVal : columns) {
            if (stash.columns.size() >= kMaxRestoredColumnsPerKey) {
                qCWarning(lcScrollEngine) << "restoreStripState: column cap reached for" << it.key() << "("
                                          << kMaxRestoredColumnsPerKey << ") — dropping the rest";
                break;
            }
            if (!colVal.isObject()) {
                continue;
            }
            const QJsonObject colObj = colVal.toObject();
            StashedColumn col;
            col.width = widthFromJson(colObj.value(kWidth()).toObject());
            col.display = colObj.value(kDisplay()).toInt(0) == static_cast<int>(ColumnDisplay::Tabbed)
                ? ColumnDisplay::Tabbed
                : ColumnDisplay::Normal;
            // Not filtered against the surviving tiles the way activeWindowId
            // is below: the restore's re-assert already refuses an owner that
            // is not on the strip, and an unclaimed owner then leaves the
            // column on the deterministic scan — the same answer a blob
            // written before this key gets.
            col.heightOwnerId = colObj.value(kHeightOwner()).toString();
            // Additive key: an older blob reads false.
            col.maximizedToEdges = colObj.value(kMaximizedToEdges()).toBool(false);
            // Additive key: an older blob reads false.
            col.arrivesAsMove = colObj.value(kArrivesAsMove()).toBool(false);
            // Additive key: an older blob reads 0 (standalone).
            col.linkId = qMax(0, colObj.value(kLink()).toInt(0));
            const QJsonArray tiles = colObj.value(kTiles()).toArray();
            for (const QJsonValue& tileVal : tiles) {
                if (col.tiles.size() >= kMaxRestoredTilesPerColumn) {
                    qCWarning(lcScrollEngine) << "restoreStripState: tile cap reached in a column of" << it.key() << "("
                                              << kMaxRestoredTilesPerColumn << ") — dropping the rest";
                    break;
                }
                if (!tileVal.isObject()) {
                    continue;
                }
                const QJsonObject tileObj = tileVal.toObject();
                StashedTile tile;
                tile.windowId = tileObj.value(kWindowId()).toString();
                tile.height = heightFromJson(tileObj.value(kHeight()).toObject());
                tile.minimized = tileObj.value(kMinimized()).toBool(false);
                // Additive key: an older blob reads false (version-free
                // policy above).
                tile.windowedFullscreen = tileObj.value(kWindowedFullscreen()).toBool(false);
                // PER-TILE lease, bounded at the system boundary like every
                // other numeric in this file (persisted config is
                // user-writable). Absent key reads 0, so an older blob gets a
                // full fresh lease. A tile at the cap has gone that many
                // logins without any claim; its app is not coming back, and
                // the aliveness sweep can never reach it (pruneStaleWindows
                // fires once per session, at bring-up, while the entry is
                // still sweep-exempt), so dropping it here is what stops it
                // living forever and eventually handing an unrelated same-app
                // window a long-dead slot. Per tile so a returning co-tenant
                // in the same key cannot renew a dead sibling's lease.
                tile.unclaimedSessions = qBound(0, tileObj.value(kUnclaimedSessions()).toInt(0), kMaxUnclaimedSessions);
                if (tile.unclaimedSessions >= kMaxUnclaimedSessions) {
                    qCInfo(lcScrollEngine) << "restoreStripState: dropping stashed tile" << tile.windowId << "for"
                                           << it.key() << "after" << tile.unclaimedSessions << "sessions with no claim";
                    continue;
                }
                tile.stagedFromPersistence = true;
                if (!tile.windowId.isEmpty() && !stagedWindowIds.contains(tile.windowId)) {
                    stagedWindowIds.insert(tile.windowId);
                    col.tiles.append(tile);
                }
            }
            if (!col.tiles.isEmpty()) {
                // The column's active tile (a tabbed column's shown tab) can
                // be dropped above by the per-tile lease or the
                // duplicate filter. A dangling id would point the tab
                // re-assert at a window this key never stages, so clear it
                // and let the arrival order decide, as it did before.
                col.activeWindowId = colObj.value(kActiveWindow()).toString();
                bool activeStaged = false;
                for (const StashedTile& t : std::as_const(col.tiles)) {
                    activeStaged = activeStaged || t.windowId == col.activeWindowId;
                }
                if (!activeStaged) {
                    col.activeWindowId.clear();
                }
                stash.columns.append(col);
            }
        }
        if (stash.isEmpty()) {
            continue;
        }
        // Renumber and normalize restored column links: runs of 1 dissolve to 0,
        // and each contiguous run of >= 2 gets a compact sequential id.
        int nextLink = 1;
        int li = 0;
        const int ln = stash.columns.size();
        while (li < ln) {
            const int id = stash.columns.at(li).linkId;
            if (id <= 0) {
                stash.columns[li].linkId = 0;
                ++li;
                continue;
            }
            int lj = li + 1;
            while (lj < ln && stash.columns.at(lj).linkId == id) {
                ++lj;
            }
            const int assigned = (lj - li >= 2) ? nextLink++ : 0;
            for (int lk = li; lk < lj; ++lk) {
                stash.columns[lk].linkId = assigned;
            }
            li = lj;
        }
        // The focus is read from JSON before the tiles are filtered, and the
        // lease or the duplicate filter above can drop the very tile it names. A
        // stash whose focus belongs to no surviving tile never hands the focus
        // over on restore, so the round trip silently re-anchors on whichever
        // window arrives first — the regression the focus carry exists to fix.
        // Fall back to the first surviving tile rather than leaving it dangling.
        if (!stash.focusedWindowId.isEmpty()) {
            bool focusSurvives = false;
            for (const StashedColumn& col : std::as_const(stash.columns)) {
                for (const StashedTile& tile : col.tiles) {
                    if (tile.windowId == stash.focusedWindowId) {
                        focusSurvives = true;
                        break;
                    }
                }
                if (focusSurvives) {
                    break;
                }
            }
            if (!focusSurvives) {
                // Every surviving column has at least one tile (empty ones are
                // dropped above), and stash.isEmpty() was just checked.
                stash.focusedWindowId = stash.columns.first().tiles.first().windowId;
            }
        }
        // Recency stamp 0, NOT ++m_stashSequence: persisted entries must rank
        // below every in-session stash, and restoreStripState can run again
        // after in-session stashes exist (the persistence delegate calls it
        // from every loadState()). A counter stamp taken then would be HIGHER
        // than a genuinely newer mode-exit stash and win the newest-first
        // dedup of the save — the exact inversion the stamp exists to prevent.
        // serializeStripState treats equal stamps as key-ordered, which is
        // fine here: the write side already deduped windows across the screens
        // of one snapshot.
        stash.sequence = 0;
        // Open the fuzzy-claim grace: this staging is exactly the moment a
        // wave of re-announced session-restore windows follows (see the
        // member's contract).
        stash.fuzzyClaimWindow.start();
        m_stripStash.insert(key, stash);
        m_stripStashConsumed.remove(key);
        ++restored;
    }
    if (restored > 0) {
        qCInfo(lcScrollEngine) << "restoreStripState: staged" << restored << "strip snapshot(s) for arrival restore";
    }
}

QJsonObject ScrollEngine::ownWorkspaceHoldJson(const QString& rawWindowId) const
{
    const auto it =
        PhosphorEngine::findOwnWorkspaceHold(std::as_const(m_ownWorkspaceHolds), canonicalizeForLookup(rawWindowId));
    if (it == m_ownWorkspaceHolds.constEnd()) {
        return {};
    }
    QJsonObject obj;
    // The canonical id: the import runs at start, before the registry knows
    // the window and could canonicalize it.
    obj[QLatin1String("id")] = it.key();
    obj[QLatin1String("screen")] = it->origin.screenId;
    obj[QLatin1String("desktop")] = it->origin.desktop;
    obj[QLatin1String("activity")] = it->origin.activity;
    obj[QLatin1String("leftAnchor")] = it->leftAnchor;
    obj[QLatin1String("stackAnchor")] = it->stackAnchor;
    if (!it->linkLeftAnchor.isEmpty()) {
        obj[QLatin1String("linkLeftAnchor")] = it->linkLeftAnchor;
    }
    if (!it->linkRightAnchor.isEmpty()) {
        obj[QLatin1String("linkRightAnchor")] = it->linkRightAnchor;
    }
    obj[QLatin1String("tileIndex")] = it->tileIndex;
    obj[kWidth()] = widthToJson(it->width);
    obj[QLatin1String("display")] = static_cast<int>(it->display);
    obj[QLatin1String("maximizedToEdges")] = it->maximizedToEdges;
    return obj;
}

void ScrollEngine::restoreOwnWorkspaceHold(const QString& rawWindowId, const QJsonObject& hold)
{
    const QString screen = hold.value(QLatin1String("screen")).toString();
    const int desktop = hold.value(QLatin1String("desktop")).toInt(0);
    if (rawWindowId.isEmpty() || screen.isEmpty() || desktop <= 0) {
        return;
    }
    OwnWorkspaceHold restored;
    restored.origin =
        PhosphorEngine::PlacementStateKey{screen, desktop, hold.value(QLatin1String("activity")).toString()};
    restored.leftAnchor = hold.value(QLatin1String("leftAnchor")).toString();
    restored.stackAnchor = hold.value(QLatin1String("stackAnchor")).toString();
    restored.linkLeftAnchor = hold.value(QLatin1String("linkLeftAnchor")).toString();
    restored.linkRightAnchor = hold.value(QLatin1String("linkRightAnchor")).toString();
    restored.tileIndex = hold.value(QLatin1String("tileIndex")).toInt(-1);
    restored.width = widthFromJson(hold.value(kWidth()).toObject());
    const int display = hold.value(QLatin1String("display")).toInt(0);
    restored.display =
        display == static_cast<int>(ColumnDisplay::Tabbed) ? ColumnDisplay::Tabbed : ColumnDisplay::Normal;
    restored.maximizedToEdges = hold.value(QLatin1String("maximizedToEdges")).toBool(false);
    const QString id = hold.value(QLatin1String("id")).toString();
    m_ownWorkspaceHolds.insert(id.isEmpty() ? canonicalizeForLookup(rawWindowId) : id, restored);
}

} // namespace PhosphorScrollEngine
