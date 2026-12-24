// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorAnimation/PhosphorProfileRegistry.h>
#include <PhosphorConfig/IBackend.h>
#include <PhosphorEngine/WindowRegistry.h>
#include <PhosphorEngineRules/Registration.h>
#include <PhosphorEngineRuntime/ConfigBackends.h>
#include <PhosphorEngineRuntime/OverlayQmlPropertyNames.h>
#include <PhosphorEngineRuntime/DropProxy.h>
#include <PhosphorEngineRuntime/GeometryUtils.h>
#include <PhosphorEngineRuntime/OverlayHelpers.h>
#include <PhosphorEngineRuntime/OverlayService.h>
#include <PhosphorEngineRuntime/PerScreenResolver.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/StripSelectorHitTest.h>
#include <PhosphorEngineRuntime/UnifiedLayoutList.h>
#include <PhosphorEngineRuntime/WindowTracker.h>
#include <PhosphorLayer/ILayerShellTransport.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorZones/AssignmentEntry.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/Zone.h>
#include <PhosphorZones/ZoneDetector.h>
#include <PhosphorZones/ZoneJsonKeys.h>

#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QObject>
#include <QQuickItem>
#include <QScreen>
#include <QTemporaryDir>
#include <QTest>
#include <QVariantList>
#include <QVariantMap>

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <new>
#include <utility>

#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__) || defined(__SANITIZE_LEAK__)                        \
    || defined(__SANITIZE_UNDEFINED__)
#define ENGINERUNTIME_DOD_HAS_SANITIZER 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer) || __has_feature(memory_sanitizer)             \
    || __has_feature(leak_sanitizer) || __has_feature(undefined_behavior_sanitizer)
#define ENGINERUNTIME_DOD_HAS_SANITIZER 1
#else
#define ENGINERUNTIME_DOD_HAS_SANITIZER 0
#endif
#else
#define ENGINERUNTIME_DOD_HAS_SANITIZER 0
#endif

#if !ENGINERUNTIME_DOD_HAS_SANITIZER && defined(__GLIBC__)
namespace {

// Thread-local counters keep background Qt and QTest watchdog threads out of
// AllocScope counts.
thread_local bool t_countAllocs = false;
thread_local std::uint64_t t_newCalls = 0;
thread_local std::uint64_t t_mallocCalls = 0;
thread_local std::uint64_t t_allocBytes = 0;

struct AllocSnapshot
{
    std::uint64_t newCalls = 0;
    std::uint64_t mallocCalls = 0;
    std::uint64_t totalBytes = 0;

    [[nodiscard]] std::uint64_t totalAllocs() const noexcept
    {
        return newCalls + mallocCalls;
    }
};

struct AllocScope
{
    AllocScope() noexcept
    {
        t_newCalls = 0;
        t_mallocCalls = 0;
        t_allocBytes = 0;
        t_countAllocs = true;
    }

    ~AllocScope() noexcept
    {
        t_countAllocs = false;
    }

    [[nodiscard]] AllocSnapshot snapshot() const noexcept
    {
        return {t_newCalls, t_mallocCalls, t_allocBytes};
    }
};

} // namespace

extern "C" {
void* __libc_malloc(std::size_t size) noexcept;
void* __libc_calloc(std::size_t count, std::size_t size) noexcept;
void* __libc_realloc(void* ptr, std::size_t size) noexcept;
void* __libc_memalign(std::size_t alignment, std::size_t size) noexcept;
void __libc_free(void* ptr) noexcept;

__attribute__((visibility("default"))) void* malloc(std::size_t size) noexcept
{
    if (t_countAllocs) {
        ++t_mallocCalls;
        t_allocBytes += size;
    }
    return __libc_malloc(size);
}

__attribute__((visibility("default"))) void* calloc(std::size_t count, std::size_t size) noexcept
{
    if (t_countAllocs) {
        ++t_mallocCalls;
        t_allocBytes += count * size;
    }
    return __libc_calloc(count, size);
}

__attribute__((visibility("default"))) void* realloc(void* ptr, std::size_t size) noexcept
{
    if (t_countAllocs) {
        ++t_mallocCalls;
        t_allocBytes += size;
    }
    return __libc_realloc(ptr, size);
}

__attribute__((visibility("default"))) void* memalign(std::size_t alignment, std::size_t size) noexcept
{
    if (t_countAllocs) {
        ++t_mallocCalls;
        t_allocBytes += size;
    }
    return __libc_memalign(alignment, size);
}

__attribute__((visibility("default"))) void* aligned_alloc(std::size_t alignment, std::size_t size) noexcept
{
    if (t_countAllocs) {
        ++t_mallocCalls;
        t_allocBytes += size;
    }
    return __libc_memalign(alignment, size);
}

__attribute__((visibility("default"))) int posix_memalign(void** memptr, std::size_t alignment,
                                                          std::size_t size) noexcept
{
    if (t_countAllocs) {
        ++t_mallocCalls;
        t_allocBytes += size;
    }
    void* ptr = __libc_memalign(alignment, size);
    if (!ptr) {
        return ENOMEM;
    }
    *memptr = ptr;
    return 0;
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
    if (t_countAllocs) {
        ++t_newCalls;
        t_allocBytes += size;
    }
    return __libc_malloc(size);
}

void* allocAligned(std::size_t size, std::align_val_t alignVal) noexcept
{
    if (size == 0) {
        size = 1;
    }
    if (t_countAllocs) {
        ++t_newCalls;
        t_allocBytes += size;
    }
    const std::size_t alignment = std::max(static_cast<std::size_t>(alignVal), sizeof(void*));
    return __libc_memalign(alignment, size);
}

} // namespace

