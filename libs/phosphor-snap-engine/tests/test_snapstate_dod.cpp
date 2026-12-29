// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngine/DesktopRemap.h>
#include <PhosphorEngine/IWindowRegistry.h>
#include <PhosphorSnapEngine/SnapState.h>
#include <PhosphorSnapEngine/SnapStateTable.h>

#include <QHash>
#include <QSet>
#include <QSignalSpy>
#include <QString>
#include <QStringList>
#include <QTest>
#include <QUuid>

#include <cstddef>
#include <cstdlib>
#include <new>

using namespace PhosphorSnapEngine;

namespace {

#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__) || defined(__SANITIZE_UNDEFINED__)
#define PSE_SANITIZER_ACTIVE 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer) || __has_feature(memory_sanitizer)             \
    || __has_feature(undefined_behavior_sanitizer)
#define PSE_SANITIZER_ACTIVE 1
#else
#define PSE_SANITIZER_ACTIVE 0
#endif
#else
#define PSE_SANITIZER_ACTIVE 0
#endif

constexpr bool kSanitizerActive = (PSE_SANITIZER_ACTIVE != 0);

thread_local int tl_countingDepth = 0;
thread_local std::size_t tl_allocCount = 0;

struct AllocScope
{
    AllocScope() noexcept
    {
        if (tl_countingDepth == 0) {
            tl_allocCount = 0;
        }
        ++tl_countingDepth;
    }

    ~AllocScope() noexcept
    {
        --tl_countingDepth;
    }

    std::size_t count() const noexcept
    {
        return tl_allocCount;
    }
};

#if !PSE_SANITIZER_ACTIVE
void* trackedAlloc(std::size_t size, std::size_t alignment) noexcept
{
    if (tl_countingDepth > 0) {
        ++tl_allocCount;
    }
    const std::size_t allocSize = size == 0 ? 1 : size;
    if (alignment <= alignof(std::max_align_t)) {
        return std::malloc(allocSize);
    }
    const std::size_t alignedSize = ((allocSize + alignment - 1) / alignment) * alignment;
    return std::aligned_alloc(alignment, alignedSize);
}

void trackedFree(void* ptr) noexcept
{
    std::free(ptr);
}
#endif

class StubWindowRegistry : public PhosphorEngine::IWindowRegistry
{
public:
    QHash<QString, QString> canonicalMap;

    QString canonicalizeWindowId(const QString& rawWindowId) override
    {
        return canonicalMap.value(rawWindowId, rawWindowId);
    }

    QString canonicalizeForLookup(const QString& windowId) const override
    {
        return canonicalMap.value(windowId, windowId);
    }

    QString appIdFor(const QString&) const override
    {
        return {};
    }
};

} // namespace

#if !PSE_SANITIZER_ACTIVE
void* operator new(std::size_t size)
{
    void* p = trackedAlloc(size, alignof(std::max_align_t));
    if (!p) {
        std::abort();
    }
    return p;
}

void* operator new[](std::size_t size)
{
    void* p = trackedAlloc(size, alignof(std::max_align_t));
    if (!p) {
        std::abort();
    }
    return p;
}

void* operator new(std::size_t size, const std::nothrow_t&) noexcept
{
    return trackedAlloc(size, alignof(std::max_align_t));
}

void* operator new[](std::size_t size, const std::nothrow_t&) noexcept
{
    return trackedAlloc(size, alignof(std::max_align_t));
}

void* operator new(std::size_t size, std::align_val_t alignment)
{
    void* p = trackedAlloc(size, static_cast<std::size_t>(alignment));
    if (!p) {
        std::abort();
    }
    return p;
}

void* operator new[](std::size_t size, std::align_val_t alignment)
{
    void* p = trackedAlloc(size, static_cast<std::size_t>(alignment));
    if (!p) {
        std::abort();
    }
    return p;
}

void* operator new(std::size_t size, std::align_val_t alignment, const std::nothrow_t&) noexcept
{
    return trackedAlloc(size, static_cast<std::size_t>(alignment));
}

void* operator new[](std::size_t size, std::align_val_t alignment, const std::nothrow_t&) noexcept
{
    return trackedAlloc(size, static_cast<std::size_t>(alignment));
}

void operator delete(void* ptr) noexcept
{
    trackedFree(ptr);
}

void operator delete[](void* ptr) noexcept
{
    trackedFree(ptr);
}

void operator delete(void* ptr, std::size_t) noexcept
{
    trackedFree(ptr);
}

void operator delete[](void* ptr, std::size_t) noexcept
{
    trackedFree(ptr);
}

void operator delete(void* ptr, const std::nothrow_t&) noexcept
{
    trackedFree(ptr);
}

