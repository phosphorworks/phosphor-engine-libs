// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorEngine/WindowPlacement.h>
#include "phosphorengine_export.h"

#include <QJsonObject>
#include <QList>
#include <QPoint>
#include <QSet>
#include <QString>
#include <QStringView>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

namespace PhosphorEngine {

class DesktopRemap;

/// The single source of truth for window restore state in the unified model.
///
/// Holds AT MOST ONE WindowPlacement record PER WINDOW INSTANCE (not per engine),
/// captured live by the engines. Records are keyed two ways so they survive both a daemon
/// restart (the instance component is stable while the window stays open) and a
/// close→reopen (uuid changes, so the appId FIFO carries it).
///
/// The core invariant — `record()` MERGES into the single record for the same
/// instance — gives per-mode state independence with a shared free/float geometry:
/// each engine updates only its OWN slot (in `engines`, keyed by engineId()) plus
/// any free-geometry change, so a window may be `snapped` in the snap engine AND
/// `floating` in the autotile engine at once, each engine remembering the window's
/// state in its own mode, while the un-managed position lives once in
/// freeGeometryByScreen (shared across modes, keyed per screen).
class PHOSPHORENGINE_EXPORT WindowPlacementStore
{
public:
    WindowPlacementStore() = default;
    ~WindowPlacementStore() = default;
    WindowPlacementStore(const WindowPlacementStore& other);
    WindowPlacementStore& operator=(const WindowPlacementStore& other);
    WindowPlacementStore(WindowPlacementStore&& other) noexcept;
    WindowPlacementStore& operator=(WindowPlacementStore&& other) noexcept;

    /// Pre-reserve dense record arrays, slot tables, and open-addressed lookup indices.
    void reserve(int expectedRecords);

    /// Record / MERGE this window's placement. The incoming record supplies only
    /// the calling engine's slot (in `engines`) and any free-geometry update; if a
    /// record for the same live instance already exists (in any appId bucket) the
    /// incoming engine slot(s) and free-geometry screen(s) are merged in, leaving
    /// the other engine's slot and other screens' free geometry intact. Otherwise
    /// the record is appended to its appId's FIFO. No-op on an invalid record.
    /// Returns true if the store actually changed — false when the merge produced
    /// a content-identical record, so callers can skip marking state dirty and
    /// avoid a self-perpetuating save loop. Stamps a fresh monotonic `sequence`
    /// whenever it changes anything (the content-identical short-circuit leaves
    /// the existing record, sequence included, untouched).
    bool record(WindowPlacement placement);

    /// Restore lookup: the first record whose `accept` predicate passes, trying
    /// the same-instance match before the appId FIFO (oldest first). The matched
    /// record is REMOVED (consumed) and returned. `accept` lets the caller reject
    /// cross-screen / disabled-context candidates.
    ///
    /// `preferred` (optional) ranks the appId-FIFO branch ONLY: when supplied, the
    /// oldest entry satisfying BOTH `accept` and `preferred` is consumed first, and
    /// only if none qualifies does the oldest merely-accepted entry win. The
    /// same-instance match is unaffected — a window's own record is always used in
    /// whatever state it holds. Lets a caller restore the most meaningful record
    /// (e.g. a snapped placement) ahead of a contentless free/floating sibling that
    /// is merely older in the FIFO.
    ///
    /// The appId branch never consumes a record bound to a still-LIVE sibling
    /// (per the live-instance probe), the same exclusion takeForReopen and
    /// claimForOpen apply. Such a record describes a different, open window,
    /// never this one's history. Unwired (tests) means no exclusion.
    std::optional<WindowPlacement> take(const QString& windowId, const QString& appId,
                                        const std::function<bool(const WindowPlacement&)>& accept = {},
                                        const std::function<bool(const WindowPlacement&)>& preferred = {});

    /// The EARLIEST-RECORDED record in @p appId's bucket that is bound to a
    /// live window OTHER than @p windowId's instance and passes @p accept, or
    /// nullopt. Non-consuming.
    std::optional<WindowPlacement>
    peekLiveSibling(const QString& windowId, const QString& appId,
                    const std::function<bool(const WindowPlacement&)>& accept = {}) const;

