// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QHashFunctions>
#include <QLatin1Char>
#include <QStringView>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

namespace PhosphorEngine::Detail {

constexpr uint32_t kFlatIndexEmpty = std::numeric_limits<uint32_t>::max();

/// Zero-allocation slice matching PhosphorIdentity::WindowId::extractInstanceId.
inline QStringView extractInstanceView(QStringView windowId) noexcept
{
    if (windowId.isEmpty()) {
        return windowId;
    }
    const qsizetype sep = windowId.indexOf(QLatin1Char('|'));
    return (sep >= 0) ? windowId.sliced(sep + 1) : windowId;
}

inline std::size_t nextPowerOfTwo(std::size_t n) noexcept
{
    std::size_t p = 16;
    while (p < n && p <= (std::numeric_limits<std::size_t>::max() >> 1)) {
        p <<= 1;
    }
    return p;
}

inline uint64_t hashStringView(QStringView key) noexcept
{
    return static_cast<uint64_t>(qHash(key));
}

template<typename T>
inline void reserveIfSmaller(std::vector<T>& vec, std::size_t target)
{
    if (vec.capacity() < target) {
        vec.reserve(target);
    }
}

template<typename Bucket>
void flatIndexClear(std::vector<Bucket>& buckets, std::size_t& count) noexcept
{
    for (Bucket& b : buckets) {
        b.hash = 0;
        b.value = kFlatIndexEmpty;
    }
    count = 0;
}

template<typename Bucket>
void flatIndexRehash(std::vector<Bucket>& buckets, std::size_t newCap)
{
    std::vector<Bucket> next(newCap);
    const std::size_t mask = newCap - 1;
    for (const Bucket& b : buckets) {
        if (b.value == kFlatIndexEmpty) {
            continue;
        }
        std::size_t pos = static_cast<std::size_t>(b.hash) & mask;
        while (next[pos].value != kFlatIndexEmpty) {
            pos = (pos + 1) & mask;
        }
        next[pos] = b;
    }
    buckets = std::move(next);
}

template<typename Bucket>
void flatIndexReserve(std::vector<Bucket>& buckets, std::size_t expectedEntries)
{
    if (expectedEntries == 0) {
        return;
    }
    const std::size_t needed = nextPowerOfTwo(expectedEntries * 2 + 1);
    if (needed > buckets.size()) {
        flatIndexRehash(buckets, needed);
    }
}

template<typename Bucket, typename KeyAccessor>
uint32_t flatIndexFind(const std::vector<Bucket>& buckets, std::size_t count, QStringView key,
                       const KeyAccessor& keyOf) noexcept
{
    const std::size_t cap = buckets.size();
    if (cap == 0 || count == 0) {
        return kFlatIndexEmpty;
    }
    const std::size_t mask = cap - 1;
    const uint64_t h = hashStringView(key);
    std::size_t pos = static_cast<std::size_t>(h) & mask;
    for (;;) {
        const Bucket& b = buckets[pos];
        if (b.value == kFlatIndexEmpty) {
            return kFlatIndexEmpty;
        }
        if (b.hash == h && keyOf(b.value) == key) {
            return b.value;
        }
        pos = (pos + 1) & mask;
    }
}

template<typename Bucket, typename KeyAccessor>
void flatIndexUpsert(std::vector<Bucket>& buckets, std::size_t& count, QStringView key, uint32_t value,
                     const KeyAccessor& keyOf)
{
    if (buckets.empty() || (count + 1) * 2 > buckets.size()) {
        const std::size_t nextCap = buckets.empty() ? 16 : (buckets.size() * 2);
        flatIndexRehash(buckets, nextCap);
    }
    const std::size_t mask = buckets.size() - 1;
    const uint64_t h = hashStringView(key);
    std::size_t pos = static_cast<std::size_t>(h) & mask;
    for (;;) {
        Bucket& b = buckets[pos];
        if (b.value == kFlatIndexEmpty) {
            b.hash = h;
            b.value = value;
            ++count;
            return;
        }
        if (b.hash == h && keyOf(b.value) == key) {
            b.value = value;
            return;
        }
        pos = (pos + 1) & mask;
    }
}

template<typename Bucket>
bool flatIndexReplaceValue(std::vector<Bucket>& buckets, std::size_t count, QStringView key, uint32_t oldValue,
                           uint32_t newValue) noexcept
{
    const std::size_t cap = buckets.size();
    if (cap == 0 || count == 0) {
        return false;
    }
    const std::size_t mask = cap - 1;
    const uint64_t h = hashStringView(key);
    std::size_t pos = static_cast<std::size_t>(h) & mask;
    for (;;) {
        Bucket& b = buckets[pos];
        if (b.value == kFlatIndexEmpty) {
            return false;
        }
        if (b.hash == h && b.value == oldValue) {
            b.value = newValue;
            return true;
        }
        pos = (pos + 1) & mask;
    }
}

template<typename Bucket>
void flatIndexBackwardShiftEraseAt(std::vector<Bucket>& buckets, std::size_t& count, std::size_t pos) noexcept
{
    const std::size_t mask = buckets.size() - 1;
    std::size_t hole = pos;
    std::size_t cur = (hole + 1) & mask;
    while (buckets[cur].value != kFlatIndexEmpty) {
        const std::size_t home = static_cast<std::size_t>(buckets[cur].hash) & mask;
        const std::size_t distCur = (cur - home) & mask;
        const std::size_t distHole = (hole - home) & mask;
        if (distHole < distCur) {
            buckets[hole] = buckets[cur];
            hole = cur;
        }
        cur = (cur + 1) & mask;
    }
    buckets[hole] = Bucket{};
    --count;
}

template<typename Bucket>
bool flatIndexEraseByKeyAndValue(std::vector<Bucket>& buckets, std::size_t& count, QStringView key,
                                 uint32_t value) noexcept
{
    const std::size_t cap = buckets.size();
    if (cap == 0 || count == 0) {
        return false;
    }
    const std::size_t mask = cap - 1;
    const uint64_t h = hashStringView(key);
    std::size_t pos = static_cast<std::size_t>(h) & mask;
    for (;;) {
        const Bucket& b = buckets[pos];
        if (b.value == kFlatIndexEmpty) {
            return false;
        }
        if (b.hash == h && b.value == value) {
            flatIndexBackwardShiftEraseAt(buckets, count, pos);
            return true;
        }
        pos = (pos + 1) & mask;
    }
}

} // namespace PhosphorEngine::Detail