void operator delete[](void* ptr, const std::nothrow_t&) noexcept
{
    trackedFree(ptr);
}

void operator delete(void* ptr, std::align_val_t) noexcept
{
    trackedFree(ptr);
}

void operator delete[](void* ptr, std::align_val_t) noexcept
{
    trackedFree(ptr);
}

void operator delete(void* ptr, std::size_t, std::align_val_t) noexcept
{
    trackedFree(ptr);
}

void operator delete[](void* ptr, std::size_t, std::align_val_t) noexcept
{
    trackedFree(ptr);
}
#endif

class TestSnapStateDod : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void generationalHandlesAndSlotReuse();
    void hashTableGrowthAndTombstoneCompaction();
    void zoneAssignmentAndSignals();
    void floatUnfloatAndPreFloatParity();
    void focusMemoryAndLayerTransitions();
    void bulkQueriesAndIntoBufferReuse();
    void migrateWindowAndDesktopRemap();
    void minimizeFloatGoesWithTheFloat();
    void frozenFloatClearedOnLiveFloatAndLiveWinsOnMigrate();
    void pruneStaleAndCanonicalLookup();
    void compatHashViewsAndSetters();
    void zeroSteadyStateOperatorNew();
};

void TestSnapStateDod::generationalHandlesAndSlotReuse()
{
    SnapState state(QStringLiteral("DP-1"));
    state.reserve(16);

    const QString w1 = QStringLiteral("app|1");
    const QString w2 = QStringLiteral("app|2");
    const QString z1 = QStringLiteral("{00000000-0000-0000-0000-000000000001}");
    const QString z2 = QStringLiteral("{00000000-0000-0000-0000-000000000002}");

    state.assignWindowToZone(w1, z1, QStringLiteral("DP-1"), 2);
    const SnapWindowHandle h1 = state.findHandle(w1);
    QVERIFY(h1.isValid());
    QVERIFY(state.table().isValidHandle(h1));
    QVERIFY(state.table().isSnapped(h1));
    QVERIFY(!state.table().isFloating(h1));
    QCOMPARE(state.table().desktop(h1), 2);
    QCOMPARE(state.table().windowIdView(h1), QStringView(w1));
    QCOMPARE(state.table().screenView(h1), QStringView(QStringLiteral("DP-1")));
    QCOMPARE(state.table().primaryZoneView(h1), QStringView(z1));

    QVERIFY(state.removeWindowData(w1));
    QVERIFY(!state.table().isValidHandle(h1));
    QVERIFY(!state.table().isSnapped(h1));
    QVERIFY(!state.table().containsWindow(h1));
    QCOMPARE(state.table().desktop(h1), 0);
    QVERIFY(state.table().windowIdView(h1).isEmpty());
    QVERIFY(state.table().zones(h1).isEmpty());

    // Inserting a new window recycles the freed slot with a bumped generation.
    state.assignWindowToZone(w2, z2, QStringLiteral("DP-1"), 3);
    const SnapWindowHandle h2 = state.findHandle(w2);
    QVERIFY(h2.isValid());
    QCOMPARE(h2.index, h1.index);
    QVERIFY(h2.generation != h1.generation);
    QVERIFY(!state.table().isValidHandle(h1));
    QVERIFY(state.table().isValidHandle(h2));
    QCOMPARE(state.table().windowIdView(h2), QStringView(w2));
    QCOMPARE(state.table().primaryZoneView(h2), QStringView(z2));

    state.clear();
    QVERIFY(!state.table().isValidHandle(h2));
    QVERIFY(state.isEmpty());
}