    /// Reopen resolve: the shared consumption pattern the tiling engines'
    /// open-time restores use. Returns the consumed record (already re-recorded),
    /// or nullopt when no record passed. It has no other side effect. The own
    /// record of the window is final when any engine wrote it, also when it has
    /// nothing for @p engineId. The window is then new in that mode, and it
    /// takes no float of another window.
    ///
    /// The record of a closed window keeps the zones on @p span only, where the
    /// new window is (WindowPlacement::passToNextWindow()). Without a span it
    /// keeps none.
    ///
    /// With @p fallbackUserFloatsOnly, the same-app fallback refuses another
    /// window's float that the engine decided (EngineSlot::engineDecided). The
    /// window's own record is accepted with either mark.
    std::optional<WindowPlacement> takeForReopen(const QString& engineId, const QString& windowId, const QString& appId,
                                                 const QString& screenId, bool fallbackUserFloatsOnly = false,
                                                 const DesktopSpan& span = {});

    /// Non-consuming lookup (unlike take): the record for the same live instance, else
    /// the NEWEST record in the appId bucket whose `accept` passes. Leaves the
    /// store unchanged.
    std::optional<WindowPlacement> peek(const QString& windowId, const QString& appId,
                                        const std::function<bool(const WindowPlacement&)>& accept = {},
                                        bool excludeLiveSiblings = false) const;

    /// Same-instance peek: branch 1 of peek() only, never the appId-FIFO fallback.
    std::optional<WindowPlacement> peekExact(const QString& windowId) const
    {
        return peek(windowId, QString());
    }

    /// Non-consuming lookup for the tiling engines' reopen claim.
    /// Returns nullopt when @p appId is empty, since a bare id has no bucket.
    std::optional<WindowPlacement> peekForReclaim(const QString& windowId, const QString& appId,
                                                  const std::function<bool(const WindowPlacement&)>& accept = {}) const;

    /// True if a record exists for the same live instance, or (if @p appId non-empty)
    /// any record in that appId bucket.
    bool contains(const QString& windowId, const QString& appId = QString()) const;

    /// The window CLOSED: drop its open claim (releaseOpenClaim).
    bool markInstanceClosed(const QString& windowId);

    /// Reserve, once per opening window instance, the record that instance owns.
    /// Returns the claimed record, or nullopt when nothing is claimable.
    std::optional<WindowPlacement> claimForOpen(const QString& windowId, const QString& appId);

    /// Drop @p windowId's open claim, so a claim never outlives the instance that made it.
    void releaseOpenClaim(const QString& windowId);

    /// The opening window @p windowId took the place of the closed window
    /// @p closedWindowId. Its claim moves to the record of that window, so that
    /// the record it had claimed is free for another window of the app. Without
    /// such a record the claim goes. A window that an engine captured keeps the
    /// claim on its own record.
    void moveOpenClaim(const QString& windowId, const QString& closedWindowId);

    /// The reopen-contract claim: claimForOpen restricted to what the opening
    /// screen can restore.
    std::optional<WindowPlacement> claimForOpen(const QString& windowId, const QString& appId,
                                                const QString& openingScreenId,
                                                const std::function<bool(const WindowPlacement&)>& restorableHere);

    /// Drop every open claim whose instance is not in @p aliveInstanceIds.
    /// Returns how many went.
    int releaseOpenClaimsExcept(const QSet<QString>& aliveInstanceIds);

    /// Inject the live-window probe behind every live-sibling exclusion in the store.
    void setLiveInstanceProbe(std::function<bool(const QString& windowId)> probe)
    {
        m_liveInstanceProbe = std::move(probe);
    }

    /// Whether the probe reports @p windowId's instance as a still-open window.
    bool isLiveInstance(const QString& windowId) const
    {
        return m_liveInstanceProbe && m_liveInstanceProbe(windowId);
    }

    /// Collapse stale pure-float duplicates for an app, keeping @p keepWindowId.
    /// Returns true if at least one sibling was removed.
    bool collapsePureFloatSiblings(const QString& appId, const QString& keepWindowId);

    /// Drop any record for the same live instance (and prune the empty bucket).
    /// Returns true if a record was actually removed.
    bool clear(const QString& windowId);

