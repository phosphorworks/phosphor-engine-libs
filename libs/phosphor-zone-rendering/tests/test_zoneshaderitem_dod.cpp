// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorZoneRendering/ZoneLabelTextureBuilder.h>
#include <PhosphorZoneRendering/ZoneShaderItem.h>
#include <PhosphorZones/ZoneDefaults.h>

#include <QColor>
#include <QSignalSpy>
#include <QSize>
#include <QString>
#include <QTest>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>

#include <cstddef>
#include <cstdlib>
#include <new>

using namespace PhosphorZoneRendering;

namespace {

#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__) || defined(__SANITIZE_UNDEFINED__)
#define PZR_SANITIZER_ACTIVE 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer) || __has_feature(memory_sanitizer)             \
    || __has_feature(undefined_behavior_sanitizer)
#define PZR_SANITIZER_ACTIVE 1
#else
#define PZR_SANITIZER_ACTIVE 0
#endif
#else
#define PZR_SANITIZER_ACTIVE 0
#endif

constexpr bool kSanitizerActive = (PZR_SANITIZER_ACTIVE != 0);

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

#if !PZR_SANITIZER_ACTIVE && defined(__GLIBC__)
extern "C" {
void* __libc_malloc(std::size_t size) noexcept;
void* __libc_calloc(std::size_t count, std::size_t size) noexcept;
void* __libc_realloc(void* ptr, std::size_t size) noexcept;
void __libc_free(void* ptr) noexcept;
}
#endif

#if !PZR_SANITIZER_ACTIVE
void* rawMalloc(std::size_t size) noexcept
{
#if defined(__GLIBC__)
    return __libc_malloc(size);
#else
    return std::malloc(size);
#endif
}

void rawFree(void* ptr) noexcept
{
#if defined(__GLIBC__)
    __libc_free(ptr);
#else
    std::free(ptr);
#endif
}

void* trackedAlloc(std::size_t size, std::size_t alignment) noexcept
{
    if (tl_countingDepth > 0) {
        ++tl_allocCount;
    }
    const std::size_t allocSize = size == 0 ? 1 : size;
    if (alignment <= alignof(std::max_align_t)) {
        return rawMalloc(allocSize);
    }
    const std::size_t alignedSize = ((allocSize + alignment - 1) / alignment) * alignment;
    return std::aligned_alloc(alignment, alignedSize);
}

void trackedFree(void* ptr) noexcept
{
    rawFree(ptr);
}
#endif

QVariantMap makeZoneMap(float x, float y, float w, float h, int num, bool highlighted, float radius = 12.0f,
                        float borderWidth = 3.0f)
{
    QVariantMap z;
    z.insert(QStringLiteral("x"), x);
    z.insert(QStringLiteral("y"), y);
    z.insert(QStringLiteral("width"), w);
    z.insert(QStringLiteral("height"), h);
    z.insert(QStringLiteral("zoneNumber"), num);
    z.insert(QStringLiteral("isHighlighted"), highlighted);
    z.insert(QStringLiteral("shaderBorderRadius"), radius);
    z.insert(QStringLiteral("shaderBorderWidth"), borderWidth);
    z.insert(QStringLiteral("fillR"), 0.25f);
    z.insert(QStringLiteral("fillG"), 0.50f);
    z.insert(QStringLiteral("fillB"), 0.75f);
    z.insert(QStringLiteral("fillA"), 0.40f);
    z.insert(QStringLiteral("borderR"), 0.10f);
    z.insert(QStringLiteral("borderG"), 0.20f);
    z.insert(QStringLiteral("borderB"), 0.30f);
    z.insert(QStringLiteral("borderA"), 0.90f);
    return z;
}

} // namespace

#if !PZR_SANITIZER_ACTIVE && defined(__GLIBC__)
extern "C" {
__attribute__((visibility("default"))) void* malloc(std::size_t size) noexcept
{
    if (tl_countingDepth > 0) {
        ++tl_allocCount;
    }
    return __libc_malloc(size);
}

__attribute__((visibility("default"))) void* calloc(std::size_t count, std::size_t size) noexcept
{
    if (tl_countingDepth > 0) {
        ++tl_allocCount;
    }
    return __libc_calloc(count, size);
}

__attribute__((visibility("default"))) void* realloc(void* ptr, std::size_t size) noexcept
{
    if (tl_countingDepth > 0) {
        ++tl_allocCount;
    }
    return __libc_realloc(ptr, size);
}

__attribute__((visibility("default"))) void free(void* ptr) noexcept
{
    __libc_free(ptr);
}
}
#endif

#if !PZR_SANITIZER_ACTIVE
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

class TestZoneShaderItemDod : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void singlePassParseParityAndDefaults();
    void hoverHighlightBaseCacheParity();
    void doubleBufferReuseAndCowSafety();
    void labelTextureBuilderParity();
    void zeroSteadyStateHoverAllocations();
};