void TestSnapStateDod::hashTableGrowthAndTombstoneCompaction()
{
    SnapState state(QStringLiteral("DP-1"));
    const QString z1 = QStringLiteral("{z-grow-1}");
    const QString z2 = QStringLiteral("{z-grow-2}");

    // Unreserved growth past several power-of-two bucket doublings (16 -> 32 -> 64 -> 128 -> 256 -> 512).
    constexpr int kTotal = 220;
    for (int i = 0; i < kTotal; ++i) {
        const QString w = QStringLiteral("grow|w%1").arg(i);
        state.assignWindowToZone(w, (i % 2 == 0) ? z1 : z2, QStringLiteral("DP-1"), (i % 4) + 1);
    }
    QCOMPARE(state.windowCount(), kTotal);
    for (int i = 0; i < kTotal; ++i) {
        const QString w = QStringLiteral("grow|w%1").arg(i);
        const SnapWindowHandle h = state.findHandle(w);
        QVERIFY(state.table().isValidHandle(h));
        QCOMPARE(state.table().desktop(h), (i % 4) + 1);
        QCOMPARE(state.zoneForWindow(w), (i % 2 == 0) ? z1 : z2);
    }

    // Remove most entries so live count stays well below 60% of bucket capacity,
    // then churn distinct window IDs to trigger in-place tombstone compaction.
    for (int i = 40; i < kTotal; ++i) {
        QVERIFY(state.removeWindowData(QStringLiteral("grow|w%1").arg(i)));
    }
    QCOMPARE(state.windowCount(), 40);

    for (int round = 0; round < 6; ++round) {
        for (int j = 0; j < 120; ++j) {
            const QString temp = QStringLiteral("churn|r%1-w%2").arg(round).arg(j);
            state.assignWindowToZone(temp, z1, QStringLiteral("DP-1"), 1);
            QVERIFY(state.isWindowSnapped(temp));
            QVERIFY(state.removeWindowData(temp));
            QVERIFY(!state.isWindowSnapped(temp));
        }
    }

    // All 40 surviving windows must remain intact and findable after repeated compactions.
    QCOMPARE(state.windowCount(), 40);
    for (int i = 0; i < 40; ++i) {
        const QString w = QStringLiteral("grow|w%1").arg(i);
        QVERIFY(state.isWindowSnapped(w));
        QCOMPARE(state.desktopForWindow(w), (i % 4) + 1);
    }
}

void TestSnapStateDod::zoneAssignmentAndSignals()
{
    SnapState state(QStringLiteral("DP-1"));
    QSignalSpy assignedSpy(&state, &SnapState::windowAssigned);
    QSignalSpy unassignedSpy(&state, &SnapState::windowUnassigned);
    QSignalSpy floatingSpy(&state, &SnapState::floatingChanged);
    QSignalSpy changedSpy(&state, &SnapState::stateChanged);

    const QString w1 = QStringLiteral("term|1");
    const QString z1 = QStringLiteral("{z-1}");
    const QString z2 = QStringLiteral("{z-2}");

    state.setFloating(w1, true);
    QCOMPARE(floatingSpy.size(), 1);
    QCOMPARE(changedSpy.size(), 1);
    QVERIFY(state.placementIdForWindow(w1).isEmpty());

    // Assigning a zone clears floating and emits all three signals.
    state.assignWindowToZone(w1, z1, QStringLiteral("DP-1"), 1);
    QCOMPARE(assignedSpy.size(), 1);
    QCOMPARE(floatingSpy.size(), 2);
    QCOMPARE(floatingSpy.last().at(1).toBool(), false);
    QCOMPARE(changedSpy.size(), 2);
    QCOMPARE(state.placementIdForWindow(w1), z1);

    // Identical write emits nothing.
    state.assignWindowToZone(w1, z1, QStringLiteral("DP-1"), 1);
    QCOMPARE(assignedSpy.size(), 1);
    QCOMPARE(changedSpy.size(), 2);

    // Multi-zone span filters out empty zone IDs. An all-empty list is a no-op.
    state.assignWindowToZones(w1, {QString(), QString()}, QStringLiteral("DP-1"), 1);
    QCOMPARE(state.zonesForWindow(w1), QStringList{z1});
    state.assignWindowToZones(w1, {z1, QString(), z2}, QStringLiteral("DP-1"), 1);
    QCOMPARE(state.zonesForWindow(w1), (QStringList{z1, z2}));
    QCOMPARE(assignedSpy.size(), 2);

    // Unassign clears matching last-used zone.
    state.updateLastUsedZone(z2, QStringLiteral("DP-1"), QStringLiteral("term"), 1);
    const auto un = state.unassignWindow(w1);
    QVERIFY(un.wasAssigned);
    QVERIFY(un.lastUsedZoneCleared);
    QVERIFY(state.lastUsedZoneId().isEmpty());
    QCOMPARE(unassignedSpy.size(), 1);
    QVERIFY(!state.containsWindow(w1));
    QVERIFY(state.screenForWindow(w1).isEmpty());
    QCOMPARE(state.desktopForWindow(w1), 0);
}