__attribute__((visibility("default"))) void* operator new(std::size_t size)
{
    void* ptr = allocUnaligned(size);
    if (!ptr) {
        std::abort();
    }
    return ptr;
}

__attribute__((visibility("default"))) void* operator new(std::size_t size, std::align_val_t align)
{
    void* ptr = allocAligned(size, align);
    if (!ptr) {
        std::abort();
    }
    return ptr;
}

__attribute__((visibility("default"))) void* operator new(std::size_t size, const std::nothrow_t&) noexcept
{
    return allocUnaligned(size);
}

__attribute__((visibility("default"))) void* operator new(std::size_t size, std::align_val_t align,
                                                          const std::nothrow_t&) noexcept
{
    return allocAligned(size, align);
}

__attribute__((visibility("default"))) void operator delete(void* ptr) noexcept
{
    __libc_free(ptr);
}

__attribute__((visibility("default"))) void operator delete(void* ptr, std::size_t) noexcept
{
    __libc_free(ptr);
}

__attribute__((visibility("default"))) void operator delete(void* ptr, std::align_val_t) noexcept
{
    __libc_free(ptr);
}

__attribute__((visibility("default"))) void operator delete(void* ptr, std::size_t, std::align_val_t) noexcept
{
    __libc_free(ptr);
}
#endif // !ENGINERUNTIME_DOD_HAS_SANITIZER && defined(__GLIBC__)

using namespace PhosphorEngineRuntime;

namespace {

class StubLayerShellTransport final : public PhosphorLayer::ILayerShellTransport
{
public:
    bool isSupported() const override
    {
        return false;
    }

    std::unique_ptr<PhosphorLayer::ITransportHandle> attach(QQuickWindow*,
                                                            const PhosphorLayer::TransportAttachArgs&) override
    {
        return nullptr;
    }

    CompositorLostCookie addCompositorLostCallback(CompositorLostCallback) override
    {
        return 0;
    }

    void removeCompositorLostCallback(CompositorLostCookie) override
    {
    }
};

PhosphorZones::Layout* makeLayout(const QString& name, int zoneCount, QObject* parent)
{
    auto* layout = new PhosphorZones::Layout(name, parent);
    const qreal w = 1.0 / static_cast<qreal>(zoneCount);
    for (int i = 0; i < zoneCount; ++i) {
        auto* z = new PhosphorZones::Zone(layout);
        z->setZoneNumber(i + 1);
        z->setName(QStringLiteral("Zone %1").arg(i + 1));
        z->setRelativeGeometry(QRectF(i * w, 0.0, w, 1.0));
        layout->addZone(z);
    }
    return layout;
}

QString makeDropProxyJson(int cellCount)
{
    QJsonArray cells;
    for (int i = 0; i < cellCount; ++i) {
        QJsonObject cell;
        cell[QStringLiteral("id")] =
            QStringLiteral("{00000000-0000-0000-0000-0000000000%1}").arg(i + 1, 2, 10, QLatin1Char('0'));
        cell[QStringLiteral("rect")] = QJsonArray{i * 30, 0, 30, 40};
        cells.append(cell);
    }
    QJsonObject root;
    root[QStringLiteral("rect")] = QJsonArray{0, 0, cellCount * 30, 40};
    root[QStringLiteral("cells")] = cells;
    return QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Compact));
}

