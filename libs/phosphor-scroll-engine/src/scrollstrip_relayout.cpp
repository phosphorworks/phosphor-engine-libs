// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorScrollEngine/ScrollStrip.h>

#include <PhosphorEngine/TouchpadGestures.h>

#include "scrollengine/scrollenginelogging.h"

#include <QVarLengthArray>
#include <QtGlobal>

#include <cmath>

namespace PhosphorScrollEngine {

namespace {

/// The work area measured along the strip, and across it. Every "how much
/// room is there" question in this file is one of these two, and naming them
/// keeps the anchor math readable once the physical axis stops being fixed.
int mainExtent(const ScrollLayoutParams& params)
{
    return params.axis.mainSize(params.workArea);
}

int crossExtent(const ScrollLayoutParams& params)
{
    return params.axis.crossSize(params.workArea);
}

/// The rect a maximized-to-edges column resolves against: the pre-gap work
/// area when the caller supplied one, else the gapped work area. The fallback
/// keeps every params construction that never sets rawWorkArea (tests, pure
/// verb math) meaning "fill the work area, gap-free" instead of collapsing to
/// the degenerate-area arms on a null rect.
QRect rawAreaFor(const ScrollLayoutParams& params)
{
    return params.rawWorkArea.isValid() ? params.rawWorkArea : params.workArea;
}

/// Where a column's content starts on the CROSS axis given the extent it
/// actually resolved to. With the center policy off, or with a column that
/// fills (or overflows) the cross extent, this is the area's start edge and
/// the layout is unchanged. With it on and slack left over, the content is
/// centered in that slack, which is what puts a half-height solo window in the
/// middle of the screen instead of against the top.
///
/// Takes the whole RECT rather than a start edge, so the low edge and the
/// extent it is centered within always come from the same place and cannot
/// disagree. That matters here beyond tidiness: a maximized-to-edges column
/// resolves against the RAW work area, which is wider than the gapped one, so
/// deriving the extent from params would center it in the wrong slack.
int crossStartFor(int contentCross, const ScrollLayoutParams& params, const QRect& areaRect)
{
    const int crossLow = params.axis.crossLow(areaRect);
    if (!params.centerShortColumns) {
        return crossLow;
    }
    return crossLow + qMax(0, params.axis.crossSize(areaRect) - contentCross) / 2;
}

/// Resolve per-tile cross extents for a non-tabbed column stack into @p heights.
/// Shared by relayoutInto() and windowTileCrossExtentPx() so both paths compute
/// identical pixel heights without duplicating distribution or min-size logic.
void solveStackHeights(const Column& col, const QVarLengthArray<int, 16>& visible, const QRect& colArea, int colGap,
                       bool toEdges, const ScrollLayoutParams& params, QVarLengthArray<int, 16>& heights,
                       int& outGapsTotal, int (*tileMinCrossFn)(const Tile&, const Column&, const ScrollLayoutParams&))
{
    const int n = static_cast<int>(visible.size());
    outGapsTotal = colGap * (n - 1);
    const int availH = qMax(n, params.axis.crossSize(colArea) - outGapsTotal);

    heights.resize(n);
    for (int vi = 0; vi < n; ++vi) {
        heights[vi] = 0;
    }
    qreal autoWeightTotal = 0;
    int fixedTotal = 0;
    for (int vi = 0; vi < n; ++vi) {
        const Tile& t = col.tiles.at(visible.at(vi));
        // Maximize-to-edges overrides Fixed and Preset intents and distributes all
        // tiles by weight while leaving stored intents untouched for restore.
        if (toEdges) {
            autoWeightTotal += qMax<qreal>(0.01, t.height.weight);
            continue;
        }
        switch (t.height.kind) {
        case WindowHeight::Fixed:
            heights[vi] = qBound(1, t.height.fixedPx, availH);
            fixedTotal += heights[vi];
            break;
        case WindowHeight::Preset:
            heights[vi] = qMin(availH,
                               proportionalPx(nearestPresetValue(params.presetWindowHeights, t.height.presetFraction),
                                              params.axis.crossSize(colArea), colGap));
            fixedTotal += heights[vi];
            break;
        case WindowHeight::Auto:
            autoWeightTotal += qMax<qreal>(0.01, t.height.weight);
            break;
        }
    }
    if (n == 1) {
        if (toEdges || col.tiles.at(visible.at(0)).height.kind == WindowHeight::Auto) {
            heights[0] = availH;
        }
    } else {
        // Reserve 1 px per Auto tile before scaling down overflowing Fixed and
        // Preset heights so Auto tiles keep their minimum floor.
        int autoCount = 0;
        for (int vi = 0; vi < n; ++vi) {
            if (col.tiles.at(visible.at(vi)).height.kind == WindowHeight::Auto) {
                ++autoCount;
            }
        }
        const int fixedBudget = qMax(0, availH - autoCount);
        if (fixedTotal > fixedBudget && fixedTotal > 0) {
            int scaledTotal = 0;
            for (int vi = 0; vi < n; ++vi) {
                if (heights[vi] > 0) {
                    heights[vi] =
                        qMax(1, static_cast<int>(static_cast<qint64>(heights[vi]) * fixedBudget / fixedTotal));
                    scaledTotal += heights[vi];
                }
            }
            fixedTotal = scaledTotal;
        }
        int autoAvail = qMax(0, availH - fixedTotal);
        qreal weightLeft = autoWeightTotal;
        for (int vi = 0; vi < n; ++vi) {
            const Tile& t = col.tiles.at(visible.at(vi));
            if (!toEdges && t.height.kind != WindowHeight::Auto) {
                continue;
            }
            const qreal w = qMax<qreal>(0.01, t.height.weight);
            const int h = (weightLeft > 0) ? qRound(autoAvail * (w / weightLeft)) : 0;
            heights[vi] = qMax(1, h);
            autoAvail -= heights[vi];
            weightLeft -= w;
        }
    }
    // Soft min-height clamp after distribution. If the clamp overflows availH,
    // shrink tiles with slack above their floor proportionally.
    if (params.respectMinimumSize) {
        QVarLengthArray<int, 8> floors(n);
        for (int vi = 0; vi < n; ++vi) {
            floors[vi] = tileMinCrossFn(col.tiles.at(visible.at(vi)), col, params);
        }
        for (int vi = 0; vi < n; ++vi) {
            const int floorPx = floors.at(vi);
            if (floorPx > 0 && heights[vi] < floorPx) {
                heights[vi] = qMin(floorPx, availH);
            }
        }
        if (n > 1) {
            int total = 0;
            for (int vi = 0; vi < n; ++vi) {
                total += heights[vi];
            }
            int excess = total - availH;
            while (excess > 0) {
                int slackTotal = 0;
                for (int vi = 0; vi < n; ++vi) {
                    slackTotal += qMax(0, heights[vi] - qMax(1, floors.at(vi)));
                }
                if (slackTotal <= 0) {
                    break;
                }
                for (int vi = 0; vi < n && excess > 0; ++vi) {
                    const int slack = qMax(0, heights[vi] - qMax(1, floors.at(vi)));
                    if (slack <= 0) {
                        continue;
                    }
                    const int cut =
                        qMin(slack, qMax(1, static_cast<int>(static_cast<qint64>(excess) * slack / slackTotal)));
                    heights[vi] -= cut;
                    excess -= cut;
                }
            }
        }
    }
}

} // namespace

int ScrollStrip::resolveColumnWidthPx(const ColumnWidth& width, const ScrollLayoutParams& params)
{
    const int workW = mainExtent(params);
    // Degenerate work area (unknown/removed screen, or outer gaps wider
    // than the screen): resolve every column to 1px instead of feeding a
    // negative bound into qBound below — its Q_ASSERT(!(max < min)) would
    // abort a debug daemon exactly during screen teardown, when
    // windowClosed/handoffRelease still build params for the dying screen.
    if (workW <= 0) {
        return 1;
    }
    switch (width.kind) {
    case ColumnWidth::Proportion:
        return qMin(workW, proportionalPx(width.proportion, workW, params.gap));
    case ColumnWidth::Fixed:
        return qBound(1, width.fixedPx, workW);
    case ColumnWidth::Preset:
        // Snap-at-resolve: the fraction anchor lands on the nearest entry of
        // the CURRENT vocabulary, so a template swap reflows preset columns
        // and clearing the template restores the anchor's original entry.
        return qMin(
            workW,
            proportionalPx(nearestPresetValue(params.presetColumnWidths, width.presetFraction), workW, params.gap));
    }
    return qMin(workW, proportionalPx(0.5, workW, params.gap));
}

int ScrollStrip::tabbedCrossReservationPx(const Column& c, const ScrollLayoutParams& params)
{
    if (c.display != ColumnDisplay::Tabbed) {
        return 0;
    }
    // The inverse of tabbedMainReservationPx's gate, and the same reasoning:
    // a Left/Right indicator is thick along x, which is the CROSS axis
    // exactly while the strip runs vertically.
    if (isVerticalTabIndicator(params.tabIndicator.position) == params.axis.isHorizontal()) {
        return 0;
    }
    return params.tabIndicator.reservedThickness(c.visibleTileCount());
}

int ScrollStrip::tabbedMainReservationPx(const Column& c, const ScrollLayoutParams& params)
{
    if (c.display != ColumnDisplay::Tabbed) {
        return 0;
    }
    // The gate is whether the indicator's THICKNESS eats the MAIN axis, which
    // is not the same question as whether it sits on a vertical screen edge:
    // the two coincide on a horizontal strip and invert on a vertical one
    // (columnMinExtentPx carries the full note). tabbedCrossReservationPx is
    // the inverse arm.
    if (isVerticalTabIndicator(params.tabIndicator.position) != params.axis.isHorizontal()) {
        return 0;
    }
    return params.tabIndicator.reservedThickness(c.visibleTileCount());
}

int ScrollStrip::committedMainFloorPx(const QString& windowId, const ScrollLayoutParams& params)
{
    // Gated here as well as at columnMinExtentPx's head, so a caller outside
    // that function cannot read a floor the setting has switched off.
    if (!params.respectMinimumSize || !params.committedFloor) {
        return 0;
    }
    return qMax(0, params.axis.mainSize(params.committedFloor(windowId)));
}

int ScrollStrip::tileMinCrossPx(const Tile& t, const Column& c, const ScrollLayoutParams& params)
{
    const int declared = t.minCross(params.axis);
    // The setting gate is here as well as at every caller, committedMainFloorPx's
    // reason: no caller can read a committed floor the setting has switched
    // off. A maximized-to-edges column declares its extent, so a committed
    // floor has nothing to hold there; its declared minimum still reads,
    // as it did before committed floors existed.
    if (!params.respectMinimumSize || !params.committedCrossFloor || c.maximizedToEdges) {
        return declared;
    }
    return qMax(declared, qMax(0, params.committedCrossFloor(t.windowId)));
}

int ScrollStrip::windowColumnMainExtentPx(const QString& windowId, const ScrollLayoutParams& params) const
{
    const int colIdx = columnOfWindow(windowId);
    return colIdx < 0 ? -1 : columnExtentPx(m_columns.at(colIdx), params);
}

int ScrollStrip::windowColumnMinExtentPx(const QString& windowId, const ScrollLayoutParams& params) const
{
    const int colIdx = columnOfWindow(windowId);
    return colIdx < 0 ? -1 : columnMinExtentPx(m_columns.at(colIdx), params);
}

int ScrollStrip::windowTileCrossExtentPx(const QString& windowId, const ScrollLayoutParams& params) const
{
    const int colIdx = columnOfWindow(windowId);
    if (colIdx < 0) {
        return -1;
    }
    const Column& col = m_columns.at(colIdx);
    const int colW = columnExtentPx(col, params);
    if (colW <= 0 || col.isEmpty()) {
        return -1;
    }

    QVarLengthArray<int, 16> visible;
    visible.reserve(col.tiles.size());
    int targetVisibleIdx = -1;
    for (int ti = 0; ti < col.tiles.size(); ++ti) {
        if (!col.tiles.at(ti).minimized) {
            if (col.tiles.at(ti).windowId == windowId) {
                targetVisibleIdx = static_cast<int>(visible.size());
            }
            visible.append(ti);
        }
    }
    if (targetVisibleIdx < 0) {
        return -1;
    }

    const QRect area = params.workArea;
    const StripAxis axis = params.axis;
    const bool toEdges = col.maximizedToEdges;
    const QRect colArea = toEdges ? rawAreaFor(params) : area;

    if (col.display == ColumnDisplay::Tabbed) {
        QRect colRect = axis.makeRect(axis.mainLow(colArea), axis.crossLow(colArea), colW, axis.crossSize(colArea));
        if (!toEdges) {
            const int tabbedCross = tabbedColumnCrossPx(col, params);
            colRect = axis.makeRect(axis.mainLow(colArea), crossStartFor(tabbedCross, params, area), colW, tabbedCross);
        }
        const QRect full = params.tabIndicator.contentRectFor(colRect, static_cast<int>(visible.size()));
        return axis.crossSize(full);
    }

    const int colGap = toEdges ? 0 : params.gap;
    QVarLengthArray<int, 16> heights;
    int gapsTotal = 0;
    solveStackHeights(col, visible, colArea, colGap, toEdges, params, heights, gapsTotal, &ScrollStrip::tileMinCrossPx);
    return heights[targetVisibleIdx];
}

int ScrollStrip::tileCrossCapacityPx(const QString& windowId, const ScrollLayoutParams& params) const
{
    const int colIdx = columnOfWindow(windowId);
    const int fullCross = crossExtent(params);
    if (colIdx < 0 || fullCross <= 0) {
        return -1;
    }
    const Column& c = m_columns.at(colIdx);
    int visibleTiles = 0;
    int siblingFloors = 0;
    bool held = false;
    for (const Tile& tile : c.tiles) {
        if (tile.minimized) {
            continue;
        }
        ++visibleTiles;
        if (tile.windowId == windowId) {
            held = true;
        } else {
            siblingFloors += qMax(1, params.respectMinimumSize ? tileMinCrossPx(tile, c, params) : 0);
        }
    }
    if (!held) {
        return -1;
    }
    // Every tab is committed at the one content rect, so no sibling takes
    // anything from it; tabbedColumnCrossPx caps the column at the work area,
    // and the tab gets that less the indicator's reservation across.
    if (c.display == ColumnDisplay::Tabbed) {
        return qMax(1, fullCross - tabbedCrossReservationPx(c, params));
    }
    // relayout's availH for this column (the gaps BETWEEN the visible tiles
    // come out of the budget), less what the siblings' own floors keep: the
    // relayout's rebalance never shrinks a tile below its floor, nor an Auto
    // one below a pixel. Never below 0: siblings whose floors alone fill the
    // column leave the tile nothing, and a negative answer would read as the
    // -1 "no tile here" sentinel, so a floor the tile holds there would be
    // neither floated nor dropped.
    const int availH = qMax(visibleTiles, fullCross - params.gap * (visibleTiles - 1));
    return qMax(0, availH - siblingFloors);
}

namespace {

/// Whether @p tiles, laid out as a stack, fit across the strip, with one more
/// tile of declared minimum @p arrivingMinCrossPx when that is 0 or more.
/// The relayout keeps each visible tile at its floor and an Auto tile at one
/// pixel at least. So the floors and the gaps between the tiles are the least
/// that the stack takes. Only the declared minimums count. A committed floor
/// that the stack cannot hold is dropped by the engine's settle sweep, and the
/// tile then takes its share.
bool stackFits(const QVector<Tile>& tiles, bool maximizedToEdges, int arrivingMinCrossPx,
               const ScrollLayoutParams& params)
{
    // With minimum sizes not respected, the relayout reads no floor.
    if (!params.respectMinimumSize) {
        return true;
    }
    // The relayout's own area and gap for the column: a column maximized to
    // the edges stacks in the raw work area with no gap between its tiles.
    const int fullCross = params.axis.crossSize(maximizedToEdges ? rawAreaFor(params) : params.workArea);
    if (fullCross <= 0) {
        return true; // a degenerate area lays nothing out, so there is nothing to judge
    }
    const int gap = maximizedToEdges ? 0 : params.gap;
    int count = 0;
    qint64 needed = 0;
    if (arrivingMinCrossPx >= 0) {
        count = 1;
        needed = qMax(1, arrivingMinCrossPx);
    }
    for (const Tile& tile : tiles) {
        if (tile.minimized) {
            continue;
        }
        ++count;
        needed += qMax(1, tile.minCross(params.axis));
    }
    if (count == 0) {
        return true;
    }
    needed += static_cast<qint64>(gap) * (count - 1);
    return needed <= fullCross;
}

} // namespace

bool ScrollStrip::columnHoldsArrival(int columnIndex, int arrivingMinCrossPx, const ScrollLayoutParams& params,
                                     std::optional<ColumnDisplay> display) const
{
    if (columnIndex < 0 || columnIndex >= m_columns.size()) {
        return false;
    }
    const Column& c = m_columns.at(columnIndex);
    // Every tab is laid out at the one content rect, so nothing can overflow.
    if (display.value_or(c.display) == ColumnDisplay::Tabbed) {
        return true;
    }
    return stackFits(c.tiles, c.maximizedToEdges, qMax(0, arrivingMinCrossPx), params);
}

bool ScrollStrip::tilesFitAsStack(const QVector<Tile>& tiles, bool maximizedToEdges, const ScrollLayoutParams& params)
{
    return stackFits(tiles, maximizedToEdges, -1, params);
}

int ScrollStrip::tabbedColumnCrossPx(const Column& c, const ScrollLayoutParams& params)
{
    const int fullCross = crossExtent(params);
    if (fullCross <= 0) {
        return 1; // degenerate work area, resolveColumnWidthPx's bail
    }
    if (c.tiles.isEmpty()) {
        return fullCross;
    }
    // ONE tab decides, NOT the tab on show. niri's rule verbatim
    // (scrolling.rs: "All tiles have the same height, equal to the height of
    // the only fixed tile (if any)"), and the reason is that the alternative
    // is unstable: reading the SHOWN tab makes the column's extent a function
    // of which tab is focused, so a plain tab switch resizes the column. That
    // is both a shape change nobody asked for and a broken premise for the
    // compositor's tab-switch cross-fade, which is built on the arriving tab
    // occupying the rect the outgoing one just vacated
    // (kwin-effect/tilinghandler/tiling.cpp).
    //
    // Which tab owns it is EXPLICIT state (Column::heightOwnerId), set when
    // the column becomes tabbed and moved by a height write. The tabs that do
    // not own it keep their own intents untouched, so untabbing restores the
    // stack the user built rather than the flattened one an ownership wipe
    // would leave behind.
    //
    // This is where the parity ends, and deliberately. niri keeps the
    // invariant that at most ONE tile per column is non-Auto — it normalizes
    // the others to weighted Auto at the height-write sites, preserving their
    // apparent heights — so a scan for "the fixed one" is safe there and its
    // display toggle needs no bookkeeping at all. A column here may legitimately
    // carry several sized tiles (the stack branch renormalizes them
    // proportionally), so that invariant does not hold and the scan cannot
    // stand in for an owner.
    const Tile* ownerTile = c.heightOwner();
    const WindowHeight* owner = ownerTile ? &ownerTile->height : nullptr;
    if (owner && owner->kind == WindowHeight::Auto) {
        // An owner that asked for Auto is asking for the whole work area,
        // which is the no-owner answer. Resolved here rather than falling
        // through to the scan: the owner has spoken, and scanning past it
        // would hand the column a height its own owner did not choose.
        owner = nullptr;
    } else if (!owner && c.heightOwnerId.isEmpty()) {
        // NO ownership recorded at all: a column tabbed before this field
        // existed (an older persisted blob), or one built by the rule,
        // template and handoff seams. Infer it the way it used to be
        // inferred — the first non-Auto tab — which is a deterministic answer
        // rather than a focus-dependent one.
        //
        // Deliberately NOT the fallback when an owner IS named but cannot be
        // resolved (its tab closed, or is minimized and so dropped from the
        // layout). The tabs that do not own the column now keep their own
        // heights, so scanning there would adopt some other tab's extent the
        // moment the owner minimizes — a resize the user did not ask for, and
        // one that did not happen under the old model because the siblings had
        // all been flattened to Auto. An unresolvable owner leaves the column
        // at the no-owner answer, the full work area, until something claims
        // it again.
        for (const Tile& tile : c.tiles) {
            if (!tile.minimized && tile.height.kind != WindowHeight::Auto) {
                owner = &tile.height;
                break;
            }
        }
    }
    // No owner: every tab is Auto, which means the whole work area — what
    // every tabbed column was pinned at before the intent was read here at
    // all.
    int px = fullCross;
    if (owner) {
        switch (owner->kind) {
        case WindowHeight::Fixed:
            px = qBound(1, owner->fixedPx, fullCross);
            break;
        case WindowHeight::Preset:
            // Resolved through the same snap-at-resolve path the stack branch
            // takes, so a template swap reflows a tabbed column the way it
            // reflows a stacked one.
            px = qMin(fullCross,
                      proportionalPx(nearestPresetValue(params.presetWindowHeights, owner->presetFraction), fullCross,
                                     params.gap));
            break;
        case WindowHeight::Auto:
            // Unreachable: the scan above only ever takes a non-Auto tab.
            // Kept as a labeled arm with no default, so a new WindowHeight
            // kind is a compiler warning here rather than silently resolving
            // to the work area.
            break;
        }
    }
    // Soft min-height clamp after distribution. If the clamp overflows availH,
    // shrink tiles with slack above their floor proportionally.
    if (params.respectMinimumSize) {
        // Every visible tab is committed at this column's content rect, the
        // hidden ones included, so the floor is the tallest minimum in the
        // set and not just the shown tab's, each raised to any committed
        // cross floor its client taught. Capped at the work area for the
        // same reason the stack branch caps its own floors: a frame minimum
        // larger than the output must not size the column past the screen.
        int floorPx = 0;
        for (const Tile& tile : c.tiles) {
            if (!tile.minimized) {
                floorPx = qMax(floorPx, tileMinCrossPx(tile, c, params));
            }
        }
        if (floorPx > 0) {
            px = qMax(px, qMin(floorPx + tabbedCrossReservationPx(c, params), fullCross));
        }
    }
    return qMax(1, px);
}

int ScrollStrip::columnExtentPx(const Column& c, const ScrollLayoutParams& params) const
{
    bool pinnedByMin = false;
    return columnExtentAndPinned(c, params, pinnedByMin);
}

int ScrollStrip::columnExtentAndPinned(const Column& c, const ScrollLayoutParams& params, bool& outPinnedByMin) const
{
    outPinnedByMin = false;
    // isEmpty first: isFullyMinimized answers FALSE for an empty column, so
    // without this the width/offset walks (columnStripPos, stripExtentPx,
    // visibleColumnIndices) would count a phantom column's width+gap while
    // relayout's own accumulator skips it — every column right of the
    // phantom would render shifted from the position the anchor math
    // computed. No mutation site produces an empty column today (each
    // either closes the emptied column or is guarded on tiles.size() >= 2);
    // this is the chokepoint every extent walk shares, kept here so the
    // invariant does not depend on every future mutation site remembering
    // it.
    if (c.isEmpty() || c.isFullyMinimized()) {
        return 0;
    }
    // Maximize-to-edges: the extent is DECLARED, not resolved from the width
    // intent (which stays stored, untouched, for the un-maximize restore).
    // No minimum floor and no work-area cap — the raw main extent already
    // exceeds the capped answer, and a frame minimum wider than the output
    // overhangs under the compositor's own enforcement, the same outcome the
    // respectMinimumSize=false arm accepts everywhere else.
    if (c.maximizedToEdges) {
        const int rawMain = params.axis.mainSize(rawAreaFor(params));
        if (rawMain > 0) {
            return rawMain;
        }
    }
    const int intentPx = resolveColumnWidthPx(c.width, params);
    const int minPx = columnMinExtentPx(c, params);
    outPinnedByMin = !c.maximizedToEdges && minPx >= intentPx;
    const int px = qMax(intentPx, minPx);
    return qMin(px, mainExtent(params));
}

int ScrollStrip::columnMinExtentPx(const Column& c, const ScrollLayoutParams& params) const
{
    if (!params.respectMinimumSize) {
        return 0;
    }
    int floor = 0;
    {
        // A tabbed column with a LEFT/RIGHT within-column indicator hands
        // its tiles contentRectFor(rect) = rect minus reservedThickness, so
        // when the min-width clamp is what sets the column width the
        // committed TILE width would land below the client's declared
        // minimum — the exact commit-a-width-the-client-refuses hazard the
        // peek floor documents (KWin then regrows the frame from x). Raise
        // the floor by the reservation so the tile, not the column, honors
        // the minimum (best-effort: the workArea cap at the tail still wins
        // when minWidth plus the reservation exceeds the output, the same
        // way it already overrode a bare minWidth wider than the screen).
        // Applied HERE, in the one function every consumer
        // (columnStripPos / stripExtentPx / relayout / the anchor math) goes
        // through, so the strip widens consistently for such columns. The
        // CROSS axis has its own copy of this, in tabbedColumnCrossPx:
        // that branch raises a tabbed column to its tabs' minimum plus the
        // cross-axis reservation for exactly the same reason.
        //
        // The gate asks whether the indicator's THICKNESS eats the MAIN axis,
        // which is not the same question as whether the indicator sits on a
        // vertical screen edge. Those two coincide on a horizontal strip and
        // invert on a vertical one: a Left/Right indicator is thick along x,
        // which is the main axis only while the strip runs horizontally.
        // TabIndicatorPosition stays a SCREEN-edge vocabulary on purpose (a
        // user who asked for the indicator on the left means the left of their
        // screen, and rotating a monitor must not move it), so the axis has to
        // be brought in here rather than folded into the enum. That gate lives
        // in tabbedMainReservationPx, the one place it is spelled.
        const int reservationFloor = tabbedMainReservationPx(c, params);
        for (const Tile& tile : c.tiles) {
            // A minimized tile is out of the layout, and skipped before its
            // committed floor is looked up.
            if (tile.minimized) {
                continue;
            }
            // minMain, not minWidth: the floor ALONG the strip (a vertical
            // one's is the minimum height), raised to any extent the client's
            // own commits hold it to, which is read the same way.
            const int tileMinMain = qMax(tile.minMain(params.axis), committedMainFloorPx(tile.windowId, params));
            if (tileMinMain + reservationFloor > floor) {
                floor = tileMinMain + reservationFloor;
            }
        }
    }
    return floor;
}

int ScrollStrip::columnStripPos(int columnIndex, const ScrollLayoutParams& params) const
{
    int mainPos = 0;
    const int end = qBound(0, columnIndex, m_columns.size());
    for (int i = 0; i < end; ++i) {
        const int extent = columnExtentPx(m_columns.at(i), params);
        if (extent > 0) {
            mainPos += extent + params.gap;
        }
    }
    return mainPos;
}

ScrollStrip::GroupSpanPx ScrollStrip::groupSpanPx(int columnIndex, const ScrollLayoutParams& params) const
{
    if (columnIndex < 0 || columnIndex >= m_columns.size()) {
        return {};
    }
    const ColumnGroupRange range = groupRange(columnIndex);
    int mainPos = 0;
    int startPos = -1;
    int extent = 0;
    for (int i = 0; i <= range.last; ++i) {
        const int w = columnExtentPx(m_columns.at(i), params);
        if (w <= 0) {
            continue;
        }
        if (i >= range.first) {
            if (startPos < 0) {
                startPos = mainPos;
            }
            extent += (extent > 0 ? params.gap : 0) + w;
        }
        mainPos += w + params.gap;
    }
    if (startPos < 0) {
        return {};
    }
    return {startPos, extent};
}

int ScrollStrip::groupMinExtentPx(int columnIndex, const ScrollLayoutParams& params) const
{
    if (columnIndex < 0 || columnIndex >= m_columns.size()) {
        return 0;
    }
    const ColumnGroupRange range = groupRange(columnIndex);
    int total = 0;
    int visibleMembers = 0;
    for (int i = range.first; i <= range.last; ++i) {
        const Column& col = m_columns.at(i);
        if (col.isEmpty() || col.isFullyMinimized()) {
            continue;
        }
        const int floorPx = columnMinExtentPx(col, params);
        if (visibleMembers > 0) {
            total += params.gap;
        }
        total += floorPx;
        ++visibleMembers;
    }
    return total;
}

ScrollStrip::GroupSpanPx ScrollStrip::focusUnitFor(int columnIndex, const ScrollLayoutParams& params) const
{
    if (columnIndex < 0 || columnIndex >= m_columns.size()) {
        return {};
    }
    const int viewMain = mainExtent(params);
    if (isGrouped(columnIndex) && viewMain > 0) {
        const GroupSpanPx span = groupSpanPx(columnIndex, params);
        if (span.extent > 0 && span.extent <= viewMain && groupMinExtentPx(columnIndex, params) <= viewMain) {
            return span;
        }
    }
    return {columnStripPos(columnIndex, params), columnExtentPx(m_columns.at(columnIndex), params)};
}

int ScrollStrip::stripExtentPx(const ScrollLayoutParams& params) const
{
    int total = 0;
    for (const Column& c : m_columns) {
        const int w = columnExtentPx(c, params);
        if (w > 0) {
            total += (total > 0 ? params.gap : 0) + w;
        }
    }
    return total;
}

int ScrollStrip::viewOffsetFor(const ScrollLayoutParams& params) const
{
    if (m_activeColumnIdx < 0) {
        return 0;
    }
    return columnStripPos(m_activeColumnIdx, params) - m_viewAnchor;
}

int ScrollStrip::centeredAnchorFor(int columnIndex, const ScrollLayoutParams& params) const
{
    if (columnIndex < 0 || columnIndex >= m_columns.size()) {
        return 0;
    }
    // Degenerate-area guard, same as clampedAnchor's (the rationale lives
    // there): a centered anchor computed against a 0-extent area is 0.
    if (mainExtent(params) <= 0) {
        return m_viewAnchor;
    }
    const Column& col = m_columns.at(columnIndex);
    if (col.maximizedToEdges) {
        const int colMain = columnExtentPx(col, params);
        const int centringExtent = params.axis.mainSize(rawAreaFor(params));
        return (centringExtent - colMain) / 2;
    }
    const GroupSpanPx unit = focusUnitFor(columnIndex, params);
    const int activePos = columnStripPos(columnIndex, params);
    return (mainExtent(params) - unit.extent) / 2 + (activePos - unit.pos);
}

int ScrollStrip::keepOrRecenterAnchor(int oldViewOffset, const ScrollLayoutParams& params)
{
    // Degenerate-area guard, same as clampedAnchor's (the rationale lives
    // there). Checked here too so the centering arms cannot bypass it.
    if (mainExtent(params) <= 0) {
        return m_viewAnchor;
    }
    // Structural changes (minimize collapse, consume) keep the view where it
    // was UNLESS the centering policy pins the focused column to the middle:
    // Always / lone-column centering must survive a strip-width change, or
    // the focused column drifts off-center until the next focus move.
    if (isCenteringActiveColumn(params)) {
        // The policy took the view back; a pan that stayed latched here would
        // leave the next pass refusing to re-derive the position it has.
        m_viewDetached = false;
        return centeredAnchorFor(m_activeColumnIdx, params);
    }
    return clampedAnchor(columnStripPos(m_activeColumnIdx, params) - oldViewOffset, params);
}

int ScrollStrip::clampedAnchor(int anchor, const ScrollLayoutParams& params) const
{
    return clampedAnchorFor(m_activeColumnIdx, anchor, params);
}

int ScrollStrip::clampedAnchorFor(int columnIndex, int anchor, const ScrollLayoutParams& params) const
{
    if (columnIndex < 0 || columnIndex >= m_columns.size()) {
        return 0;
    }
    // Degenerate work area (unknown/removed screen, or outer gaps wider than
    // the output — resolveColumnWidthPx documents the same state): every
    // column width resolves to 0/1 here, so the clamp math below collapses
    // ANY anchor to 0 — and m_viewAnchor is PERSISTED state
    // (serializeStripState), so a verb or float round trip running against a
    // dying screen would permanently reset the strip's restored scroll
    // position. Preserve the current anchor instead; the first relayout
    // against a real area re-clamps it. This is the chokepoint most anchor
    // walks share; every anchor writer with an arm that does not pass through
    // here carries its own copy of the guard and points back at this one.
    if (mainExtent(params) <= 0) {
        return m_viewAnchor;
    }
    const int viewMain = mainExtent(params);
    const int stripMain = stripExtentPx(params);
    const int activeMainPos = columnStripPos(columnIndex, params);
    // anchor = activeMainPos - viewOffset; viewOffset must stay within
    // [0, max(0, stripMain - viewMain)].
    const int maxViewOffset = qMax(0, stripMain - viewMain);
    const int viewOffset = qBound(0, activeMainPos - anchor, maxViewOffset);
    return activeMainPos - viewOffset;
}

void ScrollStrip::reanchorAfterFocusChange(int prevIdx, int oldViewOffset, const ScrollLayoutParams& params)
{
    if (m_activeColumnIdx < 0) {
        m_viewAnchor = 0;
        m_viewDetached = false;
        return;
    }
    // This is the one chokepoint every focus-driven re-anchor passes through
    // (the focus verbs, the structural paths, and updateViewForFocus's own
    // tail), which makes it the place a pan stops owning the view: the policy
    // is about to choose a position, so the latch that exists to stop it must
    // go. updateViewForFocus never reaches here while detached — it returns
    // above — so clearing here cannot undo a live pan.
    //
    // ABOVE the degenerate-area guard, unlike every other write here. The
    // guard's subject is the anchor, which cannot be computed against nothing;
    // the latch is not a position but an answer to "who owns the view", and
    // the focus DID move whether or not this screen can lay out right now.
    // Clearing here lets the first relayout against a real work area re-derive
    // the position, which is exactly what the guard promises; keeping it would
    // leave the pan owning the view across a focus change forever, since no
    // later pass revisits the question.
    m_viewDetached = false;
    // Degenerate-area guard, same as clampedAnchor's (the rationale lives
    // there): every arm below would write 0 over the persisted anchor.
    if (mainExtent(params) <= 0) {
        return;
    }
    m_viewAnchor = focusAnchorFor(m_activeColumnIdx, prevIdx, oldViewOffset, params);
    qCDebug(lcScrollEngine) << "reanchorAfterFocusChange: prevIdx" << prevIdx << "active" << m_activeColumnIdx
                            << "oldViewOffset" << oldViewOffset << "policy" << int(params.centerFocusedColumn)
                            << "verdict anchor" << m_viewAnchor;
}

int ScrollStrip::focusAnchorFor(int targetIdx, int prevIdx, int oldViewOffset, const ScrollLayoutParams& params) const
{
    if (targetIdx < 0 || targetIdx >= m_columns.size()) {
        return 0;
    }
    // Degenerate-area guard, same as clampedAnchor's (the rationale lives
    // there): every arm below would answer 0, and the callers write that
    // answer over a PERSISTED anchor.
    if (mainExtent(params) <= 0) {
        return m_viewAnchor;
    }
    // A maximized-to-edges column has exactly ONE correct position under every
    // focus policy: the raw work area it resolves against. Its extent IS the
    // raw main extent, which is strictly larger than the gapped viewport
    // whenever an outer gap is set, so without this the Never arm below takes
    // its over-wide branch and pins the column to a viewport edge measured in
    // GAPPED coordinates — spending the outer gap a second time on top of
    // relayout's unconditional shift, exactly the way the centering policy did
    // before centeredAnchorFor was taught the difference. Only the
    // TRAILING-side arrival (targetIdx < prevIdx) missed: the leading-side one
    // asks for a zero offset, and the clamp below cannot narrow that, since a
    // maximized column's own extent puts maxViewOffset above its strip
    // position by construction. That is what the regression slot drives.
    //
    // centeredAnchorFor IS that one answer, not a stand-in for it: with colMain
    // equal to the centering extent it reduces to a zero anchor, and a zero
    // anchor is what relayout's outer-gap shift lands on the raw rect.
    if (m_columns.at(targetIdx).maximizedToEdges) {
        return centeredAnchorFor(targetIdx, params);
    }

    const int viewMain = mainExtent(params);
    const GroupSpanPx unit = focusUnitFor(targetIdx, params);
    const int activeMainPos = columnStripPos(targetIdx, params);
    const ColumnGroupRange targetRange = groupRange(targetIdx);
    const bool targetUsesGroup = isGrouped(targetIdx) && unit.extent == groupSpanPx(targetIdx, params).extent
        && unit.extent > 0 && unit.extent <= viewMain && groupMinExtentPx(targetIdx, params) <= viewMain;

    bool center = isCenteringActiveColumn(params);

    if (!center && params.centerFocusedColumn == CenterFocusedColumn::OnOverflow && prevIdx >= 0
        && prevIdx < m_columns.size() && prevIdx != targetIdx) {
        const bool sameFittingGroup = targetUsesGroup && prevIdx >= targetRange.first && prevIdx <= targetRange.last;
        if (!sameFittingGroup) {
            const int dir = prevIdx > targetIdx ? 1 : -1;
            int sourceIdx =
                targetUsesGroup ? (dir > 0 ? targetRange.last + 1 : targetRange.first - 1) : (targetIdx + dir);
            while (sourceIdx >= 0 && sourceIdx < m_columns.size()
                   && columnExtentPx(m_columns.at(sourceIdx), params) <= 0) {
                sourceIdx += dir;
            }
            if (sourceIdx >= 0 && sourceIdx < m_columns.size()) {
                const GroupSpanPx sourceUnit = focusUnitFor(sourceIdx, params);
                const int spanStart = qMin(sourceUnit.pos, unit.pos);
                const int spanEnd = qMax(sourceUnit.pos + sourceUnit.extent, unit.pos + unit.extent);
                if (spanEnd - spanStart > viewMain) {
                    center = true;
                }
            }
        }
    }

    if (center) {
        return centeredAnchorFor(targetIdx, params);
    }

    // CenterFocusedColumn::Never — scroll the minimum amount that makes the
    // focused unit (group if it fits, else column) fully visible.
    int unitScreenPos = unit.pos - oldViewOffset;
    if (unit.extent >= viewMain) {
        unitScreenPos = (prevIdx >= 0 && targetIdx < prevIdx) ? viewMain - unit.extent : 0;
    } else if (unitScreenPos < 0) {
        unitScreenPos = 0;
    } else if (unitScreenPos + unit.extent > viewMain) {
        unitScreenPos = viewMain - unit.extent;
    }
    const int activeScreenPos = unitScreenPos + (activeMainPos - unit.pos);
    return clampedAnchorFor(targetIdx, activeScreenPos, params);
}

int ScrollStrip::predictedFocusScrollPx(int columnIndex, const ScrollLayoutParams& params) const
{
    // Every bail answers 0, which reads as "focusing this costs no scroll" and
    // so can never trip a cap. That is the fail-open direction on purpose: a
    // caller asking the question is deciding whether to REFUSE a focus, and a
    // question we cannot answer must not become a refusal.
    if (columnIndex < 0 || columnIndex >= m_columns.size() || m_activeColumnIdx < 0
        || columnIndex == m_activeColumnIdx) {
        return 0;
    }
    if (mainExtent(params) <= 0) {
        return 0;
    }
    const int oldViewOffset = viewOffsetFor(params);
    const int anchor = focusAnchorFor(columnIndex, m_activeColumnIdx, oldViewOffset, params);
    // The anchor is stored relative to the column it belongs to, so the view
    // offset it implies is that column's strip position minus it — the same
    // derivation viewOffsetFor makes for the active column.
    const int newViewOffset = columnStripPos(columnIndex, params) - anchor;
    return qAbs(newViewOffset - oldViewOffset);
}

void ScrollStrip::restoreViewAnchor(int anchor, const ScrollLayoutParams& params)
{
    Q_UNUSED(params)
    // Raw, deliberately UNCLAMPED: a captured centered anchor implies an
    // out-of-range derived viewOffset by design (centerActiveColumn stores the
    // same shape), and clamping here mangled exactly those anchors. Later
    // structural inserts re-clamp when the strip genuinely cannot honor
    // the view (insertWindowAt's anchor re-clamp).
    m_viewAnchor = anchor;
}

void ScrollStrip::reanchorForDropCommit(int oldViewOffset, const ScrollLayoutParams& params)
{
    if (m_activeColumnIdx < 0) {
        m_viewAnchor = 0;
        m_viewDetached = false;
        return;
    }
    // ALWAYS centering is the user asking, in so many words, for the focused
    // column to sit in the middle whatever put it there. A drop is one of the
    // things that puts it there, so the policy wins over the fit below and the
    // view stays ATTACHED — the same verdict the arrival re-anchor already
    // reaches for an open, a move-to-last, or a plain focus step onto the same
    // column. Without this a window dropped into a new slot at the end of the
    // strip landed flush against the trailing edge and stayed there until the
    // user focused away and back, which is what re-derived the anchor.
    //
    // The minimal fit below still owns every other policy, and with it the
    // regression this function was written for: under OnOverflow a column too
    // wide to share the viewport centers on focus, which after a drop pushed
    // every neighbor off screen and read as the window flying away from the
    // strip. That column reaches the fit arm exactly as before.
    if (isCenteringActiveColumn(params)) {
        // Through the verb, so the re-attach and the anchor stay one decision
        // (it clears the latch itself). mainExtent's degenerate case is
        // handled inside centeredAnchorFor, which keeps the persisted anchor.
        centerActiveColumn(params);
        return;
    }
    // The drop OWNS the view the way a pan does, so the latch is SET, not
    // cleared — and above the degenerate-area guard, for
    // reanchorAfterFocusChange's reason (the latch answers "who owns the
    // view", which needs no layout maths). Always never reaches here — it took
    // the centering arm above, which keeps the view attached on purpose.
    //
    // The commit's own applyLayout is NOT what the latch defends against on
    // this pass: the fit below always leaves the column fully visible, and
    // updateViewForFocus's own fully-visible early-return covers that for
    // every non-centering policy (a probe that cleared the latch here still
    // left commitLandsTheDropWhereTheIndicatorPromised's view at 0). What the
    // latch buys is every LATER pass — a work-area change, a neighbor
    // closing, any relayout that leaves the column no longer fully visible
    // would otherwise re-apply the policy and undo the drop's position under
    // a user who has not touched the strip since. Whatever re-attaches a pan
    // re-attaches this too (the class doc lists it).
    m_viewDetached = true;
    // Degenerate-area guard, same as clampedAnchor's (the rationale lives
    // there): every arm below would write garbage over the persisted anchor.
    if (mainExtent(params) <= 0) {
        return;
    }
    // A maximized-to-edges column has exactly ONE correct position
    // (focusAnchorFor documents why); the fit maths below would pin it to a
    // viewport edge measured in gapped coordinates.
    if (m_columns.at(m_activeColumnIdx).maximizedToEdges) {
        m_viewAnchor = centeredAnchorFor(m_activeColumnIdx, params);
        return;
    }
    const int viewMain = mainExtent(params);
    const GroupSpanPx unit = focusUnitFor(m_activeColumnIdx, params);
    const int activeMainPos = columnStripPos(m_activeColumnIdx, params);
    int unitScreenPos = unit.pos - oldViewOffset;
    if (unit.extent >= viewMain || unitScreenPos < 0) {
        unitScreenPos = 0;
    } else if (unitScreenPos + unit.extent > viewMain) {
        unitScreenPos = viewMain - unit.extent;
    }
    const int activeScreenPos = unitScreenPos + (activeMainPos - unit.pos);
    m_viewAnchor = clampedAnchorFor(m_activeColumnIdx, activeScreenPos, params);
}

void ScrollStrip::clampViewIntoStrip(const ScrollLayoutParams& params)
{
    if (m_activeColumnIdx < 0) {
        return;
    }
    // Degenerate-area guard, same as clampedAnchor's: the clamp would
    // collapse ANY anchor to 0 against a zero-width work area.
    if (mainExtent(params) <= 0) {
        return;
    }
    // TRAILING edge only, unlike clampedAnchor's both-edge bound: a leading
    // overhang (negative derived viewOffset) is how the centering mutators
    // deliberately express a centered short strip, and flattening it here
    // would pin a lone centered column flush to the edge for the whole hold.
    // The dead space the drag settle exists to reclaim is only ever past the
    // trailing end — the detach take shortened the strip under a view that
    // pointed at the vanished columns.
    const int activeMainPos = columnStripPos(m_activeColumnIdx, params);
    const int maxViewOffset = qMax(0, stripExtentPx(params) - mainExtent(params));
    if (activeMainPos - m_viewAnchor > maxViewOffset) {
        m_viewAnchor = activeMainPos - maxViewOffset;
    }
}

ScrollStrip::ViewOverhang ScrollStrip::viewOverhang(const ScrollLayoutParams& params) const
{
    ViewOverhang overhang;
    // Degenerate-area guard, same as clampedAnchor's: nothing here is a
    // position against a zero-length work area.
    if (m_activeColumnIdx < 0 || m_activeColumnIdx >= m_columns.size() || mainExtent(params) <= 0) {
        return overhang;
    }
    const int viewOffset = viewOffsetFor(params);
    const int maxViewOffset = qMax(0, stripExtentPx(params) - mainExtent(params));
    overhang.leading = qMax(0, -viewOffset);
    overhang.trailing = qMax(0, viewOffset - maxViewOffset);
    return overhang;
}

void ScrollStrip::clampViewOverhang(const ScrollLayoutParams& params, int keepLeading, int keepTrailing)
{
    // Degenerate-area guard, same as clampedAnchor's: the clamp would
    // collapse ANY anchor against a zero-length work area.
    if (m_activeColumnIdx < 0 || m_activeColumnIdx >= m_columns.size() || mainExtent(params) <= 0) {
        return;
    }
    const int activeMainPos = columnStripPos(m_activeColumnIdx, params);
    const int maxViewOffset = qMax(0, stripExtentPx(params) - mainExtent(params));
    const int viewOffset = activeMainPos - m_viewAnchor;
    const int bounded = qBound(-qMax(0, keepLeading), viewOffset, maxViewOffset + qMax(0, keepTrailing));
    m_viewAnchor = activeMainPos - bounded;
}

void ScrollStrip::updateViewForFocus(const ScrollLayoutParams& params)
{
    // A detached view belongs to the user's pan, not to the policy (class
    // doc), and this runs at the top of every applyLayout — so re-deriving
    // here is exactly what would undo the pan on the very next pass: under
    // Always unconditionally, and under Never/OnOverflow as soon as the pan
    // carried the focused column off the viewport, which is the only pan
    // worth making.
    //
    // Nothing is re-clamped on the way out, deliberately. A pan can INHERIT an
    // out-of-range anchor (the centering mutators store one by design) and
    // scrollViewBy walks such a view back one clamped delta at a time rather
    // than snapping it — running clampedAnchor here would perform in one
    // layout pass the very snap that comment forbids, hundreds of pixels
    // against the direction the user just scrolled. A view that started IN
    // range can still leave it with no pan: a viewport growth strands it at
    // the trailing end, and a column narrowing under it (a lowered minimum, a
    // committed floor given back) strands it at whichever end that column's
    // shrink exposes. Trailing dead space is the state removeWindowInternal
    // creates on purpose and the early-return below already preserves, and a
    // leading overhang is the shape the centering mutators store. Either heals
    // on the next pan or focus change.
    if (m_viewDetached) {
        return;
    }
    // Policy re-application only: when the active column is already fully
    // visible under a non-centering policy, leave the anchor alone — this
    // runs at the top of every applyLayout, and re-clamping there would
    // silently undo an explicit centerActiveColumn at the strip's edges
    // (whose centered anchor implies out-of-range viewOffset by design) and
    // reclaim removeWindowInternal's deliberate right-edge dead space.
    // BOTH ends, like every sibling bounds test in this file: this one indexes
    // m_columns directly rather than delegating to a qBound, so an
    // out-of-range active index would be an out-of-bounds read in release
    // rather than an assertion. Not reachable today — every writer of the
    // index clamps — so this is consistency, not a latent crash.
    if (!isCenteringActiveColumn(params) && m_activeColumnIdx >= 0 && m_activeColumnIdx < m_columns.size()) {
        const int viewMain = mainExtent(params);
        const GroupSpanPx unit = focusUnitFor(m_activeColumnIdx, params);
        const int pos = unit.pos - viewOffsetFor(params);
        if (pos >= 0 && pos + unit.extent <= viewMain) {
            return;
        }
    }
    reanchorAfterFocusChange(m_activeColumnIdx, viewOffsetFor(params), params);
}

bool ScrollStrip::centerActiveColumn(const ScrollLayoutParams& params)
{
    if (m_activeColumnIdx < 0) {
        return false;
    }
    // Asking to center is asking for the policy's view back, so the pan stops
    // owning it — and unconditionally, ahead of the no-move bail below: a pan
    // that happens to land on the centered anchor still has to re-attach, or
    // the verb reports "nothing to do" while leaving the view detached and
    // the next focus change behaving differently than it does everywhere else.
    m_viewDetached = false;
    const int centered = centeredAnchorFor(m_activeColumnIdx, params);
    if (m_viewAnchor == centered) {
        return false;
    }
    m_viewAnchor = centered;
    return true;
}

bool ScrollStrip::centerVisibleColumns(const ScrollLayoutParams& params)
{
    if (m_activeColumnIdx < 0) {
        return false;
    }
    // Degenerate-area guard, same rationale as clampedAnchor's: the span
    // math below would write a garbage anchor over persisted state. Refuse
    // (the verb reports no_target) rather than centering against nothing.
    if (mainExtent(params) <= 0) {
        return false;
    }
    // Re-attach for centerActiveColumn's reason, but BELOW this verb's own
    // refusal, unlike reanchorAfterFocusChange's clear: a centering verb that
    // bails changes nothing at all, where a focus change has already happened
    // by the time its guard is reached.
    m_viewDetached = false;
    const int viewMain = mainExtent(params);
    // FULLY visible columns only (niri center-visible-columns): a partially
    // clipped edge column is exactly what the verb pushes out of the way, so
    // it must not drag the span. The ONE spelling of that walk, shared with
    // expandActiveColumnToAvailableWidth — zero-extent (fully minimized) columns
    // carry no strip position and are skipped there the same way
    // stripExtentPx skips them.
    const QVector<int> visible = fullyVisibleColumnIndices(params);
    // The span in STRIP coordinates. Two columnStripPos calls rather than one
    // per column: the per-column form re-walks the prefix each time, which is
    // quadratic in the column count.
    const int spanStart = visible.isEmpty() ? -1 : columnStripPos(visible.first(), params);
    const int spanEnd = visible.isEmpty()
        ? -1
        : columnStripPos(visible.last(), params) + columnExtentPx(m_columns.at(visible.last()), params);
    if (spanStart < 0) {
        // Nothing fully visible (a lone over-wide column, or a viewport mid
        // scroll) — centering the active column is the closest sensible act.
        return centerActiveColumn(params);
    }
    // Anchor the ACTIVE column relative to the centered span: the anchor is
    // active-relative state (see class doc), so the span center has to be
    // expressed through it. Deliberately unclamped, like centerActiveColumn:
    // a centered span near the strip's edge implies out-of-range viewOffset by
    // design, and later structural inserts re-clamp when needed.
    const int newViewOffset = spanStart - (viewMain - (spanEnd - spanStart)) / 2;
    const int anchor = columnStripPos(m_activeColumnIdx, params) - newViewOffset;
    if (anchor == m_viewAnchor) {
        return false;
    }
    m_viewAnchor = anchor;
    return true;
}

bool ScrollStrip::scrollViewBy(int delta, const ScrollLayoutParams& params)
{
    if (m_activeColumnIdx < 0 || delta == 0) {
        return false;
    }
    // Degenerate-area guard, same as clampedAnchor's (the rationale lives
    // there). Checked here too because this mutator runs from a timer: a
    // screen dying mid-drag must not walk the persisted anchor.
    if (mainExtent(params) <= 0) {
        return false;
    }
    // viewOffset = columnStripPos(active) - anchor, so moving the view
    // forward along the strip by delta means shrinking the anchor by delta.
    // Clamped, unlike the centering mutators: this one scrolls to a place the
    // user pointed at rather than to a computed position, so running past
    // either end must simply stop.
    //
    // The clamp is on the DELTA, not on the absolute position, and that
    // distinction is load-bearing. centerActiveColumn and centerVisibleColumns
    // deliberately store an anchor whose derived viewOffset is out of range
    // (their comments say so), and applyLayout skips updateViewForFocus for
    // the whole drag, so such an anchor survives untouched into the first
    // tick. Running it through clampedAnchor would snap the view the entire
    // way back into range in one tick — hundreds of pixels, in the direction
    // OPPOSITE to the requested scroll on the leading band. Clamping the delta
    // instead lets an out-of-range view walk back one tick's worth at a time
    // and never snaps.
    const int viewMain = mainExtent(params);
    const int activeMainPos = columnStripPos(m_activeColumnIdx, params);
    const int maxViewOffset = qMax(0, stripExtentPx(params) - viewMain);
    const int viewOffset = activeMainPos - m_viewAnchor;
    // qMax/qMin against viewOffset itself so an already-out-of-range view is
    // never pushed FURTHER out, but is free to travel back towards the range.
    // The sum is taken wide: delta is exported API (the pixel pan hands it a
    // wire value), and an int sum near INT_MAX would overflow before the
    // clamp. The clamped result always lies between bounds that are ints.
    const qint64 wanted = qint64(viewOffset) + delta;
    const int target = delta > 0 ? int(qMin(wanted, qint64(qMax(viewOffset, maxViewOffset))))
                                 : int(qMax(wanted, qint64(qMin(viewOffset, 0))));
    const int anchor = activeMainPos - target;
    if (anchor == m_viewAnchor) {
        return false;
    }
    m_viewAnchor = anchor;
    // The view is now where the USER put it, so take it out of the centering
    // policy's hands until something re-attaches it (the class doc's View
    // detachment section lists what does). Set only on a real move: a refusal at either end must not
    // detach a view the policy still owns, or holding a scroll key against the
    // strip's end would silently change what the next layout pass does.
    m_viewDetached = true;
    return true;
}

bool ScrollStrip::commitPan(double deltaPx, double velocityPxPerSec, const ScrollLayoutParams& params)
{
    if (m_activeColumnIdx < 0 || m_columns.isEmpty() || !std::isfinite(deltaPx) || !std::isfinite(velocityPxPerSec)) {
        return false;
    }
    if (deltaPx == 0.0 && velocityPxPerSec == 0.0) {
        return false;
    }
    const int viewMain = mainExtent(params);
    if (viewMain <= 0) {
        return false;
    }
    const int activeMainPos = columnStripPos(m_activeColumnIdx, params);
    const int maxViewOffset = qMax(0, stripExtentPx(params) - viewMain);
    const int viewOffset = activeMainPos - m_viewAnchor;

    QVector<int> snapOffsets;
    snapOffsets.reserve(m_columns.size() + 1);
    const bool alwaysCenter = (params.centerFocusedColumn == CenterFocusedColumn::Always);
    int colPos = 0;
    for (int i = 0; i < m_columns.size(); ++i) {
        const int extent = columnExtentPx(m_columns.at(i), params);
        if (extent <= 0) {
            continue;
        }
        const int snap = alwaysCenter ? (colPos - (viewMain - extent) / 2) : qBound(0, colPos, maxViewOffset);
        if (snapOffsets.isEmpty() || snapOffsets.last() != snap) {
            snapOffsets.append(snap);
        }
        colPos += extent + params.gap;
    }
    if (!alwaysCenter && (snapOffsets.isEmpty() || snapOffsets.last() < maxViewOffset)) {
        snapOffsets.append(maxViewOffset);
    }
    if (snapOffsets.isEmpty()) {
        return false;
    }

    const int minBound = alwaysCenter ? snapOffsets.first() : 0;
    const int maxBound = alwaysCenter ? snapOffsets.last() : maxViewOffset;
    if (minBound == maxBound && viewOffset == minBound) {
        return false;
    }

    const int landingOffset = PhosphorEngine::TouchpadGestures::computeScrollPanLanding(
        double(viewOffset), deltaPx, velocityPxPerSec, snapOffsets, minBound, maxBound);
    const int anchor = activeMainPos - landingOffset;
    if (anchor == m_viewAnchor) {
        return false;
    }
    m_viewAnchor = anchor;
    m_viewDetached = true;
    return true;
}

bool ScrollStrip::stripFitsViewport(const ScrollLayoutParams& params) const
{
    if (mainExtent(params) <= 0) {
        return true;
    }
    return stripExtentPx(params) <= mainExtent(params);
}

bool ScrollStrip::stripSettledInViewport(const ScrollLayoutParams& params) const
{
    // The one walk of the strip's extent this per-tick disarm gate pays for
    // is stripFitsViewport's; nothing below measures the extent again.
    if (!stripFitsViewport(params)) {
        return false;
    }
    // Degenerate area or empty strip: nothing a scroll could reveal, and
    // viewOffsetFor needs a live active column to derive from.
    if (mainExtent(params) <= 0 || m_activeColumnIdx < 0) {
        return true;
    }
    // A strip that fits the viewport has exactly one in-range view offset,
    // its start: [0, max(0, stripExtent - viewport)] is [0, 0] here.
    return viewOffsetFor(params) == 0;
}

ResolvedStrip ScrollStrip::relayout(const ScrollLayoutParams& params) const
{
    ResolvedStrip out;
    relayoutInto(params, out);
    return out;
}

void ScrollStrip::relayoutInto(const ScrollLayoutParams& params, ResolvedStrip& out) const
{
    struct ColumnMeasure
    {
        int extent = 0;
        bool pinnedByMin = false;
    };

    const int colCount = static_cast<int>(m_columns.size());
    QVarLengthArray<ColumnMeasure, 32> measures;
    measures.reserve(colCount);

    int activeMainPos = 0;
    const int activeEnd = (m_activeColumnIdx < 0) ? 0 : qBound(0, m_activeColumnIdx, colCount);
    for (int ci = 0; ci < colCount; ++ci) {
        bool pinned = false;
        const int colW = columnExtentAndPinned(m_columns.at(ci), params, pinned);
        measures.append(ColumnMeasure{colW, pinned});
        if (ci < activeEnd && colW > 0) {
            activeMainPos += colW + params.gap;
        }
    }

    out.viewOffset = (m_activeColumnIdx < 0) ? 0 : (activeMainPos - m_viewAnchor);

    const QRect area = params.workArea;
    const StripAxis axis = params.axis;
    const int gap = params.gap;
    // Walks ALONG the strip. The view offset only ever slides on this axis,
    // which is what makes one spring per output enough to carry the whole
    // strip rigidly.
    const int stripStart = axis.mainLow(area) - out.viewOffset;
    int mainCursor = stripStart;

    if (out.columns.capacity() < colCount) {
        out.columns.reserve(colCount);
    }

    QVarLengthArray<int, 16> visible;
    QVarLengthArray<int, 16> heights;
    int outCount = 0;

    for (int ci = 0; ci < colCount; ++ci) {
        const Column& col = m_columns.at(ci);
        const int colW = measures[ci].extent;
        // col.isEmpty() is unreachable by construction (every removal path
        // closes an emptied column) but kept local so the invariant does
        // not depend on every future mutation site remembering it.
        if (colW <= 0 || col.isEmpty()) {
            continue; // fully minimized — occupies no strip width
        }

        if (outCount >= static_cast<int>(out.columns.size())) {
            out.columns.append(ResolvedColumn{});
        }
        ResolvedColumn& rc = out.columns[outCount++];
        rc.tiles.clear();
        rc.columnIndex = ci;
        rc.tabbed = col.display == ColumnDisplay::Tabbed;
        rc.tabIndicatorRect = QRect();
        rc.tabIndicatorPosition = TabIndicatorPosition::Left;
        const bool toEdges = col.maximizedToEdges;
        const QRect colArea = toEdges ? rawAreaFor(params) : area;
        const int colGap = toEdges ? 0 : gap;
        // Shift maximized-to-edges columns unconditionally by the outer gap so
        // every frame moves in lockstep with the strip view coordinate.
        const int mainStart = mainCursor - (axis.mainLow(area) - axis.mainLow(colArea));
        rc.extentPinnedByMinimum = measures[ci].pinnedByMin;
        rc.maximizedToEdges = toEdges;
        rc.linkId = col.linkId;
        rc.rect = axis.makeRect(mainStart, axis.crossLow(colArea), colW, axis.crossSize(colArea));

        visible.clear();
        for (int ti = 0; ti < col.tiles.size(); ++ti) {
            if (!col.tiles.at(ti).minimized) {
                visible.append(ti);
            }
        }
        if (rc.tiles.capacity() < visible.size()) {
            rc.tiles.reserve(visible.size());
        }

        if (rc.tabbed) {
            if (!toEdges) {
                const int tabbedCross = tabbedColumnCrossPx(col, params);
                rc.rect = axis.makeRect(mainStart, crossStartFor(tabbedCross, params, area), colW, tabbedCross);
            }
            // Only the active tile is laid out, at the column's content rect;
            // the others share its rect but are reported hidden.
            int activeTi = qBound(0, col.activeTileIdx, col.tiles.size() - 1);
            if (col.tiles.at(activeTi).minimized && !visible.isEmpty()) {
                activeTi = visible.first();
            }
            rc.tabIndicatorPosition = params.tabIndicator.position;
            rc.tabIndicatorRect = params.tabIndicator.indicatorRectFor(rc.rect, static_cast<int>(visible.size()));
            const QRect full = params.tabIndicator.contentRectFor(rc.rect, static_cast<int>(visible.size()));
            for (int ti : visible) {
                ResolvedTile rt;
                rt.windowId = col.tiles.at(ti).windowId;
                rt.rect = full;
                rt.hidden = (ti != activeTi);
                rt.windowedFullscreen = col.tiles.at(ti).windowedFullscreen;
                rc.tiles.append(rt);
            }
        } else if (!visible.isEmpty()) {
            const int n = static_cast<int>(visible.size());
            int gapsTotal = 0;
            solveStackHeights(col, visible, colArea, colGap, toEdges, params, heights, gapsTotal,
                              &ScrollStrip::tileMinCrossPx);

            int stackCross = gapsTotal;
            for (int vi = 0; vi < n; ++vi) {
                stackCross += heights[vi];
            }
            // Center short stacks within colArea (raw work area when maximized to edges).
            int crossCursor = crossStartFor(stackCross, params, colArea);
            for (int vi = 0; vi < n; ++vi) {
                ResolvedTile rt;
                rt.windowId = col.tiles.at(visible.at(vi)).windowId;
                rt.rect = axis.makeRect(mainStart, crossCursor, colW, heights[vi]);
                rt.windowedFullscreen = col.tiles.at(visible.at(vi)).windowedFullscreen;
                rc.tiles.append(rt);
                crossCursor += heights[vi] + colGap;
            }
        }

        mainCursor += colW + gap;
    }
    if (static_cast<int>(out.columns.size()) > outCount) {
        out.columns.resize(outCount);
    }
    out.stripExtent = (mainCursor > stripStart) ? mainCursor - stripStart - gap : 0;
}

} // namespace PhosphorScrollEngine