void TestSnapStateDod::floatUnfloatAndPreFloatParity()
{
    SnapState state(QStringLiteral("DP-1"));
    QSignalSpy floatingSpy(&state, &SnapState::floatingChanged);
    QSignalSpy changedSpy(&state, &SnapState::stateChanged);

    const QString w1 = QStringLiteral("editor|1");
    const QString z1 = QStringLiteral("{z-1}");
    const QString z2 = QStringLiteral("{z-2}");

    state.assignWindowToZones(w1, {z1, z2}, QStringLiteral("DP-1"), 2);
    changedSpy.clear();

    const auto un = state.unsnapForFloat(w1);
    QVERIFY(un.wasAssigned);
    QVERIFY(!state.isWindowSnapped(w1));
    QCOMPARE(state.screenForWindow(w1), QStringLiteral("DP-1"));
    QCOMPARE(state.desktopForWindow(w1), 2);
    QCOMPARE(state.preFloatZones(w1), (QStringList{z1, z2}));
    QCOMPARE(state.preFloatZone(w1), z1);
    QCOMPARE(state.preFloatScreen(w1), QStringLiteral("DP-1"));

    state.setFloatingOnScreen(w1, QStringLiteral("DP-1"), 2);
    QVERIFY(state.isFloating(w1));
    QCOMPARE(floatingSpy.size(), 1);
    QCOMPARE(floatingSpy.last().at(1).toBool(), true);

    // Updating desktop while already floating still emits floatingChanged + stateChanged.
    state.setFloatingOnScreen(w1, QStringLiteral("DP-1"), 3);
    QCOMPARE(state.desktopForWindow(w1), 3);
    QCOMPARE(floatingSpy.size(), 2);

    // Adding empty pre-float on absent window is a no-op.
    const int beforeChanged = changedSpy.size();
    state.addPreFloatZone(QStringLiteral("absent|9"), {});
    state.addPreFloatScreen(QStringLiteral("absent|9"), {});
    QCOMPARE(changedSpy.size(), beforeChanged);
    QVERIFY(!state.preFloatZoneAssignments().contains(QStringLiteral("absent|9")));
    QVERIFY(!state.preFloatScreenAssignments().contains(QStringLiteral("absent|9")));

    QVERIFY(state.clearPreFloatZone(w1));
    QVERIFY(!state.clearPreFloatZone(w1));
    QVERIFY(state.preFloatZones(w1).isEmpty());
    QVERIFY(state.preFloatScreen(w1).isEmpty());

    QVERIFY(state.clearScreenAndDesktop(w1));
    QVERIFY(!state.clearScreenAndDesktop(w1));
    QVERIFY(state.screenForWindow(w1).isEmpty());
    QCOMPARE(state.desktopForWindow(w1), 0);
    QVERIFY(state.isFloating(w1));
}

void TestSnapStateDod::focusMemoryAndLayerTransitions()
{
    SnapState state(QStringLiteral("DP-1"));
    const QString wSnapped = QStringLiteral("app|snapped");
    const QString wFloat = QStringLiteral("app|float");
    const QString wResidence = QStringLiteral("app|res");

    state.assignWindowToZone(wSnapped, QStringLiteral("{z-1}"), QStringLiteral("DP-1"), 1);
    state.setFloating(wFloat, true);
    state.recordResidence(wResidence, QStringLiteral("DP-1"), 1);

    state.noteFocused(wSnapped);
    state.noteFocused(wFloat);
    state.noteFocused(wResidence);
    QCOMPARE(state.lastSnappedFocus(), wSnapped);
    QCOMPARE(state.lastFloatingFocus(), wFloat);

    // Layer change clears the old layer's focus memory.
    state.setFloating(wSnapped, true);
    QVERIFY(state.lastSnappedFocus().isEmpty());
    QCOMPARE(state.lastFloatingFocus(), wFloat);

    state.assignWindowToZone(wFloat, QStringLiteral("{z-2}"), QStringLiteral("DP-1"), 1);
    QVERIFY(state.lastFloatingFocus().isEmpty());

    state.noteFocused(wFloat);
    QCOMPARE(state.lastSnappedFocus(), wFloat);
    state.unassignWindow(wFloat);
    QVERIFY(state.lastSnappedFocus().isEmpty());
}

