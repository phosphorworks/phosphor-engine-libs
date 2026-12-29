// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorsnapengine_export.h"

#include <QHash>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QStringView>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

namespace PhosphorEngine {
class DesktopRemap;
}

namespace PhosphorSnapEngine {

/**
 * @brief Generational handle that references a tracked window in SnapStateTable.
 *
 * Combines a 32-bit slot index with a 32-bit generation counter. When a slot is
 * released or the table is cleared, its generation increments so stale handles
 * fail validation instead of reading recycled entries.
 */
struct PHOSPHORSNAPENGINE_EXPORT SnapWindowHandle
{
    static constexpr uint32_t InvalidIndex = std::numeric_limits<uint32_t>::max();

    uint32_t index = InvalidIndex;
    uint32_t generation = 0;

    constexpr bool isValid() const noexcept
    {
        return index != InvalidIndex;
    }

    constexpr explicit operator bool() const noexcept
    {
        return isValid();
    }

    constexpr bool operator==(const SnapWindowHandle&) const noexcept = default;
};

/**
 * @brief QObject-free, data-oriented backing store for per-context snap state.
 *
 * Stores all per-window snap state in one generational slot map with
 * Structure-of-Arrays (SoA) hot and cold columns:
 * - Hot columns: generations, per-slot presence bitflags, desktop numbers,
 *   precomputed window-ID hashes, primary zone hashes, and a dense active-slot
 *   list. Lookups, counts, and desktop/zone filters avoid secondary hash
 *   lookups and touch cold string columns only on matches.
 * - Cold columns: canonical window IDs, zone lists, live screens, pre-float
 *   zone lists, and pre-float screens.
 *
 * A window occupies a slot while at least one attribute flag is set. When the
 * last flag clears, the slot returns to the free list with an incremented
 * generation. SnapState wraps this table as a thin QObject and IPlacementState
 * adapter. Non-copyable, movable, not thread-safe.
 */
class PHOSPHORSNAPENGINE_EXPORT SnapStateTable
{
public:
    enum Flag : uint16_t {
        FlagNone = 0,
        FlagHasZones = 1u << 0,
        FlagHasScreen = 1u << 1,
        FlagHasDesktop = 1u << 2,
        FlagFloating = 1u << 3,
        FlagHasPreFloatZones = 1u << 4,
        FlagHasPreFloatScreen = 1u << 5,
        FlagAutoSnapped = 1u << 6,
        /// Only with FlagFloating, and it goes with that flag: a minimize made the float, and not the user.
        FlagMinimizeFloat = 1u << 7,
        /// Only with FlagFloating, and it goes with that flag: a key, a menu or a command of the user made the float.
        FlagUserFloat = 1u << 8,
        /// Only with FlagFloating, and it goes with that flag: another mode owns the context now, so the float is
        /// frozen memory rather than a live snapping float.
        FlagFrozenFloat = 1u << 9,
        FlagManagedMask = FlagHasZones | FlagFloating | FlagAutoSnapped,
        FlagAnyDataMask = FlagHasZones | FlagHasScreen | FlagHasDesktop | FlagFloating | FlagHasPreFloatZones
            | FlagHasPreFloatScreen | FlagAutoSnapped,
    };

    struct AssignResult
    {
        bool zoneChanged = false;
        bool screenChanged = false;
        bool desktopChanged = false;
        bool wasFloating = false;
    };

    struct ClearZoneResult
    {
        bool wasAssigned = false;
        bool matchedLastUsed = false;
    };

    struct ResidenceResult
    {
        bool screenChanged = false;
        bool desktopChanged = false;
    };

    struct SetFloatingOnScreenResult
    {
        bool changed = false;
        bool floatingChanged = false;
        bool screenChanged = false;
        bool desktopChanged = false;
    };

    struct MigrateResult
    {
        bool moved = false;
        uint16_t srcAffectedFlags = 0;
        uint16_t dstAffectedFlags = 0;
    };

    SnapStateTable();
    ~SnapStateTable();

    SnapStateTable(const SnapStateTable&) = delete;
    SnapStateTable& operator=(const SnapStateTable&) = delete;
    SnapStateTable(SnapStateTable&& other) noexcept;
    SnapStateTable& operator=(SnapStateTable&& other) noexcept;

    /// Pre-reserve slot, active-list, and bucket capacity for steady-state zero-allocation churn.
    void reserve(int expectedWindows);

    // ── Generational handle lookup and validation ──

    bool isValidHandle(SnapWindowHandle handle) const noexcept;
    SnapWindowHandle findHandle(QStringView windowId) const noexcept;

    // ── Handle-based O(1) queries (zero allocation) ──

