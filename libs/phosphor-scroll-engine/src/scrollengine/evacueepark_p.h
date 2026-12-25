// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorEngine/EngineTypes.h>
#include <PhosphorScrollEngine/ScrollStashTypes.h>

#include <QHash>
#include <QSize>
#include <QString>

#include <functional>
#include <optional>

namespace PhosphorScrollEngine {

/// The scroll engine's evacuee park. Each parked context's structure is a
/// strip stash under its own key; this records which windows each parked
/// context still owes, per disconnected physical output.
struct ScrollEvacueePark
{
    /// How a context held a window when it was parked. A window can float on one desktop and have a column on
    /// another. The float of an engine (FloatRestore::engineDecided) has its own value, because the release forgets
    /// that mark, and a return without it records the float as the user's.
    enum class Seat {
        Tile,
        UserFloat,
        EngineFloat,
    };

    /// The windows that each parked context still owes, each with its seat there.
    using Context = QHash<QString, Seat>;
    QHash<QString, QHash<PhosphorEngine::PlacementStateKey, Context>> byOutput;
    /// The number of the last park of each output. A later park has a higher one.
    QHash<QString, quint64> parkNumbers;
    quint64 lastParkNumber = 0;
    /// Each parked window's minimum size, which the release forgot.
    QHash<QString, QSize> minSizes;
    /// Each parked window's committed extents (ScrollEngine::m_committedExtents),
    /// which the release forgot too. Carried like the minimum: a park is a
    /// round trip, not a migration, so the window comes back held to what its
    /// client already said. Kept while a context owes the window or a grant
    /// waits for it, since a granted window arrives through the open path
    /// later (insertOpenedWindow puts the entry back when it takes the grant).
    QHash<QString, CommittedExtent> committed;
    /// Windows KWin returned while their screen was not scrolling yet, per
    /// context, each with its seat there. The window's arrival
    /// in that context takes its grant (insertOpenedWindow). A float has no
    /// tile in the parked stash, so its grant carries the verdict and the
    /// arrival seats it floating where it stands. A tile's grant keeps the
    /// stash under that key parked until the tile arrives to claim it.
    QHash<PhosphorEngine::PlacementStateKey, Context> grants;

    /// Whether any parked context still owes @p windowId (canonical).
    bool owes(const QString& windowId) const;
    /// Whether a parked context under @p key still owes @p windowId.
    bool owesUnder(const PhosphorEngine::PlacementStateKey& key, const QString& windowId) const;
    /// Whether a tile granted under @p key has not arrived yet.
    bool hasTileGrant(const PhosphorEngine::PlacementStateKey& key) const;
    /// Drop @p windowId's minimum size once no parked context owes it, and its
    /// committed extents once no grant waits for it either.
    void forgetUnowed(const QString& windowId);
    /// Whether a grant under any key waits for @p windowId.
    bool hasGrantFor(const QString& windowId) const;
    /// Drop @p windowId's committed extents once no parked context owes it and
    /// no grant waits for it.
    void forgetCommittedIfUnheld(const QString& windowId);
    /// Drop every parked context @p gone accepts, and the side entries of each
    /// window none still owes, and the grants under a dropped key. The stash
    /// under a dropped key is the caller's.
    void dropContextsWhere(const std::function<bool(const PhosphorEngine::PlacementStateKey&)>& gone);
    /// Take @p windowId's grant under @p key: the seat it was parked with,
    /// or nothing when it holds no grant there.
    std::optional<Seat> takeGrant(const PhosphorEngine::PlacementStateKey& key, const QString& windowId);
    /// Drop the grants under every key @p gone accepts: @p windowId's only, or
    /// every window's when it is empty.
    void dropGrantsWhere(const QString& windowId,
                         const std::function<bool(const PhosphorEngine::PlacementStateKey&)>& gone);
};

} // namespace PhosphorScrollEngine