QVariantList makeOverlayZonesList(int count)
{
    QVariantList list;
    list.reserve(count);
    for (int i = 0; i < count; ++i) {
        QVariantMap z;
        z.insert(QString(PhosphorZones::ZoneJsonKeys::Id),
                 QStringLiteral("{00000000-0000-0000-0000-00000000000%1}").arg(i + 1));
        z.insert(QString(PhosphorZones::ZoneJsonKeys::X), static_cast<qreal>(i * 320));
        z.insert(QString(PhosphorZones::ZoneJsonKeys::Y), 0.0);
        z.insert(QString(PhosphorZones::ZoneJsonKeys::Width), 320.0);
        z.insert(QString(PhosphorZones::ZoneJsonKeys::Height), 1080.0);
        z.insert(QString(PhosphorZones::ZoneJsonKeys::ZoneNumber), i + 1);
        z.insert(QString(PhosphorZones::ZoneJsonKeys::IsHighlighted), i == 0);
        list.append(z);
    }
    return list;
}

} // namespace

class EngineRuntimeDodTest : public QObject
{
    Q_OBJECT

private:
    std::unique_ptr<QTemporaryDir> m_tempDir;
    std::unique_ptr<PhosphorConfig::IBackend> m_backend;
    std::unique_ptr<PhosphorRules::RuleStore> m_ruleStore;
    std::unique_ptr<Settings> m_settings;
    std::unique_ptr<PhosphorZones::LayoutRegistry> m_layoutRegistry;
    std::unique_ptr<PhosphorScreens::ScreenManager> m_screenManager;
    std::unique_ptr<PhosphorZones::ZoneDetector> m_zoneDetector;
    std::unique_ptr<PhosphorEngine::WindowRegistry> m_windowRegistry;
    std::unique_ptr<WindowTracker> m_windowTracker;
    std::unique_ptr<PhosphorAnimation::PhosphorProfileRegistry> m_profileRegistry;
    std::unique_ptr<OverlayService> m_overlayService;
    PhosphorZones::Layout* m_layout = nullptr;

private Q_SLOTS:
    void initTestCase()
    {
        QLoggingCategory::setFilterRules(QStringLiteral("*.debug=false"));
        PhosphorEngineRules::registerAllActions(PhosphorRules::ActionRegistry::instance());
        m_tempDir = std::make_unique<QTemporaryDir>();
        QVERIFY(m_tempDir->isValid());

        PhosphorPaths::setAppDirectoryName(QStringLiteral("phosphor-engine-runtime-dod-test"));
        for (const char* var : {"XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_STATE_HOME", "XDG_CACHE_HOME"}) {
            const QString dir = m_tempDir->filePath(QString::fromLatin1(var));
            QVERIFY(QDir().mkpath(dir));
            qputenv(var, QFile::encodeName(dir));
        }

        m_backend = createDefaultConfigBackend();
        m_ruleStore = std::make_unique<PhosphorRules::RuleStore>(m_tempDir->path() + QStringLiteral("/rules.json"));
        m_settings = std::make_unique<Settings>(m_backend.get(), nullptr, m_ruleStore.get(), nullptr);

        m_settings->setPerScreenZoneSelectorSetting(QStringLiteral("Dell:U2722D:115107"), QStringLiteral("Position"),
                                                    1);
        m_settings->setPerScreenZoneSelectorSetting(QStringLiteral("Dell:U2722D:115107"),
                                                    QStringLiteral("TriggerDistance"), 90);
        m_settings->setPerScreenAutotileSetting(QStringLiteral("Dell:U2722D:115107"), QStringLiteral("InnerGap"), 10);

        m_layoutRegistry =
            std::make_unique<PhosphorZones::LayoutRegistry>(m_ruleStore.get(), QStringLiteral("dod-layouts"));
        for (int i = 0; i < 16; ++i) {
            auto* l = makeLayout(QStringLiteral("DoD Layout %1").arg(i + 1), 6, m_layoutRegistry.get());
            if (i == 3 || i == 7) {
                l->setHiddenFromSelector(true);
            }
            if (i == 5) {
                l->setAllowedScreens({QStringLiteral("Other:Screen:0")});
            }
            if (i == 6) {
                l->setAllowedDesktops({4});
            }
            m_layoutRegistry->addLayout(l);
            if (i == 0) {
                m_layout = l;
                m_layoutRegistry->setActiveLayout(l);
            }
        }

        m_screenManager = std::make_unique<PhosphorScreens::ScreenManager>();
        m_zoneDetector = std::make_unique<PhosphorZones::ZoneDetector>();
        m_windowRegistry = std::make_unique<PhosphorEngine::WindowRegistry>();
        m_windowTracker = std::make_unique<WindowTracker>(m_layoutRegistry.get(), m_zoneDetector.get(),
                                                          m_screenManager.get(), m_settings.get(), nullptr, nullptr);
        m_windowTracker->setRuleStore(m_ruleStore.get());
        m_windowTracker->setWindowRegistry(m_windowRegistry.get());

        m_profileRegistry = std::make_unique<PhosphorAnimation::PhosphorProfileRegistry>();
        m_overlayService = std::make_unique<OverlayService>(m_screenManager.get(), nullptr, m_profileRegistry.get(),
                                                            std::make_unique<StubLayerShellTransport>(), nullptr);
        m_overlayService->setSettings(m_settings.get());
        m_overlayService->setLayoutManager(m_layoutRegistry.get());
    }