    /// Clear ONLY the shared free/float geometry for the same live instance, leaving the
    /// engine slots and context intact. Returns true if anything was cleared.
    bool clearFreeGeometry(const QString& windowId);
    bool clearFreeGeometry(const QString& windowId, const QString& screenId);

    /// Downgrade one engine's slot to WindowPlacement::stateReleased() on
    /// every record for the same live instance. Returns true if any record changed.
    bool releaseEngineSlot(const QString& windowId, const QString& engineId);
    /// The same for a window that stays on its screen: the places of its
    /// other desktops stay in the slot. The caller forgets the one it leaves.
    bool releaseSlotKeepingPlaces(const QString& windowId, const QString& engineId);

    /// Drop one desktop's entry from an engine slot's zonesByDesktop map, unless another activity has a zone there, and
    /// the entries of placeByContext that name a zone there: the one of @p activity and the
    /// one that was saved without an activity, or all of them without @p activity.
    /// Returns true when an entry was actually removed.
    bool forgetDesktopZones(const QString& windowId, const QString& engineId, int desktop,
                            const std::optional<QString>& activity = std::nullopt);

    /// Give the window @p place in @p context, where no engine can capture it now. Only a record of @p screenId that
    /// has a slot of the engine takes it. Returns true when the record changed.
    bool recordPlace(const QString& windowId, const QString& engineId, const QString& screenId,
                     const DesktopContext& context, const DesktopPlace& place);

    /// Replace the places of the window on monitors that are away. Returns true when the record changed.
    bool setWaitingPlaces(const QString& windowId, const QList<WaitingPlaces>& waiting);

    /// Drop the entries of one engine slot's placeByContext that match @p pred.
    /// Returns true when an entry was actually removed.
    bool forgetUserFloats(const QString& windowId, const QString& engineId,
                          const std::function<bool(const DesktopContext&)>& pred);
    /// Drop the entries of all records for an activity that is not in
    /// @p activities. A closed window without another place keeps them. No activity shows them, and the app's next
    /// window can use them. The number of records that changed.
    int forgetUserFloatsOfOtherActivities(const QStringList& activities);

    /// Drop @p removedDesktop from every slot's zonesByDesktop map and shift higher desktops down. A record-level
    /// desktop on the removed one keeps its number, which is the successor unless the removed desktop was the last.
    /// A caller that knows the desktop list uses remapDesktopZones.
    int renumberDesktopZones(int removedDesktop);

    /// Move every slot's zonesByDesktop and placeByContext entries and the record-level desktop through
    /// @p remap. The entries of a removed desktop go. A record-level desktop that was removed takes
    /// DesktopRemap::successor, never 0.
    int remapDesktopZones(const DesktopRemap& remap);

    /// Remap desktop zones for restored records stamped at or below @p restoredUpTo.
    int remapRestoredDesktopZones(const DesktopRemap& remap, quint64 restoredUpTo);

    /// The stamp of the newest record.
    quint64 sequence() const
    {
        return m_sequence;
    }

    /// Apply an in-place mutation to every record; @p fn returns true when it changed
    /// the record. Returns the number changed. Does not move records between app buckets.
    int transform(const std::function<bool(WindowPlacement&)>& fn);

    /// Remove every record matching @p pred. Returns the count removed.
    int removeIf(const std::function<bool(const WindowPlacement&)>& pred);

    /// All records, in no particular order.
    QList<WindowPlacement> records() const;

    /// Serialize records to JSON with output origin at (0, 0).
    QJsonObject serialize(const std::function<bool(const WindowPlacement&)>& keep = {}) const;
    void deserialize(const QJsonObject& obj);

    /// The top-left of the output a free-geometry key lies on.
    using OutputOrigin = std::function<std::optional<QPoint>(const QString& screenId)>;
    QJsonObject serialize(const std::function<bool(const WindowPlacement&)>& keep, const OutputOrigin& originFor) const;
    void deserialize(const QJsonObject& obj, const OutputOrigin& originFor);

    int size() const;

public:
    /// Per-app record cap (public so tests can pin the eviction contract).
    static constexpr int MaxPerApp = 16;

