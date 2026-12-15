// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorEngine/EngineTypes.h>
#include <PhosphorEngine/InteractiveResize.h>
#include <PhosphorScrollEngine/ScrollStrip.h>
#include <PhosphorScrollEngine/ScrollTypes.h>

#include <QPoint>
#include <QRect>
#include <QString>
#include <QStringList>

#include <cstdint>
#include <vector>

namespace PhosphorScrollEngine {

/// Flat generational slot table holding active interactive resize sessions for
/// ScrollEngine. Snapshots the ScrollStrip value and resolved ScrollLayoutParams
/// at beginInteractiveResize() so per-frame updateInteractiveResize() evaluates
/// a local ScrollStrip probe with zero live state mutation or signal emission.
struct ScrollInteractiveResizeTable
{
    struct Slot
    {
        uint32_t generation = 0;
        bool active = false;

        QString windowId;
        PhosphorEngine::PlacementStateKey stateKey;
        PhosphorEngine::ResizeEdges edges;

        ScrollStrip savedStrip;
        ScrollStrip scratchProbe;
        ResolvedStrip scratchResolved;
        int resizedColumnIndex = -1;
        int resizedTileIndex = -1;
        ColumnWidth savedColumnWidth;
        bool savedMaximizedToEdges = false;
        QString savedHeightOwnerId;
        Tile savedTile;
        int savedViewAnchor = 0;
        bool savedViewDetached = false;
        int savedPreMaximizeColumnIdx = -1;
        int totalTileCount = 0;

        ScrollLayoutParams params;
        StripAxis axis = StripAxis::horizontal();
        QRect initialWindowRect;
        int mainExtentBefore = -1;

        bool mainMoved = false;
        bool crossMoved = false;
        int mainSign = 1;
        int crossSign = 1;
        bool keepTrailingEdge = false;

        QStringList mainSettled;
        QStringList crossSettled;

        // Cached for commitInteractiveResize() when finalFrames is omitted.
        // Never read by updateInteractiveResize().
        bool hasUpdate = false;
        QPoint lastDelta;
        QRect lastProposedWindowRect;
    };

    static void initProbe(Slot& slot, const ScrollStrip& strip, int colIdx, const QString& windowId)
    {
        slot.savedStrip = strip;
        slot.scratchProbe = strip;
        slot.resizedColumnIndex = colIdx;
        slot.resizedTileIndex = -1;
        slot.savedViewAnchor = strip.m_viewAnchor;
        slot.savedViewDetached = strip.m_viewDetached;
        slot.savedPreMaximizeColumnIdx = strip.m_preMaximizeColumnIdx;
        slot.totalTileCount = strip.windowCount();
        if (colIdx >= 0 && colIdx < strip.m_columns.size()) {
            const Column& col = strip.m_columns.at(colIdx);
            slot.savedColumnWidth = col.width;
            slot.savedMaximizedToEdges = col.maximizedToEdges;
            slot.savedHeightOwnerId = col.heightOwnerId;
            slot.resizedTileIndex = col.indexOfWindow(windowId);
            if (slot.resizedTileIndex >= 0 && slot.resizedTileIndex < col.tiles.size()) {
                slot.savedTile = col.tiles.at(slot.resizedTileIndex);
            }
            // Detach m_columns and the resized column's tiles once at session start
            // so per-frame updates avoid CoW reallocations on both axes.
            slot.scratchProbe.m_columns.detach();
            slot.scratchProbe.m_columns[colIdx].tiles.detach();
        }
    }

    static void resetProbe(Slot& slot)
    {
        if (slot.resizedColumnIndex >= 0 && slot.resizedColumnIndex < slot.scratchProbe.m_columns.size()) {
            Column& col = slot.scratchProbe.m_columns[slot.resizedColumnIndex];
            col.width = slot.savedColumnWidth;
            col.maximizedToEdges = slot.savedMaximizedToEdges;
            col.heightOwnerId = slot.savedHeightOwnerId;
            if (slot.resizedTileIndex >= 0 && slot.resizedTileIndex < col.tiles.size()) {
                col.tiles[slot.resizedTileIndex] = slot.savedTile;
            }
        } else {
            slot.scratchProbe = slot.savedStrip;
        }
        slot.scratchProbe.m_viewAnchor = slot.savedViewAnchor;
        slot.scratchProbe.m_viewDetached = slot.savedViewDetached;
        slot.scratchProbe.m_preMaximizeColumnIdx = slot.savedPreMaximizeColumnIdx;
    }

    std::vector<Slot> slots;

    PhosphorEngine::ResizeSessionHandle allocate(Slot&& init)
    {
        for (uint32_t i = 0; i < static_cast<uint32_t>(slots.size()); ++i) {
            if (!slots[i].active) {
                uint32_t nextGen = slots[i].generation + 1;
                if (nextGen == 0) {
                    nextGen = 1;
                }
                init.generation = nextGen;
                init.active = true;
                slots[i] = std::move(init);
                return PhosphorEngine::ResizeSessionHandle{i, nextGen, 0};
            }
        }
        const uint32_t idx = static_cast<uint32_t>(slots.size());
        init.generation = 1;
        init.active = true;
        slots.push_back(std::move(init));
        return PhosphorEngine::ResizeSessionHandle{idx, 1, 0};
    }

    Slot* resolve(PhosphorEngine::ResizeSessionHandle handle) noexcept
    {
        if (!handle.isValid() || handle.index >= slots.size()) {
            return nullptr;
        }
        Slot& slot = slots[handle.index];
        if (!slot.active || slot.generation != handle.generation) {
            return nullptr;
        }
        return &slot;
    }

    void release(PhosphorEngine::ResizeSessionHandle handle) noexcept
    {
        if (Slot* slot = resolve(handle)) {
            const uint32_t prevGen = slot->generation;
            *slot = Slot{};
            slot->generation = prevGen + 1;
            if (slot->generation == 0) {
                slot->generation = 1;
            }
            slot->active = false;
        }
    }
};

} // namespace PhosphorScrollEngine
