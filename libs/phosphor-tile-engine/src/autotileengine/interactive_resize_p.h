// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorEngine/EngineTypes.h>
#include <PhosphorEngine/InteractiveResize.h>
#include <PhosphorLayoutApi/EdgeGaps.h>
#include <PhosphorTiles/SplitTreeResize.h>
#include <PhosphorTiles/TilingParams.h>
#include <PhosphorTiles/TilingState.h>

#include <QJsonObject>
#include <QPoint>
#include <QRect>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QVarLengthArray>
#include <QVariantMap>
#include <QVector>

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace PhosphorTileEngine {

/// Flat generational slot table holding active interactive resize sessions for
/// AutotileEngine. Snapshots read-only geometry and constraint data at
/// beginInteractiveResize() so per-frame updateInteractiveResize() runs without
/// mutating live engine state. Tier A reuses pre-reserved scratch buffers for
/// pure array math. Tier B reuses a persistent signal-blocked scratch
/// TilingState owned by the slot.
struct TileInteractiveResizeTable
{
    struct EdgeBinding
    {
        PhosphorTiles::SplitTree::Edge edge = PhosphorTiles::SplitTree::Edge::Right;
        int32_t splitNodeIndex = -1;
        QRect splitRect;
        int initialEdgePos = 0;
    };

    struct Slot
    {
        uint32_t generation = 0;
        bool active = false;
        bool isTreeMode = false;

        QString windowId;
        QString screenId;
        PhosphorEngine::PlacementStateKey stateKey;
        PhosphorEngine::ResizeEdges edges;

        QRect screenRect;
        QRect contentArea;
        int innerGap = 0;
        bool respectMinSizes = true;
        bool supportsMinSizes = true;
        bool producesOverlappingZones = false;
        bool supportsResizeHook = false;

        QStringList tiledWindows;
        QVector<QRect> initialZones;
        QVector<QSize> leafMinSizes;
        QVector<QSize> minSizesForClamp;
        QRect initialWindowRect;
        int windowIndex = -1;

        // Tier A (SplitTree) snapshot and reusable per-frame scratch buffers
        PhosphorTiles::FlatSplitTree flatTree;
        QVector<PhosphorTiles::SplitRatioOverride> savedRatios;
        QVarLengthArray<EdgeBinding, 2> edgeBindings;
        QVector<PhosphorTiles::SplitRatioOverride> scratchOverrides;
        QVector<QRect> scratchZones;

        // Tier B (non-tree resize hook) snapshot and reusable scratch state
        QString algorithmId;
        ::PhosphorLayout::EdgeGaps outerGaps;
        qreal savedSplitRatio = PhosphorTiles::AutotileDefaults::DefaultSplitRatio;
        int savedMasterCount = PhosphorTiles::AutotileDefaults::DefaultMasterCount;
        bool screenPortrait = false;
        QString focusedWindow;
        int focusedIndex = -1;
        QVector<PhosphorTiles::WindowInfo> windowInfos;
        PhosphorTiles::TilingScreenInfo screenInfo;
        QVariantMap customParams;
        QJsonObject savedScriptState;
        std::unique_ptr<PhosphorTiles::TilingState> scratchPreviewState;
        PhosphorTiles::TilingParams cachedTilingParams;

        // Last proposal delta/overrides for commitInteractiveResize() when
        // finalFrames is omitted (e.g. keyboard resize step). Never read by
        // updateInteractiveResize(), which always computes from initial snapshot.
        bool hasUpdate = false;
        QPoint lastDelta;
        QRect lastProposedRect;
        QRect lastProposedFrame;
        QVector<PhosphorTiles::SplitRatioOverride> lastOverrides;
    };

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

} // namespace PhosphorTileEngine
