// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorTiles/SplitTree.h>
#include <PhosphorTiles/AutotileConstants.h>
#include "tileslogging.h"

#include <QHashFunctions>

#include <algorithm>
#include <array>
#include <cstddef>
#include <memory_resource>

namespace PhosphorTiles {

using namespace AutotileDefaults;

namespace {

struct UniqueWindowEntry
{
    const QString* id = nullptr;
    size_t hash = 0;
};

} // anonymous namespace

bool SplitTree::rebuildFromOrder(const QStringList& tiledWindows, qreal defaultSplitRatio)
{
    if (tiledWindows.isEmpty()) {
        clearSlotsKeepCapacity();
        invalidateLegacyView();
        return true;
    }

    alignas(std::max_align_t) std::array<std::byte, 4096> ptrScratch;
    std::pmr::monotonic_buffer_resource ptrArena(ptrScratch.data(), ptrScratch.size());
    std::pmr::vector<const QString*> ptrs(&ptrArena);
    ptrs.reserve(static_cast<size_t>(tiledWindows.size()));
    for (const QString& wid : tiledWindows) {
        ptrs.push_back(&wid);
    }
    return rebuildFromOrderSpan(std::span<const QString* const>(ptrs.data(), ptrs.size()), defaultSplitRatio);
}

bool SplitTree::rebuildFromOrderSpan(std::span<const QString* const> tiledWindows, qreal defaultSplitRatio)
{
    syncFromLegacyIfDirty();

    if (tiledWindows.empty()) {
        clearSlotsKeepCapacity();
        invalidateLegacyView();
        return true;
    }

    alignas(std::max_align_t) std::array<std::byte, 4096> scratch;
    std::pmr::monotonic_buffer_resource arena(scratch.data(), scratch.size());

    // Deduplicate input while preserving order and skipping empty IDs.
    // Cap at MaxRuntimeTreeDepth unique entries while still checking duplicates
    // against the kept set so trailing duplicates do not falsely trigger truncation.
    std::pmr::vector<UniqueWindowEntry> unique(&arena);
    unique.reserve(std::min<size_t>(tiledWindows.size(), static_cast<size_t>(MaxRuntimeTreeDepth)));

    bool truncated = false;
    for (const QString* widPtr : tiledWindows) {
        if (!widPtr || widPtr->isEmpty()) {
            continue;
        }
        const size_t h = qHash(*widPtr);
        bool duplicate = false;
        for (const UniqueWindowEntry& existing : unique) {
            if (existing.hash == h && *existing.id == *widPtr) {
                duplicate = true;
                break;
            }
        }
        if (duplicate) {
            continue;
        }
        if (unique.size() < static_cast<size_t>(MaxRuntimeTreeDepth)) {
            unique.push_back(UniqueWindowEntry{widPtr, h});
        } else {
            truncated = true;
        }
    }

    if (unique.empty()) {
        clearSlotsKeepCapacity();
        invalidateLegacyView();
        return true;
    }

    if (truncated) {
        qCWarning(PhosphorTiles::lcTilesLib)
            << "rebuildFromOrder: truncating" << tiledWindows.size() << "windows to" << MaxRuntimeTreeDepth;
    }

    const size_t leafCount = unique.size();

    // Reserve all required node and leaf storage BEFORE mutating existing slots
    // so an allocation failure leaves the current tree intact.
    reserveNodes(static_cast<int>(leafCount));

    if (leafCount == 1) {
        clearSlotsKeepCapacity();
        invalidateLegacyView();
        m_rootSlot = allocateSlot(*unique[0].id, unique[0].hash, -1, true);
        return !truncated;
    }

    // The rebuilt right-leaning chain has exactly one internal node whose both
    // children are leaves: the pair (unique[leafCount - 2], unique[leafCount - 1]).
    // Check whether the old tree had those exact two windows as direct leaf siblings
    // before clearing existing slots.
    const UniqueWindowEntry& leftLeaf = unique[leafCount - 2];
    const UniqueWindowEntry& rightLeaf = unique[leafCount - 1];
    bool matchedPair = false;
    qreal matchedRatio = DefaultSplitRatio;
    bool matchedHorizontal = false;

    for (size_t i = 0; i < m_flags.size(); ++i) {
        if ((m_flags[i] & FlagAlive) == 0) {
            continue;
        }
        const int32_t first = m_firstChild[i];
        const int32_t second = m_secondChild[i];
        if (!isSlotLeaf(first) || !isSlotLeaf(second)) {
            continue;
        }
        const auto firstIdx = static_cast<size_t>(first);
        const auto secondIdx = static_cast<size_t>(second);
        const int32_t firstLeafIdx = m_slotToLeafIdx[firstIdx];
        const int32_t secondLeafIdx = m_slotToLeafIdx[secondIdx];
        const size_t firstHash =
            (firstLeafIdx >= 0) ? m_leafHashes[static_cast<size_t>(firstLeafIdx)] : qHash(m_windowIds[firstIdx]);
        const size_t secondHash =
            (secondLeafIdx >= 0) ? m_leafHashes[static_cast<size_t>(secondLeafIdx)] : qHash(m_windowIds[secondIdx]);
        const bool forward = (firstHash == leftLeaf.hash && secondHash == rightLeaf.hash
                              && m_windowIds[firstIdx] == *leftLeaf.id && m_windowIds[secondIdx] == *rightLeaf.id);
        const bool reverse = (firstHash == rightLeaf.hash && secondHash == leftLeaf.hash
                              && m_windowIds[firstIdx] == *rightLeaf.id && m_windowIds[secondIdx] == *leftLeaf.id);
        if (forward || reverse) {
            matchedPair = true;
            matchedRatio = std::clamp(m_splitRatios[i], MinSplitRatio, MaxSplitRatio);
            matchedHorizontal = (m_flags[i] & FlagHorizontal) != 0;
            break;
        }
    }

    // Rebuild a fresh right-leaning tree directly in O(N), reusing pre-reserved slot storage.
    clearSlotsKeepCapacity();
    invalidateLegacyView();

    const qreal initialRatio =
        (defaultSplitRatio > 0.0) ? std::clamp(defaultSplitRatio, MinSplitRatio, MaxSplitRatio) : DefaultSplitRatio;

    int32_t parentInternal = -1;
    bool nextHorizontal = m_rootSplitHorizontal;
    int32_t lastInternal = -1;

    for (size_t i = 0; i + 1 < leafCount; ++i) {
        const int32_t internalSlot = allocateSlot(QString{}, 0, parentInternal, false);
        const auto internalIdx = static_cast<size_t>(internalSlot);
        m_flags[internalIdx] = FlagAlive | (nextHorizontal ? FlagHorizontal : uint8_t{0});
        m_splitRatios[internalIdx] = initialRatio;

        if (parentInternal < 0) {
            m_rootSlot = internalSlot;
        } else {
            m_secondChild[static_cast<size_t>(parentInternal)] = internalSlot;
        }

        const int32_t firstLeaf = allocateSlot(*unique[i].id, unique[i].hash, internalSlot, true);
        m_firstChild[internalIdx] = firstLeaf;

        parentInternal = internalSlot;
        lastInternal = internalSlot;
        nextHorizontal = !nextHorizontal;
    }

    const int32_t finalLeaf = allocateSlot(*unique[leafCount - 1].id, unique[leafCount - 1].hash, lastInternal, true);
    m_secondChild[static_cast<size_t>(lastInternal)] = finalLeaf;

    if (matchedPair) {
        const auto lastIdx = static_cast<size_t>(lastInternal);
        m_splitRatios[lastIdx] = matchedRatio;
        if (matchedHorizontal) {
            m_flags[lastIdx] |= FlagHorizontal;
        } else {
            m_flags[lastIdx] &= static_cast<uint8_t>(~FlagHorizontal);
        }
    }

    return !truncated;
}

} // namespace PhosphorTiles