    void perScreenPathResolverAndSettingsParity()
    {
        PerScreenPathResolver resolver;

        QVERIFY(PerScreenPathResolver::isPerScreenPrefix(QStringLiteral("ZoneSelector:Dell:U2722D:115107")));
        QVERIFY(PerScreenPathResolver::isPerScreenPrefix(QStringLiteral("ScrollingZoneSelector:DP-1")));
        QVERIFY(PerScreenPathResolver::isPerScreenPrefix(QStringLiteral("AutotileScreen:Dell:U2722D:115107")));
        QVERIFY(PerScreenPathResolver::isPerScreenPrefix(QStringLiteral("SnappingScreen:DP-1")));
        QVERIFY(PerScreenPathResolver::isPerScreenPrefix(QStringLiteral("ScrollingScreen:DP-1")));
        QVERIFY(!PerScreenPathResolver::isPerScreenPrefix(QStringLiteral("ZoneSelector:")));
        QVERIFY(!PerScreenPathResolver::isPerScreenPrefix(QStringLiteral("Unknown:DP-1")));

        QVERIFY(PerScreenPathResolver::isMalformedPerScreen(QStringLiteral("ZoneSelector:")));
        QVERIFY(PerScreenPathResolver::isMalformedPerScreen(QStringLiteral("AutotileScreen:")));
        QVERIFY(!PerScreenPathResolver::isMalformedPerScreen(QStringLiteral("ZoneSelector:DP-1")));
        QVERIFY(!PerScreenPathResolver::isMalformedPerScreen(QStringLiteral("Unknown:")));

        QCOMPARE(PerScreenPathResolver::prefixToCategory(QStringLiteral("ZoneSelector")),
                 QStringLiteral("ZoneSelector"));
        QCOMPARE(PerScreenPathResolver::prefixToCategory(QStringLiteral("ScrollingZoneSelector")),
                 QStringLiteral("ScrollingZoneSelector"));
        QCOMPARE(PerScreenPathResolver::prefixToCategory(QStringLiteral("AutotileScreen")), QStringLiteral("Autotile"));
        QCOMPARE(PerScreenPathResolver::prefixToCategory(QStringLiteral("SnappingScreen")), QStringLiteral("Snapping"));
        QCOMPARE(PerScreenPathResolver::prefixToCategory(QStringLiteral("ScrollingScreen")),
                 QStringLiteral("Scrolling"));
        QCOMPARE(PerScreenPathResolver::prefixToCategory(QStringLiteral("Other")), QStringLiteral("Other"));

        QCOMPARE(PerScreenPathResolver::categoryToPrefix(QStringLiteral("Autotile")), QStringLiteral("AutotileScreen"));
        QCOMPARE(PerScreenPathResolver::categoryToPrefix(QStringLiteral("Snapping")), QStringLiteral("SnappingScreen"));
        QCOMPARE(PerScreenPathResolver::categoryToPrefix(QStringLiteral("Scrolling")),
                 QStringLiteral("ScrollingScreen"));
        QCOMPARE(PerScreenPathResolver::categoryToPrefix(QStringLiteral("Other")), QStringLiteral("Other"));

        const auto path = resolver.toJsonPath(QStringLiteral("AutotileScreen:Dell:U2722D:115107"));
        QVERIFY(path.has_value());
        QCOMPARE(*path,
                 (QStringList{QStringLiteral("PerScreen"), QStringLiteral("Autotile"),
                              QStringLiteral("Dell:U2722D:115107")}));
        const auto malformedPath = resolver.toJsonPath(QStringLiteral("AutotileScreen:"));
        QVERIFY(malformedPath.has_value());
        QVERIFY(malformedPath->isEmpty());
        QVERIFY(!resolver.toJsonPath(QStringLiteral("Unknown:DP-1")).has_value());

        const auto cfg = m_settings->resolvedZoneSelectorConfig(QStringLiteral("Dell:U2722D:115107"));
        QCOMPARE(cfg.position, 1);
        QCOMPARE(cfg.triggerDistance, 90);

        const auto plainCfg = m_settings->resolvedZoneSelectorConfig(QStringLiteral("LG:27GN950:999999"));
        QCOMPARE(plainCfg.position, static_cast<int>(m_settings->zoneSelectorPosition()));
        QCOMPARE(plainCfg.triggerDistance, m_settings->zoneSelectorTriggerDistance());
    }

