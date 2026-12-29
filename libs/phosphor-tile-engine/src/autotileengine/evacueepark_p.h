// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorEngine/EngineTypes.h>
#include <PhosphorTileEngine/AutotileEngineTypes.h>
#include <PhosphorTiles/AutotileConstants.h>

#include <QHash>
#include <QJsonObject>
#include <QSet>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QVector>

namespace PhosphorTileEngine {

/// One window's saved share in a memory algorithm's SplitTree when its output went away.
struct ParkedSplitShare
{
    qreal ratio = PhosphorTiles::AutotileDefaults::DefaultSplitRatio;
    int depth = 0; ///< Depth of the parent split node (0 = root)
    bool first = true; ///< True when this window was firstChild of its parent split
    quint64 epoch = 0; ///< TileEvacueePark::splitMemoryEpoch when captured
};

/// Per-window split shares stashed when a parked or granted context leaves autotile
/// (paired with AutotileEngine::m_stashedOrders).
struct StashedSplitShares
{
    QString algorithmId;
    bool ownAlgorithm = false;
    QHash<QString, ParkedSplitShare> shares;
};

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
    /// Each tiled window's split share in a layout with memory.
    QHash<QString, ParkedSplitShare> splitShares;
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
    QHash<QString, ParkedSplitShare> splitShares;
    QHash<QString, QSize> minSizes;
};

/// Recorded original parent split depth of a leaf restored from an evacuee park.
struct AppliedSplitDepth
{
    int depth = 0;
    quint64 epoch = 0;
};

/// The autotile engine's evacuee park, per disconnected physical output.
struct TileEvacueePark
{
    QHash<QString, QVector<ParkedTileContext>> byOutput;
    QHash<PhosphorEngine::TilingStateKey, GrantedTileContext> grants;
    quint64 lastParkNumber = 0;
    /// Monotonic epoch bumped whenever a context switches away from a memory algorithm.
    quint64 splitMemoryEpoch = 1;
    /// Highest epoch at which the global algorithm lost split memory.
    quint64 globalMemoryResetEpoch = 0;
    /// Highest epoch at which a context lost split memory. Shares captured earlier are expired.
    QHash<PhosphorEngine::TilingStateKey, quint64> memoryResetEpoch;
    /// Returning windows' split shares waiting until a split node is formed in the live tree.
    QHash<PhosphorEngine::TilingStateKey, QHash<QString, ParkedSplitShare>> waitingShares;
    /// Original split-parent depth of leaves restored into a partial tree.
    QHash<PhosphorEngine::TilingStateKey, QHash<QString, AppliedSplitDepth>> appliedDepths;
    /// Per-window split shares stashed when a parked or granted context leaves autotile.
    QHash<PhosphorEngine::TilingStateKey, StashedSplitShares> stashedShares;
};

} // namespace PhosphorTileEngine