void TestSnapStateDod::bulkQueriesAndIntoBufferReuse()
{
    SnapState state(QStringLiteral("DP-1"));
    const QString z1 = QStringLiteral("{z-1}");
    const QString z2 = QStringLiteral("{z-2}");
    const QString z3 = QStringLiteral("{z-3}");

    state.assignWindowToZone(QStringLiteral("b|2"), z1, QStringLiteral("DP-1"), 1);
    state.assignWindowToZones(QStringLiteral("a|1"), {z1, z2}, QStringLiteral("DP-1"), 0); // sticky desktop 0
    state.assignWindowToZone(QStringLiteral("c|3"), z3, QStringLiteral("HDMI-1"), 2);
    state.setFloatingOnScreen(QStringLiteral("d|4"), QStringLiteral("DP-1"), 1);
    state.markAsAutoSnapped(QStringLiteral("e|5"));

    QCOMPARE(state.windowCount(), 5);
    QCOMPARE(state.managedWindows(),
             (QStringList{QStringLiteral("a|1"), QStringLiteral("b|2"), QStringLiteral("c|3"), QStringLiteral("d|4"),
                          QStringLiteral("e|5")}));
    QCOMPARE(state.floatingWindows(), QStringList{QStringLiteral("d|4")});

    QStringList inZ1 = state.windowsInZone(z1);
    inZ1.sort();
    QCOMPARE(inZ1, (QStringList{QStringLiteral("a|1"), QStringLiteral("b|2")}));
    QCOMPARE(state.windowsInZone(z2), QStringList{QStringLiteral("a|1")});

    QCOMPARE(state.windowsOnScreenAndDesktop(QStringLiteral("DP-1"), 1),
             (QStringList{QStringLiteral("b|2"), QStringLiteral("d|4")}));

    // Sticky window (desktop 0) appears occupied on every desktop filter.
    QCOMPARE(state.buildOccupiedZoneSet(QStringLiteral("DP-1"), 2), (QSet<QString>{z1, z2}));
    QCOMPARE(state.buildOccupiedZoneSet(QStringLiteral("DP-1"), 1), (QSet<QString>{z1, z2}));
    QCOMPARE(state.buildOccupiedZoneSet(QStringLiteral("HDMI-1"), 2), (QSet<QString>{z3}));

    // Verify *Into methods clear stale contents from earlier calls.
    QStringList buf{QStringLiteral("stale-1"), QStringLiteral("stale-2")};
    state.table().windowsInZoneInto(z3, buf);
    QCOMPARE(buf, QStringList{QStringLiteral("c|3")});

    state.table().windowsInZoneInto(QStringLiteral("{missing}"), buf);
    QVERIFY(buf.isEmpty());

    QSet<QString> occ{QStringLiteral("{stale}")};
    state.table().collectOccupiedZonesInto(QStringLiteral("HDMI-1"), 2, occ);
    QCOMPARE(occ, (QSet<QString>{z3}));
}

void TestSnapStateDod::migrateWindowAndDesktopRemap()
{
    SnapState src(QStringLiteral("DP-1"));
    SnapState dst(QStringLiteral("HDMI-1"));
    QSignalSpy srcSpy(&src, &SnapState::stateChanged);
    QSignalSpy dstSpy(&dst, &SnapState::stateChanged);

    const QString w1 = QStringLiteral("app|1");
    const QString w2 = QStringLiteral("app|2");

    src.assignWindowToZones(w1, {QStringLiteral("{z-1}"), QStringLiteral("{z-2}")}, QStringLiteral("DP-1"), 2);
    src.addPreFloatZone(w1, {QStringLiteral("{pf-1}")});
    src.addPreFloatScreen(w1, QStringLiteral("DP-1"));
    src.markAsAutoSnapped(w1);
    src.noteFocused(w1);

    // Target already holds a zone for w2. Migrate preserves target's zone.
    src.assignWindowToZone(w2, QStringLiteral("{src-z}"), QStringLiteral("DP-1"), 2);
    dst.assignWindowToZone(w2, QStringLiteral("{dst-z}"), QStringLiteral("HDMI-1"), 2);

    srcSpy.clear();
    dstSpy.clear();
    src.migrateWindowTo(&dst, w1, QString());
    QCOMPARE(srcSpy.size(), 1);
    QCOMPARE(dstSpy.size(), 1);
    QVERIFY(!src.containsWindow(w1));
    QVERIFY(src.lastSnappedFocus().isEmpty());
    QCOMPARE(dst.zonesForWindow(w1), (QStringList{QStringLiteral("{z-1}"), QStringLiteral("{z-2}")}));
    QCOMPARE(dst.screenForWindow(w1), QStringLiteral("HDMI-1")); // fallback to target screen
    QCOMPARE(dst.desktopForWindow(w1), 2);
    QCOMPARE(dst.preFloatZones(w1), QStringList{QStringLiteral("{pf-1}")});
    QCOMPARE(dst.preFloatScreen(w1), QStringLiteral("DP-1"));
    QVERIFY(dst.isAutoSnapped(w1));

    src.migrateWindowTo(&dst, w2, QStringLiteral("HDMI-1"));
    QVERIFY(!src.isWindowSnapped(w2));
    QCOMPARE(dst.zoneForWindow(w2), QStringLiteral("{dst-z}"));

    // Desktop remap and renumber.
    dst.updateLastUsedZone(QStringLiteral("{z-1}"), QStringLiteral("HDMI-1"), QStringLiteral("app"), 3);
    QVERIFY(dst.reassignDesktop(w1, 3));
    QVERIFY(!dst.reassignDesktop(w1, 3));
    QVERIFY(!dst.reassignDesktop(QStringLiteral("unknown|9"), 4));
    dst.renumberDesktopsAfterRemoval(2);
    QCOMPARE(dst.desktopForWindow(w1), 2);
    QCOMPARE(dst.desktopForWindow(w2), 0); // removed desktop becomes 0
    QCOMPARE(dst.lastUsedDesktop(), 2);
}