    void effectiveGapsCascadeParity()
    {
        const QString screen = QStringLiteral("LG:27GN950:999999");

        // 1. Default cascade (no rule override, no config override, no layout override).
        {
            const PhosphorZones::ContextGapOverride emptyRule;
            const GeometryUtils::EffectiveGaps direct =
                GeometryUtils::resolveEffectiveGaps(m_layout, m_settings.get(), emptyRule, screen);
            QCOMPARE(direct.innerGap, GeometryUtils::getEffectiveInnerGap(m_layout, m_settings.get(), {}));
            QCOMPARE(direct.outerGaps, GeometryUtils::getEffectiveOuterGaps(m_layout, m_settings.get(), {}));
        }

        // 2. Context rule override beats config and layout overrides.
        {
            PhosphorZones::ContextGapOverride ruleGaps;
            ruleGaps.innerGap = 14;
            ruleGaps.usePerSideOuterGap = true;
            ruleGaps.outerGapTop = 20;
            ruleGaps.outerGapBottom = 12;
            ruleGaps.outerGapLeft = 8;
            ruleGaps.outerGapRight = 16;

            const QVariantMap map = GeometryUtils::mergeConfigPerScreenGaps(
                GeometryUtils::contextGapOverrideMap(ruleGaps), m_settings.get(), screen);
            const GeometryUtils::EffectiveGaps direct =
                GeometryUtils::resolveEffectiveGaps(m_layout, m_settings.get(), ruleGaps, screen);

            QCOMPARE(direct.innerGap, GeometryUtils::getEffectiveInnerGap(m_layout, m_settings.get(), map));
            QCOMPARE(direct.outerGaps, GeometryUtils::getEffectiveOuterGaps(m_layout, m_settings.get(), map));
            QCOMPARE(direct.innerGap, 14);
            QCOMPARE(direct.outerGaps.top, 20);
            QCOMPARE(direct.outerGaps.bottom, 12);
            QCOMPARE(direct.outerGaps.left, 8);
            QCOMPARE(direct.outerGaps.right, 16);
        }

        // 3. Out-of-range rule gaps clamp identically to the map path.
        {
            PhosphorZones::ContextGapOverride extreme;
            extreme.innerGap = 9999;
            extreme.outerGap = -42;

            const QVariantMap map = GeometryUtils::contextGapOverrideMap(extreme);
            const GeometryUtils::EffectiveGaps direct =
                GeometryUtils::resolveEffectiveGaps(m_layout, m_settings.get(), extreme, screen);
            QCOMPARE(direct.innerGap, GeometryUtils::getEffectiveInnerGap(m_layout, m_settings.get(), map));
            QCOMPARE(direct.outerGaps, GeometryUtils::getEffectiveOuterGaps(m_layout, m_settings.get(), map));
        }
    }

    void stripSelectorHitTestParity()
    {
        QVector<QRectF> verticalCards;
        QVector<QRectF> transposedCards;
        QVector<bool> tabbed;
        for (int i = 0; i < 6; ++i) {
            const QRectF r(10.0, 10.0 + i * 110.0, 180.0, 96.0);
            verticalCards.append(r);
            transposedCards.append(QRectF(r.y(), r.x(), r.height(), r.width()));
            tabbed.append((i % 2) == 0);
        }

        const QVector<QPointF> probes = {
            QPointF(100.0, 2.0), // leading edge
            QPointF(100.0, 30.0), // card 0 upper half
            QPointF(100.0, 80.0), // card 0 lower half
            QPointF(100.0, 109.0), // gap between 0 and 1
            QPointF(100.0, 150.0), // card 1 upper half (non-tabbed)
            QPointF(100.0, 680.0), // trailing edge
            QPointF(400.0, 50.0), // outside cross axis
        };
        for (const QPointF& pt : probes) {
            const auto vHit = classifyStripSelectorPoint(verticalCards, tabbed, pt, 12.0, true);
            const auto hHit = classifyStripSelectorPoint(transposedCards, tabbed, QPointF(pt.y(), pt.x()), 12.0, false);
            QCOMPARE(vHit.isValid(), hHit.isValid());
            QCOMPARE(vHit.columnIndex, hHit.columnIndex);
            QCOMPARE(vHit.gapIndex, hHit.gapIndex);
            QCOMPARE(vHit.half, hHit.half);
        }

        QVERIFY(!classifyStripSelectorPoint({}, {}, QPointF(0, 0), 12.0, true).isValid());

        // Linked interior gap preserves group contiguity on both axes.
        const QVector<int> linkIds = {1, 1, 0, 0, 0, 0};
        const auto vLinked =
            classifyStripSelectorPoint(verticalCards, tabbed, QPointF(100.0, 109.0), 12.0, true, linkIds);
        QCOMPARE(vLinked.gapIndex, 1);
        QVERIFY(vLinked.link);
        QCOMPARE(vLinked.linkNeighbor, 0);
        const auto hLinked =
            classifyStripSelectorPoint(transposedCards, tabbed, QPointF(109.0, 100.0), 12.0, false, linkIds);
        QCOMPARE(hLinked.gapIndex, 1);
        QVERIFY(hLinked.link);
        QCOMPARE(hLinked.linkNeighbor, 0);
        const auto unlinkedGap =
            classifyStripSelectorPoint(verticalCards, tabbed, QPointF(100.0, 219.0), 12.0, true, linkIds);
        QCOMPARE(unlinkedGap.gapIndex, 2);
        QVERIFY(!unlinkedGap.link);
    }

