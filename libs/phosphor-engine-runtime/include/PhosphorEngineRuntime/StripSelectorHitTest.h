// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

// Pure classification math for the strip-mode zone selector hit-test:
// rendered card rects + a cursor point → which drop target the popup is
// offering. Split out of selector_strip.cpp so a test can pin
// the gap/half/whole rules without a QML scene.
//
// Vocabulary (mirrors IPlacementEngine::DragInsertTarget through
// OverlayService's int-only SelectorStripTarget):
// All positional words below are ALONG THE STRIP AXIS, not on the screen: a
// vertical strip reads "before/after" down the popup and "top/bottom" of a
// card as its left/right. The vocabulary itself is axis-neutral in meaning,
// which is what lets the vertical case transpose into the horizontal math.
//   gapIndex g   → open a NEW column at strip position g (boundary g sits
//                  before card g along the axis; boundary count() trails the
//                  last card).
//   columnIndex i, half 0 → join column i at its FIRST tile (tile index 0) —
//                  the top half of the card on a horizontal strip, the left
//                  half on a vertical one.
//   columnIndex i, half 1 → join column i at its LAST tile (append) — the
//                  bottom half horizontally, the right half vertically.
//   columnIndex i, half 2 → whole-card join (tabbed column tab dock).
//                  A distinct hit for highlight purposes only: the consumer
//                  encodes it as the same append (-1) DragInsertTarget as
//                  half 1, because appending to a Tabbed column IS the tab
//                  dock — there is no separate verb.
//
// Gaps are checked FIRST and derived from the cards themselves — the QML
// row renders no width-taking gap items, so the space between two adjacent
// cards (inflated by `gapInflate` into each neighbor, so the thin spacing
// strip is actually hittable) is the boundary band. The leading and
// trailing boundaries band around the outer card edges (raw gapInflate on
// the outside, the clamped per-card inflate on the inside — on a narrow
// card the two widths differ on purpose, keeping the middle hittable).

#include <QPointF>
#include <QRectF>
#include <QVector>

#include <algorithm>

namespace PhosphorEngineRuntime {

struct StripSelectorHit
{
    int columnIndex = -1;
    int gapIndex = -1;
    /// 0 top half, 1 bottom half, 2 whole card; -1 when no card is hit.
    int half = -1;
    /// True when an interior gap sits between two cards in the same linked group.
    bool link = false;
    /// Pre-insert neighbor column index to link with when @c link is true.
    int linkNeighbor = -1;