void TestSnapStateDod::minimizeFloatGoesWithTheFloat()
{
    const QString window = QStringLiteral("app|w1");
    const QString screen = QStringLiteral("DP-1");
    const QString zone = QStringLiteral("zone-1");
    SnapState state(screen);
    state.assignWindowToZone(window, zone, screen, 1);
    state.setMinimizeFloat(window, true);
    QVERIFY(!state.isMinimizeFloat(window));
    state.setFloatingOnScreen(window, screen, 1);
    QVERIFY(!state.isMinimizeFloat(window));
    state.setMinimizeFloat(window, true);
    QVERIFY(state.isMinimizeFloat(window));
    state.setFloating(window, false);
    state.setFloating(window, true);
    QVERIFY(!state.isMinimizeFloat(window));
    state.setMinimizeFloat(window, true);
    state.assignWindowToZone(window, zone, screen, 1);
    state.setFloating(window, true);
    QVERIFY(!state.isMinimizeFloat(window));

    // The mark moves with the window. A float of the user on either side stays one.
    for (const bool isSourceMarked : {true, false}) {
        for (const bool isTargetFloating : {false, true}) {
            for (const bool isTargetMarked : {false, true}) {
                SnapState source(screen);
                SnapState target(screen);
                source.setFloating(window, true);
                source.setMinimizeFloat(window, isSourceMarked);
                target.setFloating(window, isTargetFloating);
                target.setMinimizeFloat(window, isTargetMarked);
                source.migrateWindowTo(&target, window, screen);
                QVERIFY(target.isFloating(window));
                QCOMPARE(target.isMinimizeFloat(window), isSourceMarked && (!isTargetFloating || isTargetMarked));
            }
        }
    }
}

void TestSnapStateDod::pruneStaleAndCanonicalLookup()
{
    StubWindowRegistry registry;
    const QString canonical = QStringLiteral("appOld|uuid-1");
    const QString mutated = QStringLiteral("appNew|uuid-1");
    registry.canonicalMap.insert(mutated, canonical);

    SnapState state(QStringLiteral("DP-1"));
    state.setWindowRegistry(&registry);

    state.assignWindowToZone(canonical, QStringLiteral("{z-1}"), QStringLiteral("DP-1"), 1);
    state.recordResidence(QStringLiteral("res|2"), QStringLiteral("DP-1"), 1);
    state.addPreFloatScreen(QStringLiteral("pf|3"), QStringLiteral("DP-1"));
    state.markAsAutoSnapped(QStringLiteral("auto|4"));

    // Lookups via mutated class resolve to the canonical window.
    QVERIFY(state.isWindowSnapped(mutated));
    QCOMPARE(state.zoneForWindow(mutated), QStringLiteral("{z-1}"));
    QVERIFY(state.findHandle(mutated) == state.findHandle(canonical));

    // Alive set containing mutated composite preserves canonical entry and prunes the other 3.
    const int pruned = state.pruneStaleAssignments(QSet<QString>{mutated});
    QCOMPARE(pruned, 3);
    QVERIFY(state.isWindowSnapped(canonical));
    QCOMPARE(state.table().activeSlotCount(), 1);
    QCOMPARE(state.pruneStaleAssignments(QSet<QString>{mutated}), 0);
}