    void dropProxyAndOverlayHelpersParity()
    {
        // DropProxyRegistry exact-key lookup and resolution.
        DropProxyRegistry reg;
        QVERIFY(reg.registerProxy(QStringLiteral("MON:MODEL:0"), makeDropProxyJson(8), QStringLiteral(":1.10")));
        QVERIFY(reg.registerProxy(QStringLiteral("MON:MODEL:1"), makeDropProxyJson(8), QStringLiteral(":1.10")));

        const auto hit = reg.resolve(QStringLiteral("MON:MODEL:1"), QPoint(75, 20));
        QCOMPARE(hit.zoneId, QStringLiteral("{00000000-0000-0000-0000-000000000003}"));
        QVERIFY(reg.resolve(QStringLiteral("MON:MODEL:99"), QPoint(10, 10)).zoneId.isEmpty());

        // Iterative QML tree traversal matches preorder.
        QQuickItem root;
        root.setObjectName(QStringLiteral("root"));
        auto addNode = [](QQuickItem* parent, const QString& name) {
            auto* item = new QQuickItem(parent);
            item->setObjectName(name);
            return item;
        };
        QQuickItem* branchA = addNode(&root, QStringLiteral("branchA"));
        QQuickItem* firstTarget = addNode(branchA, QStringLiteral("target"));
        QQuickItem* branchB = addNode(&root, QStringLiteral("branchB"));
        QQuickItem* secondTarget = addNode(branchB, QStringLiteral("target"));

        QCOMPARE(findQmlItemByName(nullptr, QStringLiteral("target")), nullptr);
        QCOMPARE(findQmlItemByName(&root, QStringLiteral("target")), firstTarget);

        QVector<QQuickItem*> collected;
        collectQmlItemsByName(&root, QStringLiteral("target"), collected);
        QCOMPARE(collected.size(), 2);
        QCOMPARE(collected[0], firstTarget);
        QCOMPARE(collected[1], secondTarget);

        // patchZonesWithHighlight: no-op preserves implicit sharing; change mutates only changed entries.
        const QVariantList baseZones = makeOverlayZonesList(6);
        QObject host;
        host.setProperty(OverlayQmlPropertyNames::HighlightedZoneId.data(),
                         QStringLiteral("{00000000-0000-0000-0000-000000000001}"));
        host.setProperty(OverlayQmlPropertyNames::HighlightedZoneIds.data(), QVariantList{});

        const QVariantList sameZones = patchZonesWithHighlight(baseZones, &host);
        QCOMPARE(sameZones.constData(), baseZones.constData());

        host.setProperty(OverlayQmlPropertyNames::HighlightedZoneId.data(),
                         QStringLiteral("{00000000-0000-0000-0000-000000000004}"));
        const QVariantList changedZones = patchZonesWithHighlight(baseZones, &host);
        QVERIFY(changedZones.constData() != baseZones.constData());
        QCOMPARE(changedZones[0].toMap().value(QString(PhosphorZones::ZoneJsonKeys::IsHighlighted)).toBool(), false);
        QCOMPARE(changedZones[3].toMap().value(QString(PhosphorZones::ZoneJsonKeys::IsHighlighted)).toBool(), true);
    }