    uint16_t flags(SnapWindowHandle handle) const noexcept;
    bool containsWindow(SnapWindowHandle handle) const noexcept;
    bool isSnapped(SnapWindowHandle handle) const noexcept;
    bool isFloating(SnapWindowHandle handle) const noexcept;
    bool isAutoSnapped(SnapWindowHandle handle) const noexcept;
    int desktop(SnapWindowHandle handle) const noexcept;
    QStringView windowIdView(SnapWindowHandle handle) const noexcept;
    QStringView screenView(SnapWindowHandle handle) const noexcept;
    QStringView primaryZoneView(SnapWindowHandle handle) const noexcept;
    QStringView preFloatScreenView(SnapWindowHandle handle) const noexcept;
    QStringView preFloatPrimaryZoneView(SnapWindowHandle handle) const noexcept;
    const QStringList& zones(SnapWindowHandle handle) const noexcept;
    const QStringList& preFloatZones(SnapWindowHandle handle) const noexcept;

    // ── String-keyed O(1) queries ──

    bool containsWindow(QStringView windowId) const noexcept;
    bool isSnapped(QStringView windowId) const noexcept;
    bool isFloating(QStringView windowId) const noexcept;
    bool isAutoSnapped(QStringView windowId) const noexcept;
    bool isMinimizeFloat(QStringView windowId) const noexcept;
    bool isUserFloat(QStringView windowId) const noexcept;
    bool isFrozenFloat(QStringView windowId) const noexcept;
    int desktopForWindow(QStringView windowId) const noexcept;
    QString screenForWindow(QStringView windowId) const;
    QString zoneForWindow(QStringView windowId) const;
    QStringList zonesForWindow(QStringView windowId) const;
    QString placementIdForWindow(QStringView windowId) const;
    QString preFloatScreen(QStringView windowId) const;
    QString preFloatZone(QStringView windowId) const;
    QStringList preFloatZones(QStringView windowId) const;

    // ── Counts and dense iteration ──

    bool isEmpty() const noexcept
    {
        return m_activeSlots.empty();
    }
    int activeSlotCount() const noexcept
    {
        return static_cast<int>(m_activeSlots.size());
    }
    int managedWindowCount() const noexcept
    {
        return static_cast<int>(m_managedCount);
    }
    int snappedWindowCount() const noexcept
    {
        return static_cast<int>(m_snappedCount);
    }
    int floatingWindowCount() const noexcept
    {
        return static_cast<int>(m_floatingCount);
    }

    std::span<const uint32_t> activeSlots() const noexcept
    {
        return m_activeSlots;
    }

    /// Direct SoA column access by live slot index from activeSlots().
    uint16_t slotFlags(uint32_t slot) const noexcept
    {
        return m_flags[slot];
    }
    const QString& slotWindowId(uint32_t slot) const noexcept
    {
        return m_windowIds[slot];
    }
    const QStringList& slotZones(uint32_t slot) const noexcept
    {
        return m_zones[slot];
    }
    const QString& slotScreen(uint32_t slot) const noexcept
    {
        return m_screens[slot];
    }
    int slotDesktop(uint32_t slot) const noexcept
    {
        return (m_flags[slot] & FlagHasDesktop) ? m_desktops[slot] : 0;
    }
    const QStringList& slotPreFloatZones(uint32_t slot) const noexcept
    {
        return m_preFloatZones[slot];
    }
    const QString& slotPreFloatScreen(uint32_t slot) const noexcept
    {
        return m_preFloatScreens[slot];
    }
    SnapWindowHandle handleForSlot(uint32_t slot) const noexcept
    {
        return SnapWindowHandle{slot, m_generations[slot]};
    }

    /// Invoke @p fn(windowId, zones, screen, desktop) for every snapped window without secondary hash lookups.
    template<typename Fn>
    void forEachSnapped(Fn&& fn) const
    {
        for (const uint32_t slot : m_activeSlots) {
            const uint16_t f = m_flags[slot];
            if ((f & FlagHasZones) == 0) {
                continue;
            }
            const QString& screen = (f & FlagHasScreen) ? m_screens[slot] : emptyString();
            const int desktopVal = (f & FlagHasDesktop) ? m_desktops[slot] : 0;
            fn(m_windowIds[slot], m_zones[slot], screen, desktopVal);
        }
    }

    /// Return the highest recorded desktop number across active slots, or 0 when none are set.
    int highestDesktop() const noexcept;

    // ── Buffer-reusing bulk queries ──

    void managedWindowsInto(QStringList& out) const;
    void snappedWindowsInto(QStringList& out) const;
    void floatingWindowsInto(QStringList& out) const;
    void windowsInZoneInto(QStringView zoneId, QStringList& out) const;
    void windowsOnScreenAndDesktopInto(QStringView screenId, int virtualDesktop, QStringList& out) const;
    void collectOccupiedZonesInto(QStringView screenFilter, int desktopFilter, QSet<QString>& out) const;

    // ── Mutations ──

