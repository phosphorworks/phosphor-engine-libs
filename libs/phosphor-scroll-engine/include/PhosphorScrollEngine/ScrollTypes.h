// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorEngine/ScrollContractTypes.h>
#include <PhosphorScrollEngine/StripAxis.h>

#include <QList>
#include <QRect>
#include <QSize>
#include <QString>
#include <QVector>

#include <functional>
#include <optional>

namespace PhosphorScrollEngine {

namespace ScrollPerScreenKeys = PhosphorEngine::ScrollPerScreenKeys;
using PhosphorEngine::CenterFocusedColumn;
using PhosphorEngine::ColumnDisplay;
using PhosphorEngine::ColumnWidth;
using PhosphorEngine::DefaultHeightKind;
using PhosphorEngine::DefaultWidthKind;
using PhosphorEngine::isVerticalTabIndicator;
using PhosphorEngine::MinColumnWidthFraction;
using PhosphorEngine::MinWindowHeightFraction;
using PhosphorEngine::ScrollBlueprintProgress;
using PhosphorEngine::ScrollInsertPosition;
using PhosphorEngine::TabIndicatorParams;
using PhosphorEngine::TabIndicatorPosition;
using PhosphorEngine::WindowHeight;

/// Shared nearest-entry resolution for the fraction anchors above — the ONE
/// implementation behind preset resolution, cycling, and height-fraction
/// probes (it replaced three per-site variants).
///
/// An EMPTY list answers -1, not 0: every other answer is a valid index into
/// @p presets, and handing back an out-of-range 0 made the empty case look
/// like a hit that a caller would then use to subscript. Every in-tree caller
/// bails on an empty list before reaching here, so the guard is the belt for
/// the one that does not.
inline int nearestPresetIndex(const QList<qreal>& presets, qreal fraction)
{
    if (presets.isEmpty()) {
        return -1;
    }
    int best = 0;
    for (int i = 1; i < presets.size(); ++i) {
        if (qAbs(presets.at(i) - fraction) < qAbs(presets.at(best) - fraction)) {
            best = i;
        }
    }
    return best;
}

/// The nearest entry's VALUE. An empty list returns @p fallback, matching the
/// old presetAt clamp's 0.5 answer.
inline qreal nearestPresetValue(const QList<qreal>& presets, qreal fraction, qreal fallback = 0.5)
{
    return presets.isEmpty() ? fallback : presets.at(nearestPresetIndex(presets, fraction));
}

/// A proportion resolves against the work extent PLUS one gap so that
/// proportions summing to 1 tile edge-to-edge with the gaps between them
/// (0.5 + 0.5 across a 1000px area with a 10px gap → 495 + 10 + 495).
///
/// Lives here rather than in relayout's anonymous namespace because the
/// preset CYCLES have to resolve a vocabulary entry to the very pixels
/// relayout will lay it out at — a second copy of this rounding is exactly
/// the drift that makes a cycle press land one entry off.
inline int proportionalPx(qreal proportion, int workExtent, int gap)
{
    return qMax(1, qRound(proportion * (workExtent + gap)) - gap);
}

/// The vocabulary index a preset CYCLE press lands on, given what the target
/// currently measures on screen.
///
/// niri's rule (`Column::toggle_width` / `toggle_window_height`), ported: a
/// press moves the size the way the key says, so a forward press takes an
/// entry strictly WIDER/TALLER than the current extent and a backward press
/// one strictly smaller, wrapping at each end. The one-pixel allowance is
/// niri's too, for fractional-scale rounding. Which entry, and which end, are
/// resolved by EXTENT here (nearest on the pressed side; the vocabulary's own
/// smallest and largest for the wraps) rather than by position in the list,
/// which is the divergence the next two paragraphs are about.
///
/// Anchored on the resolved EXTENT rather than on a stored vocabulary index,
/// which is this engine's one deliberate divergence: a stored index lets a
/// short template vocabulary rewrite an anchor's original intent, so the
/// index was removed. For an ascending list (every shipped default, and
/// every list a user would plausibly type) the two rules agree entry for
/// entry — a list typed out of size order cycles in SIZE order here and in
/// TYPED order under niri.
///
/// Both the pick and the WRAP are by extent, not by position, and that is
/// what makes the SIZE-order claim above true. Order is NOT guaranteed: the
/// settings schema's canonicalProportionList deduplicates what a user types
/// but preserves their order, refreshConfigFromSettings' parser and the
/// per-screen override path neither sort nor deduplicate, and only the
/// template channel arrives sorted (phosphor-zones normalizePresetList). So a
/// list typed as e.g. 1/2, 1/3, 2/3 keeps its narrowest entry in the middle.
/// Wrapping to position 0 there would hand a forward press the MIDDLE entry
/// and leave the narrowest reachable only backwards.
///
/// @p resolve maps a vocabulary index to the pixel extent that entry would
/// render at. Returns -1 for an empty vocabulary.
template<typename Resolver>
int cyclePresetIndexByExtent(int count, int currentPx, int delta, Resolver resolve)
{
    if (count <= 0) {
        return -1;
    }
    const bool forward = delta >= 0;
    int best = -1; // nearest entry strictly on the pressed side
    int bestPx = 0; // its extent
    int wrap = -1; // the extreme entry the press wraps to
    int wrapPx = 0; // its extent
    for (int i = 0; i < count; ++i) {
        const int px = resolve(i);
        if (forward) {
            if (currentPx + 1 < px && (best < 0 || px < bestPx)) {
                best = i;
                bestPx = px;
            }
            if (wrap < 0 || px < wrapPx) {
                wrap = i;
                wrapPx = px;
            }
        } else {
            if (px + 1 < currentPx && (best < 0 || px > bestPx)) {
                best = i;
                bestPx = px;
            }
            if (wrap < 0 || px > wrapPx) {
                wrap = i;
                wrapPx = px;
            }
        }
    }
    return best >= 0 ? best : wrap;
}

/// One window in a column.
struct Tile
{
    QString windowId;
    WindowHeight height;
    /// The height this tile carried when toggleMaximizeActiveWindowHeight last
    /// maximized it, so the un-maximize press can put it back instead of
    /// falling to Auto. Empty means "not maximized by that verb", which is
    /// also the answer for a tile that reached full height by another route
    /// (an adjust clamped at the budget, a preset cycled to the top) — those
    /// still un-maximize to Auto, since there is no remembered height to
    /// restore and Auto is the height family's "the column decides".
    ///
    /// Held HERE rather than as a strip-level index the way the width axis
    /// holds m_preMaximizeColumnIdx: an index has to be re-clamped by every
    /// insert, removal, reorder, consume and expel (that bookkeeping is why
    /// this verb originally shipped without a slot at all), while a field on
    /// the tile travels with it through all of those for free, because every
    /// one of those paths moves the Tile struct whole.
    ///
    /// Set ONLY by that verb's maximize arm. What clears it again divides on
    /// who chose the height, not on whether the tile moved.
    ///
    /// A height the CALLER names settles it, even when the tile already held
    /// that value: setActiveWindowHeight and setWindowHeightIntent both clear
    /// above their equality bail, reconcileWindowSize clears before comparing
    /// the size a user's interactive resize settled on, resetToDefaults clears
    /// as it applies the layout's default, and equalize clears every tile in
    /// the column outright. In each of those someone asked for a specific
    /// height and got it, so there is no maximize left to undo.
    ///
    /// A height the VERB computes does not, unless the write lands. adjust,
    /// minimize and expand bail when the press would move no pixels, and the
    /// preset cycle bails when the entry it picked is the one the tile already
    /// holds; all four clear only past that bail. A refusal is not a
    /// countermand — a held-down key sitting at its limit must not erase the
    /// memory. Nor does dropping a column's maximize-to-edges override on its
    /// own: that press reports a change, but it has not settled a height. Because of that the
    /// standing slot is also what the toggle READS to decide the tile is
    /// maximized: it cannot go stale the way the height itself does when the
    /// budget moves under it. Deliberately
    /// NOT serialized and not carried across a re-insert (migration, unfloat,
    /// stash restore, drag commit, and the drag CANCEL too, whose Escape is an
    /// exact restore of the slot but rebuilds the tile), which is the same
    /// session-and-place scope the width axis's slot has — a window that comes
    /// back from one of those un-maximizes to Auto.
    std::optional<WindowHeight> preMaximizeHeight;
    /// Minimized tiles keep their slot/order but are excluded from layout;
    /// unminimize restores the window into the same slot.
    bool minimized = false;
    /// Windowed fullscreen (niri toggle-windowed-fullscreen): the client is
    /// told it is fullscreen while the tile keeps its normal column slot.
    /// Layout ignores this flag entirely — it only rides the apply payload so
    /// the compositor side can flip the client's fullscreen state.
    bool windowedFullscreen = false;
    /// The window's minimum FRAME size (0 = unconstrained): the minimum its
    /// client declares, converted by the compositor to the frame size it
    /// implies on each declaring axis (decorations included), so it compares
    /// directly with the frame rects this engine commits. Stored PHYSICALLY as
    /// the compositor reports it. Relayout clamps the resolved rect to it; a
    /// window that cannot honor its slot at all is the engine's cue to float
    /// it instead.
    ///
    /// Layout wants this by ROLE, so read it through minMain/minCross rather
    /// than naming a field: on a vertical strip a window's minimum WIDTH is
    /// what constrains the tile ACROSS the strip, and its minimum HEIGHT is
    /// what constrains the column ALONG it. Picking by name silently applies
    /// each constraint to the wrong axis.
    int minWidth = 0;
    int minHeight = 0;

