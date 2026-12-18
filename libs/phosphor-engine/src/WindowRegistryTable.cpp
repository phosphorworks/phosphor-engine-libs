// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngine/WindowRegistryTable.h>
#include "FlatStringIndex.h"

#include <algorithm>
#include <array>
#include <utility>

namespace PhosphorEngine {

namespace {

constexpr std::size_t kStackAppMatchLimit = 64;

struct AppMatch
{
    uint64_t seq;
    std::size_t denseIdx;
};

void packOptionalFlag(const std::optional<bool>& field, uint32_t bit, uint32_t& present, uint32_t& values) noexcept
{
    if (field.has_value()) {
        present |= bit;
        if (*field) {
            values |= bit;
        }
    }
}

void packFlags(const WindowMetadata& m, uint32_t& present, uint32_t& values, uint32_t bitMinimized,
               uint32_t bitDemandingAttention, uint32_t bitFullscreen, uint32_t bitSticky, uint32_t bitMaximized,
               uint32_t bitFocused, uint32_t bitTransient, uint32_t bitNotification, uint32_t bitKeepAbove,
               uint32_t bitKeepBelow, uint32_t bitSkipTaskbar, uint32_t bitSkipPager, uint32_t bitSkipSwitcher,
               uint32_t bitModal, uint32_t bitHasDecoration, uint32_t bitResizable, uint32_t bitMovable,
               uint32_t bitMaximizable, uint32_t bitAxisMaximized) noexcept
{
    present = 0;
    values = 0;
    packOptionalFlag(m.isMinimized, bitMinimized, present, values);
    packOptionalFlag(m.isDemandingAttention, bitDemandingAttention, present, values);
    packOptionalFlag(m.isFullscreen, bitFullscreen, present, values);
    packOptionalFlag(m.isSticky, bitSticky, present, values);
    packOptionalFlag(m.isMaximized, bitMaximized, present, values);
    packOptionalFlag(m.isFocused, bitFocused, present, values);
    packOptionalFlag(m.isTransient, bitTransient, present, values);
    packOptionalFlag(m.isNotification, bitNotification, present, values);
    packOptionalFlag(m.keepAbove, bitKeepAbove, present, values);
    packOptionalFlag(m.keepBelow, bitKeepBelow, present, values);
    packOptionalFlag(m.skipTaskbar, bitSkipTaskbar, present, values);
    packOptionalFlag(m.skipPager, bitSkipPager, present, values);
    packOptionalFlag(m.skipSwitcher, bitSkipSwitcher, present, values);
    packOptionalFlag(m.isModal, bitModal, present, values);
    packOptionalFlag(m.hasDecoration, bitHasDecoration, present, values);
    packOptionalFlag(m.isResizable, bitResizable, present, values);
    packOptionalFlag(m.isMovable, bitMovable, present, values);
    packOptionalFlag(m.isMaximizable, bitMaximizable, present, values);
    packOptionalFlag(m.isAxisMaximized, bitAxisMaximized, present, values);
}

template<typename EmitFn>
void forEachAppIdMatch(QStringView appId, const std::vector<uint64_t>& appIdHashes,
                       const std::vector<uint64_t>& appIndexSeq, const std::vector<QString>& appIds, const EmitFn& emit)
{
    if (appId.isEmpty() || appIdHashes.empty()) {
        return;
    }

    const uint64_t targetHash = Detail::hashStringView(appId);
    const std::size_t n = appIdHashes.size();
    const uint64_t* hashes = appIdHashes.data();
    const uint64_t* seqs = appIndexSeq.data();

    std::array<AppMatch, kStackAppMatchLimit> stackMatches;
    std::size_t stackCount = 0;
    std::vector<AppMatch> heapMatches;
    bool sortedDesc = true;
    uint64_t prevSeq = std::numeric_limits<uint64_t>::max();

    for (std::size_t k = n; k > 0; --k) {
        const std::size_t i = k - 1;
        if (hashes[i] != targetHash || QStringView(appIds[i]) != appId) {
            continue;
        }
        const uint64_t seq = seqs[i];
        if (seq > prevSeq) {
            sortedDesc = false;
        }
        prevSeq = seq;
        const AppMatch match{seq, i};
        if (heapMatches.empty() && stackCount < kStackAppMatchLimit) {
            stackMatches[stackCount++] = match;
        } else {
            if (heapMatches.empty()) {
                heapMatches.reserve(stackCount + 16);
                heapMatches.insert(heapMatches.end(), stackMatches.begin(),
                                   stackMatches.begin() + static_cast<std::ptrdiff_t>(stackCount));
            }
            heapMatches.push_back(match);
        }
    }

    const auto byNewest = [](const AppMatch& a, const AppMatch& b) noexcept {
        return a.seq > b.seq;
    };

    if (!heapMatches.empty()) {
        if (!sortedDesc) {
            std::sort(heapMatches.begin(), heapMatches.end(), byNewest);
        }
        emit(heapMatches.data(), heapMatches.size());
        return;
    }

    if (stackCount == 0) {
        return;
    }
    if (!sortedDesc && stackCount > 1) {
        std::sort(stackMatches.begin(), stackMatches.begin() + static_cast<std::ptrdiff_t>(stackCount), byNewest);
    }
    emit(stackMatches.data(), stackCount);
}

} // namespace

WindowRegistryTable::WindowRegistryTable() = default;
WindowRegistryTable::~WindowRegistryTable() = default;

WindowRegistryTable::WindowRegistryTable(WindowRegistryTable&& other) noexcept
    : m_flagPresentMask(std::move(other.m_flagPresentMask))
    , m_flagValueMask(std::move(other.m_flagValueMask))
    , m_virtualDesktop(std::move(other.m_virtualDesktop))
    , m_denseToSlot(std::move(other.m_denseToSlot))
    , m_appIdHashes(std::move(other.m_appIdHashes))
    , m_appIndexSeq(std::move(other.m_appIndexSeq))
    , m_instanceIds(std::move(other.m_instanceIds))
    , m_appIds(std::move(other.m_appIds))
    , m_activities(std::move(other.m_activities))
    , m_virtualDesktops(std::move(other.m_virtualDesktops))
    , m_activitiesLists(std::move(other.m_activitiesLists))
    , m_coldMetadata(std::move(other.m_coldMetadata))
    , m_slotToDense(std::move(other.m_slotToDense))
    , m_generations(std::move(other.m_generations))
    , m_freeSlots(std::move(other.m_freeSlots))
    , m_recordBuckets(std::move(other.m_recordBuckets))
    , m_recordBucketCount(std::exchange(other.m_recordBucketCount, 0))
    , m_canonicalKeys(std::move(other.m_canonicalKeys))
    , m_canonicalValues(std::move(other.m_canonicalValues))
    , m_canonicalBuckets(std::move(other.m_canonicalBuckets))
    , m_canonicalBucketCount(std::exchange(other.m_canonicalBucketCount, 0))
    , m_nextAppIndexSeq(std::exchange(other.m_nextAppIndexSeq, 1))
{
}

WindowRegistryTable& WindowRegistryTable::operator=(WindowRegistryTable&& other) noexcept
{
    if (this == &other) {
        return *this;
    }
    m_flagPresentMask = std::move(other.m_flagPresentMask);
    m_flagValueMask = std::move(other.m_flagValueMask);
    m_virtualDesktop = std::move(other.m_virtualDesktop);
    m_denseToSlot = std::move(other.m_denseToSlot);
    m_appIdHashes = std::move(other.m_appIdHashes);
    m_appIndexSeq = std::move(other.m_appIndexSeq);
    m_instanceIds = std::move(other.m_instanceIds);
    m_appIds = std::move(other.m_appIds);
    m_activities = std::move(other.m_activities);
    m_virtualDesktops = std::move(other.m_virtualDesktops);
    m_activitiesLists = std::move(other.m_activitiesLists);
    m_coldMetadata = std::move(other.m_coldMetadata);
    m_slotToDense = std::move(other.m_slotToDense);
    m_generations = std::move(other.m_generations);
    m_freeSlots = std::move(other.m_freeSlots);
    m_recordBuckets = std::move(other.m_recordBuckets);
    m_recordBucketCount = std::exchange(other.m_recordBucketCount, 0);
    m_canonicalKeys = std::move(other.m_canonicalKeys);
    m_canonicalValues = std::move(other.m_canonicalValues);
    m_canonicalBuckets = std::move(other.m_canonicalBuckets);
    m_canonicalBucketCount = std::exchange(other.m_canonicalBucketCount, 0);
    m_nextAppIndexSeq = std::exchange(other.m_nextAppIndexSeq, 1);
    return *this;
}

void WindowRegistryTable::reserve(int expectedWindows)
{
    if (expectedWindows <= 0) {
        return;
    }
    const std::size_t target = static_cast<std::size_t>(expectedWindows);
    Detail::reserveIfSmaller(m_flagPresentMask, target);
    Detail::reserveIfSmaller(m_flagValueMask, target);
    Detail::reserveIfSmaller(m_virtualDesktop, target);
    Detail::reserveIfSmaller(m_denseToSlot, target);
    Detail::reserveIfSmaller(m_appIdHashes, target);
    Detail::reserveIfSmaller(m_appIndexSeq, target);
    Detail::reserveIfSmaller(m_instanceIds, target);
    Detail::reserveIfSmaller(m_appIds, target);
    Detail::reserveIfSmaller(m_activities, target);
    Detail::reserveIfSmaller(m_virtualDesktops, target);
    Detail::reserveIfSmaller(m_activitiesLists, target);
    Detail::reserveIfSmaller(m_coldMetadata, target);
    Detail::reserveIfSmaller(m_slotToDense, target);
    Detail::reserveIfSmaller(m_generations, target);
    Detail::reserveIfSmaller(m_freeSlots, target);
    Detail::reserveIfSmaller(m_canonicalKeys, target);
    Detail::reserveIfSmaller(m_canonicalValues, target);
    Detail::flatIndexReserve(m_recordBuckets, target);
    Detail::flatIndexReserve(m_canonicalBuckets, target);
}

void WindowRegistryTable::clear() noexcept
{
    for (const uint32_t slot : m_denseToSlot) {
        if (++m_generations[slot] == 0) {
            m_generations[slot] = 1;
        }
        m_slotToDense[slot] = -1;
        m_freeSlots.push_back(slot);
    }
    m_flagPresentMask.clear();
    m_flagValueMask.clear();
    m_virtualDesktop.clear();
    m_denseToSlot.clear();
    m_appIdHashes.clear();
    m_appIndexSeq.clear();
    m_instanceIds.clear();
    m_appIds.clear();
    m_activities.clear();
    m_virtualDesktops.clear();
    m_activitiesLists.clear();
    m_coldMetadata.clear();
    Detail::flatIndexClear(m_recordBuckets, m_recordBucketCount);

    m_canonicalKeys.clear();
    m_canonicalValues.clear();
    Detail::flatIndexClear(m_canonicalBuckets, m_canonicalBucketCount);
}

int WindowRegistryTable::recordCount() const noexcept
{
    return static_cast<int>(m_instanceIds.size());
}

int WindowRegistryTable::canonicalCount() const noexcept
{
    return static_cast<int>(m_canonicalKeys.size());
}

bool WindowRegistryTable::isEmpty() const noexcept
{
    return m_instanceIds.empty();
}

int32_t WindowRegistryTable::resolveHandleToDense(WindowHandle handle) const noexcept
{
    if (!handle.isValid() || handle.index >= m_slotToDense.size()) {
        return -1;
    }
    if (m_generations[handle.index] != handle.generation) {
        return -1;
    }
    return m_slotToDense[handle.index];
}

WindowHandle WindowRegistryTable::handleForDense(std::size_t denseIdx) const noexcept
{
    const uint32_t slot = m_denseToSlot[denseIdx];
    return WindowHandle{slot, m_generations[slot]};
}

uint32_t WindowRegistryTable::findRecordDense(QStringView instanceId) const noexcept
{
    return Detail::flatIndexFind(m_recordBuckets, m_recordBucketCount, instanceId,
                                 [this](uint32_t idx) noexcept -> QStringView {
                                     return QStringView(m_instanceIds[idx]);
                                 });
}

uint32_t WindowRegistryTable::findCanonicalDense(QStringView instanceId) const noexcept
{
    return Detail::flatIndexFind(m_canonicalBuckets, m_canonicalBucketCount, instanceId,
                                 [this](uint32_t idx) noexcept -> QStringView {
                                     return QStringView(m_canonicalKeys[idx]);
                                 });
}

void WindowRegistryTable::ensureRecordCapacityForAdd()
{
    const std::size_t needed = m_instanceIds.size() + 1;
    const std::size_t denseCap = m_instanceIds.capacity();
    const std::size_t target =
        (needed > denseCap) ? std::max(needed, std::max<std::size_t>(8, denseCap * 2)) : denseCap;

    Detail::reserveIfSmaller(m_flagPresentMask, target);
    Detail::reserveIfSmaller(m_flagValueMask, target);
    Detail::reserveIfSmaller(m_virtualDesktop, target);
    Detail::reserveIfSmaller(m_denseToSlot, target);
    Detail::reserveIfSmaller(m_appIdHashes, target);
    Detail::reserveIfSmaller(m_appIndexSeq, target);
    Detail::reserveIfSmaller(m_instanceIds, target);
    Detail::reserveIfSmaller(m_appIds, target);
    Detail::reserveIfSmaller(m_activities, target);
    Detail::reserveIfSmaller(m_virtualDesktops, target);
    Detail::reserveIfSmaller(m_activitiesLists, target);
    Detail::reserveIfSmaller(m_coldMetadata, target);

    if (m_freeSlots.empty()) {
        const std::size_t slotNeeded = m_slotToDense.size() + 1;
        const std::size_t slotCap = m_slotToDense.capacity();
        const std::size_t slotTarget =
            (slotNeeded > slotCap) ? std::max(slotNeeded, std::max<std::size_t>(8, slotCap * 2)) : slotCap;
        Detail::reserveIfSmaller(m_slotToDense, slotTarget);
        Detail::reserveIfSmaller(m_generations, slotTarget);
        Detail::reserveIfSmaller(m_freeSlots, slotTarget);
    }

    Detail::flatIndexReserve(m_recordBuckets, needed);
}

void WindowRegistryTable::ensureCanonicalCapacityForAdd()
{
    const std::size_t needed = m_canonicalKeys.size() + 1;
    const std::size_t cap = m_canonicalKeys.capacity();
    const std::size_t target = (needed > cap) ? std::max(needed, std::max<std::size_t>(8, cap * 2)) : cap;
    Detail::reserveIfSmaller(m_canonicalKeys, target);
    Detail::reserveIfSmaller(m_canonicalValues, target);
    Detail::flatIndexReserve(m_canonicalBuckets, needed);
}

void WindowRegistryTable::writeHotColumns(std::size_t denseIdx, const WindowMetadata& metadata,
                                          bool appIdChanged) noexcept
{
    packFlags(metadata, m_flagPresentMask[denseIdx], m_flagValueMask[denseIdx], FlagMinimized, FlagDemandingAttention,
              FlagFullscreen, FlagSticky, FlagMaximized, FlagFocused, FlagTransient, FlagNotification, FlagKeepAbove,
              FlagKeepBelow, FlagSkipTaskbar, FlagSkipPager, FlagSkipSwitcher, FlagModal, FlagHasDecoration,
              FlagResizable, FlagMovable, FlagMaximizable, FlagAxisMaximized);
    m_virtualDesktop[denseIdx] = metadata.virtualDesktop;
    if (appIdChanged) {
        m_appIds[denseIdx] = metadata.appId;
        m_appIdHashes[denseIdx] = metadata.appId.isEmpty() ? 0ULL : Detail::hashStringView(QStringView(metadata.appId));
        m_appIndexSeq[denseIdx] = m_nextAppIndexSeq++;
    }
    if (m_activities[denseIdx] != metadata.activity) {
        m_activities[denseIdx] = metadata.activity;
    }
    if (m_virtualDesktops[denseIdx] != metadata.virtualDesktops) {
        m_virtualDesktops[denseIdx] = metadata.virtualDesktops;
    }
    if (m_activitiesLists[denseIdx] != metadata.activities) {
        m_activitiesLists[denseIdx] = metadata.activities;
    }
}

WindowRegistryTable::UpsertStatus WindowRegistryTable::upsert(const QString& instanceId, const WindowMetadata& metadata,
                                                              WindowMetadata* outOldMetadata)
{
    if (instanceId.isEmpty()) {
        return UpsertStatus::Rejected;
    }

    const uint32_t existing = findRecordDense(QStringView(instanceId));
    if (existing != Detail::kFlatIndexEmpty) {
        const std::size_t dense = static_cast<std::size_t>(existing);
        if (m_coldMetadata[dense] == metadata) {
            return UpsertStatus::Unchanged;
        }
        if (outOldMetadata) {
            *outOldMetadata = m_coldMetadata[dense];
        }
        const bool appIdChanged = (m_appIds[dense] != metadata.appId);
        m_coldMetadata[dense] = metadata;
        writeHotColumns(dense, metadata, appIdChanged);
        return UpsertStatus::Updated;
    }

    ensureRecordCapacityForAdd();

    uint32_t slot = 0;
    if (!m_freeSlots.empty()) {
        slot = m_freeSlots.back();
        m_freeSlots.pop_back();
    } else {
        slot = static_cast<uint32_t>(m_slotToDense.size());
        m_slotToDense.push_back(-1);
        m_generations.push_back(1);
    }

    const std::size_t dense = m_instanceIds.size();
    m_slotToDense[slot] = static_cast<int32_t>(dense);
    m_denseToSlot.push_back(slot);
    m_flagPresentMask.push_back(0);
    m_flagValueMask.push_back(0);
    m_virtualDesktop.push_back(0);
    m_appIdHashes.push_back(0);
    m_appIndexSeq.push_back(0);
    m_instanceIds.push_back(instanceId);
    m_appIds.emplace_back();
    m_activities.emplace_back();
    m_virtualDesktops.emplace_back();
    m_activitiesLists.emplace_back();
    m_coldMetadata.push_back(metadata);

    writeHotColumns(dense, metadata, /*appIdChanged=*/true);

    Detail::flatIndexUpsert(m_recordBuckets, m_recordBucketCount, QStringView(m_instanceIds[dense]),
                            static_cast<uint32_t>(dense), [this](uint32_t idx) noexcept -> QStringView {
                                return QStringView(m_instanceIds[idx]);
                            });
    return UpsertStatus::Inserted;
}

void WindowRegistryTable::removeRecordDense(std::size_t denseIdx) noexcept
{
    Detail::flatIndexEraseByKeyAndValue(m_recordBuckets, m_recordBucketCount, QStringView(m_instanceIds[denseIdx]),
                                        static_cast<uint32_t>(denseIdx));

    const uint32_t removedSlot = m_denseToSlot[denseIdx];
    if (++m_generations[removedSlot] == 0) {
        m_generations[removedSlot] = 1;
    }
    m_slotToDense[removedSlot] = -1;
    m_freeSlots.push_back(removedSlot);

    const std::size_t last = m_instanceIds.size() - 1;
    if (denseIdx != last) {
        m_flagPresentMask[denseIdx] = m_flagPresentMask[last];
        m_flagValueMask[denseIdx] = m_flagValueMask[last];
        m_virtualDesktop[denseIdx] = m_virtualDesktop[last];
        m_denseToSlot[denseIdx] = m_denseToSlot[last];
        m_appIdHashes[denseIdx] = m_appIdHashes[last];
        m_appIndexSeq[denseIdx] = m_appIndexSeq[last];
        m_instanceIds[denseIdx] = std::move(m_instanceIds[last]);
        m_appIds[denseIdx] = std::move(m_appIds[last]);
        m_activities[denseIdx] = std::move(m_activities[last]);
        m_virtualDesktops[denseIdx] = std::move(m_virtualDesktops[last]);
        m_activitiesLists[denseIdx] = std::move(m_activitiesLists[last]);
        m_coldMetadata[denseIdx] = std::move(m_coldMetadata[last]);

        m_slotToDense[m_denseToSlot[denseIdx]] = static_cast<int32_t>(denseIdx);
        Detail::flatIndexReplaceValue(m_recordBuckets, m_recordBucketCount, QStringView(m_instanceIds[denseIdx]),
                                      static_cast<uint32_t>(last), static_cast<uint32_t>(denseIdx));
    }

    m_flagPresentMask.pop_back();
    m_flagValueMask.pop_back();
    m_virtualDesktop.pop_back();
    m_denseToSlot.pop_back();
    m_appIdHashes.pop_back();
    m_appIndexSeq.pop_back();
    m_instanceIds.pop_back();
    m_appIds.pop_back();
    m_activities.pop_back();
    m_virtualDesktops.pop_back();
    m_activitiesLists.pop_back();
    m_coldMetadata.pop_back();
}

bool WindowRegistryTable::removeRecord(QStringView instanceId) noexcept
{
    const uint32_t dense = findRecordDense(instanceId);
    if (dense == Detail::kFlatIndexEmpty) {
        return false;
    }
    removeRecordDense(static_cast<std::size_t>(dense));
    return true;
}

bool WindowRegistryTable::removeRecord(WindowHandle handle) noexcept
{
    const int32_t dense = resolveHandleToDense(handle);
    if (dense < 0) {
        return false;
    }
    removeRecordDense(static_cast<std::size_t>(dense));
    return true;
}

bool WindowRegistryTable::updateDesktops(WindowHandle handle, int virtualDesktop, const QList<int>& virtualDesktops,
                                         WindowMetadata* outOldMetadata, WindowMetadata* outNewMetadata)
{
    const int32_t denseSigned = resolveHandleToDense(handle);
    if (denseSigned < 0) {
        return false;
    }
    const std::size_t dense = static_cast<std::size_t>(denseSigned);
    if (m_virtualDesktop[dense] == virtualDesktop && m_virtualDesktops[dense] == virtualDesktops) {
        return false;
    }
    if (outOldMetadata) {
        *outOldMetadata = m_coldMetadata[dense];
    }
    m_virtualDesktop[dense] = virtualDesktop;
    m_virtualDesktops[dense] = virtualDesktops;
    m_coldMetadata[dense].virtualDesktop = virtualDesktop;
    m_coldMetadata[dense].virtualDesktops = virtualDesktops;
    if (outNewMetadata) {
        *outNewMetadata = m_coldMetadata[dense];
    }
    return true;
}

QString WindowRegistryTable::canonicalizeWindowId(const QString& rawWindowId)
{
    if (rawWindowId.isEmpty()) {
        return rawWindowId;
    }
    const QStringView instanceView = Detail::extractInstanceView(QStringView(rawWindowId));
    if (instanceView.isEmpty()) {
        return rawWindowId;
    }
    const uint32_t existing = findCanonicalDense(instanceView);
    if (existing != Detail::kFlatIndexEmpty) {
        return m_canonicalValues[existing];
    }

    ensureCanonicalCapacityForAdd();
    const std::size_t dense = m_canonicalKeys.size();
    m_canonicalKeys.push_back(instanceView.size() == rawWindowId.size() ? rawWindowId : instanceView.toString());
    m_canonicalValues.push_back(rawWindowId);
    Detail::flatIndexUpsert(m_canonicalBuckets, m_canonicalBucketCount, QStringView(m_canonicalKeys[dense]),
                            static_cast<uint32_t>(dense), [this](uint32_t idx) noexcept -> QStringView {
                                return QStringView(m_canonicalKeys[idx]);
                            });
    return rawWindowId;
}

QString WindowRegistryTable::canonicalizeForLookup(const QString& rawWindowId) const
{
    if (rawWindowId.isEmpty()) {
        return rawWindowId;
    }
    const QStringView instanceView = Detail::extractInstanceView(QStringView(rawWindowId));
    if (instanceView.isEmpty()) {
        return rawWindowId;
    }
    const uint32_t existing = findCanonicalDense(instanceView);
    return (existing != Detail::kFlatIndexEmpty) ? m_canonicalValues[existing] : rawWindowId;
}

QString WindowRegistryTable::canonicalValue(QStringView instanceId) const
{
    if (instanceId.isEmpty()) {
        return {};
    }
    const uint32_t existing = findCanonicalDense(instanceId);
    return (existing != Detail::kFlatIndexEmpty) ? m_canonicalValues[existing] : QString();
}

bool WindowRegistryTable::hasCanonical(QStringView instanceId) const noexcept
{
    return !instanceId.isEmpty() && findCanonicalDense(instanceId) != Detail::kFlatIndexEmpty;
}

void WindowRegistryTable::setCanonical(const QString& instanceId, const QString& canonicalId)
{
    if (instanceId.isEmpty()) {
        return;
    }
    const uint32_t existing = findCanonicalDense(QStringView(instanceId));
    if (existing != Detail::kFlatIndexEmpty) {
        m_canonicalValues[existing] = canonicalId;
        return;
    }
    ensureCanonicalCapacityForAdd();
    const std::size_t dense = m_canonicalKeys.size();
    m_canonicalKeys.push_back(instanceId);
    m_canonicalValues.push_back(canonicalId);
    Detail::flatIndexUpsert(m_canonicalBuckets, m_canonicalBucketCount, QStringView(m_canonicalKeys[dense]),
                            static_cast<uint32_t>(dense), [this](uint32_t idx) noexcept -> QStringView {
                                return QStringView(m_canonicalKeys[idx]);
                            });
}

bool WindowRegistryTable::removeCanonical(QStringView instanceId) noexcept
{
    if (instanceId.isEmpty()) {
        return false;
    }
    const uint32_t dense = findCanonicalDense(instanceId);
    if (dense == Detail::kFlatIndexEmpty) {
        return false;
    }
    const std::size_t idx = static_cast<std::size_t>(dense);
    Detail::flatIndexEraseByKeyAndValue(m_canonicalBuckets, m_canonicalBucketCount, QStringView(m_canonicalKeys[idx]),
                                        dense);
    const std::size_t last = m_canonicalKeys.size() - 1;
    if (idx != last) {
        m_canonicalKeys[idx] = std::move(m_canonicalKeys[last]);
        m_canonicalValues[idx] = std::move(m_canonicalValues[last]);
        Detail::flatIndexReplaceValue(m_canonicalBuckets, m_canonicalBucketCount, QStringView(m_canonicalKeys[idx]),
                                      static_cast<uint32_t>(last), static_cast<uint32_t>(idx));
    }
    m_canonicalKeys.pop_back();
    m_canonicalValues.pop_back();
    return true;
}

bool WindowRegistryTable::isValidHandle(WindowHandle handle) const noexcept
{
    return resolveHandleToDense(handle) >= 0;
}

WindowHandle WindowRegistryTable::handleForInstance(QStringView instanceId) const noexcept
{
    if (instanceId.isEmpty()) {
        return {};
    }
    const uint32_t dense = findRecordDense(instanceId);
    if (dense == Detail::kFlatIndexEmpty) {
        return {};
    }
    return handleForDense(static_cast<std::size_t>(dense));
}

WindowHandle WindowRegistryTable::handleForWindowId(QStringView windowId) const noexcept
{
    return handleForInstance(Detail::extractInstanceView(windowId));
}

WindowHandle WindowRegistryTable::handleAt(int denseIndex) const noexcept
{
    if (denseIndex < 0 || static_cast<std::size_t>(denseIndex) >= m_denseToSlot.size()) {
        return {};
    }
    return handleForDense(static_cast<std::size_t>(denseIndex));
}

bool WindowRegistryTable::contains(QStringView instanceId) const noexcept
{
    return !instanceId.isEmpty() && findRecordDense(instanceId) != Detail::kFlatIndexEmpty;
}

QString WindowRegistryTable::appIdFor(QStringView instanceId) const
{
    if (instanceId.isEmpty()) {
        return {};
    }
    const uint32_t dense = findRecordDense(instanceId);
    return (dense != Detail::kFlatIndexEmpty) ? m_appIds[dense] : QString();
}

QString WindowRegistryTable::appId(WindowHandle handle) const
{
    const int32_t dense = resolveHandleToDense(handle);
    return (dense >= 0) ? m_appIds[static_cast<std::size_t>(dense)] : QString();
}

QString WindowRegistryTable::instanceId(WindowHandle handle) const
{
    const int32_t dense = resolveHandleToDense(handle);
    return (dense >= 0) ? m_instanceIds[static_cast<std::size_t>(dense)] : QString();
}

int WindowRegistryTable::virtualDesktop(WindowHandle handle) const noexcept
{
    const int32_t dense = resolveHandleToDense(handle);
    return (dense >= 0) ? m_virtualDesktop[static_cast<std::size_t>(dense)] : 0;
}

std::optional<bool> WindowRegistryTable::minimizedState(WindowHandle handle) const noexcept
{
    const int32_t dense = resolveHandleToDense(handle);
    if (dense < 0) {
        return std::nullopt;
    }
    const std::size_t idx = static_cast<std::size_t>(dense);
    if ((m_flagPresentMask[idx] & FlagMinimized) == 0) {
        return std::nullopt;
    }
    return (m_flagValueMask[idx] & FlagMinimized) != 0;
}

std::optional<bool> WindowRegistryTable::minimizedState(QStringView windowId) const noexcept
{
    const QStringView instanceView = Detail::extractInstanceView(windowId);
    if (instanceView.isEmpty()) {
        return std::nullopt;
    }
    const uint32_t dense = findRecordDense(instanceView);
    if (dense == Detail::kFlatIndexEmpty) {
        return std::nullopt;
    }
    const std::size_t idx = static_cast<std::size_t>(dense);
    if ((m_flagPresentMask[idx] & FlagMinimized) == 0) {
        return std::nullopt;
    }
    return (m_flagValueMask[idx] & FlagMinimized) != 0;
}

std::optional<bool> WindowRegistryTable::fillsOutputState(WindowHandle handle) const noexcept
{
    const int32_t dense = resolveHandleToDense(handle);
    if (dense < 0) {
        return std::nullopt;
    }
    const std::size_t idx = static_cast<std::size_t>(dense);
    const uint32_t present = m_flagPresentMask[idx];
    const uint32_t values = m_flagValueMask[idx];
    constexpr uint32_t kFillsMask = FlagMaximized | FlagAxisMaximized | FlagFullscreen;
    if ((present & values & kFillsMask) != 0) {
        return true;
    }
    constexpr uint32_t kBothKnownMask = FlagMaximized | FlagFullscreen;
    if ((present & kBothKnownMask) == kBothKnownMask) {
        return false;
    }
    return std::nullopt;
}

std::optional<bool> WindowRegistryTable::fillsOutputState(QStringView windowId) const noexcept
{
    const QStringView instanceView = Detail::extractInstanceView(windowId);
    if (instanceView.isEmpty()) {
        return std::nullopt;
    }
    const uint32_t dense = findRecordDense(instanceView);
    if (dense == Detail::kFlatIndexEmpty) {
        return std::nullopt;
    }
    const std::size_t idx = static_cast<std::size_t>(dense);
    const uint32_t present = m_flagPresentMask[idx];
    const uint32_t values = m_flagValueMask[idx];
    constexpr uint32_t kFillsMask = FlagMaximized | FlagAxisMaximized | FlagFullscreen;
    if ((present & values & kFillsMask) != 0) {
        return true;
    }
    constexpr uint32_t kBothKnownMask = FlagMaximized | FlagFullscreen;
    if ((present & kBothKnownMask) == kBothKnownMask) {
        return false;
    }
    return std::nullopt;
}

bool WindowRegistryTable::isTransientOrFullscreen(WindowHandle handle) const noexcept
{
    const int32_t dense = resolveHandleToDense(handle);
    if (dense < 0) {
        return false;
    }
    const std::size_t idx = static_cast<std::size_t>(dense);
    constexpr uint32_t kMask = FlagTransient | FlagModal | FlagFullscreen;
    return (m_flagPresentMask[idx] & m_flagValueMask[idx] & kMask) != 0;
}

bool WindowRegistryTable::isTransientOrFullscreen(QStringView windowId) const noexcept
{
    const QStringView instanceView = Detail::extractInstanceView(windowId);
    if (instanceView.isEmpty()) {
        return false;
    }
    return isTransientOrFullscreen(handleForInstance(instanceView));
}

std::optional<WindowDesktopContext> WindowRegistryTable::desktopContext(WindowHandle handle) const
{
    const int32_t dense = resolveHandleToDense(handle);
    if (dense < 0) {
        return std::nullopt;
    }
    const std::size_t idx = static_cast<std::size_t>(dense);
    std::optional<bool> sticky;
    if ((m_flagPresentMask[idx] & FlagSticky) != 0) {
        sticky = (m_flagValueMask[idx] & FlagSticky) != 0;
    }
    return WindowDesktopContext{m_virtualDesktop[idx], m_virtualDesktops[idx], sticky, m_activities[idx],
                                m_activitiesLists[idx]};
}

std::optional<WindowDesktopContext> WindowRegistryTable::desktopContext(QStringView windowId) const
{
    const QStringView instanceView = Detail::extractInstanceView(windowId);
    if (instanceView.isEmpty()) {
        return std::nullopt;
    }
    const uint32_t dense = findRecordDense(instanceView);
    if (dense == Detail::kFlatIndexEmpty) {
        return std::nullopt;
    }
    const std::size_t idx = static_cast<std::size_t>(dense);
    std::optional<bool> sticky;
    if ((m_flagPresentMask[idx] & FlagSticky) != 0) {
        sticky = (m_flagValueMask[idx] & FlagSticky) != 0;
    }
    return WindowDesktopContext{m_virtualDesktop[idx], m_virtualDesktops[idx], sticky, m_activities[idx],
                                m_activitiesLists[idx]};
}

std::optional<WindowMetadata> WindowRegistryTable::metadata(WindowHandle handle) const
{
    const int32_t dense = resolveHandleToDense(handle);
    if (dense < 0) {
        return std::nullopt;
    }
    return m_coldMetadata[static_cast<std::size_t>(dense)];
}

std::optional<WindowMetadata> WindowRegistryTable::metadata(QStringView instanceId) const
{
    if (instanceId.isEmpty()) {
        return std::nullopt;
    }
    const uint32_t dense = findRecordDense(instanceId);
    if (dense == Detail::kFlatIndexEmpty) {
        return std::nullopt;
    }
    return m_coldMetadata[static_cast<std::size_t>(dense)];
}

void WindowRegistryTable::collectHandlesWithAppId(QStringView appId, std::pmr::vector<WindowHandle>& out) const
{
    out.clear();
    forEachAppIdMatch(appId, m_appIdHashes, m_appIndexSeq, m_appIds, [this, &out](const AppMatch* data, std::size_t n) {
        out.reserve(n);
        for (std::size_t i = 0; i < n; ++i) {
            out.push_back(handleForDense(data[i].denseIdx));
        }
    });
}

QStringList WindowRegistryTable::instancesWithAppId(QStringView appId) const
{
    QStringList result;
    forEachAppIdMatch(appId, m_appIdHashes, m_appIndexSeq, m_appIds,
                      [this, &result](const AppMatch* data, std::size_t n) {
                          result.reserve(static_cast<qsizetype>(n));
                          for (std::size_t i = 0; i < n; ++i) {
                              result.append(m_instanceIds[data[i].denseIdx]);
                          }
                      });
    return result;
}

QStringList WindowRegistryTable::instanceIds() const
{
    QStringList ids;
    ids.reserve(static_cast<qsizetype>(m_instanceIds.size()));
    for (const QString& id : m_instanceIds) {
        ids.append(id);
    }
    return ids;
}

void WindowRegistryTable::collectAllTrackedInstanceIds(std::pmr::vector<QString>& out) const
{
    out.clear();
    out.reserve(m_instanceIds.size() + m_canonicalKeys.size());
    for (const QString& id : m_instanceIds) {
        out.push_back(id);
    }
    for (const QString& key : m_canonicalKeys) {
        if (findRecordDense(QStringView(key)) == Detail::kFlatIndexEmpty) {
            out.push_back(key);
        }
    }
}

} // namespace PhosphorEngine
