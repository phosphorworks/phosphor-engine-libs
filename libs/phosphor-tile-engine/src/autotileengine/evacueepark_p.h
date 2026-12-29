// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorEngine/EngineTypes.h>
#include <PhosphorTileEngine/AutotileEngineTypes.h>
#include <PhosphorTiles/SplitTree.h>

#include <QHash>
#include <QJsonObject>
#include <QSet>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QVector>

#include <memory>

namespace PhosphorTileEngine {

/// One tiling context of an output that disconnected, as it stood when the
/// output went away.
struct ParkedTileContext
{
    PhosphorEngine::TilingStateKey key;
    /// The park that made this context. A later park of the output has a higher number.
    quint64 parkNumber = 0;
    /// windowOrder(), floats included: what a re-seat counts predecessors in.
    QStringList order;
    /// The saved position of each window that a restart gave back. The windows come one at a time.
    QHash<QString, int> savedPositions;
    /// The user's floats; an overflow float is parked as a tile.
    QSet<QString> floating;
    /// Those of @ref floating that are not the word of the user (AutotileEngine::markEngineFloat).
    QSet<QString> engineFloats;
    /// Windows not yet re-seated or dropped.
    QSet<QString> pending;
    /// The user's own tuning of the context, handed back once with the first
    /// window the context takes back.
    KeptTuning tuning;
    QJsonObject scriptState;
    /// The resizes of the user in a layout with memory. Shared, because the vector of the contexts copies.
    std::shared_ptr<PhosphorTiles::SplitTree> splitTree;
    /// Each pending window's minimum. The release forgets the minimum, and
    /// windowMinSizeUpdated writes a new one here while the window is away.
    QHash<QString, QSize> minSizes;
};

/// Places granted to windows that returned on a hidden autotile context whose
/// screen was not tiling yet, keyed by the returned context.
struct GrantedTileContext
{
    QStringList order;
    QHash<QString, int> savedPositions;
    QSet<QString> floating;
    QSet<QString> engineFloats;
    QSet<QString> windows;
    KeptTuning tuning;
    QJsonObject scriptState;
    std::shared_ptr<PhosphorTiles::SplitTree> splitTree;
    QHash<QString, QSize> minSizes;
};

/// The autotile engine's evacuee park, per disconnected physical output.
struct TileEvacueePark
{
    QHash<QString, QVector<ParkedTileContext>> byOutput;
    QHash<PhosphorEngine::TilingStateKey, GrantedTileContext> grants;
    quint64 lastParkNumber = 0;
};

} // namespace PhosphorTileEngine