    /// The frame minimum along the strip (a column-width floor).
    int minMain(StripAxis axis) const
    {
        return axis.isHorizontal() ? minWidth : minHeight;
    }
    /// The frame minimum across the strip (a stacked-tile floor).
    int minCross(StripAxis axis) const
    {
        return axis.isHorizontal() ? minHeight : minWidth;
    }
};

/// One column: a stack of tiles ACROSS the strip (vertical on a horizontal
/// strip, horizontal on a vertical one).
struct Column
{
    QVector<Tile> tiles;
    int activeTileIdx = 0;
    ColumnWidth width;
    ColumnDisplay display = ColumnDisplay::Normal;
    /// Which tab's height intent decides a TABBED column's cross extent, by
    /// window id. Meaningless while the column is Normal, where every tile's
    /// own height governs its slice of the stack.
    ///
    /// A tabbed column shows one tab at a time, so its extent cannot be "the
    /// shown tab's height" — that would resize the column on every tab switch
    /// and break the compositor's cross-fade, which is built on the arriving
    /// tab occupying the rect the outgoing one vacated. One tab therefore owns
    /// the extent for as long as the column is tabbed.
    ///
    /// Held as an ID rather than an index because tiles are inserted, removed
    /// and reordered underneath it (an index would need re-clamping at every
    /// one of those sites, which is precisely the bookkeeping that rots), and
    /// because an id that no longer names a live tile is self-describing: the
    /// resolver falls back rather than pointing at whatever moved into the
    /// slot. Empty means "no tab has claimed it", which resolves to the
    /// deterministic scan tabbedColumnCrossPx documents.
    ///
    /// This is the ONE place the ownership lives. It used to be inferred —
    /// every height writer rewrote its siblings to Auto so a scan for the
    /// first non-Auto tab would find the right one. That destroyed the
    /// siblings' intents irrecoverably on a tab toggle, and it could not be
    /// maintained at all while the column was Normal, so a Normal column with
    /// several sized tiles handed its extent to whichever tile sat first in
    /// the stack the moment it was tabbed.
    QString heightOwnerId;
    /// Maximize-to-edges (niri parity): the column takes the RAW work area
    /// (ScrollLayoutParams::rawWorkArea) on BOTH axes, with inner gaps
    /// suppressed between its stacked tiles. Declared state, never inferred
    /// from rendered rects — the width intent below stays untouched while the
    /// flag holds, so clearing it is a plain "stop overriding". The user-facing
    /// width and height sizing verbs clear it (the width toggles and presets,
    /// expand, equalize, minimize-width, the interactive resize reconcile, and
    /// the height verbs when they actually change a height or move a tabbed
    /// column's extent owner); display (tab/stack) toggles do not, and neither
    /// do the restore paths that re-state a remembered height intent through
    /// setWindowHeightIntent. resetToDefaults is the deliberate split: it
    /// clears the flag when a default width is supplied and keeps it when the
    /// context's width default is "the client decides". This is the one state
    /// the effect mirrors onto KWin's maximize
    /// bit; toggleMaximizeColumn is a pure width verb with no mirror.
    bool maximizedToEdges = false;
    /// Non-zero linked-column group id within this strip, or 0 when standalone.
    /// A group is a maximal contiguous run of at least two columns sharing the
    /// same non-zero id. Maintained by ScrollStrip::normalizeLinks().
    int linkId = 0;

