// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// ScrollStrip::stripModel: the whole-strip description a strip MAP renders.
// Its own translation unit, beside scrollstrip_relayout.cpp where the position
// walks it reuses live, because it answers a reader's question rather than
// resolving the layout.

#include <PhosphorScrollEngine/ScrollStrip.h>

namespace PhosphorScrollEngine {

ScrollStripModel ScrollStrip::stripModel(const ScrollLayoutParams& params) const
{
    // One relayout provides viewOffset, stripExtent, and each visible column's
    // resolved main extent and tile cross extents in ascending columnIndex order.
    const ResolvedStrip resolved = relayout(params);

    ScrollStripModel model;
    model.axis = params.axis;
    model.viewportPx = params.axis.mainSize(params.workArea);
    model.viewOffsetPx = resolved.viewOffset;
    model.stripExtentPx = resolved.stripExtent;
    model.activeColumn = m_activeColumnIdx;

    int mainPos = 0;
    int resolvedCursor = 0;
    const int resolvedCount = static_cast<int>(resolved.columns.size());
    model.columns.reserve(m_columns.size());
    for (int i = 0; i < m_columns.size(); ++i) {
        const Column& column = m_columns.at(i);
        const ResolvedColumn* resolvedColumn = nullptr;
        while (resolvedCursor < resolvedCount && resolved.columns.at(resolvedCursor).columnIndex < i) {
            ++resolvedCursor;
        }
        if (resolvedCursor < resolvedCount && resolved.columns.at(resolvedCursor).columnIndex == i) {
            resolvedColumn = &resolved.columns.at(resolvedCursor);
            ++resolvedCursor;
        }

        ScrollStripModelColumn out;
        out.index = i;
        out.stripPosPx = mainPos;
        out.extentPx = resolvedColumn ? params.axis.mainSize(resolvedColumn->rect) : 0;
        out.display = column.display;
        out.activeTile = column.activeTileIdx;
        out.maximized = column.maximizedToEdges;
        out.linkId = column.linkId;
        if (out.extentPx > 0) {
            mainPos += out.extentPx + params.gap;
        }

        out.tiles.reserve(column.tiles.size());
        for (const Tile& tile : column.tiles) {
            ScrollStripModelTile outTile;
            outTile.windowId = tile.windowId;
            outTile.minimized = tile.minimized;
            if (resolvedColumn) {
                for (const ResolvedTile& resolvedTile : resolvedColumn->tiles) {
                    if (resolvedTile.windowId == tile.windowId) {
                        outTile.crossPx = params.axis.crossSize(resolvedTile.rect);
                        break;
                    }
                }
            }
            out.tiles.append(outTile);
        }
        model.columns.append(out);
    }
    return model;
}

} // namespace PhosphorScrollEngine
