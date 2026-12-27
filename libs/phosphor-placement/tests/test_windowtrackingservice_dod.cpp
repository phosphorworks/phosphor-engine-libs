// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngine/PlacementEngineBase.h>
#include <PhosphorEngine/DesktopRemap.h>
#include <PhosphorEngine/EngineTypes.h>
#include <PhosphorEngine/WindowRegistry.h>
#include <PhosphorPlacement/SnapStateResolver.h>
#include <PhosphorPlacement/WindowTrackingService.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorScreens/IPhysicalScreenSource.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorSnapEngine/SnapState.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/Zone.h>

#include <QHash>
#include <QLoggingCategory>
#include <QSet>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QUuid>
#include <QVector>

#include <algorithm>
#include <cstdlib>
#include <memory>
#include <new>

// Detect active sanitizers via one unified macro.
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__) || defined(__SANITIZE_LEAK__)                        \
    || defined(__SANITIZE_UNDEFINED__)
#define PP_SANITIZER_ACTIVE 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer) || __has_feature(memory_sanitizer)             \
    || __has_feature(undefined_behavior_sanitizer)
#define PP_SANITIZER_ACTIVE 1
#else
#define PP_SANITIZER_ACTIVE 0
#endif
#else
#define PP_SANITIZER_ACTIVE 0
#endif