    /// The serialized format's version, stamped as "_version". 1 (no stamp):
    /// absolute float-back rects. 2: rects relative to their output.
    static constexpr int FormatVersion = 2;
    /// The version @p stored was written in (1 when unstamped).
    static int formatVersionOf(const QJsonObject& stored);

private:
    bool releaseSlot(const QString& windowId, const QString& engineId, bool keepsPlaces);
    static constexpr uint32_t InvalidSlot = std::numeric_limits<uint32_t>::max();

    static constexpr uint8_t FlagCompositeKey = 1U << 0;
    static constexpr uint8_t FlagHasEngines = 1U << 1;
    static constexpr uint8_t FlagHasRestorable = 1U << 2;
    static constexpr uint8_t FlagIsPureFloat = 1U << 3;
    static constexpr uint8_t FlagTouchedThisSession = 1U << 4;

    struct IndexBucket
    {
        uint64_t hash = 0;
        uint32_t value = InvalidSlot;
    };

    // ── Dense contiguous record storage (0 .. recordCount - 1) ──
    std::vector<WindowPlacement> m_records;
    std::vector<QString> m_windowIds;
    std::vector<QString> m_keyStrings;
    std::vector<QString> m_appIds;
    std::vector<quint64> m_sequences;
    std::vector<uint8_t> m_flags;
    std::vector<uint32_t> m_denseToSlot;

    // ── Stable slot indirection & intrusive same-key chains ──
    std::vector<int32_t> m_slotToDense;
    std::vector<uint32_t> m_nextSameKeySlot;
    std::vector<int32_t> m_slotClaimDense;
    std::vector<uint32_t> m_freeSlots;

    // ── Open-addressed O(1) instance/exact key indices (QStringView -> head slot) ──
    std::vector<IndexBucket> m_compositeBuckets;
    std::size_t m_compositeCount = 0;
    std::vector<IndexBucket> m_exactBuckets;
    std::size_t m_exactCount = 0;

    // ── Flat appId FIFO buckets (ordered slot vectors, max MaxPerApp entries each) ──
    std::vector<QString> m_appBucketKeys;
    std::vector<std::vector<uint32_t>> m_appBucketSlots;
    std::vector<IndexBucket> m_appBucketBuckets;
    std::size_t m_appBucketCount = 0;

    // ── Transient open-claim table (kept in lockstep with m_slotClaimDense) ──
    std::vector<QString> m_claimInstances;
    std::vector<uint32_t> m_claimSlots;
    std::vector<IndexBucket> m_openPairingBuckets;
    std::size_t m_openPairingCount = 0;

    quint64 m_sequence = 0;
    std::function<bool(const QString&)> m_liveInstanceProbe;

    // ── Internal storage & index helpers ──
    void clearAllStorage() noexcept;
    void ensureRecordCapacityForAdd();
    uint32_t allocateSlot();
    uint32_t insertRecord(WindowPlacement&& placement);
    void removeSlot(uint32_t slot, bool removeFromAppBucket = true) noexcept;
    void refreshDerivedFlags(std::size_t denseIdx) noexcept;

    uint32_t findFirstMatchingSlot(QStringView windowId) const noexcept;
    void indexKeyInsert(uint32_t slot, QStringView key, bool isComposite);
    void indexKeyRemove(uint32_t slot, QStringView key, bool isComposite) noexcept;

    uint32_t findAppBucket(QStringView appId) const noexcept;
    uint32_t getOrCreateAppBucket(const QString& appId);
    void eraseSlotFromAppBucket(QStringView appId, uint32_t slot) noexcept;
    void removeEmptyAppBucket(uint32_t bucketIdx) noexcept;
    void evictForCapacity(uint32_t bucketIdx);

    bool pairingAllows(QStringView windowId, uint32_t candidateSlot) const noexcept;
    void setOpenClaim(const QString& instanceId, uint32_t targetSlot);
    void dropClaimsNaming(uint32_t slot) noexcept;
    void removeClaimDense(std::size_t claimDense) noexcept;
    bool boundToLiveOther(const QString& askingWindowId, const WindowPlacement& p) const;

    std::optional<WindowPlacement> claimForOpenImpl(const QString& windowId, const QString& appId, bool ownRecordFinal,
                                                    const QString& openingScreenId,
                                                    const std::function<bool(const WindowPlacement&)>& restorableHere);
};

} // namespace PhosphorEngine
