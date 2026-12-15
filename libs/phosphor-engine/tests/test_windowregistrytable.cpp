// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngine/WindowMetadata.h>
#include <PhosphorEngine/WindowRegistry.h>
#include <PhosphorEngine/WindowRegistryTable.h>

#include <QSet>
#include <QSignalSpy>
#include <QString>
#include <QStringList>
#include <QStringView>
#include <QTest>
#include <QVector>

#include <array>
#include <cstddef>
#include <cstdlib>
#include <memory_resource>
#include <new>
#include <optional>
#include <utility>

#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
#define ENGINE_SANITIZER_ACTIVE 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer) || __has_feature(memory_sanitizer)
#define ENGINE_SANITIZER_ACTIVE 1
#else
#define ENGINE_SANITIZER_ACTIVE 0
#endif
#else
#define ENGINE_SANITIZER_ACTIVE 0
#endif

namespace {

thread_local bool g_countAllocs = false;
thread_local std::size_t g_allocCount = 0;

struct ScopedAllocCounter
{
    ScopedAllocCounter()
    {
        g_allocCount = 0;
        g_countAllocs = true;
    }
    ~ScopedAllocCounter()
    {
        g_countAllocs = false;
    }
    std::size_t count() const noexcept
    {
        return g_allocCount;
    }
};

} // namespace

#if !ENGINE_SANITIZER_ACTIVE
void* operator new(std::size_t size)
{
    if (g_countAllocs) {
        ++g_allocCount;
    }
    if (size == 0) {
        size = 1;
    }
    void* p = std::malloc(size);
    if (!p) {
        std::abort();
    }
    return p;
}

void* operator new[](std::size_t size)
{
    return ::operator new(size);
}

void* operator new(std::size_t size, std::align_val_t alignment)
{
    if (g_countAllocs) {
        ++g_allocCount;
    }
    const std::size_t align = static_cast<std::size_t>(alignment);
    const std::size_t rounded = ((size == 0 ? 1 : size) + align - 1) & ~(align - 1);
    void* p = std::aligned_alloc(align, rounded);
    if (!p) {
        std::abort();
    }
    return p;
}

void* operator new[](std::size_t size, std::align_val_t alignment)
{
    return ::operator new(size, alignment);
}

void operator delete(void* p) noexcept
{
    std::free(p);
}

void operator delete[](void* p) noexcept
{
    std::free(p);
}

void operator delete(void* p, std::size_t) noexcept
{
    std::free(p);
}

void operator delete[](void* p, std::size_t) noexcept
{
    std::free(p);
}

void operator delete(void* p, std::align_val_t) noexcept
{
    std::free(p);
}

void operator delete[](void* p, std::align_val_t) noexcept
{
    std::free(p);
}

void operator delete(void* p, std::size_t, std::align_val_t) noexcept
{
    std::free(p);
}

void operator delete[](void* p, std::size_t, std::align_val_t) noexcept
{
    std::free(p);
}
#endif

using namespace PhosphorEngine;