    bool isValid() const
    {
        return columnIndex >= 0 || gapIndex >= 0;
    }
};

/// @p cardRects is index-aligned with the snapshot's columns, and the rects
/// must be monotonically increasing ALONG THE STRIP AXIS — in x when
/// @p verticalAxis is false, in y when it is true. The interior-band math
/// assumes index order is visual order along that axis (rects out of order
/// compute negative-extent bands, which silently never match). A null/empty
/// rect means QML has not laid that card out (scrolled out or first frame) and
/// it can be neither hit nor used as a gap edge; an un-laid-out card in the
/// MIDDLE of the row therefore silences both of its adjacent boundaries —
/// latent by construction, since a scrolled row/stack only ever un-lays the
/// ends. @p tabbed is the per-card tabbed flag, same indexing
/// (a shorter vector deliberately degrades the surplus cards to top/bottom
/// halves rather than asserting). @p gapInflate is how far a gap band
/// reaches into each neighboring card (clamped so a card always keeps a
/// hittable middle). An EMPTY @p cardRects yields no hit at all: the
/// empty-strip "whole bar opens the first column" target is the CALLER's
/// branch (selector_strip.cpp), not this function's.
///
/// @p verticalAxis keeps its default because the horizontal case IS the
/// identity here (the vertical arm transposes into it), and the pinned tests
/// take the default deliberately to say so. The sole production caller passes
/// it explicitly, read back off the property the row was laid out with, and a
/// future caller should do the same: a wrong axis is silent, so guessing it
/// from the rects is not an option this function offers.
inline StripSelectorHit classifyStripSelectorPoint(const QVector<QRectF>& cardRects, const QVector<bool>& tabbed,
                                                   const QPointF& pos, qreal gapInflate, bool verticalAxis = false,
                                                   const QVector<int>& linkIds = {})
{
    // The popup is a MINIATURE of the strip, so it must mirror the axis. If
    // the strip runs vertically and this row stayed horizontal, half 0/1 would
    // still mean "top/bottom of the card" while a column has become a
    // horizontal band — which silently REVERSES insert order, with no error
    // and no visual tell.
    //
    // Transposed at the BOUNDARY rather than by forking the math below: swap
    // every rect and the point through the line y = x, run the existing
    // classification untouched, and return the hit as-is. The returned
    // vocabulary is already axis-neutral in meaning (gapIndex, columnIndex,
    // half 0 = first tile, 1 = append, 2 = whole card), so nothing downstream
    // changes — and the horizontal case stays byte-identical, which keeps
    // every pinned test meaningful as the identity case.
    const auto rectAt = [&](int i) -> QRectF {
        const QRectF& r = cardRects.at(i);
        return verticalAxis ? QRectF(r.y(), r.x(), r.height(), r.width()) : r;
    };
    const QPointF p = verticalAxis ? QPointF(pos.y(), pos.x()) : pos;

    StripSelectorHit hit;
    const int count = cardRects.size();

    auto laidOut = [&](int i) {
        return i >= 0 && i < count && !cardRects.at(i).isEmpty();
    };
    // A gap band may not reach past a third of either neighbor: a single
    // narrow card must keep a hittable middle between its two boundaries.
    auto inflateFor = [&](const QRectF& r) {
        return std::min(gapInflate, r.width() / 3.0);
    };

    // Interior boundaries first: the strip spacing between adjacent
    // laid-out cards, inflated into both neighbors.
    for (int i = 1; i < count; ++i) {
        if (!laidOut(i - 1) || !laidOut(i)) {
            continue;
        }
        const QRectF left = rectAt(i - 1);
        const QRectF right = rectAt(i);
        const qreal leftInflate = inflateFor(left);
        const qreal rightInflate = inflateFor(right);
        const qreal top = std::min(left.top(), right.top());
        const QRectF band(left.right() - leftInflate, top, (right.left() + rightInflate) - (left.right() - leftInflate),
                          std::max(left.bottom(), right.bottom()) - top);
        if (band.contains(p)) {
            hit.gapIndex = i;
            if (i < linkIds.size() && linkIds.at(i - 1) > 0 && linkIds.at(i - 1) == linkIds.at(i)) {
                hit.link = true;
                hit.linkNeighbor = i - 1;
            }
            return hit;
        }
    }
    // Outer boundaries: bands around the first laid-out card's left edge
    // and the last one's right edge (raw gapInflate outside, clamped
    // inflate inside — see the header note).
    int first = 0;
    while (first < count && !laidOut(first)) {
        ++first;
    }
    int last = count - 1;
    while (last >= 0 && !laidOut(last)) {
        --last;
    }
    if (first < count) {
        const QRectF firstRect = rectAt(first);
        const qreal firstInflate = inflateFor(firstRect);
        const QRectF leadBand(firstRect.left() - gapInflate, firstRect.top(), gapInflate + firstInflate,
                              firstRect.height());
        if (leadBand.contains(p)) {
            hit.gapIndex = first;
            return hit;
        }
        const QRectF lastRect = rectAt(last);
        const qreal lastInflate = inflateFor(lastRect);
        const QRectF trailBand(lastRect.right() - lastInflate, lastRect.top(), lastInflate + gapInflate,
                               lastRect.height());
        if (trailBand.contains(p)) {
            hit.gapIndex = last + 1;
            return hit;
        }
    }

    for (int i = 0; i < count; ++i) {
        if (!laidOut(i)) {
            continue;
        }
        const QRectF r = rectAt(i);
        if (!r.contains(p)) {
            continue;
        }
        hit.columnIndex = i;
        if (i < tabbed.size() && tabbed.at(i)) {
            hit.half = 2;
        } else {
            hit.half = p.y() <= r.center().y() ? 0 : 1;
        }
        return hit;
    }
    return hit;
}

} // namespace PhosphorEngineRuntime
