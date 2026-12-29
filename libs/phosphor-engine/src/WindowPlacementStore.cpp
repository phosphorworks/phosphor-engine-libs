// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngine/WindowPlacementStore.h>
#include <PhosphorEngine/DesktopRemap.h>
#include <PhosphorIdentity/WindowId.h>
#include "FlatStringIndex.h"

#include <QLatin1Char>
#include <QLoggingCategory>
#include <QSet>

#include <algorithm>
#include <limits>
#include <optional>
#include <utility>

namespace PhosphorEngine {

namespace {
Q_LOGGING_CATEGORY(lcPlacementStore, "org.phosphor.engine.placementstore")

using PhosphorIdentity::WindowId::sameWindowInstance;

struct WindowKeyView
{
    QStringView key;
    bool isComposite = false;
};

WindowKeyView classifyWindowKey(QStringView windowId) noexcept
{
    const qsizetype sep = windowId.indexOf(QLatin1Char('|'));
    if (sep >= 0 && sep + 1 < windowId.size()) {
        return {windowId.sliced(sep + 1), true};
    }
    return {windowId, false};
}

/// True when @p p carries float-back geometry but NO managed (snapped/tiled)
/// engine slot. A record with a snapped/tiled slot or non-empty zonesByDesktop
/// is a managed placement and is never a collapse candidate.
bool isPureFloatRecord(const WindowPlacement& p)
{
    if (p.engines.isEmpty()) {
        return !p.freeGeometryByScreen.isEmpty();
    }
    for (auto it = p.engines.constBegin(); it != p.engines.constEnd(); ++it) {
        if (it.value().managed || it.value().state == WindowPlacement::stateSnapped()
            || it.value().state == WindowPlacement::stateTiled() || !it.value().zonesByDesktop.isEmpty()) {
            return false;
        }
    }
    return true;
}

/// Reopen accept predicate shared by the tiling engines. With
/// @p fallbackUserFloatsOnly, another window's record must hold a float that
/// the user made (EngineSlot::engineDecided false).
bool acceptsReopen(const WindowPlacement& p, const QString& engineId, const QString& windowId, const QString& screenId,
                   bool fallbackUserFloatsOnly)
{
    const EngineSlot s = p.slotFor(engineId);
    if (s.state == WindowPlacement::stateFloating()) {
        const bool sameInstance = sameWindowInstance(p.windowId, windowId);
        if (!sameInstance && fallbackUserFloatsOnly && s.engineDecided) {
            return false;
        }
        if (!sameInstance && !p.floatsAnotherWindow(engineId)) {
            return false;
        }
        return p.screenId.isEmpty() || p.screenId == screenId;
    }
    return false;
}

/// Drops the places on monitors that are away that match @p pred. True when one did.
template<typename Predicate>
bool dropWaitingPlaces(WindowPlacement& p, Predicate pred)
{
    bool dropped = false;
    for (WaitingPlaces& waiting : p.waiting) {
        for (QList<WaitingPlace>& places : waiting.places) {
            dropped = places.removeIf(pred) > 0 || dropped;
        }
        waiting.places.removeIf([](const auto& entry) {
            return entry.value().isEmpty();
        });
    }
    p.waiting.removeIf([](const WaitingPlaces& waiting) {
        return waiting.places.isEmpty();
    });
    return dropped;
}

/// Move @p p's per-desktop zones and its record-level desktop through @p remap.
/// True when anything moved. The zones of a removed desktop go with it. The
/// record-level desktop of a removed desktop takes its successor, where KWin
/// moves the windows that were on it (as WindowRegistry does), and never 0,
/// which a record reads as all desktops.
bool remapPlacementDesktops(WindowPlacement& p, const DesktopRemap& remap)
{
    bool touched = false;
    for (auto slot = p.engines.begin(); slot != p.engines.end(); ++slot) {
        const std::optional<bool> before = slot->isUnchosen;
        slot->keepChoiceOfPlaces({p.virtualDesktop, p.activity});
        QHash<DesktopContext, DesktopPlace> floats;
        for (auto f = slot->placeByContext.constBegin(); f != slot->placeByContext.constEnd(); ++f) {
            const int to = remap.map(f.key().desktop);
            touched = touched || to != f.key().desktop;
            if (to >= 1) {
                floats.insert({to, f.key().activity}, f.value());
            }
        }
        if (floats.size() == slot->placeByContext.size()) {
            slot->isUnchosen = before;
        }
        slot->placeByContext = std::move(floats);
        QHash<int, QStringList>& byDesktop = slot->zonesByDesktop;
        if (byDesktop.isEmpty()) {
            continue;
        }
        QHash<int, QStringList> moved;
        QHash<int, QStringList> kept;
        for (auto d = byDesktop.constBegin(); d != byDesktop.constEnd(); ++d) {
            const int to = remap.map(d.key());
            touched = touched || to != d.key();
            if (to < 1) {
                continue;
            }
            (to != d.key() ? moved : kept).insert(to, d.value());
        }
        kept.insert(moved);
        byDesktop = std::move(kept);
    }
    for (WaitingPlaces& waiting : p.waiting) {
        for (QList<WaitingPlace>& places : waiting.places) {
            for (WaitingPlace& place : places) {
                const int to = remap.map(place.context.desktop);
                touched = touched || to != place.context.desktop;
                place.context.desktop = to;
            }
        }
    }
    dropWaitingPlaces(p, [](const WaitingPlace& place) {
        return place.context.desktop < 1;
    });
    if (const int to = remap.successor(p.virtualDesktop); to > 0 && to != p.virtualDesktop) {
        p.virtualDesktop = to;
        touched = true;
    }
    return touched;
}

} // namespace

WindowPlacementStore::WindowPlacementStore(const WindowPlacementStore& other)
    : m_records(other.m_records)
    , m_windowIds(other.m_windowIds)
    , m_keyStrings(other.m_keyStrings)
    , m_appIds(other.m_appIds)
    , m_sequences(other.m_sequences)
    , m_flags(other.m_flags)
    , m_denseToSlot(other.m_denseToSlot)
    , m_slotToDense(other.m_slotToDense)
    , m_nextSameKeySlot(other.m_nextSameKeySlot)
    , m_slotClaimDense(other.m_slotClaimDense)
    , m_freeSlots(other.m_freeSlots)
    , m_compositeBuckets(other.m_compositeBuckets)
    , m_compositeCount(other.m_compositeCount)
    , m_exactBuckets(other.m_exactBuckets)
    , m_exactCount(other.m_exactCount)
    , m_appBucketKeys(other.m_appBucketKeys)
    , m_appBucketSlots(other.m_appBucketSlots)
    , m_appBucketBuckets(other.m_appBucketBuckets)
    , m_appBucketCount(other.m_appBucketCount)
    , m_claimInstances(other.m_claimInstances)
    , m_claimSlots(other.m_claimSlots)
    , m_openPairingBuckets(other.m_openPairingBuckets)
    , m_openPairingCount(other.m_openPairingCount)
    , m_sequence(other.m_sequence)
    , m_liveInstanceProbe(other.m_liveInstanceProbe)
{
    // Preserve noexcept removeSlot() capacity guarantee on copied stores.
    Detail::reserveIfSmaller(m_freeSlots, m_slotToDense.size());
}

WindowPlacementStore& WindowPlacementStore::operator=(const WindowPlacementStore& other)
{
    if (this == &other) {
        return *this;
    }
    WindowPlacementStore copy(other);
    *this = std::move(copy);
    return *this;
}

WindowPlacementStore::WindowPlacementStore(WindowPlacementStore&& other) noexcept
    : m_records(std::move(other.m_records))
    , m_windowIds(std::move(other.m_windowIds))
    , m_keyStrings(std::move(other.m_keyStrings))
    , m_appIds(std::move(other.m_appIds))
    , m_sequences(std::move(other.m_sequences))
    , m_flags(std::move(other.m_flags))
    , m_denseToSlot(std::move(other.m_denseToSlot))
    , m_slotToDense(std::move(other.m_slotToDense))
    , m_nextSameKeySlot(std::move(other.m_nextSameKeySlot))
    , m_slotClaimDense(std::move(other.m_slotClaimDense))
    , m_freeSlots(std::move(other.m_freeSlots))
    , m_compositeBuckets(std::move(other.m_compositeBuckets))
    , m_compositeCount(std::exchange(other.m_compositeCount, 0))
    , m_exactBuckets(std::move(other.m_exactBuckets))
    , m_exactCount(std::exchange(other.m_exactCount, 0))
    , m_appBucketKeys(std::move(other.m_appBucketKeys))
    , m_appBucketSlots(std::move(other.m_appBucketSlots))
    , m_appBucketBuckets(std::move(other.m_appBucketBuckets))
    , m_appBucketCount(std::exchange(other.m_appBucketCount, 0))
    , m_claimInstances(std::move(other.m_claimInstances))
    , m_claimSlots(std::move(other.m_claimSlots))
    , m_openPairingBuckets(std::move(other.m_openPairingBuckets))
    , m_openPairingCount(std::exchange(other.m_openPairingCount, 0))
    , m_sequence(std::exchange(other.m_sequence, 0))
    , m_liveInstanceProbe(std::move(other.m_liveInstanceProbe))
{
}

WindowPlacementStore& WindowPlacementStore::operator=(WindowPlacementStore&& other) noexcept
{
    if (this == &other) {
        return *this;
    }
    m_records = std::move(other.m_records);
    m_windowIds = std::move(other.m_windowIds);
    m_keyStrings = std::move(other.m_keyStrings);
    m_appIds = std::move(other.m_appIds);
    m_sequences = std::move(other.m_sequences);
    m_flags = std::move(other.m_flags);
    m_denseToSlot = std::move(other.m_denseToSlot);
    m_slotToDense = std::move(other.m_slotToDense);
    m_nextSameKeySlot = std::move(other.m_nextSameKeySlot);
    m_slotClaimDense = std::move(other.m_slotClaimDense);
    m_freeSlots = std::move(other.m_freeSlots);
    m_compositeBuckets = std::move(other.m_compositeBuckets);
    m_compositeCount = std::exchange(other.m_compositeCount, 0);
    m_exactBuckets = std::move(other.m_exactBuckets);
    m_exactCount = std::exchange(other.m_exactCount, 0);
    m_appBucketKeys = std::move(other.m_appBucketKeys);
    m_appBucketSlots = std::move(other.m_appBucketSlots);
    m_appBucketBuckets = std::move(other.m_appBucketBuckets);
    m_appBucketCount = std::exchange(other.m_appBucketCount, 0);
    m_claimInstances = std::move(other.m_claimInstances);
    m_claimSlots = std::move(other.m_claimSlots);
    m_openPairingBuckets = std::move(other.m_openPairingBuckets);
    m_openPairingCount = std::exchange(other.m_openPairingCount, 0);
    m_sequence = std::exchange(other.m_sequence, 0);
    m_liveInstanceProbe = std::move(other.m_liveInstanceProbe);
    return *this;
}

void WindowPlacementStore::reserve(int expectedRecords)
{
    if (expectedRecords <= 0) {
        return;
    }
    const std::size_t target = static_cast<std::size_t>(expectedRecords);
    Detail::reserveIfSmaller(m_records, target);
    Detail::reserveIfSmaller(m_windowIds, target);
    Detail::reserveIfSmaller(m_keyStrings, target);
    Detail::reserveIfSmaller(m_appIds, target);
    Detail::reserveIfSmaller(m_sequences, target);
    Detail::reserveIfSmaller(m_flags, target);
    Detail::reserveIfSmaller(m_denseToSlot, target);
    Detail::reserveIfSmaller(m_slotToDense, target);
    Detail::reserveIfSmaller(m_nextSameKeySlot, target);
    Detail::reserveIfSmaller(m_slotClaimDense, target);
    Detail::reserveIfSmaller(m_freeSlots, target);
    Detail::flatIndexReserve(m_compositeBuckets, target);
    Detail::flatIndexReserve(m_exactBuckets, std::max<std::size_t>(8, target / 4));
    Detail::flatIndexReserve(m_appBucketBuckets, std::max<std::size_t>(8, target / 2));
}

void WindowPlacementStore::clearAllStorage() noexcept
{
    m_records.clear();
    m_windowIds.clear();
    m_keyStrings.clear();
    m_appIds.clear();
    m_sequences.clear();
    m_flags.clear();
    m_denseToSlot.clear();

    m_slotToDense.clear();
    m_nextSameKeySlot.clear();
    m_slotClaimDense.clear();
    m_freeSlots.clear();

    Detail::flatIndexClear(m_compositeBuckets, m_compositeCount);
    Detail::flatIndexClear(m_exactBuckets, m_exactCount);

    m_appBucketKeys.clear();
    m_appBucketSlots.clear();
    Detail::flatIndexClear(m_appBucketBuckets, m_appBucketCount);

    m_claimInstances.clear();
    m_claimSlots.clear();
    Detail::flatIndexClear(m_openPairingBuckets, m_openPairingCount);

    m_sequence = 0;
}

void WindowPlacementStore::ensureRecordCapacityForAdd()
{
    const std::size_t needed = m_records.size() + 1;
    const std::size_t cap = m_records.capacity();
    const std::size_t target = (needed > cap) ? std::max(needed, std::max<std::size_t>(8, cap * 2)) : cap;

    Detail::reserveIfSmaller(m_records, target);
    Detail::reserveIfSmaller(m_windowIds, target);
    Detail::reserveIfSmaller(m_keyStrings, target);
    Detail::reserveIfSmaller(m_appIds, target);
    Detail::reserveIfSmaller(m_sequences, target);
    Detail::reserveIfSmaller(m_flags, target);
    Detail::reserveIfSmaller(m_denseToSlot, target);

    if (m_freeSlots.empty()) {
        const std::size_t slotNeeded = m_slotToDense.size() + 1;
        const std::size_t slotCap = m_slotToDense.capacity();
        const std::size_t slotTarget =
            (slotNeeded > slotCap) ? std::max(slotNeeded, std::max<std::size_t>(8, slotCap * 2)) : slotCap;
        Detail::reserveIfSmaller(m_slotToDense, slotTarget);
        Detail::reserveIfSmaller(m_nextSameKeySlot, slotTarget);
        Detail::reserveIfSmaller(m_slotClaimDense, slotTarget);
        Detail::reserveIfSmaller(m_freeSlots, slotTarget);
    }
}

uint32_t WindowPlacementStore::allocateSlot()
{
    if (!m_freeSlots.empty()) {
        const uint32_t slot = m_freeSlots.back();
        m_freeSlots.pop_back();
        m_nextSameKeySlot[slot] = InvalidSlot;
        m_slotClaimDense[slot] = -1;
        return slot;
    }
    const uint32_t slot = static_cast<uint32_t>(m_slotToDense.size());
    m_slotToDense.push_back(-1);
    m_nextSameKeySlot.push_back(InvalidSlot);
    m_slotClaimDense.push_back(-1);
    return slot;
}

void WindowPlacementStore::refreshDerivedFlags(std::size_t denseIdx) noexcept
{
    const WindowPlacement& p = m_records[denseIdx];
    uint8_t fl = static_cast<uint8_t>(m_flags[denseIdx] & (FlagCompositeKey | FlagTouchedThisSession));
    if (!p.engines.isEmpty()) {
        fl |= FlagHasEngines;
    }
    if (p.hasRestorableContent()) {
        fl |= FlagHasRestorable;
    }
    if (isPureFloatRecord(p)) {
        fl |= FlagIsPureFloat;
    }
    m_flags[denseIdx] = fl;
}

uint32_t WindowPlacementStore::findFirstMatchingSlot(QStringView windowId) const noexcept
{
    if (windowId.isEmpty()) {
        return InvalidSlot;
    }
    const WindowKeyView kv = classifyWindowKey(windowId);
    const auto keyOfSlot = [this](uint32_t slot) noexcept -> QStringView {
        return QStringView(m_keyStrings[static_cast<std::size_t>(m_slotToDense[slot])]);
    };
    if (kv.isComposite) {
        return Detail::flatIndexFind(m_compositeBuckets, m_compositeCount, kv.key, keyOfSlot);
    }
    return Detail::flatIndexFind(m_exactBuckets, m_exactCount, kv.key, keyOfSlot);
}

void WindowPlacementStore::indexKeyInsert(uint32_t slot, QStringView key, bool isComposite)
{
    auto& buckets = isComposite ? m_compositeBuckets : m_exactBuckets;
    auto& count = isComposite ? m_compositeCount : m_exactCount;
    const auto keyOfSlot = [this](uint32_t s) noexcept -> QStringView {
        return QStringView(m_keyStrings[static_cast<std::size_t>(m_slotToDense[s])]);
    };
    const uint32_t prevHead = Detail::flatIndexFind(buckets, count, key, keyOfSlot);
    m_nextSameKeySlot[slot] = prevHead;
    Detail::flatIndexUpsert(buckets, count, key, slot, keyOfSlot);
}

void WindowPlacementStore::indexKeyRemove(uint32_t slot, QStringView key, bool isComposite) noexcept
{
    auto& buckets = isComposite ? m_compositeBuckets : m_exactBuckets;
    auto& count = isComposite ? m_compositeCount : m_exactCount;
    const auto keyOfSlot = [this](uint32_t s) noexcept -> QStringView {
        return QStringView(m_keyStrings[static_cast<std::size_t>(m_slotToDense[s])]);
    };
    const uint32_t head = Detail::flatIndexFind(buckets, count, key, keyOfSlot);
    if (head == InvalidSlot) {
        m_nextSameKeySlot[slot] = InvalidSlot;
        return;
    }
    if (head == slot) {
        const uint32_t next = m_nextSameKeySlot[slot];
        if (next == InvalidSlot) {
            Detail::flatIndexEraseByKeyAndValue(buckets, count, key, slot);
        } else {
            Detail::flatIndexReplaceValue(buckets, count, key, slot, next);
        }
        m_nextSameKeySlot[slot] = InvalidSlot;
        return;
    }
    uint32_t prev = head;
    while (prev != InvalidSlot && m_nextSameKeySlot[prev] != slot) {
        prev = m_nextSameKeySlot[prev];
    }
    if (prev != InvalidSlot) {
        m_nextSameKeySlot[prev] = m_nextSameKeySlot[slot];
    }
    m_nextSameKeySlot[slot] = InvalidSlot;
}

uint32_t WindowPlacementStore::findAppBucket(QStringView appId) const noexcept
{
    if (appId.isEmpty()) {
        return InvalidSlot;
    }
    return Detail::flatIndexFind(m_appBucketBuckets, m_appBucketCount, appId,
                                 [this](uint32_t idx) noexcept -> QStringView {
                                     return QStringView(m_appBucketKeys[idx]);
                                 });
}

uint32_t WindowPlacementStore::getOrCreateAppBucket(const QString& appId)
{
    const uint32_t existing = findAppBucket(QStringView(appId));
    if (existing != InvalidSlot) {
        return existing;
    }
    const std::size_t needed = m_appBucketKeys.size() + 1;
    const std::size_t cap = m_appBucketKeys.capacity();
    if (needed > cap) {
        const std::size_t target = std::max(needed, std::max<std::size_t>(8, cap * 2));
        Detail::reserveIfSmaller(m_appBucketKeys, target);
        Detail::reserveIfSmaller(m_appBucketSlots, target);
    }
    const uint32_t bucketIdx = static_cast<uint32_t>(m_appBucketKeys.size());
    m_appBucketKeys.push_back(appId);
    m_appBucketSlots.emplace_back();
    m_appBucketSlots.back().reserve(MaxPerApp);
    Detail::flatIndexUpsert(m_appBucketBuckets, m_appBucketCount, QStringView(m_appBucketKeys[bucketIdx]), bucketIdx,
                            [this](uint32_t idx) noexcept -> QStringView {
                                return QStringView(m_appBucketKeys[idx]);
                            });
    return bucketIdx;
}

void WindowPlacementStore::removeEmptyAppBucket(uint32_t bucketIdx) noexcept
{
    Detail::flatIndexEraseByKeyAndValue(m_appBucketBuckets, m_appBucketCount, QStringView(m_appBucketKeys[bucketIdx]),
                                        bucketIdx);
    const std::size_t idx = static_cast<std::size_t>(bucketIdx);
    const std::size_t last = m_appBucketKeys.size() - 1;
    if (idx != last) {
        m_appBucketKeys[idx] = std::move(m_appBucketKeys[last]);
        m_appBucketSlots[idx] = std::move(m_appBucketSlots[last]);
        Detail::flatIndexReplaceValue(m_appBucketBuckets, m_appBucketCount, QStringView(m_appBucketKeys[idx]),
                                      static_cast<uint32_t>(last), bucketIdx);
    }
    m_appBucketKeys.pop_back();
    m_appBucketSlots.pop_back();
}

void WindowPlacementStore::eraseSlotFromAppBucket(QStringView appId, uint32_t slot) noexcept
{
    const uint32_t bucketIdx = findAppBucket(appId);
    if (bucketIdx == InvalidSlot) {
        return;
    }
    auto& slots = m_appBucketSlots[bucketIdx];
    const auto it = std::find(slots.begin(), slots.end(), slot);
    if (it != slots.end()) {
        slots.erase(it);
    }
    if (slots.empty()) {
        removeEmptyAppBucket(bucketIdx);
    }
}

uint32_t WindowPlacementStore::insertRecord(WindowPlacement&& placement)
{
    ensureRecordCapacityForAdd();
    const uint32_t slot = allocateSlot();
    const std::size_t dense = m_records.size();

    const WindowKeyView kv = classifyWindowKey(QStringView(placement.windowId));
    QString keyStr = kv.isComposite ? kv.key.toString() : placement.windowId;

    m_slotToDense[slot] = static_cast<int32_t>(dense);
    m_denseToSlot.push_back(slot);
    m_windowIds.push_back(placement.windowId);
    m_keyStrings.push_back(std::move(keyStr));
    m_appIds.push_back(placement.appId);
    m_sequences.push_back(placement.sequence);
    m_flags.push_back(kv.isComposite ? FlagCompositeKey : 0U);
    m_records.push_back(std::move(placement));

    refreshDerivedFlags(dense);
    indexKeyInsert(slot, QStringView(m_keyStrings[dense]), kv.isComposite);
    return slot;
}

void WindowPlacementStore::removeSlot(uint32_t slot, bool removeFromAppBucket) noexcept
{
    if (slot >= m_slotToDense.size() || m_slotToDense[slot] < 0) {
        return;
    }
    const std::size_t dense = static_cast<std::size_t>(m_slotToDense[slot]);

    dropClaimsNaming(slot);
    indexKeyRemove(slot, QStringView(m_keyStrings[dense]), (m_flags[dense] & FlagCompositeKey) != 0);
    if (removeFromAppBucket) {
        eraseSlotFromAppBucket(QStringView(m_appIds[dense]), slot);
    }

    const std::size_t last = m_records.size() - 1;
    if (dense != last) {
        m_records[dense] = std::move(m_records[last]);
        m_windowIds[dense] = std::move(m_windowIds[last]);
        m_keyStrings[dense] = std::move(m_keyStrings[last]);
        m_appIds[dense] = std::move(m_appIds[last]);
        m_sequences[dense] = m_sequences[last];
        m_flags[dense] = m_flags[last];
        m_denseToSlot[dense] = m_denseToSlot[last];
        m_slotToDense[m_denseToSlot[dense]] = static_cast<int32_t>(dense);
    }

    m_records.pop_back();
    m_windowIds.pop_back();
    m_keyStrings.pop_back();
    m_appIds.pop_back();
    m_sequences.pop_back();
    m_flags.pop_back();
    m_denseToSlot.pop_back();

    m_slotToDense[slot] = -1;
    m_nextSameKeySlot[slot] = InvalidSlot;
    m_slotClaimDense[slot] = -1;
    m_freeSlots.push_back(slot);
}

bool WindowPlacementStore::record(WindowPlacement incoming)
{
    if (incoming.windowId.isEmpty() || incoming.appId.isEmpty() || !incoming.isValid()) {
        qCDebug(lcPlacementStore) << "record: refusing" << incoming.windowId << "appId" << incoming.appId << "valid"
                                  << incoming.isValid();
        return false;
    }

    const uint32_t existingSlot = findFirstMatchingSlot(QStringView(incoming.windowId));
    if (existingSlot != InvalidSlot) {
        const std::size_t dense = static_cast<std::size_t>(m_slotToDense[existingSlot]);
        const WindowPlacement& stored = m_records[dense];
        const bool appIdChanged = (m_appIds[dense] != incoming.appId);

        // Zero-copy fast path for content-identical re-captures (avoids copying and detaching QHashes).
        if (!appIdChanged && stored.windowId == incoming.windowId) {
            bool identical = true;
            if (!incoming.engines.isEmpty()) {
                if ((!incoming.screenId.isEmpty() && stored.screenId != incoming.screenId)
                    || stored.virtualDesktop != incoming.virtualDesktop || stored.activity != incoming.activity) {
                    identical = false;
                }
            }
            if (identical) {
                for (auto e = incoming.engines.constBegin(); e != incoming.engines.constEnd(); ++e) {
                    const auto storedSlot = stored.engines.constFind(e.key());
                    if (storedSlot == stored.engines.constEnd() || storedSlot->state != e->state
                        || storedSlot->zoneIds != e->zoneIds || storedSlot->order != e->order
                        || storedSlot->maximizedToEdges != e->maximizedToEdges
                        || storedSlot->engineDecided != e->engineDecided || storedSlot->userFloat != e->userFloat
                        || storedSlot->managed != e->managed || storedSlot->data != e->data) {
                        identical = false;
                        break;
                    }
                    for (auto d = e->zonesByDesktop.constBegin(); d != e->zonesByDesktop.constEnd(); ++d) {
                        const auto sd = storedSlot->zonesByDesktop.constFind(d.key());
                        if (sd == storedSlot->zonesByDesktop.constEnd() || sd.value() != d.value()) {
                            identical = false;
                            break;
                        }
                    }
                    if ((e->hasAllUserFloats || !e->placeByContext.isEmpty())
                        && e->placeByContext != storedSlot->placeByContext) {
                        identical = false;
                    }
                    if (!identical) {
                        break;
                    }
                }
            }
            if (identical) {
                for (auto g = incoming.freeGeometryByScreen.constBegin(); g != incoming.freeGeometryByScreen.constEnd();
                     ++g) {
                    const auto sg = stored.freeGeometryByScreen.constFind(g.key());
                    if (sg == stored.freeGeometryByScreen.constEnd() || sg.value() != g.value()) {
                        identical = false;
                        break;
                    }
                }
            }
            if (identical) {
                m_flags[dense] |= FlagTouchedThisSession;
                return false;
            }
        }

        WindowPlacement merged = stored;
        merged.windowId = incoming.windowId;
        if (!incoming.engines.isEmpty()) {
            if (!incoming.screenId.isEmpty()) {
                merged.moveToScreen(incoming.screenId);
            }
            merged.virtualDesktop = incoming.virtualDesktop;
            merged.activity = incoming.activity;
        }
        for (auto e = incoming.engines.constBegin(); e != incoming.engines.constEnd(); ++e) {
            EngineSlot slot = e.value();
            if (const auto storedSlot = merged.engines.constFind(e.key()); storedSlot != merged.engines.constEnd()) {
                for (auto d = storedSlot->zonesByDesktop.constBegin(); d != storedSlot->zonesByDesktop.constEnd();
                     ++d) {
                    if (!slot.zonesByDesktop.contains(d.key())) {
                        slot.zonesByDesktop.insert(d.key(), d.value());
                    }
                }
                // An engine tells of all desktops at once. Another writer tells nothing.
                if (slot.placeByContext.isEmpty() && !slot.hasAllUserFloats) {
                    slot.placeByContext = storedSlot->placeByContext;
                    slot.isUnchosen = slot.state == storedSlot->state ? storedSlot->isUnchosen : slot.isUnchosen;
                }
            }
            merged.engines.insert(e.key(), slot);
        }
        for (auto g = incoming.freeGeometryByScreen.constBegin(); g != incoming.freeGeometryByScreen.constEnd(); ++g) {
            merged.freeGeometryByScreen.insert(g.key(), g.value());
        }

        if (!appIdChanged && merged.sameContentAs(stored)) {
            m_flags[dense] |= FlagTouchedThisSession;
            return false;
        }
        merged.appId = incoming.appId;
        merged.sequence = ++m_sequence;

        const QString oldAppId = m_appIds[dense];
        m_windowIds[dense] = merged.windowId;
        m_appIds[dense] = merged.appId;
        m_sequences[dense] = merged.sequence;
        m_records[dense] = std::move(merged);
        refreshDerivedFlags(dense);

        if (!appIdChanged) {
            return true;
        }

        // Mid-session rename: move the existing slot from old app bucket to new app bucket.
        // Open claims reference the slot directly, so they remain intact across renames.
        eraseSlotFromAppBucket(QStringView(oldAppId), existingSlot);
        const uint32_t dstBucket = getOrCreateAppBucket(m_appIds[dense]);
        evictForCapacity(dstBucket);
        m_appBucketSlots[dstBucket].push_back(existingSlot);
        return true;
    }

    // No existing record for this window: append a fresh one.
    incoming.sequence = ++m_sequence;
    const uint32_t bucketIdx = getOrCreateAppBucket(incoming.appId);
    evictForCapacity(bucketIdx);
    const uint32_t slot = insertRecord(std::move(incoming));
    m_appBucketSlots[bucketIdx].push_back(slot);
    return true;
}

void WindowPlacementStore::evictForCapacity(uint32_t bucketIdx)
{
    auto& slots = m_appBucketSlots[bucketIdx];
    while (static_cast<int>(slots.size()) >= MaxPerApp) {
        int victim = -1;
        for (int i = 0; i < static_cast<int>(slots.size()); ++i) {
            const std::size_t dense = static_cast<std::size_t>(m_slotToDense[slots[static_cast<std::size_t>(i)]]);
            // The places of an open window that wait for a monitor count as content.
            const bool isWaiting = !m_records[dense].waiting.isEmpty()
                && (!m_liveInstanceProbe || m_liveInstanceProbe(m_windowIds[dense]));
            if ((m_flags[dense] & FlagHasRestorable) == 0 && !isWaiting) {
                victim = i;
                break;
            }
        }
        // Next, the record of a closed window that holds only engine floats:
        // it can restore only its own window, which seldom opens again.
        if (victim < 0 && m_liveInstanceProbe) {
            for (int i = 0; i < static_cast<int>(slots.size()); ++i) {
                const std::size_t dense = static_cast<std::size_t>(m_slotToDense[slots[static_cast<std::size_t>(i)]]);
                if (m_liveInstanceProbe(m_windowIds[dense])) {
                    continue;
                }
                const auto& engines = m_records[dense].engines;
                const bool onlyEngineFloats =
                    std::any_of(engines.cbegin(), engines.cend(),
                                [](const EngineSlot& slot) {
                                    return slot.engineDecided;
                                })
                    && std::all_of(engines.cbegin(), engines.cend(), [](const EngineSlot& slot) {
                           return slot.isEmpty()
                               || (slot.engineDecided && slot.state == WindowPlacement::stateFloating());
                       });
                if (onlyEngineFloats) {
                    victim = i;
                    break;
                }
            }
        }
        if (victim < 0 && m_liveInstanceProbe) {
            for (int i = 0; i < static_cast<int>(slots.size()); ++i) {
                const std::size_t dense = static_cast<std::size_t>(m_slotToDense[slots[static_cast<std::size_t>(i)]]);
                if (!m_liveInstanceProbe(m_windowIds[dense])) {
                    victim = i;
                    break;
                }
            }
        }
        const int idx = victim >= 0 ? victim : 0;
        const uint32_t victimSlot = slots[static_cast<std::size_t>(idx)];
        if (victim < 0) {
            const std::size_t dense = static_cast<std::size_t>(m_slotToDense[victimSlot]);
            qCWarning(lcPlacementStore) << "evictForCapacity: bucket full of live records, evicting"
                                        << m_windowIds[dense] << "which is still open";
        }
        slots.erase(slots.begin() + idx);
        removeSlot(victimSlot, /*removeFromAppBucket=*/false);
    }
}

namespace {

/// Whether both records are floats of the user in the same engine on the same
/// screen. Such records say the same when one of them has no position.
bool sameUserFloat(const WindowPlacement& a, const WindowPlacement& b)
{
    if (a.screenId != b.screenId) {
        return false;
    }
    for (auto it = a.engines.constBegin(); it != a.engines.constEnd(); ++it) {
        if (it->isUserFloat() && b.slotFor(it.key()).isUserFloat()) {
            return true;
        }
    }
    return false;
}

} // namespace

bool WindowPlacementStore::collapsePureFloatSiblings(const QString& appId, const QString& keepWindowId)
{
    if (appId.isEmpty() || keepWindowId.isEmpty()) {
        return false;
    }
    const uint32_t bucketIdx = findAppBucket(QStringView(appId));
    if (bucketIdx == InvalidSlot) {
        return false;
    }

    auto& slots = m_appBucketSlots[bucketIdx];
    const auto findKeepPos = [&]() -> int {
        for (int i = 0; i < static_cast<int>(slots.size()); ++i) {
            const std::size_t dense = static_cast<std::size_t>(m_slotToDense[slots[static_cast<std::size_t>(i)]]);
            if (sameWindowInstance(m_windowIds[dense], keepWindowId)) {
                return i;
            }
        }
        return -1;
    };

    int keepPos = findKeepPos();
    if (keepPos < 0) {
        return false;
    }
    const uint32_t keepSlot = slots[static_cast<std::size_t>(keepPos)];
    const std::size_t initialKeepDense = static_cast<std::size_t>(m_slotToDense[keepSlot]);
    if ((m_flags[initialKeepDense] & FlagIsPureFloat) == 0 || (m_flags[initialKeepDense] & FlagHasRestorable) == 0) {
        return false;
    }
    // A float that the engine decided does not replace the user's floats. The
    // gated reopen gives it to no other window (EngineSlot::engineDecided), so
    // the app's next window takes the user's older float.
    for (const EngineSlot& slot : std::as_const(m_records[initialKeepDense].engines)) {
        if (slot.engineDecided) {
            return false;
        }
    }

    bool removedAny = false;
    bool changed = true;
    while (changed) {
        changed = false;
        keepPos = findKeepPos();
        if (keepPos < 0) {
            break;
        }
        for (int i = static_cast<int>(slots.size()) - 1; i >= 0; --i) {
            if (i == keepPos) {
                continue;
            }
            const uint32_t otherSlot = slots[static_cast<std::size_t>(i)];
            const std::size_t otherDense = static_cast<std::size_t>(m_slotToDense[otherSlot]);
            if ((m_flags[otherDense] & FlagIsPureFloat) == 0) {
                continue;
            }
            // An engine float of a sibling floats only the sibling: none of it,
            // slot or geometry, goes into the user's float.
            const auto& otherEngines = m_records[otherDense].engines;
            if (std::any_of(otherEngines.cbegin(), otherEngines.cend(), [](const EngineSlot& slot) {
                    return slot.engineDecided;
                })) {
                continue;
            }
            if (m_liveInstanceProbe && m_liveInstanceProbe(m_windowIds[otherDense])) {
                continue;
            }

            const std::size_t keepDense = static_cast<std::size_t>(m_slotToDense[keepSlot]);
            const WindowPlacement& other = m_records[otherDense];
            WindowPlacement& keep = m_records[keepDense];

            bool sharesScreen = (keep.freeGeometryByScreen.isEmpty() || other.freeGeometryByScreen.isEmpty())
                && sameUserFloat(keep, other);
            for (auto git = other.freeGeometryByScreen.constBegin(); git != other.freeGeometryByScreen.constEnd();
                 ++git) {
                if (keep.freeGeometryByScreen.contains(git.key())) {
                    sharesScreen = true;
                    break;
                }
            }
            if (!sharesScreen) {
                continue;
            }

            for (auto git = other.freeGeometryByScreen.constBegin(); git != other.freeGeometryByScreen.constEnd();
                 ++git) {
                if (!keep.freeGeometryByScreen.contains(git.key())) {
                    keep.freeGeometryByScreen.insert(git.key(), git.value());
                }
            }
            for (auto eit = other.engines.constBegin(); eit != other.engines.constEnd(); ++eit) {
                if (!keep.engines.contains(eit.key())) {
                    keep.engines.insert(eit.key(), eit.value());
                    // The floats of each desktop were those of the other window.
                    keep.engines[eit.key()].keepChoiceOfPlaces({other.virtualDesktop, other.activity});
                    keep.engines[eit.key()].placeByContext.clear();
                }
            }
            refreshDerivedFlags(keepDense);

            slots.erase(slots.begin() + i);
            removeSlot(otherSlot, /*removeFromAppBucket=*/false);
            removedAny = true;
            changed = true;
            break;
        }
    }
    return removedAny;
}

std::optional<WindowPlacement> WindowPlacementStore::take(const QString& windowId, const QString& appId,
                                                          const std::function<bool(const WindowPlacement&)>& accept,
                                                          const std::function<bool(const WindowPlacement&)>& preferred)
{
    const auto matches = [&](const WindowPlacement& p) {
        return !accept || accept(p);
    };

    // 1. Same-instance match first (daemon restart, uuid stable).
    if (!windowId.isEmpty()) {
        for (uint32_t slot = findFirstMatchingSlot(QStringView(windowId)); slot != InvalidSlot;
             slot = m_nextSameKeySlot[slot]) {
            const std::size_t dense = static_cast<std::size_t>(m_slotToDense[slot]);
            if (matches(m_records[dense])) {
                WindowPlacement p = std::move(m_records[dense]);
                removeSlot(slot, /*removeFromAppBucket=*/true);
                releaseOpenClaim(windowId);
                return p;
            }
        }
    }

    // 2. appId FIFO (close/reopen, new uuid).
    if (!appId.isEmpty()) {
        const uint32_t bucketIdx = findAppBucket(QStringView(appId));
        if (bucketIdx != InvalidSlot) {
            auto& slots = m_appBucketSlots[bucketIdx];
            const auto consumeAt = [&](std::size_t pos) {
                const uint32_t slot = slots[pos];
                const std::size_t dense = static_cast<std::size_t>(m_slotToDense[slot]);
                WindowPlacement p = std::move(m_records[dense]);
                // Snapping puts the window into a zone at once. The places of each desktop are those of one window, and
                // the new one has been on none of the desktops.
                if (!sameWindowInstance(p.windowId, windowId)) {
                    if (const auto snapping = p.engines.find(WindowPlacement::snapEngineId());
                        snapping != p.engines.end()) {
                        snapping->forgetZonesOfLeftDesktops();
                    }
                    p.forgetUserFloats();
                    p.waiting.clear();
                }
                slots.erase(slots.begin() + static_cast<std::ptrdiff_t>(pos));
                removeSlot(slot, /*removeFromAppBucket=*/false);
                if (m_appBucketSlots[bucketIdx].empty()) {
                    removeEmptyAppBucket(bucketIdx);
                }
                releaseOpenClaim(windowId);
                return p;
            };
            const auto consumable = [&](uint32_t slot, const WindowPlacement& p) {
                return matches(p) && pairingAllows(QStringView(windowId), slot) && !boundToLiveOther(windowId, p);
            };
            if (preferred) {
                for (std::size_t i = 0; i < slots.size(); ++i) {
                    const uint32_t slot = slots[i];
                    const WindowPlacement& p = m_records[static_cast<std::size_t>(m_slotToDense[slot])];
                    if (consumable(slot, p) && preferred(p)) {
                        return consumeAt(i);
                    }
                }
            }
            for (std::size_t i = 0; i < slots.size(); ++i) {
                const uint32_t slot = slots[i];
                const WindowPlacement& p = m_records[static_cast<std::size_t>(m_slotToDense[slot])];
                if (consumable(slot, p)) {
                    return consumeAt(i);
                }
            }
        }
    }
    return std::nullopt;
}

std::optional<WindowPlacement>
WindowPlacementStore::peekLiveSibling(const QString& windowId, const QString& appId,
                                      const std::function<bool(const WindowPlacement&)>& accept) const
{
    if (windowId.isEmpty() || appId.isEmpty() || !m_liveInstanceProbe) {
        return std::nullopt;
    }
    const uint32_t bucketIdx = findAppBucket(QStringView(appId));
    if (bucketIdx == InvalidSlot) {
        return std::nullopt;
    }
    for (const uint32_t slot : m_appBucketSlots[bucketIdx]) {
        const WindowPlacement& p = m_records[static_cast<std::size_t>(m_slotToDense[slot])];
        if (!boundToLiveOther(windowId, p)) {
            continue;
        }
        if (!accept || accept(p)) {
            return p;
        }
    }
    return std::nullopt;
}

std::optional<WindowPlacement> WindowPlacementStore::takeForReopen(const QString& engineId, const QString& windowId,
                                                                   const QString& appId, const QString& screenId,
                                                                   bool fallbackUserFloatsOnly, const DesktopSpan& span)
{
    const auto accept = [&](const WindowPlacement& p) {
        return acceptsReopen(p, engineId, windowId, screenId, fallbackUserFloatsOnly);
    };
    if (const auto own = peekExact(windowId); own && !own->engines.isEmpty() && !accept(*own)) {
        qCDebug(lcPlacementStore) << "takeForReopen:" << engineId << "exact record for" << windowId
                                  << "rejected (slot state" << own->slotFor(engineId).state << "screen" << own->screenId
                                  << ") — final, no FIFO fallback";
        return std::nullopt;
    }

    std::optional<WindowPlacement> rec = take(windowId, QString(), accept);
    if (!rec && !appId.isEmpty()) {
        const uint32_t bucketIdx = findAppBucket(QStringView(appId));
        if (bucketIdx != InvalidSlot) {
            auto& slots = m_appBucketSlots[bucketIdx];
            int bestPos = -1;
            quint64 bestSeq = 0;
            for (int i = 0; i < static_cast<int>(slots.size()); ++i) {
                const uint32_t slot = slots[static_cast<std::size_t>(i)];
                const std::size_t dense = static_cast<std::size_t>(m_slotToDense[slot]);
                const WindowPlacement& p = m_records[dense];
                if (!accept(p)) {
                    continue;
                }
                if (m_liveInstanceProbe && m_liveInstanceProbe(m_windowIds[dense])) {
                    continue;
                }
                if (!pairingAllows(QStringView(windowId), slot)) {
                    continue;
                }
                if (bestPos < 0 || m_sequences[dense] > bestSeq) {
                    bestPos = i;
                    bestSeq = m_sequences[dense];
                }
            }
            if (bestPos >= 0) {
                const uint32_t bestSlot = slots[static_cast<std::size_t>(bestPos)];
                const std::size_t dense = static_cast<std::size_t>(m_slotToDense[bestSlot]);
                rec = std::move(m_records[dense]);
                slots.erase(slots.begin() + bestPos);
                removeSlot(bestSlot, /*removeFromAppBucket=*/false);
                if (m_appBucketSlots[bucketIdx].empty()) {
                    removeEmptyAppBucket(bucketIdx);
                }
                releaseOpenClaim(windowId);
            }
        }
    }
    if (rec) {
        qCDebug(lcPlacementStore) << "takeForReopen:" << engineId << "consumed" << rec->windowId << "for" << windowId
                                  << "slot state" << rec->slotFor(engineId).state << "order"
                                  << rec->slotFor(engineId).order << "screen" << rec->screenId;
        if (!sameWindowInstance(rec->windowId, windowId)) {
            rec->passToNextWindow(span);
        }
        rec->windowId = windowId;
        record(*rec);
    } else {
        qCDebug(lcPlacementStore) << "takeForReopen:" << engineId << "no restorable record for" << windowId << "appId"
                                  << appId << "on" << screenId;
    }
    return rec;
}

bool WindowPlacementStore::markInstanceClosed(const QString& windowId)
{
    releaseOpenClaim(windowId);
    return false;
}

std::optional<WindowPlacement> WindowPlacementStore::peek(const QString& windowId, const QString& appId,
                                                          const std::function<bool(const WindowPlacement&)>& accept,
                                                          bool excludeLiveSiblings) const
{
    const auto matches = [&](const WindowPlacement& p) {
        return !accept || accept(p);
    };

    // 1. Same-instance match first (O(1) key lookup).
    if (!windowId.isEmpty()) {
        for (uint32_t slot = findFirstMatchingSlot(QStringView(windowId)); slot != InvalidSlot;
             slot = m_nextSameKeySlot[slot]) {
            const WindowPlacement& p = m_records[static_cast<std::size_t>(m_slotToDense[slot])];
            if (matches(p)) {
                return p;
            }
        }
    }

    // 2. appId fallback: newest accepted record.
    if (!appId.isEmpty()) {
        const uint32_t bucketIdx = findAppBucket(QStringView(appId));
        if (bucketIdx != InvalidSlot) {
            const WindowPlacement* best = nullptr;
            quint64 bestSeq = 0;
            for (const uint32_t slot : m_appBucketSlots[bucketIdx]) {
                const std::size_t dense = static_cast<std::size_t>(m_slotToDense[slot]);
                const WindowPlacement& p = m_records[dense];
                if (excludeLiveSiblings && boundToLiveOther(windowId, p)) {
                    continue;
                }
                if (matches(p) && pairingAllows(QStringView(windowId), slot)
                    && (!best || m_sequences[dense] > bestSeq)) {
                    best = &p;
                    bestSeq = m_sequences[dense];
                }
            }
            if (best) {
                return *best;
            }
        }
    }
    return std::nullopt;
}

std::optional<WindowPlacement>
WindowPlacementStore::peekForReclaim(const QString& windowId, const QString& appId,
                                     const std::function<bool(const WindowPlacement&)>& accept) const
{
    if (appId.isEmpty()) {
        return std::nullopt;
    }
    const uint32_t bucketIdx = findAppBucket(QStringView(appId));
    if (bucketIdx == InvalidSlot) {
        return std::nullopt;
    }
    const auto matches = [&](const WindowPlacement& p) {
        return !accept || accept(p);
    };
    const WindowPlacement* best = nullptr;
    quint64 bestSeq = 0;
    for (const uint32_t slot : m_appBucketSlots[bucketIdx]) {
        const std::size_t dense = static_cast<std::size_t>(m_slotToDense[slot]);
        const WindowPlacement& p = m_records[dense];
        if (!matches(p)) {
            continue;
        }
        if (sameWindowInstance(m_windowIds[dense], windowId)) {
            return p;
        }
        if (boundToLiveOther(windowId, p)) {
            continue;
        }
        if (!pairingAllows(QStringView(windowId), slot)) {
            continue;
        }
        if (!best || m_sequences[dense] > bestSeq) {
            best = &p;
            bestSeq = m_sequences[dense];
        }
    }
    if (best) {
        return *best;
    }
    return std::nullopt;
}

namespace {
/// Makes the entry of @p desktop in zonesByDesktop agree with the places: it goes when no activity has a zone there,
/// and it names the zone of one that has. The answer is whether it changed.
bool refreshZonesOfDesktop(EngineSlot& slot, int desktop)
{
    const auto entry = slot.zonesByDesktop.find(desktop);
    if (entry == slot.zonesByDesktop.end()) {
        return false;
    }
    std::optional<QString> activity;
    for (auto it = slot.placeByContext.cbegin(); it != slot.placeByContext.cend(); ++it) {
        if (it.key().desktop == desktop && !it->isFloat && !it->zoneIds.isEmpty()
            && (!activity || it.key().activity < *activity)) {
            activity = it.key().activity;
        }
    }
    if (!activity) {
        slot.zonesByDesktop.erase(entry);
        return true;
    }
    const QStringList zones = slot.placeByContext.value({desktop, *activity}).zoneIds;
    if (*entry == zones) {
        return false;
    }
    *entry = zones;
    return true;
}

/// Drops the places of @p slot in the record @p p that match @p pred, and what zonesByDesktop says of them.
template<typename Pred>
bool dropPlaces(const WindowPlacement& p, EngineSlot& slot, const Pred& pred)
{
    QSet<int> desktops;
    const std::optional<bool> before = slot.isUnchosen;
    slot.keepChoiceOfPlaces({p.virtualDesktop, p.activity});
    slot.placeByContext.removeIf([&](const auto& entry) {
        if (!pred(entry)) {
            return false;
        }
        desktops.insert(entry.key().desktop);
        return true;
    });
    for (const int desktop : std::as_const(desktops)) {
        refreshZonesOfDesktop(slot, desktop);
    }
    if (desktops.isEmpty()) {
        slot.isUnchosen = before;
    }
    return !desktops.isEmpty();
}
} // namespace

bool WindowPlacementStore::releaseSlot(const QString& windowId, const QString& engineId, bool keepsPlaces)
{
    if (windowId.isEmpty()) {
        return false;
    }
    bool changed = false;
    for (uint32_t slot = findFirstMatchingSlot(QStringView(windowId)); slot != InvalidSlot;
         slot = m_nextSameKeySlot[slot]) {
        const std::size_t dense = static_cast<std::size_t>(m_slotToDense[slot]);
        WindowPlacement& p = m_records[dense];
        const auto slotIt = p.engines.find(engineId);
        if (slotIt == p.engines.end() || slotIt->state == WindowPlacement::stateReleased()) {
            continue;
        }
        slotIt->state = QString(WindowPlacement::stateReleased());
        slotIt->zoneIds.clear();
        if (!keepsPlaces) {
            slotIt->zonesByDesktop.clear();
            // That the window did not float there stays known.
            for (DesktopPlace& place : slotIt->placeByContext) {
                place.zoneIds.clear();
            }
        }
        slotIt->order = -1;
        slotIt->userFloat = false;
        slotIt->managed = false;
        slotIt->data = QJsonObject{};
        m_flags[dense] |= FlagTouchedThisSession;
        refreshDerivedFlags(dense);
        changed = true;
    }
    return changed;
}

bool WindowPlacementStore::releaseEngineSlot(const QString& windowId, const QString& engineId)
{
    return releaseSlot(windowId, engineId, false);
}

bool WindowPlacementStore::releaseSlotKeepingPlaces(const QString& windowId, const QString& engineId)
{
    return releaseSlot(windowId, engineId, true);
}

bool WindowPlacementStore::forgetDesktopZones(const QString& windowId, const QString& engineId, int desktop,
                                              const std::optional<QString>& activity)
{
    if (desktop < 1 || windowId.isEmpty()) {
        return false;
    }
    bool changed = false;
    for (uint32_t slot = findFirstMatchingSlot(QStringView(windowId)); slot != InvalidSlot;
         slot = m_nextSameKeySlot[slot]) {
        const std::size_t dense = static_cast<std::size_t>(m_slotToDense[slot]);
        WindowPlacement& p = m_records[dense];
        const auto slotIt = p.engines.find(engineId);
        if (slotIt == p.engines.end()) {
            continue;
        }
        // Without the zone, nothing says that the window does not float there.
        const bool placesLost = dropPlaces(p, *slotIt, [desktop, &activity](const auto& entry) {
            return entry.key().desktop == desktop
                && (!activity || entry.key().activity.isEmpty() || entry.key().activity == *activity)
                && !entry.value().isFloat;
        });
        if (!refreshZonesOfDesktop(*slotIt, desktop) && !placesLost) {
            continue;
        }
        p.sequence = ++m_sequence;
        m_sequences[dense] = p.sequence;
        refreshDerivedFlags(dense);
        changed = true;
    }
    return changed;
}

bool WindowPlacementStore::recordPlace(const QString& windowId, const QString& engineId, const QString& screenId,
                                       const DesktopContext& context, const DesktopPlace& place)
{
    bool changed = false;
    for (uint32_t slot = findFirstMatchingSlot(QStringView(windowId)); slot != InvalidSlot;
         slot = m_nextSameKeySlot[slot]) {
        const std::size_t dense = static_cast<std::size_t>(m_slotToDense[slot]);
        WindowPlacement& p = m_records[dense];
        const auto slotIt = p.engines.find(engineId);
        if (p.screenId != screenId || slotIt == p.engines.end()) {
            continue;
        }
        // An older program told no activity. Its zones are places of the activity of the record.
        if (slotIt->placeByContext.isEmpty()) {
            for (auto it = slotIt->zonesByDesktop.cbegin(); it != slotIt->zonesByDesktop.cend(); ++it) {
                slotIt->placeByContext.insert({it.key(), p.activity}, {false, it.value()});
            }
        }
        if (const auto held = slotIt->placeByContext.constFind(context);
            held != slotIt->placeByContext.cend() && *held == place) {
            continue;
        }
        slotIt->placeByContext.insert(context, place);
        p.sequence = ++m_sequence;
        m_sequences[dense] = p.sequence;
        refreshDerivedFlags(dense);
        changed = true;
    }
    return changed;
}

bool WindowPlacementStore::setWaitingPlaces(const QString& windowId, const QList<WaitingPlaces>& waiting)
{
    bool changed = false;
    for (uint32_t slot = findFirstMatchingSlot(QStringView(windowId)); slot != InvalidSlot;
         slot = m_nextSameKeySlot[slot]) {
        const std::size_t dense = static_cast<std::size_t>(m_slotToDense[slot]);
        WindowPlacement& p = m_records[dense];
        if (p.waiting != waiting) {
            p.waiting = waiting;
            changed = true;
        }
    }
    return changed;
}

bool WindowPlacementStore::forgetUserFloats(const QString& windowId, const QString& engineId,
                                            const std::function<bool(const DesktopContext&)>& pred)
{
    if (windowId.isEmpty()) {
        return false;
    }
    bool changed = false;
    for (uint32_t slot = findFirstMatchingSlot(QStringView(windowId)); slot != InvalidSlot;
         slot = m_nextSameKeySlot[slot]) {
        const std::size_t dense = static_cast<std::size_t>(m_slotToDense[slot]);
        WindowPlacement& p = m_records[dense];
        const auto slotIt = p.engines.find(engineId);
        if (slotIt == p.engines.end() || !dropPlaces(p, *slotIt, [&pred](const auto& entry) {
                return pred(entry.key());
            })) {
            continue;
        }
        p.sequence = ++m_sequence;
        m_sequences[dense] = p.sequence;
        refreshDerivedFlags(dense);
        changed = true;
    }
    return changed;
}

int WindowPlacementStore::forgetUserFloatsOfOtherActivities(const QStringList& activities)
{
    int changed = 0;
    for (std::size_t dense = 0; dense < m_records.size(); ++dense) {
        const auto isGone = [&activities](const DesktopContext& context) {
            return !context.activity.isEmpty() && !activities.contains(context.activity);
        };
        bool removed = dropWaitingPlaces(m_records[dense], [&isGone](const WaitingPlace& place) {
            return isGone(place.context);
        });
        for (EngineSlot& slot : m_records[dense].engines) {
            if (!isLiveInstance(m_windowIds[dense])
                && std::all_of(slot.placeByContext.keyBegin(), slot.placeByContext.keyEnd(), isGone)) {
                // The window is closed, or the host starts and does not know it
                // yet. Without its places, a restore would give it the zone in
                // each activity.
                continue;
            }
            if (dropPlaces(m_records[dense], slot, [&isGone](const auto& entry) {
                    return isGone(entry.key());
                })) {
                removed = true;
                // Without places, a restore reads the state for each activity.
                if (slot.placeByContext.isEmpty()) {
                    slot.state = QString(WindowPlacement::stateReleased());
                    slot.zoneIds.clear();
                    slot.order = -1;
                    slot.userFloat = false;
                    slot.managed = false;
                    slot.data = QJsonObject{};
                    slot.isUnchosen.reset();
                }
            }
        }
        if (removed) {
            m_records[dense].sequence = ++m_sequence;
            m_sequences[dense] = m_records[dense].sequence;
            refreshDerivedFlags(dense);
            ++changed;
        }
    }
    return changed;
}

int WindowPlacementStore::renumberDesktopZones(int removedDesktop)
{
    if (removedDesktop < 1) {
        return 0;
    }
    int highest = removedDesktop;
    for (const WindowPlacement& p : m_records) {
        highest = std::max(highest, p.virtualDesktop);
        for (const EngineSlot& slot : p.engines) {
            for (auto d = slot.zonesByDesktop.constBegin(); d != slot.zonesByDesktop.constEnd(); ++d) {
                highest = std::max(highest, d.key());
            }
            for (auto f = slot.placeByContext.constBegin(); f != slot.placeByContext.constEnd(); ++f) {
                highest = std::max(highest, f.key().desktop);
            }
        }
        for (const WaitingPlaces& waiting : p.waiting) {
            for (const QList<WaitingPlace>& places : waiting.places) {
                for (const WaitingPlace& place : places) {
                    highest = std::max(highest, place.context.desktop);
                }
            }
        }
    }
    // One position past the highest number held: a desktop after the removed
    // one can exist with no record on it. A record on the removed desktop then
    // keeps its number, which is the successor unless the removed desktop was
    // the last. This form knows no desktop count. A caller that knows the list
    // uses remapDesktopZones.
    return remapDesktopZones(DesktopRemap::removal(removedDesktop, highest + 1));
}

int WindowPlacementStore::remapDesktopZones(const DesktopRemap& remap)
{
    if (remap.isIdentity()) {
        return 0;
    }
    int changed = 0;
    for (std::size_t d = 0; d < m_records.size(); ++d) {
        if (remapPlacementDesktops(m_records[d], remap)) {
            m_records[d].sequence = ++m_sequence;
            m_sequences[d] = m_records[d].sequence;
            refreshDerivedFlags(d);
            ++changed;
        }
    }
    return changed;
}

int WindowPlacementStore::remapRestoredDesktopZones(const DesktopRemap& remap, quint64 restoredUpTo)
{
    if (remap.isIdentity()) {
        return 0;
    }
    int changed = 0;
    for (std::size_t d = 0; d < m_records.size(); ++d) {
        const uint32_t slot = m_denseToSlot[d];
        if (m_sequences[d] > restoredUpTo || (m_flags[d] & FlagTouchedThisSession) != 0 || m_slotClaimDense[slot] >= 0
            || isLiveInstance(m_windowIds[d])) {
            continue;
        }
        if (remapPlacementDesktops(m_records[d], remap)) {
            refreshDerivedFlags(d);
            ++changed;
        }
    }
    return changed;
}

bool WindowPlacementStore::contains(const QString& windowId, const QString& appId) const
{
    if (!appId.isEmpty()) {
        const uint32_t bucketIdx = findAppBucket(QStringView(appId));
        if (bucketIdx != InvalidSlot && !m_appBucketSlots[bucketIdx].empty()) {
            return true;
        }
    }
    if (windowId.isEmpty()) {
        return false;
    }
    return findFirstMatchingSlot(QStringView(windowId)) != InvalidSlot;
}

bool WindowPlacementStore::clear(const QString& windowId)
{
    if (windowId.isEmpty()) {
        return false;
    }
    releaseOpenClaim(windowId);
    bool removed = false;
    uint32_t slot = findFirstMatchingSlot(QStringView(windowId));
    while (slot != InvalidSlot) {
        const uint32_t nextSlot = m_nextSameKeySlot[slot];
        removeSlot(slot, /*removeFromAppBucket=*/true);
        removed = true;
        slot = nextSlot;
    }
    return removed;
}

bool WindowPlacementStore::clearFreeGeometry(const QString& windowId)
{
    if (windowId.isEmpty()) {
        return false;
    }
    bool cleared = false;
    for (uint32_t slot = findFirstMatchingSlot(QStringView(windowId)); slot != InvalidSlot;
         slot = m_nextSameKeySlot[slot]) {
        const std::size_t dense = static_cast<std::size_t>(m_slotToDense[slot]);
        WindowPlacement& p = m_records[dense];
        if (!p.freeGeometryByScreen.isEmpty()) {
            p.freeGeometryByScreen.clear();
            m_flags[dense] |= FlagTouchedThisSession;
            refreshDerivedFlags(dense);
            cleared = true;
        }
    }
    return cleared;
}

bool WindowPlacementStore::clearFreeGeometry(const QString& windowId, const QString& screenId)
{
    if (windowId.isEmpty() || screenId.isEmpty()) {
        return false;
    }
    bool cleared = false;
    for (uint32_t slot = findFirstMatchingSlot(QStringView(windowId)); slot != InvalidSlot;
         slot = m_nextSameKeySlot[slot]) {
        const std::size_t dense = static_cast<std::size_t>(m_slotToDense[slot]);
        WindowPlacement& p = m_records[dense];
        if (p.freeGeometryByScreen.remove(screenId) > 0) {
            m_flags[dense] |= FlagTouchedThisSession;
            refreshDerivedFlags(dense);
            cleared = true;
        }
    }
    return cleared;
}

int WindowPlacementStore::transform(const std::function<bool(WindowPlacement&)>& fn)
{
    if (!fn) {
        return 0;
    }
    int changed = 0;
    for (std::size_t d = 0; d < m_records.size(); ++d) {
        if (fn(m_records[d])) {
            ++changed;
            if (m_records[d].windowId != m_windowIds[d]) {
                const uint32_t slot = m_denseToSlot[d];
                const bool oldComposite = (m_flags[d] & FlagCompositeKey) != 0;
                indexKeyRemove(slot, QStringView(m_keyStrings[d]), oldComposite);
                const WindowKeyView kv = classifyWindowKey(QStringView(m_records[d].windowId));
                m_windowIds[d] = m_records[d].windowId;
                m_keyStrings[d] = kv.isComposite ? kv.key.toString() : m_records[d].windowId;
                if (kv.isComposite) {
                    m_flags[d] |= FlagCompositeKey;
                } else {
                    m_flags[d] &= static_cast<uint8_t>(~FlagCompositeKey);
                }
                indexKeyInsert(slot, QStringView(m_keyStrings[d]), kv.isComposite);
            }
            m_sequences[d] = m_records[d].sequence;
            refreshDerivedFlags(d);
        }
    }
    return changed;
}

int WindowPlacementStore::removeIf(const std::function<bool(const WindowPlacement&)>& pred)
{
    if (!pred) {
        return 0;
    }
    int removed = 0;
    for (std::size_t i = m_records.size(); i > 0; --i) {
        const std::size_t d = i - 1;
        if (pred(m_records[d])) {
            removeSlot(m_denseToSlot[d], /*removeFromAppBucket=*/true);
            ++removed;
        }
    }
    return removed;
}

} // namespace PhosphorEngine