void TestZoneShaderItemDod::singlePassParseParityAndDefaults()
{
    ZoneShaderItem item;
    item.setSize(QSizeF(2000.0, 1000.0));

    QVariantMap full = makeZoneMap(200.0f, 100.0f, 800.0f, 500.0f, 3, true, 14.0f, 4.0f);
    full.insert(QStringLiteral("ignoredExtraKey"), QStringLiteral("noop"));
    full.insert(QStringLiteral("k"), 42); // Length-1 key that is neither x nor y.

    QVariantMap defaultsOnly;
    defaultsOnly.insert(QStringLiteral("x"), 1000.0f);
    defaultsOnly.insert(QStringLiteral("y"), 500.0f);
    defaultsOnly.insert(QStringLiteral("width"), 400.0f);
    defaultsOnly.insert(QStringLiteral("height"), 250.0f);

    item.setZones(QVariantList{full, defaultsOnly});

    QCOMPARE(item.zoneCount(), 2);
    QCOMPARE(item.highlightedCount(), 1);

    const PhosphorRendering::ZoneDataSnapshot snap = item.getZoneDataSnapshot();
    QCOMPARE(snap.zoneCount, 2);
    QCOMPARE(snap.highlightedCount, 1);
    QCOMPARE(snap.rects.size(), 2);
    QCOMPARE(snap.fillColors.size(), 2);
    QCOMPARE(snap.borderColors.size(), 2);

    QCOMPARE(snap.rects[0].x, 0.1f);
    QCOMPARE(snap.rects[0].y, 0.1f);
    QCOMPARE(snap.rects[0].width, 0.4f);
    QCOMPARE(snap.rects[0].height, 0.5f);
    QCOMPARE(snap.rects[0].zoneNumber, 3);
    QVERIFY(snap.rects[0].highlighted);
    QCOMPARE(snap.rects[0].borderRadius, 14.0f);
    QCOMPARE(snap.rects[0].borderWidth, 4.0f);

    QCOMPARE(snap.fillColors[0].r, 0.25f);
    QCOMPARE(snap.fillColors[0].g, 0.50f);
    QCOMPARE(snap.fillColors[0].b, 0.75f);
    QCOMPARE(snap.fillColors[0].a, 0.40f);
    QCOMPARE(snap.borderColors[0].r, 0.10f);
    QCOMPARE(snap.borderColors[0].g, 0.20f);
    QCOMPARE(snap.borderColors[0].b, 0.30f);
    QCOMPARE(snap.borderColors[0].a, 0.90f);

    QCOMPARE(snap.rects[1].x, 0.5f);
    QCOMPARE(snap.rects[1].y, 0.5f);
    QCOMPARE(snap.rects[1].width, 0.2f);
    QCOMPARE(snap.rects[1].height, 0.25f);
    QCOMPARE(snap.rects[1].zoneNumber, 0);
    QVERIFY(!snap.rects[1].highlighted);
    QCOMPARE(snap.rects[1].borderRadius, static_cast<float>(PhosphorZones::ZoneDefaults::BorderRadius));
    QCOMPARE(snap.rects[1].borderWidth, static_cast<float>(PhosphorZones::ZoneDefaults::BorderWidth));
    QCOMPARE(snap.fillColors[1].r, 0.0f);
    QCOMPARE(snap.fillColors[1].a, 0.0f);
    QCOMPARE(snap.borderColors[1].r, 1.0f);
    QCOMPARE(snap.borderColors[1].a, 1.0f);
}