    AssignResult assignSingleZone(const QString& windowId, const QString& zoneId, const QString& screenId,
                                  int virtualDesktop);
    AssignResult assignZones(const QString& windowId, const QStringList& validZoneIds, const QString& screenId,
                             int virtualDesktop);
    ClearZoneResult clearZoneAssignment(QStringView windowId, bool preserveScreenAndDesktop,
                                        QStringView lastUsedZoneId);
    ClearZoneResult unsnapForFloat(QStringView windowId, QStringView lastUsedZoneId);
    bool clearScreenAndDesktop(QStringView windowId);
    ResidenceResult recordResidence(const QString& windowId, const QString& screenId, int virtualDesktop);
    bool reassignDesktop(QStringView windowId, int virtualDesktop);
    bool remapDesktops(const PhosphorEngine::DesktopRemap& remap);

    bool setFloating(const QString& windowId, bool floating);
    SetFloatingOnScreenResult setFloatingOnScreen(const QString& windowId, const QString& screenId, int virtualDesktop);
    /// Says who made the float that the window has. Changes nothing for a window that does not float.
    void setMinimizeFloat(QStringView windowId, bool isMinimizeFloat);
    /// Returns whether the mark changed.
    bool setUserFloat(QStringView windowId, bool isUserFloat);
    void setFrozenFloat(QStringView windowId, bool isFrozenFloat);

    bool clearPreFloatZone(QStringView windowId);
    bool addPreFloatZone(const QString& windowId, const QStringList& zoneIds);
    bool addPreFloatScreen(const QString& windowId, const QString& screenId);

    bool markAsAutoSnapped(const QString& windowId);
    bool clearAutoSnapped(QStringView windowId);

    bool removeWindowData(QStringView windowId);
    MigrateResult migrateWindowTo(SnapStateTable& target, QStringView windowId, const QString& newScreenId,
                                  const QString& targetFallbackScreen);
    int pruneNotIn(const QSet<QString>& aliveWindowIds);
    int clearAllWindowData();

    // ── Focus memory (stored as generational handles) ──

    void noteFocused(QStringView windowId);
    SnapWindowHandle lastSnappedFocusHandle() const noexcept
    {
        return m_lastSnappedFocus;
    }
    SnapWindowHandle lastFloatingFocusHandle() const noexcept
    {
        return m_lastFloatingFocus;
    }
    QString lastSnappedFocus() const;
    QString lastFloatingFocus() const;
    bool hasFocusMemory() const noexcept
    {
        return isValidHandle(m_lastSnappedFocus) || isValidHandle(m_lastFloatingFocus);
    }

    // ── Compatibility view export and bulk replacement ──

    void exportZoneAssignments(QHash<QString, QStringList>& out) const;
    void exportScreenAssignments(QHash<QString, QString>& out) const;
    void exportDesktopAssignments(QHash<QString, int>& out) const;
    void exportPreFloatZoneAssignments(QHash<QString, QStringList>& out) const;
    void exportPreFloatScreenAssignments(QHash<QString, QString>& out) const;

    bool replaceScreenAssignments(const QHash<QString, QString>& screens);
    bool replacePreFloatScreenAssignments(const QHash<QString, QString>& screens);

private:
    static constexpr uint32_t EmptyBucket = std::numeric_limits<uint32_t>::max();
    static constexpr uint32_t TombstoneBucket = EmptyBucket - 1u;

    static const QString& emptyString() noexcept;
    static const QStringList& emptyStringList() noexcept;

    uint32_t findSlot(QStringView windowId, size_t hash) const noexcept;
    uint32_t findSlot(QStringView windowId) const noexcept;
    uint32_t findOrCreateSlot(const QString& windowId, size_t hash);
    void releaseSlot(uint32_t slot);
    void setSlotFlags(uint32_t slot, uint16_t newFlags);

    void ensureBucketCapacity(size_t requiredEntries);
    void rehashBuckets(size_t newBucketCount);
    void insertBucketEntry(uint32_t slot, size_t hash);
    void eraseBucketEntry(uint32_t slot, size_t hash);

    // Hot SoA columns.
    std::vector<uint32_t> m_generations;
    std::vector<uint16_t> m_flags;
    std::vector<int32_t> m_desktops;
    std::vector<size_t> m_idHashes;
    std::vector<size_t> m_primaryZoneHashes;
    std::vector<uint32_t> m_activePos;
    std::vector<uint32_t> m_activeSlots;
    std::vector<uint32_t> m_freeSlots;
    std::vector<uint32_t> m_buckets;

    size_t m_bucketOccupied = 0; // Live entries plus tombstones.
    uint32_t m_managedCount = 0;
    uint32_t m_snappedCount = 0;
    uint32_t m_floatingCount = 0;
    uint32_t m_screenCount = 0;
    uint32_t m_desktopCount = 0;
    uint32_t m_preFloatZonesCount = 0;
    uint32_t m_preFloatScreenCount = 0;

    SnapWindowHandle m_lastSnappedFocus;
    SnapWindowHandle m_lastFloatingFocus;

    // Cold SoA columns.
    std::vector<QString> m_windowIds;
    std::vector<QStringList> m_zones;
    std::vector<QString> m_screens;
    std::vector<QStringList> m_preFloatZones;
    std::vector<QString> m_preFloatScreens;
};

} // namespace PhosphorSnapEngine
