// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorWorkspaces/VirtualDesktopManager.h>
#include <PhosphorWorkspaces/WorkspaceMap.h>

#include <QLoggingCategory>
#include <QMetaObject>
#include <QSignalSpy>
#include <QTest>
#include <QVector>

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <new>
#include <utility>

// Detect active sanitizers via one unified macro.
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__) || defined(__SANITIZE_LEAK__)                        \
    || defined(__SANITIZE_UNDEFINED__)
#define PW_SANITIZER_ACTIVE 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer) || __has_feature(memory_sanitizer)             \
    || __has_feature(undefined_behavior_sanitizer)
#define PW_SANITIZER_ACTIVE 1
#else
#define PW_SANITIZER_ACTIVE 0
#endif
#else
#define PW_SANITIZER_ACTIVE 0
#endif

#if !PW_SANITIZER_ACTIVE && defined(__GLIBC__)
namespace {

// Thread-local counters keep background QTest watchdog threads out of AllocScope counts.
thread_local bool g_trackAllocs = false;
thread_local int g_allocCount = 0;

struct AllocScope
{
    AllocScope()
    {
        g_allocCount = 0;
        g_trackAllocs = true;
    }
    ~AllocScope()
    {
        g_trackAllocs = false;
    }
    int count() const
    {
        return g_allocCount;
    }
};

} // namespace

extern "C" {
void* __libc_malloc(std::size_t size);
void* __libc_calloc(std::size_t nmemb, std::size_t size);
void* __libc_realloc(void* ptr, std::size_t size);
void* __libc_memalign(std::size_t alignment, std::size_t size);
void __libc_free(void* ptr);

__attribute__((visibility("default"))) void* malloc(std::size_t size) noexcept
{
    if (g_trackAllocs) {
        ++g_allocCount;
    }
    return __libc_malloc(size);
}

__attribute__((visibility("default"))) void* calloc(std::size_t nmemb, std::size_t size) noexcept
{
    if (g_trackAllocs) {
        ++g_allocCount;
    }
    return __libc_calloc(nmemb, size);
}

__attribute__((visibility("default"))) void* realloc(void* ptr, std::size_t size) noexcept
{
    if (g_trackAllocs) {
        ++g_allocCount;
    }
    return __libc_realloc(ptr, size);
}

__attribute__((visibility("default"))) void free(void* ptr) noexcept
{
    __libc_free(ptr);
}
} // extern "C"

namespace {

void* allocUnaligned(std::size_t size) noexcept
{
    if (size == 0) {
        size = 1;
    }
    if (g_trackAllocs) {
        ++g_allocCount;
    }
    return __libc_malloc(size);
}

void* allocAligned(std::size_t size, std::align_val_t alignVal) noexcept
{
    if (size == 0) {
        size = 1;
    }
    if (g_trackAllocs) {
        ++g_allocCount;
    }
    const std::size_t alignment = std::max(static_cast<std::size_t>(alignVal), sizeof(void*));
    return __libc_memalign(alignment, size);
}

} // namespace

void* operator new(std::size_t size)
{
    if (void* p = allocUnaligned(size)) {
        return p;
    }
    std::abort();
}

void* operator new[](std::size_t size)
{
    if (void* p = allocUnaligned(size)) {
        return p;
    }
    std::abort();
}

void* operator new(std::size_t size, const std::nothrow_t&) noexcept
{
    return allocUnaligned(size);
}

void* operator new[](std::size_t size, const std::nothrow_t&) noexcept
{
    return allocUnaligned(size);
}

void* operator new(std::size_t size, std::align_val_t alignVal)
{
    if (void* p = allocAligned(size, alignVal)) {
        return p;
    }
    std::abort();
}

void* operator new[](std::size_t size, std::align_val_t alignVal)
{
    if (void* p = allocAligned(size, alignVal)) {
        return p;
    }
    std::abort();
}

void* operator new(std::size_t size, std::align_val_t alignVal, const std::nothrow_t&) noexcept
{
    return allocAligned(size, alignVal);
}

void* operator new[](std::size_t size, std::align_val_t alignVal, const std::nothrow_t&) noexcept
{
    return allocAligned(size, alignVal);
}