    /// With an unknown shape of the screen, no layout is for another shape.
    void unknownScreenShapeRecommendsEachLayout()
    {
        const QString name = QStringLiteral("DoD Layout 2");
        PhosphorZones::Layout* wide = nullptr;
        const auto layouts = m_layoutRegistry->layouts();
        for (PhosphorZones::Layout* layout : layouts) {
            if (layout->name() == name) {
                wide = layout;
            }
        }
        QVERIFY(wide != nullptr);
        const auto recommended = [&](qreal shape) {
            const auto list = PhosphorZones::LayoutUtils::buildUnifiedLayoutList(
                m_layoutRegistry.get(), nullptr, QStringLiteral("Dell:U2722D:115107"), 1, QString(), true, false, shape,
                false, {}, nullptr, QSize(), false, nullptr, false, false);
            return std::count_if(list.begin(), list.end(), [&](const auto& row) {
                return row.displayName == name && row.recommended;
            });
        };
        const auto before = wide->aspectRatioClass();
        wide->setAspectRatioClass(PhosphorLayout::AspectRatioClass::Ultrawide);
        const auto onStandard = recommended(16.0 / 9.0);
        const auto onUnknown = recommended(0.0);
        wide->setAspectRatioClass(before);
        QCOMPARE(onStandard, 0);
        QCOMPARE(onUnknown, 1);
    }

    void unifiedLayoutCountParity()
    {
        const QString screen = QStringLiteral("Dell:U2722D:115107");
        for (const bool includeManual : {false, true}) {
            for (const bool includeNoneRow : {false, true}) {
                for (const bool filterAspect : {false, true}) {
                    const auto list = PhosphorZones::LayoutUtils::buildUnifiedLayoutList(
                        m_layoutRegistry.get(), nullptr, screen, 1, QString(), includeManual, false, 16.0 / 9.0,
                        filterAspect, {}, nullptr, QSize(), false, nullptr, includeNoneRow, false);
                    const int count = PhosphorZones::LayoutUtils::countUnifiedLayouts(
                        m_layoutRegistry.get(), nullptr, screen, 1, QString(), includeManual, false, 16.0 / 9.0,
                        filterAspect, nullptr, false, nullptr, includeNoneRow);
                    QCOMPARE(count, list.size());
                }
            }
        }
    }

