// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The open-claim bookkeeping and the live-sibling predicate of
// WindowPlacementStore, split out of WindowPlacementStore.cpp by concern: who
// may read which record during one open (claimForOpen / pairingAllows), how a
// claim is released, and the one predicate every live-sibling exclusion in
// the store shares.

#include <PhosphorEngine/WindowPlacementStore.h>
#include <PhosphorIdentity/WindowId.h>
#include "FlatStringIndex.h"

#include <utility>

namespace PhosphorEngine {

namespace {
using PhosphorIdentity::WindowId::sameWindowInstance;
} // namespace

bool WindowPlacementStore::pairingAllows(QStringView windowId, uint32_t candidateSlot) const noexcept
{
    if (m_claimInstances.empty()) {
        return true;
    }
    const QStringView instance = Detail::extractInstanceView(windowId);
    const uint32_t claimDense = Detail::flatIndexFind(m_openPairingBuckets, m_openPairingCount, instance,
                                                      [this](uint32_t idx) noexcept -> QStringView {
                                                          return QStringView(m_claimInstances[idx]);
                                                      });
    if (claimDense != Detail::kFlatIndexEmpty) {
        const uint32_t claimedSlot = m_claimSlots[claimDense];
        if (claimedSlot >= m_slotToDense.size() || m_slotToDense[claimedSlot] < 0
            || m_slotClaimDense[claimedSlot] != static_cast<int32_t>(claimDense)) {
            return true;
        }
        return candidateSlot == claimedSlot;
    }
    const int32_t ownerDense = m_slotClaimDense[candidateSlot];
    return ownerDense < 0 || QStringView(m_claimInstances[static_cast<std::size_t>(ownerDense)]) == instance;
}

void WindowPlacementStore::removeClaimDense(std::size_t claimDense) noexcept
{
    const uint32_t slot = m_claimSlots[claimDense];
    if (slot < m_slotClaimDense.size()) {
        m_slotClaimDense[slot] = -1;
    }
    Detail::flatIndexEraseByKeyAndValue(m_openPairingBuckets, m_openPairingCount,
                                        QStringView(m_claimInstances[claimDense]), static_cast<uint32_t>(claimDense));

    const std::size_t last = m_claimInstances.size() - 1;
    if (claimDense != last) {
        m_claimInstances[claimDense] = std::move(m_claimInstances[last]);
        m_claimSlots[claimDense] = m_claimSlots[last];
        const uint32_t movedSlot = m_claimSlots[claimDense];
        if (movedSlot < m_slotClaimDense.size()) {
            m_slotClaimDense[movedSlot] = static_cast<int32_t>(claimDense);
        }
        Detail::flatIndexReplaceValue(m_openPairingBuckets, m_openPairingCount,
                                      QStringView(m_claimInstances[claimDense]), static_cast<uint32_t>(last),
                                      static_cast<uint32_t>(claimDense));
    }
    m_claimInstances.pop_back();
    m_claimSlots.pop_back();
}

void WindowPlacementStore::dropClaimsNaming(uint32_t slot) noexcept
{
    if (slot >= m_slotClaimDense.size()) {
        return;
    }
    const int32_t claimDense = m_slotClaimDense[slot];
    if (claimDense < 0) {
        return;
    }
    removeClaimDense(static_cast<std::size_t>(claimDense));
}

void WindowPlacementStore::setOpenClaim(const QString& instanceId, uint32_t targetSlot)
{
    if (m_slotClaimDense[targetSlot] >= 0) {
        removeClaimDense(static_cast<std::size_t>(m_slotClaimDense[targetSlot]));
    }
    const uint32_t existing = Detail::flatIndexFind(m_openPairingBuckets, m_openPairingCount, QStringView(instanceId),
                                                    [this](uint32_t idx) noexcept -> QStringView {
                                                        return QStringView(m_claimInstances[idx]);
                                                    });
    if (existing != Detail::kFlatIndexEmpty) {
        removeClaimDense(static_cast<std::size_t>(existing));
    }

    const std::size_t claimDense = m_claimInstances.size();
    m_claimInstances.push_back(instanceId);
    m_claimSlots.push_back(targetSlot);
    m_slotClaimDense[targetSlot] = static_cast<int32_t>(claimDense);
    Detail::flatIndexUpsert(m_openPairingBuckets, m_openPairingCount, QStringView(m_claimInstances[claimDense]),
                            static_cast<uint32_t>(claimDense), [this](uint32_t idx) noexcept -> QStringView {
                                return QStringView(m_claimInstances[idx]);
                            });
}

bool WindowPlacementStore::boundToLiveOther(const QString& askingWindowId, const WindowPlacement& p) const
{
    return m_liveInstanceProbe && m_liveInstanceProbe(p.windowId) && !sameWindowInstance(p.windowId, askingWindowId);
}

void WindowPlacementStore::releaseOpenClaim(const QString& windowId)
{
    if (windowId.isEmpty() || m_claimInstances.empty()) {
        return;
    }
    const QStringView instance = Detail::extractInstanceView(QStringView(windowId));
    const uint32_t claimDense = Detail::flatIndexFind(m_openPairingBuckets, m_openPairingCount, instance,
                                                      [this](uint32_t idx) noexcept -> QStringView {
                                                          return QStringView(m_claimInstances[idx]);
                                                      });
    if (claimDense == Detail::kFlatIndexEmpty) {
        return;
    }
    removeClaimDense(static_cast<std::size_t>(claimDense));
}

void WindowPlacementStore::moveOpenClaim(const QString& windowId, const QString& closedWindowId)
{
    if (windowId.isEmpty()) {
        return;
    }
    // The own record of a window is final (claimForOpenImpl()).
    for (uint32_t own = findFirstMatchingSlot(QStringView(windowId)); own != InvalidSlot;
         own = m_nextSameKeySlot[own]) {
        if ((m_flags[static_cast<std::size_t>(m_slotToDense[own])] & FlagHasEngines) != 0) {
            return;
        }
    }
    const uint32_t slot = closedWindowId.isEmpty() ? InvalidSlot : findFirstMatchingSlot(QStringView(closedWindowId));
    if (slot == InvalidSlot || (m_flags[static_cast<std::size_t>(m_slotToDense[slot])] & FlagHasRestorable) == 0) {
        releaseOpenClaim(windowId);
        return;
    }
    setOpenClaim(Detail::extractInstanceView(QStringView(windowId)).toString(), slot);
}

int WindowPlacementStore::releaseOpenClaimsExcept(const QSet<QString>& aliveInstanceIds)
{
    int released = 0;
    for (std::size_t i = m_claimInstances.size(); i > 0; --i) {
        const std::size_t idx = i - 1;
        if (!aliveInstanceIds.contains(m_claimInstances[idx])) {
            removeClaimDense(idx);
            ++released;
        }
    }
    return released;
}

std::optional<WindowPlacement> WindowPlacementStore::claimForOpen(const QString& windowId, const QString& appId)
{
    return claimForOpenImpl(windowId, appId, /*ownRecordFinal=*/false, QString(), {});
}

std::optional<WindowPlacement>
WindowPlacementStore::claimForOpen(const QString& windowId, const QString& appId, const QString& openingScreenId,
                                   const std::function<bool(const WindowPlacement&)>& restorableHere)
{
    return claimForOpenImpl(windowId, appId, /*ownRecordFinal=*/true, openingScreenId, restorableHere);
}

std::optional<WindowPlacement>
WindowPlacementStore::claimForOpenImpl(const QString& windowId, const QString& appId, bool ownRecordFinal,
                                       const QString& openingScreenId,
                                       const std::function<bool(const WindowPlacement&)>& restorableHere)
{
    if (windowId.isEmpty()) {
        return std::nullopt;
    }
    const QStringView instanceView = Detail::extractInstanceView(QStringView(windowId));

    // Idempotent: an instance that already claimed keeps the same record in O(1).
    const uint32_t existingClaim = Detail::flatIndexFind(m_openPairingBuckets, m_openPairingCount, instanceView,
                                                         [this](uint32_t idx) noexcept -> QStringView {
                                                             return QStringView(m_claimInstances[idx]);
                                                         });
    if (existingClaim != Detail::kFlatIndexEmpty) {
        const uint32_t claimedSlot = m_claimSlots[existingClaim];
        if (claimedSlot < m_slotToDense.size() && m_slotToDense[claimedSlot] >= 0) {
            return m_records[static_cast<std::size_t>(m_slotToDense[claimedSlot])];
        }
        removeClaimDense(static_cast<std::size_t>(existingClaim));
    }

    // 1. The window's own record, when an engine has ever captured it (O(1) key lookup).
    for (uint32_t slot = findFirstMatchingSlot(QStringView(windowId)); slot != InvalidSlot;
         slot = m_nextSameKeySlot[slot]) {
        const std::size_t dense = static_cast<std::size_t>(m_slotToDense[slot]);
        if ((m_flags[dense] & FlagHasEngines) == 0) {
            continue;
        }
        if ((m_flags[dense] & FlagHasRestorable) != 0) {
            const QString instance = instanceView.size() == windowId.size() ? windowId : instanceView.toString();
            setOpenClaim(instance, slot);
            return m_records[dense];
        }
        if (ownRecordFinal) {
            return std::nullopt;
        }
    }

    // 2. Newest unclaimed record in the appId bucket that no live sibling owns.
    if (appId.isEmpty()) {
        return std::nullopt;
    }
    const uint32_t bucketIdx = findAppBucket(QStringView(appId));
    if (bucketIdx == InvalidSlot) {
        return std::nullopt;
    }

    uint32_t bestSlot = InvalidSlot;
    quint64 bestSeq = 0;
    for (const uint32_t slot : m_appBucketSlots[bucketIdx]) {
        const std::size_t dense = static_cast<std::size_t>(m_slotToDense[slot]);
        if ((m_flags[dense] & FlagHasRestorable) == 0) {
            continue;
        }
        if (sameWindowInstance(m_windowIds[dense], windowId)) {
            continue;
        }
        const WindowPlacement& p = m_records[dense];
        if (boundToLiveOther(windowId, p)) {
            continue;
        }
        const int32_t ownerDense = m_slotClaimDense[slot];
        if (ownerDense >= 0 && QStringView(m_claimInstances[static_cast<std::size_t>(ownerDense)]) != instanceView) {
            continue;
        }
        if (!openingScreenId.isEmpty() && !p.screenId.isEmpty()
            && !PhosphorIdentity::VirtualScreenId::samePhysical(p.screenId, openingScreenId)) {
            continue;
        }
        if (restorableHere && !restorableHere(p)) {
            continue;
        }
        if (bestSlot == InvalidSlot || m_sequences[dense] > bestSeq) {
            bestSlot = slot;
            bestSeq = m_sequences[dense];
        }
    }
    if (bestSlot == InvalidSlot) {
        return std::nullopt;
    }
    const QString instance = instanceView.size() == windowId.size() ? windowId : instanceView.toString();
    setOpenClaim(instance, bestSlot);
    return m_records[static_cast<std::size_t>(m_slotToDense[bestSlot])];
}

} // namespace PhosphorEngine