void operator delete(void* ptr) noexcept
{
    __libc_free(ptr);
}

void operator delete[](void* ptr) noexcept
{
    __libc_free(ptr);
}

void operator delete(void* ptr, std::size_t) noexcept
{
    __libc_free(ptr);
}

void operator delete[](void* ptr, std::size_t) noexcept
{
    __libc_free(ptr);
}

void operator delete(void* ptr, std::align_val_t) noexcept
{
    __libc_free(ptr);
}

void operator delete[](void* ptr, std::align_val_t) noexcept
{
    __libc_free(ptr);
}

void operator delete(void* ptr, std::size_t, std::align_val_t) noexcept
{
    __libc_free(ptr);
}

void operator delete[](void* ptr, std::size_t, std::align_val_t) noexcept
{
    __libc_free(ptr);
}
#endif

namespace {

using PhosphorWorkspaces::DesktopEntry;
using PhosphorWorkspaces::VirtualDesktopManager;
using PhosphorWorkspaces::WorkspaceEntry;
using PhosphorWorkspaces::WorkspaceMap;

WorkspaceEntry makeEntry(const QString& desktopId, const QString& name = QString())
{
    WorkspaceEntry e;
    e.desktopId = desktopId;
    e.name = name;
    return e;
}

class TestableVdm final : public VirtualDesktopManager
{
public:
    using VirtualDesktopManager::commitDesktopList;
    using VirtualDesktopManager::VirtualDesktopManager;
};

} // namespace