    void zeroAllocationHotPaths()
    {
#if !ENGINERUNTIME_DOD_HAS_SANITIZER && defined(__GLIBC__)
        // 0. Sanity probe: confirm both operator new and malloc are intercepted across DSOs.
        {
            AllocSnapshot probe;
            {
                AllocScope scope;
                auto heapObj = std::make_unique<QObject>();
                QByteArray buf;
                buf.reserve(128);
                buf.append('x');
                probe = scope.snapshot();
                Q_UNUSED(heapObj);
                Q_UNUSED(buf);
            }
            QVERIFY(probe.newCalls > 0);
            QVERIFY(probe.mallocCalls > 0);
        }

        // 1. Per-screen settings lookup + PerScreenPathResolver helpers: 0 steady-state allocs.
        {
            const QString knownScreen = QStringLiteral("Dell:U2722D:115107");
            const QString plainScreen = QStringLiteral("LG:27GN950:999999");
            const QString groupOk = QStringLiteral("AutotileScreen:Dell:U2722D:115107");
            const QString groupBad = QStringLiteral("ZoneSelector:");
            const QString prefix = QStringLiteral("AutotileScreen");
            const QString category = QStringLiteral("Autotile");

            // Warm static caches once.
            (void)m_settings->resolvedZoneSelectorConfig(knownScreen);
            (void)m_settings->resolvedScrollingZoneSelectorConfig(plainScreen);
            (void)m_settings->perScreenGapOverrides(plainScreen);
            (void)PerScreenPathResolver::isPerScreenPrefix(groupOk);
            (void)PerScreenPathResolver::isMalformedPerScreen(groupBad);
            (void)PerScreenPathResolver::prefixToCategory(prefix);
            (void)PerScreenPathResolver::categoryToPrefix(category);

            int sink = 0;
            AllocSnapshot snap;
            {
                AllocScope scope;
                for (int i = 0; i < 500; ++i) {
                    sink += m_settings->resolvedZoneSelectorConfig(knownScreen).triggerDistance;
                    sink += m_settings->resolvedZoneSelectorConfig(plainScreen).triggerDistance;
                    sink += m_settings->resolvedScrollingZoneSelectorConfig(plainScreen).triggerDistance;
                    sink += m_settings->perScreenGapOverrides(plainScreen).size();
                    sink += PerScreenPathResolver::isPerScreenPrefix(groupOk) ? 1 : 0;
                    sink += PerScreenPathResolver::isMalformedPerScreen(groupBad) ? 1 : 0;
                    sink += PerScreenPathResolver::prefixToCategory(prefix).size();
                    sink += PerScreenPathResolver::categoryToPrefix(category).size();
                }
                snap = scope.snapshot();
            }
            QVERIFY(sink > 0);
            QCOMPARE(snap.totalAllocs(), std::uint64_t{0});
        }

        // 2. Geometry gap cascade (pre-resolved ContextGapOverride, no config override): 0 allocs.
        {
            const QString plainScreen = QStringLiteral("LG:27GN950:999999");
            QScreen* screen = QGuiApplication::primaryScreen();
            QVERIFY(screen != nullptr);
            const auto zones = m_layout->zones();
            const PhosphorZones::ContextGapOverride ruleGaps;

            int sink = 0;
            AllocSnapshot snap;
            {
                AllocScope scope;
                for (int i = 0; i < 500; ++i) {
                    const GeometryUtils::EffectiveGaps gaps =
                        GeometryUtils::resolveEffectiveGaps(m_layout, m_settings.get(), ruleGaps, plainScreen);
                    for (PhosphorZones::Zone* z : zones) {
                        sink += ::PhosphorZones::GeometryUtils::getZoneGeometryForScreen(m_screenManager.get(), z,
                                                                                         screen, plainScreen, m_layout,
                                                                                         gaps.innerGap, gaps.outerGaps)
                                    .width();
                    }
                }
                snap = scope.snapshot();
            }
            QVERIFY(sink > 0);
            QCOMPARE(snap.totalAllocs(), std::uint64_t{0});
        }

        // 3. Strip selector vertical and horizontal hit-testing: 0 allocs.
        {
            QVector<QRectF> cards;
            QVector<bool> tabbed;
            for (int i = 0; i < 8; ++i) {
                cards.append(QRectF(10.0, 10.0 + i * 110.0, 180.0, 96.0));
                tabbed.append((i % 3) == 0);
            }

            int sink = 0;
            AllocSnapshot snap;
            {
                AllocScope scope;
                for (int i = 0; i < 2000; ++i) {
                    const auto vHit = classifyStripSelectorPoint(cards, tabbed, QPointF(100.0, 58.0), 12.0, true);
                    const auto hHit = classifyStripSelectorPoint(cards, tabbed, QPointF(100.0, 58.0), 12.0, false);
                    sink += (vHit.isValid() ? 1 : 0) + (hHit.isValid() ? 1 : 0);
                }
                snap = scope.snapshot();
            }
            QVERIFY(sink > 0);
            QCOMPARE(snap.totalAllocs(), std::uint64_t{0});
        }

        // 4. DropProxy exact-key resolution and no-op overlay highlight patching: 0 allocs.
        {
            DropProxyRegistry dropReg;
            for (int s = 0; s < 4; ++s) {
                QVERIFY(dropReg.registerProxy(QStringLiteral("MON:MODEL:%1").arg(s), makeDropProxyJson(16),
                                              QStringLiteral(":1.42")));
            }
            const QString targetScreen = QStringLiteral("MON:MODEL:2");
            const QVariantList overlayZones = makeOverlayZonesList(6);
            QObject host;
            host.setProperty(OverlayQmlPropertyNames::HighlightedZoneId.data(),
                             QStringLiteral("{00000000-0000-0000-0000-000000000001}"));
            host.setProperty(OverlayQmlPropertyNames::HighlightedZoneIds.data(), QVariantList{});

            // Warm static key QStrings once.
            (void)patchZonesWithHighlight(overlayZones, &host);

            int sink = 0;
            AllocSnapshot snap;
            {
                AllocScope scope;
                for (int i = 0; i < 1000; ++i) {
                    const auto hit = dropReg.resolve(targetScreen, QPoint(250, 20));
                    const QVariantList patched = patchZonesWithHighlight(overlayZones, &host);
                    sink += hit.zoneId.size() + patched.size();
                }
                snap = scope.snapshot();
            }
            QVERIFY(sink > 0);
            QCOMPARE(snap.totalAllocs(), std::uint64_t{0});
        }

        // 5. WindowTracker pure-read rule predicates with empty rule set: 0 allocs.
        {
            const QString winId = QStringLiteral("org.example.app99|win-dod-1");
            const QString screen = QStringLiteral("Dell:U2722D:115107");

            int sink = 0;
            AllocSnapshot snap;
            {
                AllocScope scope;
                for (int i = 0; i < 2000; ++i) {
                    sink += m_windowTracker->shouldFloatByRule(winId, screen) ? 1 : 0;
                    sink += m_windowTracker->shouldRestoreSizeOnUnsnap(winId) ? 1 : 0;
                    sink += m_windowTracker->shouldRestoreFloatedPosition(
                                winId, PhosphorZones::AssignmentEntry::Mode::Snapping, true, screen)
                        ? 1
                        : 0;
                    sink += m_windowTracker->tabColorRuleParams(winId).size();
                }
                snap = scope.snapshot();
            }
            QVERIFY(sink >= 0);
            QCOMPARE(snap.totalAllocs(), std::uint64_t{0});
        }
#endif
    }
};

QTEST_MAIN(EngineRuntimeDodTest)
#include "test_engineruntime_dod.moc"