    bool isEmpty() const
    {
        return tiles.isEmpty();
    }
    /// The tile whose height decides this column's cross extent while tabbed,
    /// or nullptr when no live non-minimized tab owns it. Minimized tabs are
    /// refused: they are dropped from the layout entirely, so a height they
    /// carry must not size a column they do not appear in.
    const Tile* heightOwner() const
    {
        if (heightOwnerId.isEmpty()) {
            return nullptr;
        }
        for (const Tile& tile : tiles) {
            if (tile.windowId == heightOwnerId) {
                return tile.minimized ? nullptr : &tile;
            }
        }
        return nullptr;
    }
    /// How many tiles are laid out, i.e. every tile that is not minimized.
    ///
    /// The tab indicator's reserved thickness scales with this (one segment per
    /// visible tab), and the relayout's own visible-tile walk shares the
    /// definition, so it lives beside isFullyMinimized rather than being
    /// re-counted at each site — the two answers must agree, and a count that
    /// drifted from the minimized predicate would size the reservation for
    /// tabs the column does not draw.
    int visibleTileCount() const
    {
        int visible = 0;
        for (const Tile& t : tiles) {
            if (!t.minimized) {
                ++visible;
            }
        }
        return visible;
    }
    /// True when every tile is minimized — the column occupies no strip MAIN
    /// extent.
    bool isFullyMinimized() const
    {
        for (const Tile& t : tiles) {
            if (!t.minimized) {
                return false;
            }
        }
        return !tiles.isEmpty();
    }
    /// The window of the active tile, as the strip shows it. A minimized
    /// active tile is not shown. Relayout's tabbed branch then shows the first
    /// tile that is not minimized, so this names that tile. Empty when the
    /// index is out of range or every tile is minimized.
    QString shownActiveWindowId() const
    {
        if (activeTileIdx < 0 || activeTileIdx >= tiles.size()) {
            return QString();
        }
        if (!tiles.at(activeTileIdx).minimized) {
            return tiles.at(activeTileIdx).windowId;
        }
        for (const Tile& t : tiles) {
            if (!t.minimized) {
                return t.windowId;
            }
        }
        return QString();
    }
    int indexOfWindow(const QString& windowId) const
    {
        for (int i = 0; i < tiles.size(); ++i) {
            if (tiles.at(i).windowId == windowId) {
                return i;
            }
        }
        return -1;
    }
    /// Surviving sibling to anchor a stack re-insert on: the nearest tile
    /// above @p tileIdx with a non-empty id, else the nearest below, else
    /// empty. Shared by the float capture, the minimize round trip and the
    /// drag-preview slot capture, which must agree on the anchor choice.
    QString anchorSiblingFor(int tileIdx) const
    {
        QString anchor;
        for (int i = tileIdx - 1; i >= 0 && anchor.isEmpty(); --i) {
            anchor = tiles.at(i).windowId;
        }
        for (int i = tileIdx + 1; i < tiles.size() && anchor.isEmpty(); ++i) {
            anchor = tiles.at(i).windowId;
        }
        return anchor;
    }
};

/// Inputs a relayout resolves pixel rects against. The work area is the
/// screen's available geometry already shrunk by the outer gaps; @c gap is the
/// inner gap between columns and between tiles in a column.
struct ScrollLayoutParams
{
    QRect workArea;
    /// The screen's available geometry BEFORE the outer-gap shrink and the
    /// smart-gaps zeroing — still strut-adjusted, so panels stay respected.
    /// Only a maximized-to-edges column resolves against it; everything else
    /// reads workArea. Clamped to null exactly like workArea when the screen
    /// is unknown or removed, so the degenerate-area bails cover both.
    QRect rawWorkArea;
    int gap = 0;
    /// Which way this screen's strip runs. Resolved per screen in
    /// layoutParamsForScreen, so a portrait and a landscape monitor in one
    /// session hold different axes at the same time. A resolved axis is never
    /// an INPUT to a new layout: resolve it per screen, per pass, from the
    /// tri-state setting and the live work area, so a rotation or a monitor
    /// swap cannot hand one screen the other's verdict.
    ///
    /// RECORDING the axis a past pass resolved is a different thing, and
    /// deliberate. ScrollState stamps both `lastAppliedAxis` (part of the
    /// view-delta baseline, which is meaningless without knowing which axis
    /// the offset was measured along) and `resolvedAxis` (what the flip sweep
    /// compares against). Those are history, not inputs, and must not be
    /// deleted in the name of the rule above.
    ///
    /// Defaulted to Horizontal so every existing construction, the test
    /// fixtures included, keeps the historical layout with no edit.
    StripAxis axis = StripAxis::horizontal();
    /// Preset proportion lists (the niri 1/3, 1/2, 2/3 plus 3/4 and full). Never empty —
    /// resolvers snap a Preset fraction anchor to the nearest entry.
    /// KEEP IN SYNC with FOUR other copies, not one:
    ///   1. ScrollEngine::m_presetColumnWidths / m_presetWindowHeights, the
    ///      member seeds these mirror (ScrollEngine.h);
    ///   2. ScrollEngine::refreshConfigFromSettings' fallback list
    ///      (engine_core.cpp), the empty-config fallback;
    ///   3. ConfigDefaults' "0.333,0.5,0.667,0.75,1" strings
    ///      (configdefaults_scrolling.h) — the one a CONFIGURED user actually
    ///      gets, and the only one expressed in decimal rather than as
    ///      thirds, so it is already very slightly different by construction;
    ///   4. EditorController::createNewScrollingTemplate's seed for a brand-new
    ///      template (src/editor/controller/scrollingtemplate.cpp). A template's
    ///      list REPLACES this one wholesale on the screens it covers, so a
    ///      stale seed there narrows the cycle rather than diverging quietly.
    /// The ops-suite assertion that pins THIS copy is the 800 one in
    /// reconcileLoneTileRecordsHeightIntent (test_scrollstrip_ops.cpp): a
    /// forward press from 720px only reaches the full-height entry if this list
    /// carries it. The neighboring literal-260 assertion is the wrap-to-
    /// shortest answer and stays green under any vocabulary that starts at 1/3,
    /// so it pins nothing here. A change to any of the other four copies still
    /// leaves the suite green while the running engine shifts.
    QList<qreal> presetColumnWidths{1.0 / 3.0, 0.5, 2.0 / 3.0, 0.75, 1.0};
    QList<qreal> presetWindowHeights{1.0 / 3.0, 0.5, 2.0 / 3.0, 0.75, 1.0};
    CenterFocusedColumn centerFocusedColumn = CenterFocusedColumn::Never;
    bool alwaysCenterSingleColumn = false;
    /// Whether the strip's layout math honors windows' minimum frame sizes (the
    /// column MAIN floor, the tile CROSS floor and its rebalance, and the
    /// interactive-resize floor), and with them the extents a client's own
    /// commits hold its column and its tile to (committedFloor and
    /// committedCrossFloor below) and the peek floor that memory raises. Off,
    /// the resolved rects obey the user's intents and the compositor's own
    /// min-size enforcement decides what overhangs, and no committed extent is
    /// learned or read. The work-area-oversized float escape for a DECLARED
    /// minimum ignores this flag; the one for a committed extent cannot fire
    /// without it, since nothing is learned.
    bool respectMinimumSize = true;
    /// Whether a column whose visible tiles resolve to less than the column's
    /// own CROSS extent is centered on that axis instead of hugging the start
    /// edge. Off (the niri behavior) a solo window with an explicit
    /// Fixed/Preset height sits at the top of its column and the slack is
    /// left below it. A column that already fills the cross axis, the
    /// all-Auto case included, resolves identically either way.
    bool centerShortColumns = false;
    /// Whether main-axis straddlers keep their TRUE rect for the effect to
    /// crop (`true`) instead of being clamped at the screen edge. Resolved
    /// once in layoutParamsForScreen like every other per-screen bool, so
    /// the apply path does not fetch the override map a second time per
    /// batch for this one value.
    bool cropStraddlers = false;
    /// The context's default window height intent, seeded onto every
    /// fresh-created tile (restore paths overwrite it via
    /// setWindowHeightIntent). Default-constructed = Auto weight 1, the
    /// historical even split.
    WindowHeight defaultWindowHeight{};
    /// The context's default column width — the un-maximize fallback for a
    /// full-MAIN-extent column with no stored pre-maximize intent.
    ColumnWidth defaultColumnWidth = ColumnWidth::makeProportion(0.5);
    /// Geometry inputs for the tab indicator drawn beside a tabbed column.
    /// Default-constructed = the family's own defaults, so a caller that never
    /// sets it gets an indicator that reserves nothing.
    TabIndicatorParams tabIndicator{};
    /// Per window: the extent along the strip a client's own commits hold its
    /// column to (ScrollEngine::reportCommittedSize), read by the strip
    /// exactly like the tile's declared minimum along the strip and under the
    /// same respectMinimumSize gate. Answered as a size whose WIDTH is the
    /// floor along a horizontal strip and whose HEIGHT is the floor along a
    /// vertical one, so the strip takes axis.mainSize() of it and a floor
    /// learned on a strip running the other way never reads as its own. 0 on
    /// either axis is no floor. Empty (the default) is no floor for any
    /// window, which is what a strip laid out outside an engine gets; the
    /// engine sets it on every params it resolves, so the drag-insert probe
    /// and every verb read the same floors the apply does.
    std::function<QSize(const QString& windowId)> committedFloor;
    /// Per window: the share of its column ACROSS the strip a client's own
    /// commits hold its tile to (ScrollEngine::reportCommittedSize), read by
    /// the strip exactly like the tile's declared minimum across the strip,
    /// and only under respectMinimumSize. Already resolved for this params'
    /// axis, so a floor learned across a strip running the other way never
    /// reads here. 0 is no floor, and empty (the default) is no floor for any
    /// window, like committedFloor.
    std::function<int(const QString& windowId)> committedCrossFloor;
};

/// One tile's resolved output for a relayout pass.
struct ResolvedTile
{
    QString windowId;
    /// Absolute pixel rect in screen coordinates. Valid even for hidden
    /// tiles of a tabbed column (they share the active tile's rect) so a
    /// display toggle can animate from a sane origin; not valid for
    /// minimized tiles (those are omitted entirely).
    QRect rect;
    /// True for the non-active tiles of a tabbed column — visually
    /// suppressed, not clickable, represented by the tab strip.
    bool hidden = false;
    /// Copied from Tile::windowedFullscreen so the apply payload can carry
    /// it; never influences the resolved rect.
    bool windowedFullscreen = false;
};

/// One column's resolved output.
struct ResolvedColumn
{
    int columnIndex = -1;
    /// The column's bounding rect. This is the column's FULL extent, before
    /// any within-column indicator reservation — the tiles carry the reduced
    /// rects, and @c tabIndicatorRect carries what was reserved.
    ///
    /// On the CROSS axis this rect always spans the whole work area, even when
    /// centerShortColumns has centered the tiles WITHIN it, so a stack's tiles
    /// may not start where this rect starts. A tabbed column is the exception:
    /// its tiles ride this rect, so centering moves the rect itself. Read the
    /// tile rects, never this one, to ask where a column's windows sit on the
    /// cross axis.
    QRect rect;
    bool tabbed = false;
    /// Where the tab indicator is drawn, in the same absolute screen
    /// coordinates as @c rect. NULL (default-constructed) whenever no
    /// indicator resolves: a normal column, the indicator switched off, or a
    /// single-tab column under hideWhenSingleTab. Under placeWithinColumn this
    /// sits inside @c rect; otherwise it sits outside, which is exactly niri's
    /// "the indicator can overlay other windows or go off-screen".
    QRect tabIndicatorRect;
    /// Which edge @c tabIndicatorRect runs along, so a consumer can tell the
    /// indicator's long axis without re-deriving it from the rect's aspect (a
    /// one-tab indicator can be square).
    TabIndicatorPosition tabIndicatorPosition = TabIndicatorPosition::Left;
    /// True when the column's main extent came from its FLOOR rather than
    /// from its stored width intent — its tiles' declared minimum or committed
    /// floor (plus any main-axis indicator reservation) is at least as wide as
    /// the intent. A consumer inferring "this column is maximized" from
    /// @c rect must exclude these: a column whose floor already reaches the
    /// work area renders at full extent no matter what the user asks for.
    /// Nothing in this repository reads it (the apply pass publishes the
    /// declared @c maximizedToEdges instead); it stays for out-of-tree
    /// consumers of this installed struct.
    bool extentPinnedByMinimum = false;
    /// The column's declared maximize-to-edges state, copied through from
    /// Column::maximizedToEdges so the apply pass publishes the DECLARED
    /// state instead of measuring the rect (measuring is exactly what the
    /// extentPinnedByMinimum note above warns against).
    bool maximizedToEdges = false;
    /// Non-zero linked-column group id copied from Column::linkId, or 0 when
    /// standalone.
    int linkId = 0;
    QVector<ResolvedTile> tiles;
};

/// A full relayout pass over one strip.
struct ResolvedStrip
{
    QVector<ResolvedColumn> columns;
    /// The viewport's LEADING edge in strip coordinates — what the engine uses
    /// to decide which columns are visible vs parked off-screen.
    int viewOffset = 0;
    /// Total strip MAIN extent in pixels (all non-minimized columns + gaps).
    int stripExtent = 0;
};

/// Clear @p out and write pointers to the columns of @p resolved that intersect
/// @p workArea in strip order. Written pointers alias @p resolved and stay valid
/// only while @p resolved is alive and unmodified.
template<typename OutVec>
inline void visibleColumnsInto(const ResolvedStrip& resolved, const QRect& workArea, OutVec& out)
{
    out.clear();
    for (const ResolvedColumn& column : resolved.columns) {
        if (column.rect.intersects(workArea)) {
            out.append(&column);
        }
    }
}

/// The columns of @p resolved that intersect @p workArea, in strip order.
///
/// Single definition of "visible" on purpose. The drag-insert hit-test and
/// the edge auto-scroll's target writer both need it, and the auto-scroll's
/// owned target is only coherent with the hit-test while the two agree: if
/// one drifted, the owned target would name a column the hit-test does not
/// consider visible and the painted indicator would disagree with the drop.
/// The returned pointers alias @p resolved and are valid only as long as it is.
inline QVector<const ResolvedColumn*> visibleColumnsOf(const ResolvedStrip& resolved, const QRect& workArea)
{
    QVector<const ResolvedColumn*> visible;
    visibleColumnsInto(resolved, workArea, visible);
    return visible;
}

} // namespace PhosphorScrollEngine