void TestZoneShaderItemDod::hoverHighlightBaseCacheParity()
{
    ZoneShaderItem item;
    item.setSize(QSizeF(1920.0, 1080.0));
    QSignalSpy highlightedSpy(&item, &ZoneShaderItem::highlightedCountChanged);

    // Zone 0 has intrinsic highlight, zones 1 and 2 do not.
    const QVariantList threeZones{
        makeZoneMap(0, 0, 600, 1080, 1, true),
        makeZoneMap(640, 0, 600, 1080, 2, false),
        makeZoneMap(1280, 0, 600, 1080, 3, false),
    };
    item.setZones(threeZones);
    QCOMPARE(item.highlightedCount(), 1);
    highlightedSpy.clear();

    // Hovering zone 0 (already intrinsically highlighted) keeps count at 1.
    item.setHoveredZoneIndex(0);
    QCOMPARE(item.highlightedCount(), 1);
    QCOMPARE(highlightedSpy.size(), 0);
    {
        const auto snap = item.getZoneDataSnapshot();
        QCOMPARE(snap.rects.size(), 3);
        QVERIFY(snap.rects[0].highlighted);
        QVERIFY(!snap.rects[1].highlighted);
        QVERIFY(!snap.rects[2].highlighted);
    }

    // Hovering zone 2 highlights both zone 0 (base) and zone 2 (hover).
    item.setHoveredZoneIndex(2);
    QCOMPARE(item.highlightedCount(), 2);
    QCOMPARE(highlightedSpy.size(), 1);
    {
        const auto snap = item.getZoneDataSnapshot();
        QCOMPARE(snap.rects.size(), 3);
        QVERIFY(snap.rects[0].highlighted);
        QVERIFY(!snap.rects[1].highlighted);
        QVERIFY(snap.rects[2].highlighted);
    }

    // Shrinking zones to 2 clamps hover to -1, then growing back to 3 restores hover on zone 2.
    item.setZones(QVariantList{threeZones[0], threeZones[1]});
    QCOMPARE(item.hoveredZoneIndex(), -1);
    QCOMPARE(item.highlightedCount(), 1);

    item.setZones(threeZones);
    QCOMPARE(item.hoveredZoneIndex(), 2);
    QCOMPARE(item.highlightedCount(), 2);
    {
        const auto snap = item.getZoneDataSnapshot();
        QCOMPARE(snap.rects.size(), 3);
        QVERIFY(snap.rects[2].highlighted);
    }

    // Clearing hover returns to intrinsic highlights only.
    item.setHoveredZoneIndex(-1);
    QCOMPARE(item.highlightedCount(), 1);
    {
        const auto snap = item.getZoneDataSnapshot();
        QCOMPARE(snap.rects.size(), 3);
        QVERIFY(snap.rects[0].highlighted);
        QVERIFY(!snap.rects[2].highlighted);
    }
}

void TestZoneShaderItemDod::doubleBufferReuseAndCowSafety()
{
    ZoneShaderItem item;
    item.setSize(QSizeF(1920.0, 1080.0));

    const QVariantList twoZones{
        makeZoneMap(0, 0, 960, 1080, 1, false),
        makeZoneMap(960, 0, 960, 1080, 2, true),
    };
    const QVariantList fourZones{
        makeZoneMap(0, 0, 960, 540, 1, true),
        makeZoneMap(960, 0, 960, 540, 2, false),
        makeZoneMap(0, 540, 960, 540, 3, false),
        makeZoneMap(960, 540, 960, 540, 4, true),
    };

    item.setZones(twoZones);
    // Hold a render-thread snapshot across a hover update.
    const PhosphorRendering::ZoneDataSnapshot retained = item.getZoneDataSnapshot();
    QCOMPARE(retained.zoneCount, 2);
    QCOMPARE(retained.rects.size(), 2);
    QCOMPARE(retained.fillColors.size(), 2);
    QCOMPARE(retained.borderColors.size(), 2);
    QVERIFY(!retained.rects[0].highlighted);
    QVERIFY(retained.rects[1].highlighted);

    item.setHoveredZoneIndex(0);
    {
        const auto hoveredSnap = item.getZoneDataSnapshot();
        QCOMPARE(hoveredSnap.rects.size(), 2);
        QVERIFY(hoveredSnap.rects[0].highlighted);
    }
    // Retained snapshot must remain untouched (Qt CoW detach preserved it).
    QVERIFY(!retained.rects[0].highlighted);

    // Take snap4, then trigger two consecutive setZones() calls so snap4's
    // shared vectors swap into m_parse* on the first call and are resized and
    // overwritten on the second call.
    item.setZones(fourZones);
    const PhosphorRendering::ZoneDataSnapshot snap4 = item.getZoneDataSnapshot();
    QCOMPARE(snap4.zoneCount, 4);
    QCOMPARE(snap4.highlightedCount, 2);
    QCOMPARE(snap4.rects.size(), 4);
    QCOMPARE(snap4.fillColors.size(), 4);
    QCOMPARE(snap4.borderColors.size(), 4);
    QVERIFY(snap4.version > retained.version);

    item.setZones(QVariantList{});
    QCOMPARE(item.zoneCount(), 0);
    QCOMPARE(item.highlightedCount(), 0);
    QVERIFY(item.getZoneDataSnapshot().rects.isEmpty());

    // Second setZones() writes into m_parse* while snap4 still holds references.
    item.setZones(twoZones);
    const PhosphorRendering::ZoneDataSnapshot snap2 = item.getZoneDataSnapshot();
    QCOMPARE(snap2.zoneCount, 2);
    QCOMPARE(snap2.rects.size(), 2);
    QCOMPARE(snap2.rects[1].zoneNumber, 2);

    // Verify both retained snapshots kept their original vector sizes and values.
    QCOMPARE(snap4.rects.size(), 4);
    QCOMPARE(snap4.fillColors.size(), 4);
    QCOMPARE(snap4.borderColors.size(), 4);
    QCOMPARE(snap4.rects[0].zoneNumber, 1);
    QCOMPARE(snap4.rects[3].zoneNumber, 4);
    QVERIFY(snap4.rects[0].highlighted);
    QVERIFY(!snap4.rects[1].highlighted);
    QVERIFY(snap4.rects[3].highlighted);
    QCOMPARE(snap4.fillColors[3].b, 0.75f);
    QCOMPARE(snap4.borderColors[3].a, 0.90f);

    QCOMPARE(retained.rects.size(), 2);
    QCOMPARE(retained.fillColors.size(), 2);
    QCOMPARE(retained.borderColors.size(), 2);
    QCOMPARE(retained.rects[1].zoneNumber, 2);
    QVERIFY(!retained.rects[0].highlighted);
    QVERIFY(retained.rects[1].highlighted);
}