void TestSnapStateDod::compatHashViewsAndSetters()
{
    SnapState state(QStringLiteral("DP-1"));
    QSignalSpy changedSpy(&state, &SnapState::stateChanged);

    state.assignWindowToZone(QStringLiteral("w|1"), QStringLiteral("{z-1}"), QStringLiteral("DP-1"), 1);
    state.assignWindowToZone(QStringLiteral("w|2"), QStringLiteral("{z-2}"), QStringLiteral("DP-1"), 2);
    state.unsnapForFloat(QStringLiteral("w|2"));

    QCOMPARE(state.zoneAssignments(),
             (QHash<QString, QStringList>{{QStringLiteral("w|1"), {QStringLiteral("{z-1}")}}}));
    QCOMPARE(state.screenAssignments(),
             (QHash<QString, QString>{{QStringLiteral("w|1"), QStringLiteral("DP-1")},
                                      {QStringLiteral("w|2"), QStringLiteral("DP-1")}}));
    QCOMPARE(state.desktopAssignments(), (QHash<QString, int>{{QStringLiteral("w|1"), 1}, {QStringLiteral("w|2"), 2}}));
    QCOMPARE(state.preFloatZoneAssignments(),
             (QHash<QString, QStringList>{{QStringLiteral("w|2"), {QStringLiteral("{z-2}")}}}));
    QCOMPARE(state.preFloatScreenAssignments(),
             (QHash<QString, QString>{{QStringLiteral("w|2"), QStringLiteral("DP-1")}}));

    // Bulk replace with identical map is a no-op.
    changedSpy.clear();
    const QHash<QString, QString> sameScreens = state.screenAssignments();
    state.setScreenAssignments(sameScreens);
    QCOMPARE(changedSpy.size(), 0);

    // Bulk replace adds, updates, and removes entries cleanly.
    const QHash<QString, QString> updatedScreens{
        {QStringLiteral("w|1"), QStringLiteral("DP-2")},
        {QStringLiteral("w|3"), QString()},
    };
    state.setScreenAssignments(updatedScreens);
    QCOMPARE(changedSpy.size(), 1);
    QCOMPARE(state.screenAssignments(), updatedScreens);
    QCOMPARE(state.screenForWindow(QStringLiteral("w|1")), QStringLiteral("DP-2"));
    QVERIFY(state.screenForWindow(QStringLiteral("w|2")).isEmpty());

    const QHash<QString, QString> updatedPreFloat{
        {QStringLiteral("w|2"), QStringLiteral("DP-2")},
    };
    state.setPreFloatScreenAssignments(updatedPreFloat);
    QCOMPARE(changedSpy.size(), 2);
    QCOMPARE(state.preFloatScreenAssignments(), updatedPreFloat);
    state.setPreFloatScreenAssignments(updatedPreFloat);
    QCOMPARE(changedSpy.size(), 2);
}

void TestSnapStateDod::zeroSteadyStateOperatorNew()
{
    // Probe cross-DSO operator new interposition inside libPhosphorSnapEngine.so.
    std::size_t probeAllocs = 0;
    {
        AllocScope probe;
        SnapStateTable probeTable;
        probeTable.reserve(64);
        probeAllocs = probe.count();
    }
    if constexpr (!kSanitizerActive) {
        QVERIFY2(probeAllocs > 0,
                 "Expected operator new interposition to observe libPhosphorSnapEngine.so allocations");
    }

    constexpr int kCount = 64;
    const QString screenA = QStringLiteral("DP-1");
    const QString screenB = QStringLiteral("HDMI-1");

    QStringList windowIds;
    QStringList zoneIds;
    QSet<QString> aliveSet;
    windowIds.reserve(kCount);
    zoneIds.reserve(8);
    aliveSet.reserve(kCount);
    for (int i = 0; i < kCount; ++i) {
        const QString id = QStringLiteral("app|w%1").arg(i);
        windowIds.append(id);
        aliveSet.insert(id);
    }
    for (int z = 0; z < 8; ++z) {
        zoneIds.append(QUuid::createUuid().toString());
    }

    SnapState stateA(screenA);
    SnapState stateB(screenB);
    stateA.reserve(kCount);
    stateB.reserve(kCount);

    // Warm up slots and QStringList zone buffers in both stores.
    for (int i = 0; i < kCount; ++i) {
        stateA.assignWindowToZone(windowIds[i], zoneIds[i % 8], screenA, (i % 4) + 1);
    }
    for (int i = 0; i < kCount; ++i) {
        stateA.migrateWindowTo(&stateB, windowIds[i], screenB);
    }
    for (int i = 0; i < kCount; ++i) {
        stateB.migrateWindowTo(&stateA, windowIds[i], screenA);
    }

    QStringList scratchWindows;
    scratchWindows.reserve(kCount);

    std::size_t steadyAllocs = 0;
    bool allHandlesValid = true;
    bool allSnapped = true;
    bool noneFloating = true;
    bool allDesktopsMatched = true;
    bool allReassigned = true;
    int inZoneCount = 0;
    int onDesktopCount = 0;
    int prunedCount = -1;
    int countB = 0;
    int countA = 0;
    {
        AllocScope scope;
        for (int i = 0; i < kCount; ++i) {
            const SnapWindowHandle h = stateA.findHandle(windowIds[i]);
            allHandlesValid &= stateA.table().isValidHandle(h);
            allSnapped &= stateA.table().isSnapped(h);
            noneFloating &= !stateA.table().isFloating(h);
            allDesktopsMatched &= (stateA.table().desktop(h) == (i % 4) + 1);

            stateA.assignWindowToZone(windowIds[i], zoneIds[(i + 1) % 8], screenA, (i % 4) + 1);
            allReassigned &= stateA.reassignDesktop(windowIds[i], ((i + 1) % 4) + 1);
            stateA.noteFocused(windowIds[i]);
        }

        stateA.table().windowsInZoneInto(zoneIds[0], scratchWindows);
        inZoneCount = scratchWindows.size();

        stateA.table().windowsOnScreenAndDesktopInto(screenA, 1, scratchWindows);
        onDesktopCount = scratchWindows.size();

        prunedCount = stateA.pruneStaleAssignments(aliveSet);

        for (int i = 0; i < kCount; ++i) {
            stateA.migrateWindowTo(&stateB, windowIds[i], screenB);
        }
        countB = stateB.windowCount();
        for (int i = 0; i < kCount; ++i) {
            stateB.migrateWindowTo(&stateA, windowIds[i], screenA);
        }
        countA = stateA.windowCount();

        steadyAllocs = scope.count();
    }
    QVERIFY(allHandlesValid);
    QVERIFY(allSnapped);
    QVERIFY(noneFloating);
    QVERIFY(allDesktopsMatched);
    QVERIFY(allReassigned);
    QCOMPARE(inZoneCount, kCount / 8);
    QCOMPARE(onDesktopCount, kCount / 4);
    QCOMPARE(prunedCount, 0);
    QCOMPARE(countB, kCount);
    QCOMPARE(countA, kCount);
    if constexpr (!kSanitizerActive) {
        QCOMPARE(steadyAllocs, std::size_t{0});
    }
}

