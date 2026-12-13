// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

// The move of a stashed strip from one context key to another, shared by
// migrateStateKey (engine_context.cpp) and the screen rename
// (engine_screenrename.cpp). The comment in migrateStateKey explains the
// rule: move only over a key with no structure, and merge the cursor, the
// blueprint identity and the consumed set.

#include <PhosphorEngine/EngineTypes.h>
#include <PhosphorScrollEngine/ScrollStashTypes.h>

#include <QHash>
#include <QSet>
#include <QString>

namespace PhosphorScrollEngine {

inline void moveStripStashIfVacant(QHash<PhosphorEngine::PlacementStateKey, StashedStrip>& stash,
                                   QHash<PhosphorEngine::PlacementStateKey, QSet<QString>>& consumed,
                                   const PhosphorEngine::PlacementStateKey& oldKey,
                                   const PhosphorEngine::PlacementStateKey& newKey)
{
    if (stash.contains(oldKey) && stash.value(newKey).isEmpty()) {
        StashedStrip moved = stash.take(oldKey);
        const StashedStrip displaced = stash.value(newKey);
        // Absorb the displaced cursor ONLY when the two cursors are counting
        // against the same blueprint. Either the identities match, or the
        // moved entry has none of its own and takes the displaced one below.
        // Two entries with DIFFERENT valid identities are counting against
        // different templates, and a qMax across them would pair this entry's
        // identity with the other's progress, the pairing that migrateStateKey's
        // comment says must hold.
        const bool sameBlueprint = !moved.blueprintIdentity.isValid() || !displaced.blueprintIdentity.isValid()
            || moved.blueprintIdentity == displaced.blueprintIdentity;
        if (sameBlueprint) {
            moved.blueprintCursor = qMax(moved.blueprintCursor, displaced.blueprintCursor);
        }
        if (!moved.blueprintIdentity.isValid() && displaced.blueprintIdentity.isValid()) {
            moved.blueprintIdentity = displaced.blueprintIdentity;
        }
        // The consumed marker is merged the same way the cursor above was,
        // NOT moved over the top of the destination's. Both sets name ids
        // already restored out of the stash at their key, and the two stashes
        // just became one, so the union is what that one entry has had
        // restored. A plain overwrite dropped the displaced entry's half and a
        // plain move would have been unreachable for it.
        //
        // Intersected with the merged entry's own ids, because
        // restoreFromStripStash drops the pair once the consumed set reaches
        // tileCount(). An id from the displaced entry that names no tile here
        // would inflate the count against a smaller total and retire a stash
        // that still has tiles waiting to be claimed. Every writer of this set
        // keeps it a subset of its stash. The intersect keeps it so.
        QSet<QString> mergedConsumed = consumed.take(oldKey);
        mergedConsumed.unite(consumed.take(newKey));
        if (!mergedConsumed.isEmpty()) {
            QSet<QString> stillStashed;
            for (const StashedColumn& column : std::as_const(moved.columns)) {
                for (const StashedTile& tile : column.tiles) {
                    stillStashed.insert(tile.windowId);
                }
            }
            mergedConsumed.intersect(stillStashed);
        }
        stash.insert(newKey, moved);
        if (!mergedConsumed.isEmpty()) {
            consumed.insert(newKey, mergedConsumed);
        }
    }
}

} // namespace PhosphorScrollEngine