void TestZoneShaderItemDod::labelTextureBuilderParity()
{
    const QVariantList zones{
        makeZoneMap(0, 0, 480, 540, 1, false),
        makeZoneMap(520, 40, 760, 500, 9, false),
        makeZoneMap(0, 0, 0, 0, 3, false), // degenerate zone skipped
    };

    const auto emptyHidden = ZoneLabelTextureBuilder::build(zones, QSize(1280, 540), 1.0, Qt::white, false, Qt::black);
    QVERIFY(emptyHidden.tiles.isEmpty());

    const auto tex = ZoneLabelTextureBuilder::build(zones, QSize(1280, 540), 1.5, Qt::white, true, Qt::black, QString(),
                                                    1.0, 700, false, true, true);
    QCOMPARE(tex.size, QSize(1920, 810));
    QCOMPARE(tex.tiles.size(), 2);
    for (const auto& tile : tex.tiles) {
        QVERIFY(!tile.image.isNull());
        QVERIFY(tile.image.width() > 0);
        QVERIFY(tile.image.height() > 0);
        QVERIFY(tile.dest.x() >= 0);
        QVERIFY(tile.dest.y() >= 0);
        QVERIFY(tile.dest.x() + tile.image.width() <= tex.size.width());
        QVERIFY(tile.dest.y() + tile.image.height() <= tex.size.height());
    }
    QVERIFY(tex.tiles[1].dest.x() > tex.tiles[0].dest.x());
    QVERIFY(tex.tiles[0].image != tex.tiles[1].image);
}

void TestZoneShaderItemDod::zeroSteadyStateHoverAllocations()
{
    ZoneShaderItem item;
    item.setSize(QSizeF(1920.0, 1080.0));

    QVariantList zones;
    zones.reserve(16);
    for (int i = 0; i < 16; ++i) {
        zones.append(makeZoneMap((i % 4) * 480.0f, (i / 4) * 270.0f, 472.0f, 262.0f, i + 1, i == 0));
    }

    // Probe cross-DSO allocator interposition inside libPhosphorZoneRendering.so
    // via initial m_zoneData and m_baseHighlights growth in setZones().
    std::size_t probeAllocs = 0;
    {
        AllocScope probe;
        item.setZones(zones);
        probeAllocs = probe.count();
    }
    if constexpr (!kSanitizerActive) {
        QVERIFY2(probeAllocs > 0,
                 "Expected allocator interposition to observe libPhosphorZoneRendering.so allocations");
    }

#if defined(__GLIBC__)
    // Probe Qt container (QArrayData -> malloc) visibility directly so any
    // regression that re-introduces QVector or QString allocations fails below.
    std::size_t qtProbeAllocs = 0;
    qsizetype qtProbeSink = 0;
    {
        AllocScope qtProbe;
        QVector<bool> scratch(16, false);
        QString key(QLatin1String("isHighlighted"));
        qtProbeSink = scratch.size() + key.size();
        qtProbeAllocs = qtProbe.count();
    }
    QCOMPARE(qtProbeSink, qsizetype{29});
    if constexpr (!kSanitizerActive) {
        QVERIFY2(qtProbeAllocs > 0, "Expected malloc interposition to observe Qt container allocations");
    }
#endif

    // Warm one hover transition before measuring steady state.
    item.setHoveredZoneIndex(1);

    std::size_t steadyAllocs = 0;
    int lastHighlighted = 0;
    {
        AllocScope scope;
        for (int m = 0; m < 64; ++m) {
            item.setHoveredZoneIndex(m % 16);
        }
        lastHighlighted = item.highlightedCount();
        steadyAllocs = scope.count();
    }
    QCOMPARE(lastHighlighted, 2);
    if constexpr (!kSanitizerActive) {
        QCOMPARE(steadyAllocs, std::size_t{0});
    }
}

QTEST_MAIN(TestZoneShaderItemDod)
#include "test_zoneshaderitem_dod.moc"