void TestSnapStateDod::frozenFloatClearedOnLiveFloatAndLiveWinsOnMigrate()
{
    const QString w1 = QStringLiteral("org.example.app|frozen1");
    const QString w2 = QStringLiteral("org.example.app|frozen2");
    const QString screen = QStringLiteral("DP-1");

    // setFloating(w, true) clears FlagFrozenFloat without reporting a floating transition.
    SnapStateTable table;
    QVERIFY(table.setFloating(w1, true));
    table.setFrozenFloat(w1, true);
    QVERIFY(table.isFloating(w1));
    QVERIFY(table.isFrozenFloat(w1));
    QVERIFY(!table.setFloating(w1, true));
    QVERIFY(table.isFloating(w1));
    QVERIFY(!table.isFrozenFloat(w1));

    // setFloatingOnScreen clears FlagFrozenFloat without setting res.changed when nothing else changed.
    auto res = table.setFloatingOnScreen(w2, screen, 1);
    QVERIFY(res.changed);
    table.setFrozenFloat(w2, true);
    QVERIFY(table.isFrozenFloat(w2));
    res = table.setFloatingOnScreen(w2, screen, 1);
    QVERIFY(!res.changed);
    QVERIFY(table.isFloating(w2));
    QVERIFY(!table.isFrozenFloat(w2));

    // recordResidence preserves FlagFrozenFloat (does not touch the floating set).
    table.setFloatingOnScreen(w1, screen, 1);
    table.setFrozenFloat(w1, true);
    QVERIFY(table.isFrozenFloat(w1));
    table.recordResidence(w1, QStringLiteral("HDMI-1"), 2);
    QVERIFY(table.isFloating(w1));
    QVERIFY(table.isFrozenFloat(w1));
    QCOMPARE(table.screenForWindow(w1), QStringLiteral("HDMI-1"));
    QCOMPARE(table.desktopForWindow(w1), 2);

    // migrateWindowTo: a live float on either side beats a frozen float.
    SnapStateTable src;
    SnapStateTable dst;
    src.setFloatingOnScreen(w1, screen, 1);
    src.setFrozenFloat(w1, true);
    dst.setFloatingOnScreen(w1, screen, 1);
    QVERIFY(src.isFrozenFloat(w1));
    QVERIFY(!dst.isFrozenFloat(w1));
    src.migrateWindowTo(dst, w1, screen, screen);
    QVERIFY(dst.isFloating(w1));
    QVERIFY(!dst.isFrozenFloat(w1));

    // Both frozen stays frozen. Live src into frozen dst becomes live.
    SnapStateTable src2;
    SnapStateTable dst2;
    src2.setFloatingOnScreen(w1, screen, 1);
    src2.setFrozenFloat(w1, true);
    dst2.setFloatingOnScreen(w1, screen, 1);
    dst2.setFrozenFloat(w1, true);
    src2.migrateWindowTo(dst2, w1, screen, screen);
    QVERIFY(dst2.isFrozenFloat(w1));

    src2.setFloatingOnScreen(w2, screen, 1);
    dst2.setFloatingOnScreen(w2, screen, 1);
    dst2.setFrozenFloat(w2, true);
    src2.migrateWindowTo(dst2, w2, screen, screen);
    QVERIFY(dst2.isFloating(w2));
    QVERIFY(!dst2.isFrozenFloat(w2));
}

QTEST_GUILESS_MAIN(TestSnapStateDod)
#include "test_snapstate_dod.moc"