class TestWorkspacesDod : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        QLoggingCategory::setFilterRules(QStringLiteral("org.phosphor.*=false"));
    }

    void workspaceMapDirectIndexEdgeCases()
    {
        // 1. renameScreen onto a screen that already appears empty before and after fromScreenId.
        {
            WorkspaceMap map;
            map.setScreenOrder({QStringLiteral("EmptyBefore"), QStringLiteral("A"), QStringLiteral("B")});
            map.insert(QStringLiteral("A"), 0, makeEntry(QStringLiteral("d1")));
            map.insert(QStringLiteral("B"), 0, makeEntry(QStringLiteral("d2")));
            map.insert(QStringLiteral("B"), 1, makeEntry(QStringLiteral("d3")));

            // Target appears before source in screenOrder and holds no entries.
            QVERIFY(map.renameScreen(QStringLiteral("B"), QStringLiteral("EmptyBefore")));
            QCOMPARE(map.screenOrder(), (QStringList{QStringLiteral("A"), QStringLiteral("EmptyBefore")}));
            QCOMPARE(map.ownerOf(QStringLiteral("d1")), QStringLiteral("A"));
            QCOMPARE(map.ownerOf(QStringLiteral("d2")), QStringLiteral("EmptyBefore"));
            QCOMPARE(map.sliceIndexOf(QStringLiteral("d3")), 1);
            QVERIFY(map.consistentWith({QStringLiteral("d1"), QStringLiteral("d2"), QStringLiteral("d3")}));
        }
        {
            WorkspaceMap map;
            map.setScreenOrder({QStringLiteral("A"), QStringLiteral("B"), QStringLiteral("EmptyAfter")});
            map.insert(QStringLiteral("A"), 0, makeEntry(QStringLiteral("d1")));
            map.insert(QStringLiteral("B"), 0, makeEntry(QStringLiteral("d2")));

            // Target appears after source in screenOrder and holds no entries.
            QVERIFY(map.renameScreen(QStringLiteral("A"), QStringLiteral("EmptyAfter")));
            QCOMPARE(map.screenOrder(), (QStringList{QStringLiteral("EmptyAfter"), QStringLiteral("B")}));
            QCOMPARE(map.ownerOf(QStringLiteral("d1")), QStringLiteral("EmptyAfter"));
            QCOMPARE(map.ownerOf(QStringLiteral("d2")), QStringLiteral("B"));
            QVERIFY(map.consistentWith({QStringLiteral("d1"), QStringLiteral("d2")}));
        }

        // 2. takeSlice from the first screen shifts screenIndex for all following screens.
        {
            WorkspaceMap map;
            map.setScreenOrder({QStringLiteral("S0"), QStringLiteral("S1"), QStringLiteral("S2")});
            map.insert(QStringLiteral("S0"), 0, makeEntry(QStringLiteral("d0")));
            map.insert(QStringLiteral("S1"), 0, makeEntry(QStringLiteral("d1")));
            map.insert(QStringLiteral("S2"), 0, makeEntry(QStringLiteral("d2")));
            map.insert(QStringLiteral("S2"), 1, makeEntry(QStringLiteral("d3")));

            const auto taken = map.takeSlice(QStringLiteral("S0"));
            QCOMPARE(taken.size(), 1);
            QCOMPARE(map.ownerOf(QStringLiteral("d1")), QStringLiteral("S1"));
            QCOMPARE(map.ownerOf(QStringLiteral("d2")), QStringLiteral("S2"));
            QCOMPARE(map.sliceIndexOf(QStringLiteral("d3")), 1);
            QCOMPARE(map.entryFor(QStringLiteral("d3")).desktopId, QStringLiteral("d3"));
            QVERIFY(map.consistentWith({QStringLiteral("d1"), QStringLiteral("d2"), QStringLiteral("d3")}));
        }

        // 3. setScreenOrder drops empty omitted screens and reorders populated ones cleanly.
        {
            WorkspaceMap map;
            map.setScreenOrder(
                {QStringLiteral("Empty"), QStringLiteral("S0"), QStringLiteral("S1"), QStringLiteral("S2")});
            map.insert(QStringLiteral("S0"), 0, makeEntry(QStringLiteral("d0")));
            map.insert(QStringLiteral("S1"), 0, makeEntry(QStringLiteral("d1")));
            map.insert(QStringLiteral("S2"), 0, makeEntry(QStringLiteral("d2")));

            map.setScreenOrder({QStringLiteral("S2"), QStringLiteral("S0")});
            QVERIFY(!map.knowsScreen(QStringLiteral("Empty")));
            QCOMPARE(map.screenOrder(),
                     (QStringList{QStringLiteral("S2"), QStringLiteral("S0"), QStringLiteral("S1")}));
            QCOMPARE(map.ownerOf(QStringLiteral("d0")), QStringLiteral("S0"));
            QCOMPARE(map.ownerOf(QStringLiteral("d1")), QStringLiteral("S1"));
            QCOMPARE(map.ownerOf(QStringLiteral("d2")), QStringLiteral("S2"));
            QVERIFY(map.consistentWith({QStringLiteral("d2"), QStringLiteral("d0"), QStringLiteral("d1")}));
        }

        // 4. insert at index 0, duplicate insert repair (same-screen and cross-screen), remove,
        //    reorderWithinSlice (forward, backward, clamped), transfer, and foreign reorderSlice.
        {
            WorkspaceMap map;
            map.setScreenOrder({QStringLiteral("S0"), QStringLiteral("S1")});
            map.insert(QStringLiteral("S0"), 0, makeEntry(QStringLiteral("d1")));
            map.insert(QStringLiteral("S0"), 1, makeEntry(QStringLiteral("d2")));
            // Insert at index 0 shifts d1 and d2 down.
            map.insert(QStringLiteral("S0"), 0, makeEntry(QStringLiteral("d0")));
            QCOMPARE(map.sliceIndexOf(QStringLiteral("d0")), 0);
            QCOMPARE(map.sliceIndexOf(QStringLiteral("d1")), 1);
            QCOMPARE(map.sliceIndexOf(QStringLiteral("d2")), 2);
            QVERIFY(map.consistentWith({QStringLiteral("d0"), QStringLiteral("d1"), QStringLiteral("d2")}));

            // Duplicate insert repairs from the middle of the same slice.
            map.insert(QStringLiteral("S0"), 2, makeEntry(QStringLiteral("d1")));
            QCOMPARE(map.sliceIndexOf(QStringLiteral("d0")), 0);
            QCOMPARE(map.sliceIndexOf(QStringLiteral("d2")), 1);
            QCOMPARE(map.sliceIndexOf(QStringLiteral("d1")), 2);
            QVERIFY(map.consistentWith({QStringLiteral("d0"), QStringLiteral("d2"), QStringLiteral("d1")}));

            // Duplicate insert repairs across screens from a middle slot.
            map.insert(QStringLiteral("S1"), 0, makeEntry(QStringLiteral("d2")));
            QCOMPARE(map.ownerOf(QStringLiteral("d2")), QStringLiteral("S1"));
            QCOMPARE(map.sliceIndexOf(QStringLiteral("d0")), 0);
            QCOMPARE(map.sliceIndexOf(QStringLiteral("d1")), 1);
            QVERIFY(map.consistentWith({QStringLiteral("d0"), QStringLiteral("d1"), QStringLiteral("d2")}));

            // reorderSlice rejects an id owned by a different screen.
            QVERIFY(!map.reorderSlice(QStringLiteral("S0"), {QStringLiteral("d0"), QStringLiteral("d2")}));

            // reorderWithinSlice forward, backward, and clamped bounds.
            map.insert(QStringLiteral("S0"), 2, makeEntry(QStringLiteral("d3")));
            QVERIFY(map.reorderWithinSlice(QStringLiteral("d0"), 99)); // clamped to end
            QCOMPARE(map.sliceIndexOf(QStringLiteral("d1")), 0);
            QCOMPARE(map.sliceIndexOf(QStringLiteral("d3")), 1);
            QCOMPARE(map.sliceIndexOf(QStringLiteral("d0")), 2);
            QVERIFY(map.reorderWithinSlice(QStringLiteral("d0"), -5)); // clamped to 0
            QCOMPARE(map.sliceIndexOf(QStringLiteral("d0")), 0);
            QCOMPARE(map.sliceIndexOf(QStringLiteral("d1")), 1);
            QCOMPARE(map.sliceIndexOf(QStringLiteral("d3")), 2);
            QVERIFY(map.consistentWith(
                {QStringLiteral("d0"), QStringLiteral("d1"), QStringLiteral("d3"), QStringLiteral("d2")}));

            // Same-screen transfer and cross-screen transfer keep index synchronized.
            QVERIFY(map.transfer(QStringLiteral("d0"), QStringLiteral("S0"), 2));
            QCOMPARE(map.sliceIndexOf(QStringLiteral("d1")), 0);
            QCOMPARE(map.sliceIndexOf(QStringLiteral("d3")), 1);
            QCOMPARE(map.sliceIndexOf(QStringLiteral("d0")), 2);
            QVERIFY(map.transfer(QStringLiteral("d1"), QStringLiteral("S1"), 0));
            QCOMPARE(map.ownerOf(QStringLiteral("d1")), QStringLiteral("S1"));
            QCOMPARE(map.sliceIndexOf(QStringLiteral("d1")), 0);
            QCOMPARE(map.sliceIndexOf(QStringLiteral("d2")), 1);
            QCOMPARE(map.sliceIndexOf(QStringLiteral("d3")), 0);
            QCOMPARE(map.sliceIndexOf(QStringLiteral("d0")), 1);

            // remove from front shifts survivor sliceIndexOf.
            QVERIFY(map.remove(QStringLiteral("d3")));
            QCOMPARE(map.sliceIndexOf(QStringLiteral("d0")), 0);
            QVERIFY(map.consistentWith({QStringLiteral("d0"), QStringLiteral("d1"), QStringLiteral("d2")}));
        }

        // 5. reorderSlice with > 32 entries exercises heap spill on seen array.
        {
            WorkspaceMap map;
            QStringList ids;
            for (int i = 0; i < 36; ++i) {
                const QString dId = QStringLiteral("d-%1").arg(i);
                ids.append(dId);
                map.insert(QStringLiteral("S0"), i, makeEntry(dId));
            }
            QStringList reversed = ids;
            std::reverse(reversed.begin(), reversed.end());
            QVERIFY(map.reorderSlice(QStringLiteral("S0"), reversed));
            QCOMPARE(map.sliceIndexOf(ids.first()), 35);
            QCOMPARE(map.sliceIndexOf(ids.last()), 0);
            QVERIFY(map.consistentWith(reversed));
        }

        // 6. repairAgainst drops entries at front, middle, and back and reindexes survivors.
        {
            WorkspaceMap map;
            map.setScreenOrder({QStringLiteral("S0")});
            for (int i = 0; i < 5; ++i) {
                map.insert(QStringLiteral("S0"), i, makeEntry(QStringLiteral("d%1").arg(i)));
            }
            const QStringList unowned =
                map.repairAgainst({QStringLiteral("d1"), QStringLiteral("d3"), QStringLiteral("d9")});
            QCOMPARE(unowned, QStringList{QStringLiteral("d9")});
            QCOMPARE(map.sliceIndexOf(QStringLiteral("d1")), 0);
            QCOMPARE(map.sliceIndexOf(QStringLiteral("d3")), 1);
            QCOMPARE(map.entryFor(QStringLiteral("d3")).desktopId, QStringLiteral("d3"));
            QVERIFY(map.consistentWith({QStringLiteral("d1"), QStringLiteral("d3")}));
        }
    }

    void virtualDesktopManagerSwapPopAndRenameParity()
    {
        TestableVdm vdm;
        QList<DesktopEntry> desktops{
            {0, QStringLiteral("id-1"), QStringLiteral("One")},
            {1, QStringLiteral("id-2"), QStringLiteral("Two")},
            {2, QStringLiteral("id-3"), QStringLiteral("Three")},
            {3, QStringLiteral("id-4"), QStringLiteral("Four")},
        };
        QVERIFY(vdm.commitDesktopList(desktops, QStringLiteral("id-1"), 1));

        vdm.updateScreenDesktop(QStringLiteral("DP-1"), 2);
        vdm.updateScreenDesktop(QStringLiteral("DP-2"), 3);
        vdm.updateScreenDesktop(QStringLiteral("HDMI-1"), 4);

        // Virtual screen queries resolve to their backing physical screen.
        QCOMPARE(vdm.currentDesktopForScreen(QStringLiteral("DP-1/vs:0")), 2);
        QCOMPARE(vdm.currentDesktopForScreen(QStringLiteral("DP-2/vs:1")), 3);
        QVERIFY(vdm.hasScreenDesktopReport(QStringLiteral("HDMI-1/vs:0")));
        QVERIFY(!vdm.hasScreenDesktopReport(QStringLiteral("eDP-1/vs:0")));

        // Degenerate virtual-screen prefix with empty physical id (sep == 0) must not match.
        QVERIFY(!vdm.hasScreenDesktopReport(QStringLiteral("/vs:0")));
        QCOMPARE(vdm.currentDesktopForScreen(QStringLiteral("/vs:0")), vdm.currentDesktop());

        // Exact virtual-screen key takes precedence over its physical output prefix.
        vdm.updateScreenDesktop(QStringLiteral("DP-1/vs:0"), 4);
        QCOMPARE(vdm.currentDesktopForScreen(QStringLiteral("DP-1/vs:0")), 4);
        QCOMPARE(vdm.currentDesktopForScreen(QStringLiteral("DP-1/vs:1")), 2);
        // Remove the last element (pos == last).
        vdm.removeScreenDesktop(QStringLiteral("DP-1/vs:0"));
        QCOMPARE(vdm.currentDesktopForScreen(QStringLiteral("DP-1/vs:0")), 2);

        // Remove first screen (swap-and-pop moves HDMI-1 into slot 0).
        vdm.removeScreenDesktop(QStringLiteral("DP-1"));
        QVERIFY(!vdm.hasScreenDesktopReport(QStringLiteral("DP-1")));
        QVERIFY(!vdm.hasScreenDesktopReport(QStringLiteral("DP-1/vs:0")));
        QCOMPARE(vdm.currentDesktopForScreen(QStringLiteral("HDMI-1")), 4);
        QCOMPARE(vdm.currentDesktopForScreen(QStringLiteral("DP-2/vs:0")), 3);

        // Rename DP-2 -> DP-2-EDID carries desktop 3 and emits screenDesktopSeeded.
        QSignalSpy seededSpy(&vdm, &VirtualDesktopManager::screenDesktopSeeded);
        vdm.renameScreen(QStringLiteral("DP-2"), QStringLiteral("DP-2-EDID"));
        QCOMPARE(seededSpy.count(), 1);
        QCOMPARE(vdm.currentDesktopForScreen(QStringLiteral("DP-2-EDID")), 3);
        QCOMPARE(vdm.currentDesktopForScreen(QStringLiteral("DP-2-EDID/vs:1")), 3);
        QCOMPARE(vdm.liveScreenIdFor(QStringLiteral("DP-2")), QStringLiteral("DP-2-EDID"));

        // Rename onto an already-reported id when oldId is at the last slot drops it silently.
        vdm.updateScreenDesktop(QStringLiteral("LAST-SCR"), 4);
        vdm.renameScreen(QStringLiteral("LAST-SCR"), QStringLiteral("DP-2-EDID"));
        QCOMPARE(seededSpy.count(), 1);
        QVERIFY(!vdm.hasScreenDesktopReport(QStringLiteral("LAST-SCR")));

        // Rename onto an already-reported id when oldId is not last also drops it silently.
        vdm.renameScreen(QStringLiteral("HDMI-1"), QStringLiteral("DP-2-EDID"));
        QCOMPARE(seededSpy.count(), 1);
        QCOMPARE(vdm.currentDesktopForScreen(QStringLiteral("DP-2-EDID")), 3);
        QVERIFY(!vdm.hasScreenDesktopReport(QStringLiteral("HDMI-1")));

        // Renumber via commitDesktopList shifts per-screen desktops cleanly.
        QList<DesktopEntry> shrunk{
            {0, QStringLiteral("id-1"), QStringLiteral("One")},
            {1, QStringLiteral("id-3"), QStringLiteral("Three")},
        };
        QVERIFY(vdm.commitDesktopList(shrunk, QStringLiteral("id-1"), 1));
        QCOMPARE(vdm.currentDesktopForScreen(QStringLiteral("DP-2-EDID")), 2);

        // Remove the sole remaining screen cleanly.
        vdm.removeScreenDesktop(QStringLiteral("DP-2-EDID"));
        QVERIFY(!vdm.hasScreenDesktopReport(QStringLiteral("DP-2-EDID")));
    }

    void virtualDesktopManagerClampReentrancyAndSpill()
    {
        TestableVdm vdm;
        QList<DesktopEntry> desktops{
            {0, QStringLiteral("id-1"), QStringLiteral("One")},
            {1, QStringLiteral("id-2"), QStringLiteral("Two")},
            {2, QStringLiteral("id-3"), QStringLiteral("Three")},
            {3, QStringLiteral("id-4"), QStringLiteral("Four")},
        };
        QVERIFY(vdm.commitDesktopList(desktops, QStringLiteral("id-1"), 1));

        // Populate 10 screens on desktop 4 to exceed the 8-element QVarLengthArray inline buffer.
        for (int i = 0; i < 10; ++i) {
            vdm.updateScreenDesktop(QStringLiteral("SCR-%1").arg(i), 4);
        }

        // Re-entrantly mutate vdm from a screenDesktopChanged handler during clamp.
        int clampedSignals = 0;
        bool mutatedDuringClamp = false;
        VirtualDesktopManager* vdmPtr = &vdm;
        QObject::connect(&vdm, &VirtualDesktopManager::screenDesktopChanged, this,
                         [vdmPtr, &clampedSignals, &mutatedDuringClamp](const QString& screenId, int desktop) {
                             if (desktop == 2 && screenId.startsWith(QStringLiteral("SCR-"))) {
                                 ++clampedSignals;
                                 if (!mutatedDuringClamp) {
                                     mutatedDuringClamp = true;
                                     vdmPtr->updateScreenDesktop(QStringLiteral("ADDED-IN-SLOT"), 1);
                                     vdmPtr->removeScreenDesktop(QStringLiteral("SCR-9"));
                                     vdmPtr->renameScreen(QStringLiteral("SCR-8"), QStringLiteral("SCR-8-RENAMED"));
                                 }
                             }
                         });

        // Shrinking count via onSourceCountChanged triggers clampScreenDesktopsToCount().
        QVERIFY(QMetaObject::invokeMethod(&vdm, "onSourceCountChanged", Qt::DirectConnection, Q_ARG(int, 2)));
        QCOMPARE(clampedSignals, 10);
        QCOMPARE(vdm.currentDesktopForScreen(QStringLiteral("SCR-0")), 2);
        QCOMPARE(vdm.currentDesktopForScreen(QStringLiteral("ADDED-IN-SLOT")), 1);
        QVERIFY(!vdm.hasScreenDesktopReport(QStringLiteral("SCR-9")));
        QCOMPARE(vdm.currentDesktopForScreen(QStringLiteral("SCR-8-RENAMED")), 2);
    }

    void steadyStateZeroAllocHotPaths()
    {
#if PW_SANITIZER_ACTIVE
        QSKIP("Allocator interposition is disabled under sanitizers");
#elif !defined(__GLIBC__)
        QSKIP("glibc malloc interposition requires glibc");
#else
        // Explicit Qt container probe to verify malloc interposition is active.
        int qtProbeAllocs = 0;
        {
            AllocScope probe;
            QVector<int> vec;
            vec.reserve(64);
            vec.append(7);
            QString str = QString::number(vec.size() * 100000);
            qtProbeAllocs = (vec.size() > 0 && !str.isEmpty()) ? probe.count() : -1;
        }
        QVERIFY2(qtProbeAllocs > 0, "glibc malloc interposition did not intercept Qt container allocations");

        // Build a 4-screen, 24-desktop WorkspaceMap and a populated VirtualDesktopManager.
        const QStringList screens{
            QStringLiteral("DP-1"),
            QStringLiteral("DP-2"),
            QStringLiteral("HDMI-A-1"),
            QStringLiteral("eDP-1"),
        };
        const QStringList virtualScreens{
            QStringLiteral("DP-1/vs:0"),
            QStringLiteral("DP-2/vs:1"),
            QStringLiteral("HDMI-A-1/vs:0"),
            QStringLiteral("Unknown/vs:0"),
        };
        WorkspaceMap map;
        map.setScreenOrder(screens);
        QStringList desktopIds;
        for (int s = 0; s < 4; ++s) {
            for (int d = 0; d < 6; ++d) {
                const QString dId = QStringLiteral("desktop-%1-%2").arg(s).arg(d);
                desktopIds.append(dId);
                map.insert(screens[s], d, makeEntry(dId));
            }
        }

        VirtualDesktopManager emptyVdm;
        VirtualDesktopManager popVdm;
        for (int i = 0; i < screens.size(); ++i) {
            popVdm.updateScreenDesktop(screens[i], i + 1);
        }

        const QString newName = QStringLiteral("work");
        const QString newNamedId = QStringLiteral("decl-1");
        const QString newHome = QStringLiteral("DP-1");

        int hotAllocs = -1;
        qint64 acc = 0;
        {
            AllocScope scope;
            for (int iter = 0; iter < 4; ++iter) {
                for (const QString& s : screens) {
                    acc += emptyVdm.currentDesktopForScreen(s);
                    acc += popVdm.currentDesktopForScreen(s);
                    acc += popVdm.hasScreenDesktopReport(s) ? 1 : 0;
                    acc += popVdm.liveScreenIdFor(s).size();
                    acc += map.hasScreen(s) ? 1 : 0;
                    acc += map.knowsScreen(s) ? 1 : 0;
                    acc += map.sliceSize(s);
                    acc += static_cast<qint64>(map.globalPositionForInsert(s, 3));
                }
                for (const QString& vs : virtualScreens) {
                    acc += emptyVdm.currentDesktopForScreen(vs);
                    acc += popVdm.currentDesktopForScreen(vs);
                    acc += popVdm.hasScreenDesktopReport(vs) ? 1 : 0;
                }
                for (const QString& dId : std::as_const(desktopIds)) {
                    acc += map.ownerOf(dId).size();
                    acc += map.sliceIndexOf(dId);
                    acc += map.entryFor(dId).desktopId.size();
                    map.setName(dId, newName);
                    map.setNamedId(dId, newNamedId);
                    map.setHomeScreen(dId, newHome);
                }
            }
            hotAllocs = scope.count();
        }
        QVERIFY(acc > 0);
        QCOMPARE(hotAllocs, 0);
#endif
    }
};

QTEST_GUILESS_MAIN(TestWorkspacesDod)
#include "test_workspaces_dod.moc"