class TestWindowRegistryTable : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void generationalHandlesRejectStaleLookups()
    {
        WindowRegistryTable table;
        table.reserve(8);

        WindowMetadata m1;
        m1.appId = QStringLiteral("org.example.one");
        m1.virtualDesktop = 2;
        m1.isMinimized = true;

        QCOMPARE(table.upsert(QStringLiteral("u1"), m1), WindowRegistryTable::UpsertStatus::Inserted);
        const WindowHandle h1 = table.handleForInstance(QStringLiteral("u1"));
        QVERIFY(h1.isValid());
        QVERIFY(table.isValidHandle(h1));
        QCOMPARE(table.virtualDesktop(h1), 2);
        QCOMPARE(table.minimizedState(h1), std::optional<bool>(true));

        QVERIFY(table.removeRecord(h1));
        QVERIFY(!table.isValidHandle(h1));
        QCOMPARE(table.minimizedState(h1), std::nullopt);
        QCOMPARE(table.virtualDesktop(h1), 0);

        // Slot recycling increments generation so h1 stays invalid.
        WindowMetadata m2;
        m2.appId = QStringLiteral("org.example.two");
        m2.virtualDesktop = 4;
        QCOMPARE(table.upsert(QStringLiteral("u2"), m2), WindowRegistryTable::UpsertStatus::Inserted);
        const WindowHandle h2 = table.handleForInstance(QStringLiteral("u2"));
        QVERIFY(h2.isValid());
        QCOMPARE(h2.index, h1.index);
        QVERIFY(h2.generation != h1.generation);
        QVERIFY(!table.isValidHandle(h1));
        QCOMPARE(table.virtualDesktop(h2), 4);

        table.clear();
        QVERIFY(!table.isValidHandle(h2));
        QVERIFY(table.isEmpty());
    }

    void packedFlagsMatchTriStateContracts()
    {
        WindowRegistryTable table;

        WindowMetadata unknown;
        unknown.appId = QStringLiteral("org.example.app");
        table.upsert(QStringLiteral("u-unknown"), unknown);
        QCOMPARE(table.minimizedState(QStringLiteral("org.example.app|u-unknown")), std::nullopt);
        QCOMPARE(table.fillsOutputState(QStringLiteral("org.example.app|u-unknown")), std::nullopt);

        WindowMetadata halfKnown;
        halfKnown.appId = QStringLiteral("org.example.app");
        halfKnown.isFullscreen = false;
        table.upsert(QStringLiteral("u-half"), halfKnown);
        QCOMPARE(table.fillsOutputState(QStringLiteral("u-half")), std::nullopt);

        WindowMetadata bothFalse;
        bothFalse.appId = QStringLiteral("org.example.app");
        bothFalse.isMaximized = false;
        bothFalse.isFullscreen = false;
        bothFalse.isMinimized = false;
        table.upsert(QStringLiteral("u-false"), bothFalse);
        QCOMPARE(table.minimizedState(QStringLiteral("u-false")), std::optional<bool>(false));
        QCOMPARE(table.fillsOutputState(QStringLiteral("u-false")), std::optional<bool>(false));

        WindowMetadata axisMax;
        axisMax.appId = QStringLiteral("org.example.app");
        axisMax.isAxisMaximized = true;
        table.upsert(QStringLiteral("u-axis"), axisMax);
        QCOMPARE(table.fillsOutputState(QStringLiteral("org.example.app|u-axis")), std::optional<bool>(true));
    }

    void appIdRecencyOrderAndStackOverflowFallback()
    {
        WindowRegistryTable table;
        WindowMetadata meta;
        meta.appId = QStringLiteral("org.example.editor");

        // Insert 70 windows to cross the 64-entry stack sort buffer limit.
        for (int i = 0; i < 70; ++i) {
            table.upsert(QStringLiteral("w-%1").arg(i), meta);
        }
        const QStringList list = table.instancesWithAppId(QStringLiteral("org.example.editor"));
        QCOMPARE(list.size(), 70);
        QCOMPARE(list.first(), QStringLiteral("w-69"));
        QCOMPARE(list.last(), QStringLiteral("w-0"));

        // Renaming w-0's appId and back moves it to the head of recency order.
        meta.appId = QStringLiteral("org.example.other");
        table.upsert(QStringLiteral("w-0"), meta);
        QCOMPARE(table.instancesWithAppId(QStringLiteral("org.example.other")), QStringList{QStringLiteral("w-0")});
        meta.appId = QStringLiteral("org.example.editor");
        table.upsert(QStringLiteral("w-0"), meta);
        const QStringList reindexed = table.instancesWithAppId(QStringLiteral("org.example.editor"));
        QVERIFY(!reindexed.isEmpty());
        QCOMPARE(reindexed.first(), QStringLiteral("w-0"));
    }

    void movedFromTableCanBeReusedCleanly()
    {
        WindowRegistryTable src;
        WindowMetadata m;
        m.appId = QStringLiteral("org.example.app");
        m.virtualDesktop = 2;
        src.upsert(QStringLiteral("u1"), m);
        src.canonicalizeWindowId(QStringLiteral("org.example.app|u1"));

        WindowRegistryTable dst(std::move(src));
        QCOMPARE(dst.recordCount(), 1);
        QCOMPARE(dst.canonicalCount(), 1);

        // Reuse moved-from source without stale bucket counts or spurious corruption.
        QCOMPARE(src.recordCount(), 0);
        QCOMPARE(src.canonicalCount(), 0);
        QCOMPARE(src.upsert(QStringLiteral("u2"), m), WindowRegistryTable::UpsertStatus::Inserted);
        QCOMPARE(src.canonicalizeWindowId(QStringLiteral("org.example.app|u2")), QStringLiteral("org.example.app|u2"));
        QCOMPARE(src.recordCount(), 1);
        QCOMPARE(src.canonicalCount(), 1);
        QVERIFY(src.contains(QStringLiteral("u2")));
    }

    void canonicalAndReentrantRegistrySemantics()
    {
        WindowRegistry reg;
        QSignalSpy appeared(&reg, &WindowRegistry::windowAppeared);
        QSignalSpy disappeared(&reg, &WindowRegistry::windowDisappeared);

        // Trailing pipe is never frozen.
        QCOMPARE(reg.canonicalizeWindowId(QStringLiteral("app|")), QStringLiteral("app|"));
        QCOMPARE(reg.table().canonicalCount(), 0);

        // Freeze first canonical ID and preserve across prefix drift.
        QCOMPARE(reg.canonicalizeWindowId(QStringLiteral("|u1")), QStringLiteral("|u1"));
        QCOMPARE(reg.canonicalizeWindowId(QStringLiteral("org.example.app|u1")), QStringLiteral("|u1"));
        QCOMPARE(reg.canonicalizeForLookup(QStringLiteral("other|u1")), QStringLiteral("|u1"));

        WindowMetadata m;
        m.appId = QStringLiteral("org.example.app");
        m.virtualDesktop = 1;
        reg.upsert(QStringLiteral("u1"), m);
        QCOMPARE(appeared.count(), 1);

        // Re-entrant upsert during windowDisappeared replays after remove() finishes.
        bool replayed = false;
        connect(&reg, &WindowRegistry::windowDisappeared, &reg, [&](const QString& id) {
            if (!replayed && id == QStringLiteral("u1")) {
                replayed = true;
                WindowMetadata next = m;
                next.virtualDesktop = 3;
                reg.upsert(id, next);
            }
        });
        reg.remove(QStringLiteral("u1"));
        QCOMPARE(disappeared.count(), 1);
        QVERIFY(reg.contains(QStringLiteral("u1")));
        const auto replayedMeta = reg.metadata(QStringLiteral("u1"));
        QVERIFY(replayedMeta.has_value());
        QCOMPARE(replayedMeta->virtualDesktop, 3);
        QCOMPARE(reg.canonicalizeForLookup(QStringLiteral("other|u1")), QStringLiteral("|u1"));

        // clear() drops re-entrant upserts so the cleared instance does not survive.
        replayed = false;
        reg.clear();
        QVERIFY(!reg.contains(QStringLiteral("u1")));
        QCOMPARE(reg.table().canonicalCount(), 0);

        // pruneStaleInstances refuses empty alive set while records exist.
        reg.upsert(QStringLiteral("alive"), m);
        reg.upsert(QStringLiteral("stale"), m);
        QCOMPARE(reg.pruneStaleInstances(QSet<QString>{}), 0);
        QCOMPARE(reg.size(), 2);
        QCOMPARE(reg.pruneStaleInstances(QSet<QString>{QStringLiteral("alive")}), 1);
        QVERIFY(reg.contains(QStringLiteral("alive")));
        QVERIFY(!reg.contains(QStringLiteral("stale")));
    }

    void zeroSteadyStateOperatorNewAllocations()
    {
#if !ENGINE_SANITIZER_ACTIVE
        // Verify that operator new interposition observes allocations inside libPhosphorEngine.
        {
            std::size_t baselineAllocs = 0;
            bool probeEmpty = false;
            {
                ScopedAllocCounter baseline;
                WindowRegistryTable probe;
                probe.reserve(64);
                probeEmpty = probe.isEmpty();
                baselineAllocs = baseline.count();
            }
            QVERIFY(probeEmpty);
            QVERIFY(baselineAllocs > 0);
        }
#endif

        constexpr int kCount = 32;
        WindowRegistryTable table;
        table.reserve(kCount);

        QVector<QString> instanceIds;
        QVector<QString> compositeIds;
        instanceIds.reserve(kCount);
        compositeIds.reserve(kCount);

        for (int i = 0; i < kCount; ++i) {
            const QString inst = QStringLiteral("steady-%1").arg(i);
            WindowMetadata m;
            m.appId = QStringLiteral("org.example.app%1").arg(i % 4);
            m.virtualDesktop = (i % 3) + 1;
            m.isMinimized = (i % 2 == 0);
            m.isMaximized = false;
            m.isFullscreen = false;
            const QString comp = m.appId + QLatin1Char('|') + inst;
            instanceIds.append(inst);
            compositeIds.append(comp);
            table.canonicalizeWindowId(comp);
            table.upsert(inst, m);
        }

        const QString queryApp = QStringLiteral("org.example.app0");
        alignas(std::max_align_t) std::array<std::byte, 2048> scratch;
        std::pmr::monotonic_buffer_resource arena(scratch.data(), scratch.size());
        std::pmr::vector<WindowHandle> appHandles(&arena);
        appHandles.reserve(kCount);

        int hits = 0;
        std::size_t steadyAllocs = 0;
        {
            ScopedAllocCounter counter;
            for (int i = 0; i < kCount; ++i) {
                const WindowHandle h = table.handleForWindowId(QStringView(compositeIds[i]));
                if (h.isValid()) {
                    ++hits;
                }
                if (table.minimizedState(QStringView(compositeIds[i])).value_or(false)) {
                    ++hits;
                }
                if (!table.fillsOutputState(QStringView(compositeIds[i])).value_or(true)) {
                    ++hits;
                }
                if (table.contains(QStringView(instanceIds[i]))) {
                    ++hits;
                }
                if (!table.canonicalizeForLookup(compositeIds[i]).isEmpty()) {
                    ++hits;
                }
                if (!table.appIdFor(QStringView(instanceIds[i])).isEmpty()) {
                    ++hits;
                }
            }
            table.collectHandlesWithAppId(QStringView(queryApp), appHandles);
            steadyAllocs = counter.count();
        }

        QVERIFY(hits > 0);
        QCOMPARE(appHandles.size(), std::size_t{8});
#if !ENGINE_SANITIZER_ACTIVE
        QCOMPARE(steadyAllocs, std::size_t{0});
#else
        Q_UNUSED(steadyAllocs);
#endif
    }
};

QTEST_APPLESS_MAIN(TestWindowRegistryTable)
#include "test_windowregistrytable.moc"