namespace {

constexpr bool kSanitizerActive = (PP_SANITIZER_ACTIVE != 0);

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

#if !PP_SANITIZER_ACTIVE && defined(__GLIBC__)
extern "C" {
void* __libc_malloc(size_t size);
void* __libc_calloc(size_t nmemb, size_t size);
void* __libc_realloc(void* ptr, size_t size);
void* __libc_memalign(size_t alignment, size_t size);
void __libc_free(void* ptr);

__attribute__((visibility("default"))) void* malloc(size_t size) noexcept
{
    if (g_trackAllocs) {
        ++g_allocCount;
    }
    return __libc_malloc(size);
}

__attribute__((visibility("default"))) void* calloc(size_t nmemb, size_t size) noexcept
{
    if (g_trackAllocs) {
        ++g_allocCount;
    }
    return __libc_calloc(nmemb, size);
}

__attribute__((visibility("default"))) void* realloc(void* ptr, size_t size) noexcept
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

using PhosphorEngine::PlacementStateKey;
using PhosphorPlacement::SnapStateResolver;
using PhosphorPlacement::WindowTrackingService;
using PhosphorScreens::IPhysicalScreenSource;
using PhosphorScreens::PhysicalScreen;
using PhosphorScreens::ScreenManager;
using PhosphorScreens::ScreenManagerConfig;
using PhosphorSnapEngine::SnapState;
using PhosphorZones::Layout;
using PhosphorZones::LayoutRegistry;
using PhosphorZones::Zone;

class SyntheticScreenSource final : public IPhysicalScreenSource
{
public:
    explicit SyntheticScreenSource(QVector<PhysicalScreen> list, QObject* parent = nullptr)
        : IPhysicalScreenSource(parent)
        , m_screens(std::move(list))
    {
    }

    QVector<PhysicalScreen> screens() const override
    {
        return m_screens;
    }

    PhysicalScreen primaryScreen() const override
    {
        return m_screens.isEmpty() ? PhysicalScreen{} : m_screens.constFirst();
    }

private:
    QVector<PhysicalScreen> m_screens;
};

struct TestFixture
{
    QTemporaryDir tmpDir;
    std::unique_ptr<PhosphorRules::RuleStore> ruleStore;
    std::unique_ptr<LayoutRegistry> layoutRegistry;
    std::unique_ptr<SyntheticScreenSource> screenSource;
    std::unique_ptr<ScreenManager> screenManager;
    std::unique_ptr<WindowTrackingService> wts;

    explicit TestFixture(bool withSyntheticScreen = false)
    {
        ruleStore = std::make_unique<PhosphorRules::RuleStore>(tmpDir.filePath(QStringLiteral("rules.json")));
        layoutRegistry = std::make_unique<LayoutRegistry>(ruleStore.get(), QStringLiteral("pp-dod-test-layouts"));
        if (withSyntheticScreen) {
            PhysicalScreen scr;
            scr.name = QStringLiteral("DP-1");
            scr.identifier = QStringLiteral("DP-1");
            scr.geometry = QRect(0, 0, 1920, 1080);
            screenSource = std::make_unique<SyntheticScreenSource>(QVector<PhysicalScreen>{scr});
            ScreenManagerConfig cfg;
            cfg.physicalScreenSource = screenSource.get();
            cfg.useGeometrySensors = false;
            screenManager = std::make_unique<ScreenManager>(cfg);
            screenManager->start();
        }
        wts = std::make_unique<WindowTrackingService>(layoutRegistry.get(), screenManager.get(), nullptr);
    }

    Layout* addLayoutWithZones(const QString& name, int count, QStringList* outIds = nullptr)
    {
        auto* layout = new Layout(name);
        const qreal w = count > 0 ? (1.0 / count) : 1.0;
        for (int i = 0; i < count; ++i) {
            auto* z = new Zone(layout);
            z->setZoneNumber(i + 1);
            z->setRelativeGeometry(QRectF(w * i, 0.0, w, 1.0));
            layout->addZone(z);
            if (outIds) {
                outIds->append(z->id().toString());
            }
        }
        layoutRegistry->addLayout(layout);
        return layout;
    }
};

} // namespace

class TestWindowTrackingServiceDod : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        QLoggingCategory::setFilterRules(QStringLiteral("org.phosphor.*=false"));
    }

    void singleZoneAndMultiZoneAssignParity()
    {
        TestFixture fx;
        SnapState state(QStringLiteral("DP-1"));
        fx.wts->setSnapState(&state);
        fx.wts->clearDirty();

        const QString win = QStringLiteral("org.example.app|win-1");
        const QString win2 = QStringLiteral("org.example.app|win-2");
        const QString z1 = QUuid::createUuid().toString();
        const QString z2 = QUuid::createUuid().toString();

        // Seed legacy floating set with both windowId and bare appId to verify clear on assign.
        fx.wts->setFloatingWindows({win, QStringLiteral("org.example.app")});
        QVERIFY(fx.wts->isWindowFloating(win));

        QSignalSpy zoneSpy(fx.wts.get(), &WindowTrackingService::windowZoneChanged);
        fx.wts->assignWindowToZone(win, z1, QStringLiteral("DP-1"), 1);

        QCOMPARE(zoneSpy.count(), 1);
        QCOMPARE(zoneSpy.at(0).at(0).toString(), win);
        QCOMPARE(zoneSpy.at(0).at(1).toString(), z1);
        QCOMPARE(fx.wts->zoneForWindow(win), z1);
        QCOMPARE(fx.wts->zonesForWindow(win), QStringList{z1});
        QCOMPARE(fx.wts->screenForWindow(win), QStringLiteral("DP-1"));
        QVERIFY(!fx.wts->isWindowFloating(win));
        QCOMPARE(fx.wts->takeDirty(),
                 static_cast<WindowTrackingService::DirtyMask>(WindowTrackingService::DirtyZoneAssignments));

        // Single-store fast paths of windowsInZone and snappedWindows.
        fx.wts->assignWindowToZone(win2, z1, QStringLiteral("DP-1"), 1);
        const QStringList inZ1 = fx.wts->windowsInZone(z1);
        QCOMPARE(inZ1.size(), 2);
        QVERIFY(inZ1.contains(win));
        QVERIFY(inZ1.contains(win2));
        QVERIFY(fx.wts->windowsInZone(z2).isEmpty());
        const QStringList snapped = fx.wts->snappedWindows();
        QCOMPARE(snapped.size(), 2);
        QVERIFY(snapped.contains(win));
        QVERIFY(snapped.contains(win2));
        fx.wts->unassignWindow(win2);
        fx.wts->clearDirty();
        zoneSpy.clear();

        // Identical no-op reassign must neither emit nor dirty.
        fx.wts->assignWindowToZone(win, z1, QStringLiteral("DP-1"), 1);
        QCOMPARE(zoneSpy.count(), 0);
        QCOMPARE(fx.wts->peekDirty(), static_cast<WindowTrackingService::DirtyMask>(WindowTrackingService::DirtyNone));

        // Same zone, different desktop: must mark dirty without emitting windowZoneChanged.
        fx.wts->assignWindowToZone(win, z1, QStringLiteral("DP-1"), 2);
        QCOMPARE(zoneSpy.count(), 0);
        QCOMPARE(fx.wts->takeDirty(),
                 static_cast<WindowTrackingService::DirtyMask>(WindowTrackingService::DirtyZoneAssignments));

        // Multi-zone assign with empty entries filtered out.
        fx.wts->assignWindowToZones(win, {QString(), z1, QString(), z2}, QStringLiteral("DP-1"), 2);
        QCOMPARE(zoneSpy.count(), 1);
        QCOMPARE(zoneSpy.at(0).at(1).toString(), z1);
        QCOMPARE(fx.wts->zonesForWindow(win), (QStringList{z1, z2}));
        QCOMPARE(fx.wts->takeDirty(),
                 static_cast<WindowTrackingService::DirtyMask>(WindowTrackingService::DirtyZoneAssignments));

        // A float that goes from the record is saved, once.
        PhosphorEngine::WindowPlacement placement;
        placement.windowId = win;
        placement.appId = QStringLiteral("app");
        placement.screenId = QStringLiteral("DP-1");
        PhosphorEngine::EngineSlot slot;
        slot.state = PhosphorEngine::WindowPlacement::stateTiled();
        slot.placeByContext.insert({2, QString()}, true);
        const QString engine = PhosphorEngine::WindowPlacement::autotileEngineId();
        placement.engines.insert(engine, slot);
        QVERIFY(fx.wts->placementStore().record(placement));
        const auto all = [](const PhosphorEngine::DesktopContext&) {
            return true;
        };
        fx.wts->forgetUserFloats(win, engine, all);
        QCOMPARE(fx.wts->takeDirty(),
                 static_cast<WindowTrackingService::DirtyMask>(WindowTrackingService::DirtyWindowPlacements));
        fx.wts->forgetUserFloats(win, engine, all);
        QCOMPARE(fx.wts->peekDirty(), static_cast<WindowTrackingService::DirtyMask>(WindowTrackingService::DirtyNone));

        // An activity that is gone takes its entry along.
        const PhosphorEngine::DesktopContext kept{1, QStringLiteral("kept")};
        const PhosphorEngine::DesktopContext everywhere{2, QString()};
        placement.engines[engine].placeByContext = {{kept, true},
                                                    {{1, QStringLiteral("gone")}, false},
                                                    {everywhere, true}};
        QVERIFY(fx.wts->placementStore().record(placement));
        fx.wts->forgetUserFloatsOfOtherActivities({QStringLiteral("kept")});
        QCOMPARE(fx.wts->takeDirty(),
                 static_cast<WindowTrackingService::DirtyMask>(WindowTrackingService::DirtyWindowPlacements));
        const auto entries = [&store = fx.wts->placementStore(), &win, &engine] {
            return store.peekExact(win)->slotFor(engine).placeByContext;
        };
        QCOMPARE(
            entries(),
            (QHash<PhosphorEngine::DesktopContext, PhosphorEngine::DesktopPlace>{{kept, true}, {everywhere, true}}));
        fx.wts->forgetUserFloatsOfOtherActivities({QStringLiteral("kept")});
        QCOMPARE(fx.wts->peekDirty(), static_cast<WindowTrackingService::DirtyMask>(WindowTrackingService::DirtyNone));

        // A window that left its screen keeps no float of a desktop there.
        PhosphorEngine::PlacementEngineBase::releaseLeftRecord(fx.wts.get(), win);
        QVERIFY(entries().isEmpty());
        QCOMPARE(fx.wts->placementStore().peekExact(win)->slotFor(engine).state,
                 QString(PhosphorEngine::WindowPlacement::stateReleased()));

        // The slot of the engine that keeps the window stays, without the places of the other screen.
        const QString snapping = PhosphorEngine::WindowPlacement::snapEngineId();
        for (const bool isFloat : {false, true}) {
            const QString state = isFloat ? QString(PhosphorEngine::WindowPlacement::stateFloating())
                                          : QString(PhosphorEngine::WindowPlacement::stateSnapped());
            PhosphorEngine::EngineSlot held;
            held.state = state;
            held.zoneIds = {z1};
            held.placeByContext.insert({1, QString()}, {isFloat, {z1}});
            placement.engines.insert(snapping, held);
            QVERIFY(fx.wts->placementStore().record(placement));
            PhosphorEngine::PlacementEngineBase::releaseLeftRecord(fx.wts.get(), win, snapping);
            const PhosphorEngine::EngineSlot after = fx.wts->placementStore().peekExact(win)->slotFor(snapping);
            QVERIFY(after.placeByContext.isEmpty());
            QCOMPARE(after.state, state);
        }
        fx.wts->takeDirty();

        // All-empty multi-zone assign is a no-op.
        fx.wts->assignWindowToZones(win, {QString(), QString()}, QStringLiteral("DP-1"), 2);
        QCOMPARE(zoneSpy.count(), 1);
        QCOMPARE(fx.wts->zonesForWindow(win), (QStringList{z1, z2}));
        QCOMPARE(fx.wts->peekDirty(), static_cast<WindowTrackingService::DirtyMask>(WindowTrackingService::DirtyNone));

        // Single-element multi-zone assign matches single-zone semantics.
        fx.wts->assignWindowToZones(win, {z2}, QStringLiteral("DP-2"), 3);
        QCOMPARE(zoneSpy.count(), 2);
        QCOMPARE(zoneSpy.at(1).at(1).toString(), z2);
        QCOMPARE(fx.wts->zonesForWindow(win), QStringList{z2});
        QCOMPARE(fx.wts->screenForWindow(win), QStringLiteral("DP-2"));
        QCOMPARE(state.desktopForWindow(win), 3);
    }

    void unassignAndUnsnapForFloatParity()
    {
        TestFixture fx;
        SnapState state(QStringLiteral("DP-1"));
        fx.wts->setSnapState(&state);
        fx.wts->clearDirty();

        const QString win = QStringLiteral("org.example.app|win-unassign");
        const QString z1 = QUuid::createUuid().toString();

        // Unassigning an untracked window is a silent no-op.
        QSignalSpy zoneSpy(fx.wts.get(), &WindowTrackingService::windowZoneChanged);
        fx.wts->unassignWindow(win);
        QCOMPARE(zoneSpy.count(), 0);
        QCOMPARE(fx.wts->peekDirty(), static_cast<WindowTrackingService::DirtyMask>(WindowTrackingService::DirtyNone));

        // Assign, set last-used to same zone, then unsnapForFloat.
        fx.wts->assignWindowToZone(win, z1, QStringLiteral("DP-1"), 1);
        fx.wts->updateLastUsedZone(z1, QStringLiteral("DP-1"), QStringLiteral("org.example.app"), 1);
        fx.wts->clearDirty();
        zoneSpy.clear();

        fx.wts->unsnapForFloat(win);
        QCOMPARE(zoneSpy.count(), 1);
        QCOMPARE(zoneSpy.at(0).at(1).toString(), QString());
        QVERIFY(!fx.wts->isWindowSnapped(win));
        QCOMPARE(fx.wts->preFloatZones(win), QStringList{z1});
        QCOMPARE(fx.wts->preFloatScreen(win), QStringLiteral("DP-1"));
        QCOMPARE(fx.wts->screenForWindow(win), QStringLiteral("DP-1"));
        QCOMPARE(fx.wts->lastUsedZoneId(), QString());
        const auto dirty = fx.wts->takeDirty();
        QVERIFY((dirty & WindowTrackingService::DirtyZoneAssignments) != 0);
        QVERIFY((dirty & WindowTrackingService::DirtyPreFloatZones) != 0);
        QVERIFY((dirty & WindowTrackingService::DirtyLastUsedZone) != 0);

        // Re-assign and unassignWindow clears zone and screen.
        fx.wts->assignWindowToZone(win, z1, QStringLiteral("DP-1"), 2);
        fx.wts->clearDirty();
        zoneSpy.clear();

        fx.wts->unassignWindow(win);
        QCOMPARE(zoneSpy.count(), 1);
        QVERIFY(!fx.wts->isWindowSnapped(win));
        QCOMPARE(fx.wts->screenForWindow(win), QString());
        QVERIFY((fx.wts->takeDirty() & WindowTrackingService::DirtyZoneAssignments) != 0);
    }

    void multiStoreMembershipGuardAndOccupiedZones()
    {
        TestFixture fx;
        QStringList zonesA;
        Layout* layoutA = fx.addLayoutWithZones(QStringLiteral("A"), 4, &zonesA);
        fx.layoutRegistry->setActiveLayout(layoutA);

        const QString screenA = QStringLiteral("DP-1");
        SnapState storeD1(screenA);
        SnapState storeD2(screenA);
        SnapState storeOtherActivity(screenA);

        const QString winRekeyed = QStringLiteral("app|rekeyed");
        const QString winMultiDesktop = QStringLiteral("app|multi");
        const QString winSticky = QStringLiteral("app|sticky");
        const QString winOtherAct = QStringLiteral("app|other-act");

        // Leftover entry in storeD2 for winRekeyed (whose authoritative member is storeD1 only).
        storeD1.assignWindowToZone(winRekeyed, zonesA[0], screenA, 1);
        storeD2.assignWindowToZone(winRekeyed, zonesA[1], screenA, 2);

        // Multi-desktop window is a member of both storeD1 and storeD2 on different desktops.
        storeD1.assignWindowToZone(winMultiDesktop, zonesA[2], screenA, 1);
        storeD2.assignWindowToZone(winMultiDesktop, zonesA[2], screenA, 2);

        // Sticky window (desktop 0) in storeD2 must still count on desktop 1.
        storeD2.assignWindowToZone(winSticky, zonesA[3], screenA, 0);

        // Window on a different activity must not count in the current (empty) activity.
        storeOtherActivity.assignWindowToZone(winOtherAct, zonesA[1], screenA, 1);

        QHash<const SnapState*, PlacementStateKey> keys{
            {&storeD1, PlacementStateKey{screenA, 1, QString()}},
            {&storeD2, PlacementStateKey{screenA, 2, QString()}},
            {&storeOtherActivity, PlacementStateKey{screenA, 1, QStringLiteral("act-2")}},
        };

        auto primaryFor = [&](const QString& wId) -> SnapState* {
            if (wId == winOtherAct) {
                return &storeOtherActivity;
            }
            if (wId == winSticky) {
                return &storeD2;
            }
            return &storeD1;
        };

        SnapStateResolver resolver;
        resolver.forWindow = primaryFor;
        resolver.holdsWindow = [&](const QString& wId, const SnapState* st) -> bool {
            if (wId == winMultiDesktop) {
                return st == &storeD1 || st == &storeD2;
            }
            return primaryFor(wId) == st;
        };
        resolver.forWindowOnScreen = [&](const QString&, const QString&, int d) -> SnapState* {
            return (d == 2) ? &storeD2 : &storeD1;
        };
        resolver.forScreen = [&](const QString&) -> SnapState* {
            return &storeD1;
        };
        resolver.globals = [&]() -> SnapState* {
            return &storeD1;
        };
        resolver.allStates = [&]() -> QList<SnapState*> {
            return {&storeD1, &storeD2, &storeOtherActivity};
        };
        resolver.keyFor = [&](const SnapState* st) -> std::optional<PlacementStateKey> {
            const auto it = keys.constFind(st);
            return it == keys.constEnd() ? std::nullopt : std::optional<PlacementStateKey>(it.value());
        };
        fx.wts->setSnapStateResolver(std::move(resolver));

        // Desktop 1 on screenA: zonesA[0] (rekeyed), zonesA[2] (multi), zonesA[3] (sticky).
        // zonesA[1] MUST be empty (leftover in storeD2 is skipped, other activity is filtered out).
        const QSet<QUuid> occD1 = fx.wts->buildOccupiedZoneSet(screenA, 1);
        QVERIFY(occD1.contains(QUuid::fromString(zonesA[0])));
        QVERIFY(!occD1.contains(QUuid::fromString(zonesA[1])));
        QVERIFY(occD1.contains(QUuid::fromString(zonesA[2])));
        QVERIFY(occD1.contains(QUuid::fromString(zonesA[3])));
        QCOMPARE(fx.wts->findEmptyZoneInLayout(layoutA, screenA, 1), zonesA[1]);

        // Desktop 2 on screenA: zonesA[2] (multi) and zonesA[3] (sticky). zonesA[0] and zonesA[1] empty.
        const QSet<QUuid> occD2 = fx.wts->buildOccupiedZoneSet(screenA, 2);
        QVERIFY(!occD2.contains(QUuid::fromString(zonesA[0])));
        QVERIFY(!occD2.contains(QUuid::fromString(zonesA[1])));
        QVERIFY(occD2.contains(QUuid::fromString(zonesA[2])));
        QVERIFY(occD2.contains(QUuid::fromString(zonesA[3])));
        QCOMPARE(fx.wts->findEmptyZoneInLayout(layoutA, screenA, 2), zonesA[0]);

        // Without the window of two desktops, its zone is empty on each of them, and the others stay.
        const QUuid zoneOfMulti = QUuid::fromString(zonesA[2]);
        QCOMPARE(fx.wts->buildOccupiedZoneSetWithout({winMultiDesktop}, screenA, 1), occD1 - QSet<QUuid>{zoneOfMulti});
        QCOMPARE(fx.wts->buildOccupiedZoneSetWithout({winMultiDesktop}, screenA, 2), occD2 - QSet<QUuid>{zoneOfMulti});
        const QUuid zoneOfSticky = QUuid::fromString(zonesA[3]);
        QCOMPARE(fx.wts->buildOccupiedZoneSetWithout({winSticky}, screenA, 1), occD1 - QSet<QUuid>{zoneOfSticky});
        QCOMPARE(fx.wts->buildOccupiedZoneSetWithout({winSticky}, screenA, 2), occD2 - QSet<QUuid>{zoneOfSticky});

        // The class of the window changed after it got its zone.
        PhosphorEngine::WindowRegistry registry;
        registry.canonicalizeWindowId(winMultiDesktop);
        fx.wts->setWindowRegistry(&registry);
        QCOMPARE(fx.wts->buildOccupiedZoneSetWithout({QStringLiteral("other|multi")}, screenA, 1),
                 occD1 - QSet<QUuid>{zoneOfMulti});
        fx.wts->setWindowRegistry(nullptr);

        // windowsInZone and snappedWindows deduplicate multi-store membership.
        const QStringList inZ2 = fx.wts->windowsInZone(zonesA[2]);
        QCOMPARE(inZ2, QStringList{winMultiDesktop});
        const QStringList allSnapped = fx.wts->snappedWindows();
        QCOMPARE(allSnapped.count(winMultiDesktop), 1);
        QCOMPARE(allSnapped.size(), 4);
        QVERIFY(fx.wts->windowsInZone(QString()).isEmpty());
    }

    void recordedSnapZonesPrimaryAndInViewOverride()
    {
        TestFixture fx;
        QStringList zones;
        Layout* layout = fx.addLayoutWithZones(QStringLiteral("L"), 3, &zones);
        fx.layoutRegistry->setActiveLayout(layout);

        const QString screen = QStringLiteral("DP-1");
        SnapState storeD1(screen);
        SnapState storeD2(screen);

        const QString winSingle = QStringLiteral("app|single-d1");
        const QString winSpanned = QStringLiteral("app|spanned");

        // winSingle lives only in storeD1 (which is in view).
        storeD1.assignWindowToZone(winSingle, zones[0], screen, 1);

        // winSpanned has storeD2 as primary, while storeD1 is in view and also holds it.
        storeD1.assignWindowToZone(winSpanned, zones[1], screen, 1);
        storeD2.assignWindowToZone(winSpanned, zones[2], screen, 2);

        auto primaryFor = [&](const QString& wId) -> SnapState* {
            return (wId == winSpanned) ? &storeD2 : &storeD1;
        };

        SnapStateResolver resolver;
        resolver.forWindow = primaryFor;
        resolver.holdsWindow = [&](const QString& wId, const SnapState* st) -> bool {
            if (wId == winSpanned) {
                return st == &storeD1 || st == &storeD2;
            }
            return st == &storeD1;
        };
        resolver.forScreen = [&](const QString&) -> SnapState* {
            return &storeD1;
        };
        resolver.globals = [&]() -> SnapState* {
            return &storeD1;
        };
        resolver.allStates = [&]() -> QList<SnapState*> {
            return {&storeD1, &storeD2};
        };
        fx.wts->setSnapStateResolver(std::move(resolver));

        // Primary store equals inView: reads zones from primaryTbl via handle.
        QCOMPARE(fx.wts->recordedSnapZones(winSingle), QStringList{zones[0]});
        // inView differs from primary and holds winSpanned: returns inView's zone.
        QCOMPARE(fx.wts->recordedSnapZones(winSpanned), QStringList{zones[1]});
    }

    void findEmptyZoneTieBreakingAndLargeLayout()
    {
        TestFixture fx;
        SnapState state(QStringLiteral("DP-1"));
        fx.wts->setSnapState(&state);

        // Insert the larger UUID first so insertion order disagrees with UUID order.
        // The smaller QUuid must still win to match LayoutUtils::sortZonesByNumber.
        auto* tieLayout = new Layout(QStringLiteral("Tie"));
        auto* zA = new Zone(tieLayout);
        auto* zB = new Zone(tieLayout);
        zA->setZoneNumber(2);
        zB->setZoneNumber(2);
        Zone* zHigh = (zA->id() > zB->id()) ? zA : zB;
        Zone* zLow = (zHigh == zA) ? zB : zA;
        tieLayout->addZone(zHigh);
        tieLayout->addZone(zLow);

        auto* zOne = new Zone(tieLayout);
        zOne->setZoneNumber(1);
        tieLayout->addZone(zOne);
        fx.layoutRegistry->addLayout(tieLayout);

        QCOMPARE(fx.wts->findEmptyZoneInLayout(tieLayout, QStringLiteral("DP-1"), 1), zOne->id().toString());
        fx.wts->assignWindowToZone(QStringLiteral("app|w1"), zOne->id().toString(), QStringLiteral("DP-1"), 1);
        QCOMPARE(fx.wts->findEmptyZoneInLayout(tieLayout, QStringLiteral("DP-1"), 1), zLow->id().toString());

        // Layout with > 64 zones exercises the heap-set fallback branch.
        QStringList bigIds;
        Layout* bigLayout = fx.addLayoutWithZones(QStringLiteral("Big70"), 70, &bigIds);
        for (int i = 0; i < 69; ++i) {
            fx.wts->assignWindowToZone(QStringLiteral("app|big-%1").arg(i), bigIds[i], QStringLiteral("DP-1"), 2);
        }
        QCOMPARE(fx.wts->findEmptyZoneInLayout(bigLayout, QStringLiteral("DP-1"), 2), bigIds[69]);
    }

    void occupiesZoneManagedFrameAndHoldsAnyZone()
    {
        TestFixture fx(/*withSyntheticScreen=*/true);
        QStringList zones;
        Layout* layout = fx.addLayoutWithZones(QStringLiteral("L"), 2, &zones);
        fx.layoutRegistry->setActiveLayout(layout);

        const QString screen = QStringLiteral("DP-1");
        SnapState inViewStore(screen);
        SnapState hiddenStore(screen);
        // Empty screenId forces isManagedFrame to fall back to tbl.slotScreen(handle.index).
        SnapState unscreenedStore(QString{});

        const QString winLive = QStringLiteral("app|live");
        const QString winHidden = QStringLiteral("app|hidden");
        const QString winFloated = QStringLiteral("app|floated");
        const QString winFallback = QStringLiteral("app|fallback-screen");

        inViewStore.assignWindowToZone(winLive, zones[0], screen, 1);
        hiddenStore.assignWindowToZone(winHidden, zones[1], screen, 2);
        inViewStore.assignWindowToZone(winFloated, zones[1], screen, 1);
        inViewStore.unsnapForFloat(winFloated);
        inViewStore.setFloating(winFloated, true);
        unscreenedStore.assignWindowToZone(winFallback, zones[0], screen, 1);

        auto primaryFor = [&](const QString& wId) -> SnapState* {
            if (wId == winHidden) {
                return &hiddenStore;
            }
            if (wId == winFallback) {
                return &unscreenedStore;
            }
            return &inViewStore;
        };

        SnapStateResolver resolver;
        resolver.forWindow = primaryFor;
        resolver.holdsWindow = [&](const QString& wId, const SnapState* st) -> bool {
            return primaryFor(wId) == st;
        };
        resolver.forWindowOnScreen = [&](const QString&, const QString&, int d) -> SnapState* {
            return (d == 2) ? &hiddenStore : &inViewStore;
        };
        resolver.forScreen = [&](const QString&) -> SnapState* {
            return &inViewStore;
        };
        resolver.globals = [&]() -> SnapState* {
            return &inViewStore;
        };
        resolver.allStates = [&]() -> QList<SnapState*> {
            return {&inViewStore, &hiddenStore, &unscreenedStore};
        };
        fx.wts->setSnapStateResolver(std::move(resolver));

        QVERIFY(fx.wts->occupiesZoneInView(winLive));
        QVERIFY(!fx.wts->occupiesZoneInView(winHidden));
        QVERIFY(!fx.wts->occupiesZoneInView(winFloated));

        // Real zone rectangles resolved against the synthetic 1920x1080 screen.
        const QRect zone0Rect = fx.wts->zoneGeometry(zones[0], screen);
        const QRect zone1Rect = fx.wts->zoneGeometry(zones[1], screen);
        QVERIFY(zone0Rect.isValid());
        QVERIFY(zone1Rect.isValid());
        QVERIFY(zone0Rect != zone1Rect);

        // Live zone hit (FlagHasZones), pre-float zone hit (FlagHasPreFloatZones),
        // and empty store->screenId() fallback to tbl.slotScreen(handle.index).
        QVERIFY(fx.wts->isManagedFrame(winLive, zone0Rect));
        QVERIFY(!fx.wts->isManagedFrame(winLive, zone1Rect));
        QVERIFY(fx.wts->isManagedFrame(winFloated, zone1Rect));
        QVERIFY(!fx.wts->isManagedFrame(winFloated, zone0Rect));
        QVERIFY(fx.wts->isManagedFrame(winFallback, zone0Rect));

        // Predicate fallback on isManagedFrame works for any window.
        bool predicateCalled = false;
        fx.wts->setManagedFramePredicate([&](const QString& wId, const QRect& r) {
            predicateCalled = (wId == winLive && r == QRect(10, 20, 300, 200));
            return predicateCalled;
        });
        QVERIFY(fx.wts->isManagedFrame(winLive, QRect(10, 20, 300, 200)));
        QVERIFY(predicateCalled);
        QVERIFY(!fx.wts->isManagedFrame(QString(), QRect(10, 20, 300, 200)));
        QVERIFY(!fx.wts->isManagedFrame(winLive, QRect()));
    }

    void reslotSuspendedPreFloatsMultiStoreAndStaleVirtualScan()
    {
        TestFixture fx;
        QStringList oldZones;
        QStringList newZones;
        Layout* oldLayout = fx.addLayoutWithZones(QStringLiteral("Old"), 3, &oldZones);
        Layout* newLayout = fx.addLayoutWithZones(QStringLiteral("New"), 3, &newZones);
        fx.layoutRegistry->setActiveLayout(oldLayout);

        const QString screen = QStringLiteral("DP-1");
        SnapState keyedStore(screen);
        SnapState emptyKeyScreenStore(QString{});
        SnapState leftoverStore(screen);

        const QString winSusp1 = QStringLiteral("app|suspended-1");
        const QString winSusp2 = QStringLiteral("app|suspended-2");
        const QString winRegularFloat = QStringLiteral("app|regular-float");
        const QString winEmptyKeyScreen = QStringLiteral("app|empty-key-screen");

        // Two suspended floats in keyedStore exercise multi-entry updates batching.
        keyedStore.assignWindowToZone(winSusp1, oldZones[0], screen, 1);
        keyedStore.unsnapForFloat(winSusp1);
        keyedStore.setFloating(winSusp1, true);
        fx.wts->markSuspensionFloat(winSusp1);

        keyedStore.assignWindowToZone(winSusp2, oldZones[1], screen, 1);
        keyedStore.unsnapForFloat(winSusp2);
        keyedStore.setFloating(winSusp2, true);
        fx.wts->markSuspensionFloat(winSusp2);

        // Non-suspension float must stay untouched.
        keyedStore.assignWindowToZone(winRegularFloat, oldZones[2], screen, 1);
        keyedStore.unsnapForFloat(winRegularFloat);
        keyedStore.setFloating(winRegularFloat, true);

        // Store whose PlacementStateKey has empty screenId falls back to slotScreen.
        emptyKeyScreenStore.assignWindowToZone(winEmptyKeyScreen, oldZones[1], screen, 1);
        emptyKeyScreenStore.unsnapForFloat(winEmptyKeyScreen);
        emptyKeyScreenStore.setFloating(winEmptyKeyScreen, true);
        fx.wts->markSuspensionFloat(winEmptyKeyScreen);

        // Non-member leftover copy of winSusp1 in leftoverStore must be skipped.
        leftoverStore.assignWindowToZone(winSusp1, oldZones[2], screen, 2);
        leftoverStore.unsnapForFloat(winSusp1);
        leftoverStore.setFloating(winSusp1, true);

        QHash<const SnapState*, PlacementStateKey> keys{
            {&keyedStore, PlacementStateKey{screen, 1, QString()}},
            {&emptyKeyScreenStore, PlacementStateKey{QString(), 1, QString()}},
            {&leftoverStore, PlacementStateKey{screen, 2, QString()}},
        };

        auto primaryFor = [&](const QString& wId) -> SnapState* {
            return (wId == winEmptyKeyScreen) ? &emptyKeyScreenStore : &keyedStore;
        };

        SnapStateResolver resolver;
        resolver.forWindow = primaryFor;
        resolver.holdsWindow = [&](const QString& wId, const SnapState* st) -> bool {
            return primaryFor(wId) == st;
        };
        resolver.forWindowOnScreen = [&](const QString&, const QString&, int) -> SnapState* {
            return &keyedStore;
        };
        resolver.forScreen = [&](const QString&) -> SnapState* {
            return &keyedStore;
        };
        resolver.globals = [&]() -> SnapState* {
            return &keyedStore;
        };
        resolver.allStates = [&]() -> QList<SnapState*> {
            return {&keyedStore, &emptyKeyScreenStore, &leftoverStore};
        };
        resolver.keyFor = [&](const SnapState* st) -> std::optional<PlacementStateKey> {
            const auto it = keys.constFind(st);
            return it == keys.constEnd() ? std::nullopt : std::optional<PlacementStateKey>(it.value());
        };
        fx.wts->setSnapStateResolver(std::move(resolver));

        // Assign newLayout to DP-1 and populate resnap buffer.
        fx.layoutRegistry->assignLayout(screen, 0, QString(), newLayout);
        fx.layoutRegistry->setActiveLayout(newLayout);
        fx.wts->populateResnapBufferForAllScreens();

        // Both suspended floats in keyedStore re-slotted to matching positions in newLayout.
        QCOMPARE(keyedStore.preFloatZones(winSusp1), QStringList{newZones[0]});
        QCOMPARE(keyedStore.preFloatZones(winSusp2), QStringList{newZones[1]});
        // Non-suspension float stayed on oldZones[2].
        QCOMPARE(keyedStore.preFloatZones(winRegularFloat), QStringList{oldZones[2]});
        // Empty key->screenId fell back to tbl.slotScreen(slot) and re-slotted.
        QCOMPARE(emptyKeyScreenStore.preFloatZones(winEmptyKeyScreen), QStringList{newZones[1]});
        // Non-member leftover store was skipped.
        QCOMPARE(leftoverStore.preFloatZones(winSusp1), QStringList{oldZones[2]});

        // Stale virtual screen detection via SnapStateTable directly (live + pre-float screens).
        keyedStore.assignWindowToZone(QStringLiteral("app|vs-live"), newZones[0], QStringLiteral("DP-1/vs:0"), 1);
        keyedStore.addPreFloatScreen(QStringLiteral("app|vs-pf"), QStringLiteral("HDMI-1/vs:1"));

        const QSet<QString> stale = fx.wts->physicalScreensWithStaleVirtualAssignments({QStringLiteral("DP-1")});
        QVERIFY(!stale.contains(QStringLiteral("DP-1")));
        QVERIFY(stale.contains(QStringLiteral("HDMI-1")));
    }

    /// A buffered resnap row of a removed desktop goes with the window to the
    /// desktop that KWin moves it to. A 0 would resnap it on whatever desktop
    /// its screen shows.
    void resnapRowOfRemovedDesktopTakesItsSuccessor()
    {
        TestFixture fx;
        QStringList zones;
        fx.addLayoutWithZones(QStringLiteral("Columns"), 2, &zones);
        const QString screen = QStringLiteral("DP-1");
        SnapState state(screen);
        fx.wts->setSnapState(&state);
        const QString onFirst = QStringLiteral("app|on-first");
        const QString onLast = QStringLiteral("app|on-last");
        // The service, not the fixture. In a unity build GCC warns
        // (-Wsubobject-linkage) when a lambda of this class captures a type of
        // the anonymous namespace.
        WindowTrackingService* const wts = fx.wts.get();
        const auto populate = [&state, &zones, &screen, &onFirst, &onLast, wts]() {
            state.assignWindowToZone(onFirst, zones[0], screen, 1);
            state.assignWindowToZone(onLast, zones[1], screen, 3);
            wts->populateResnapBufferForAllScreens();
        };
        const auto desktopsOf = [wts]() {
            QHash<QString, int> desktops;
            for (const PhosphorEngine::ResnapEntry& entry : wts->takeResnapBuffer()) {
                desktops.insert(entry.windowId, entry.virtualDesktop);
            }
            return desktops;
        };

        // Desktop 1 of 3 goes: desktop 2 takes its number.
        populate();
        fx.wts->remapDesktopZones(PhosphorEngine::DesktopRemap::removal(1, 3));
        QHash<QString, int> desktops = desktopsOf();
        QCOMPARE(desktops.value(onFirst, -1), 1);
        QCOMPARE(desktops.value(onLast, -1), 2);

        // The single-removal form moves the rows the same way.
        populate();
        fx.wts->renumberDesktopZones(1);
        desktops = desktopsOf();
        QCOMPARE(desktops.value(onFirst, -1), 1);
        QCOMPARE(desktops.value(onLast, -1), 2);

        // The last desktop goes: the one before it is the successor.
        populate();
        fx.wts->remapDesktopZones(PhosphorEngine::DesktopRemap::removal(3, 3));
        desktops = desktopsOf();
        QCOMPARE(desktops.value(onFirst, -1), 1);
        QCOMPARE(desktops.value(onLast, -1), 2);
        fx.wts->setSnapState(nullptr);
    }

    /// A self-resize in a zone moves each free spot to the new size at its
    /// own top-left corner. A spot that would leave its screen keeps its
    /// rect, and a window with no free geometry gets no record.
    void resizeFreeGeometryKeepsTheCornerOfEachSpot()
    {
        TestFixture fx(/*withSyntheticScreen=*/true);
        const QString window = QStringLiteral("app|grow");
        PhosphorEngine::WindowPlacement rec;
        rec.windowId = window;
        rec.appId = QStringLiteral("app");
        rec.screenId = QStringLiteral("DP-1");
        rec.freeGeometryByScreen.insert(QStringLiteral("DP-1"), QRect(498, 245, 924, 590));
        QVERIFY(fx.wts->placementStore().record(rec));
        fx.wts->clearDirty();

        QVERIFY(fx.wts->resizeFreeGeometry(window, QSize(924, 650)));
        const auto after = fx.wts->placementStore().peekExact(window);
        QVERIFY(after.has_value());
        QCOMPARE(after->freeGeometryByScreen.value(QStringLiteral("DP-1")), QRect(498, 245, 924, 650));
        QVERIFY(fx.wts->peekDirty() & WindowTrackingService::DirtyWindowPlacements);

        QVERIFY(!fx.wts->resizeFreeGeometry(window, QSize(924, 650)));
        QVERIFY(!fx.wts->resizeFreeGeometry(window, QSize()));
        QVERIFY(!fx.wts->resizeFreeGeometry(QStringLiteral("app|none"), QSize(924, 650)));
        QVERIFY(!fx.wts->placementStore().peekExact(QStringLiteral("app|none")).has_value());

        // A spot whose resized rect would not touch its screen keeps its rect.
        const QString offScreen = QStringLiteral("app|off");
        PhosphorEngine::WindowPlacement off;
        off.windowId = offScreen;
        off.appId = QStringLiteral("app");
        off.screenId = QStringLiteral("DP-1");
        off.freeGeometryByScreen.insert(QStringLiteral("DP-1"), QRect(4400, 100, 60, 60));
        QVERIFY(fx.wts->placementStore().record(off));
        QVERIFY(!fx.wts->resizeFreeGeometry(offScreen, QSize(924, 650)));
        QCOMPARE(fx.wts->placementStore().peekExact(offScreen)->freeGeometryByScreen.value(QStringLiteral("DP-1")),
                 QRect(4400, 100, 60, 60));

        // A resized spot that equals a managed frame is refused (M), as
        // recordFreeGeometry refuses it.
        const QRect managed(498, 245, 924, 700);
        fx.wts->setManagedFramePredicate([&](const QString& wId, const QRect& r) {
            return wId == window && r == managed;
        });
        QVERIFY(!fx.wts->resizeFreeGeometry(window, managed.size()));
        QCOMPARE(fx.wts->placementStore().peekExact(window)->freeGeometryByScreen.value(QStringLiteral("DP-1")),
                 QRect(498, 245, 924, 650));
        fx.wts->setManagedFramePredicate({});
    }

    void steadyStateZeroAllocHotPaths()
    {
        if constexpr (kSanitizerActive) {
            QSKIP("Allocator interposition is disabled under sanitizers");
        }
#if !defined(__GLIBC__)
        QSKIP("glibc malloc interposition requires glibc");
#else
        // Explicit Qt container probe to verify malloc interposition is active.
        int qtProbeAllocs = 0;
        {
            AllocScope probe;
            QVector<int> vec;
            vec.reserve(64);
            vec.append(42);
            QString str = QString::number(vec.size() * 100000);
            qtProbeAllocs = (vec.size() > 0 && !str.isEmpty()) ? probe.count() : -1;
        }
        QVERIFY2(qtProbeAllocs > 0, "glibc malloc interposition did not intercept Qt container allocations");

        TestFixture fx;
        QStringList zones;
        Layout* layout = fx.addLayoutWithZones(QStringLiteral("Hot"), 8, &zones);
        fx.layoutRegistry->setActiveLayout(layout);

        SnapState state(QStringLiteral("DP-1"));
        state.reserve(64);
        fx.wts->setSnapState(&state);

        QStringList windows;
        windows.reserve(32);
        const QString screen = QStringLiteral("DP-1");
        for (int i = 0; i < 32; ++i) {
            const QString wId = QStringLiteral("org.example.app%1|w-%2").arg(i % 4).arg(i);
            windows.append(wId);
            fx.wts->assignWindowToZone(wId, zones[i % 7], screen, 1);
        }
        // Prime layout geometry table before measuring steady-state queries.
        (void)layout->geometryTable();

        // Steady-state single-zone reassign and queries must allocate zero heap memory.
        int steadyAllocs = -1;
        int occupiedCount = 0;
        bool anyFloating = false;
        bool anySuspended = false;
        bool anySticky = false;
        {
            AllocScope scope;
            for (int iter = 0; iter < 4; ++iter) {
                for (int i = 0; i < 32; ++i) {
                    fx.wts->assignWindowToZone(windows[i], zones[(i + iter + 1) % 7], screen, 1);
                    occupiedCount += fx.wts->occupiesZoneInView(windows[i]) ? 1 : 0;
                    anyFloating |= fx.wts->isWindowFloating(windows[i]);
                    anySuspended |= fx.wts->isSuspensionFloat(windows[i]);
                    anySticky |= fx.wts->isWindowSticky(windows[i]);
                }
            }
            steadyAllocs = scope.count();
        }
        QCOMPARE(occupiedCount, 32 * 4);
        QVERIFY(!anyFloating);
        QVERIFY(!anySuspended);
        QVERIFY(!anySticky);
        QCOMPARE(steadyAllocs, 0);

        // Pass an empty screenId to bypass LayoutRegistry rule-evaluator suppression queries.
        // Layouts up to 64 zones allocate at most for snapAllStates() and QUuid::toString().
        int findEmptyAllocs = -1;
        QString emptyZone;
        {
            AllocScope scope;
            emptyZone = fx.wts->findEmptyZoneInLayout(layout, QString(), 1);
            findEmptyAllocs = scope.count();
        }
        QCOMPARE(emptyZone, zones[7]);
        QVERIFY2(findEmptyAllocs <= 2, qPrintable(QStringLiteral("Expected <= 2 allocs, got %1").arg(findEmptyAllocs)));
#endif
    }
};

QTEST_GUILESS_MAIN(TestWindowTrackingServiceDod)
#include "test_windowtrackingservice_dod.moc"
