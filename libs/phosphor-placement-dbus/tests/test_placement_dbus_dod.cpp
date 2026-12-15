// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorPlacementDBus/CompositorBridgeAdaptor.h>
#include <PhosphorPlacementDBus/ControlAdaptor.h>
#include <PhosphorPlacementDBus/DBusHelpers.h>
#include <PhosphorPlacementDBus/DBusVariantUtils.h>
#include <PhosphorPlacementDBus/OverlayAdaptor.h>
#include <PhosphorPlacementDBus/PlacementDBusHost.h>
#include <PhosphorPlacementDBus/WindowTrackingAdaptor.h>

#include "../src/procpid_p.h"

#include <PhosphorEngineRuntime/ControlService.h>
#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/WindowTracker.h>
#include <PhosphorLayer/ILayerShellTransport.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorProtocol/ServiceConstants.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/ZoneDetector.h>

#include <QByteArray>
#include <QDBusContext>
#include <QDBusVariant>
#include <QObject>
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
#include <string>
#include <string_view>
#include <utility>

#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__) || defined(__SANITIZE_LEAK__)                        \
    || defined(__SANITIZE_UNDEFINED__)
#define PLACEMENTDBUS_DOD_HAS_SANITIZER 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer) || __has_feature(memory_sanitizer)             \
    || __has_feature(leak_sanitizer) || __has_feature(undefined_behavior_sanitizer)
#define PLACEMENTDBUS_DOD_HAS_SANITIZER 1
#else
#define PLACEMENTDBUS_DOD_HAS_SANITIZER 0
#endif
#else
#define PLACEMENTDBUS_DOD_HAS_SANITIZER 0
#endif

#if !PLACEMENTDBUS_DOD_HAS_SANITIZER && defined(__GLIBC__)
namespace {

// Thread-local counters keep background QtDBus and QTest watchdog threads out
// of AllocScope counts.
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
void* __libc_malloc(std::size_t size);
void* __libc_calloc(std::size_t nmemb, std::size_t size);
void* __libc_realloc(void* ptr, std::size_t size);
void* __libc_memalign(std::size_t alignment, std::size_t size);
void __libc_free(void* ptr);

__attribute__((visibility("default"))) void* malloc(std::size_t size) noexcept
{
    if (t_countAllocs) {
        ++t_mallocCalls;
        t_allocBytes += size;
    }
    return __libc_malloc(size);
}

__attribute__((visibility("default"))) void* calloc(std::size_t nmemb, std::size_t size) noexcept
{
    if (t_countAllocs) {
        ++t_mallocCalls;
        t_allocBytes += nmemb * size;
    }
    return __libc_calloc(nmemb, size);
}

__attribute__((visibility("default"))) void* realloc(void* ptr, std::size_t size) noexcept
{
    if (t_countAllocs) {
        ++t_mallocCalls;
        t_allocBytes += size;
    }
    return __libc_realloc(ptr, size);
}

__attribute__((visibility("default"))) int posix_memalign(void** memptr, std::size_t alignment,
                                                          std::size_t size) noexcept
{
    if (alignment < sizeof(void*) || (alignment & (alignment - 1)) != 0) {
        return EINVAL;
    }
    if (t_countAllocs) {
        ++t_mallocCalls;
        t_allocBytes += size;
    }
    void* ptr = __libc_memalign(alignment, size);
    if (!ptr && size != 0) {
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
#endif // !PLACEMENTDBUS_DOD_HAS_SANITIZER && defined(__GLIBC__)

using namespace PhosphorPlacementDBus;

namespace {

class DodBusHost : public QObject, protected QDBusContext
{
    Q_OBJECT

public:
    explicit DodBusHost(QObject* parent = nullptr)
        : QObject(parent)
    {
    }
};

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

QVariantMap makePlainSettingsMap()
{
    QVariantList triggers;
    triggers.reserve(4);
    for (int i = 0; i < 4; ++i) {
        QVariantMap trigger;
        trigger.insert(QStringLiteral("modifier"), i + 1);
        trigger.insert(QStringLiteral("mouseButton"), 0);
        trigger.insert(QStringLiteral("enabled"), true);
        triggers.append(trigger);
    }

    QVariantMap nested;
    nested.insert(QStringLiteral("innerGap"), 8);
    nested.insert(QStringLiteral("outerGap"), 12);
    nested.insert(QStringLiteral("smartGaps"), true);

    QVariantMap map;
    map.insert(QStringLiteral("zoneSpanEnabled"), true);
    map.insert(QStringLiteral("zonePadding"), 8);
    map.insert(QStringLiteral("opacity"), 0.85);
    map.insert(QStringLiteral("defaultLayoutId"), QStringLiteral("{11111111-2222-3333-4444-555555555555}"));
    map.insert(QStringLiteral("excludedApps"),
               QStringList{QStringLiteral("org.example.one"), QStringLiteral("org.example.two")});
    map.insert(QStringLiteral("dragActivationTriggers"), triggers);
    map.insert(QStringLiteral("tilingDefaults"), nested);
    return map;
}

} // namespace

class PlacementDBusDodTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        PhosphorPaths::setAppDirectoryName(QStringLiteral("test-placement-dbus-dod"));
    }

    void variantUtilsLazyUnwrapBehavior()
    {
        // Plain containers pass through unchanged with identical contents.
        const QVariantMap plainMap = makePlainSettingsMap();
        const QVariant plainOut = DBusVariantUtils::convertDbusArgument(QVariant(plainMap));
        QCOMPARE(plainOut.toMap(), plainMap);

        const QVariantList plainList{1, 2, QStringLiteral("three")};
        QCOMPARE(DBusVariantUtils::convertDbusArgument(QVariant(plainList)).toList(), plainList);

        // Invalid and scalar variants pass through unchanged.
        QVERIFY(!DBusVariantUtils::convertDbusArgument(QVariant()).isValid());
        QCOMPARE(DBusVariantUtils::convertDbusArgument(QVariant(7)).toInt(), 7);
        QCOMPARE(DBusVariantUtils::convertDbusArgument(QVariant(QStringLiteral("ok"))).toString(),
                 QStringLiteral("ok"));

        // Nested QDBusVariant inside a list inside a map unwraps recursively while
        // preserving untouched sibling subtrees.
        QVariantMap mixed = plainMap;
        QVariantList wrappedTriggers = mixed.value(QStringLiteral("dragActivationTriggers")).toList();
        QVariantMap wrappedEntry = wrappedTriggers.at(2).toMap();
        wrappedEntry.insert(QStringLiteral("modifier"), QVariant::fromValue(QDBusVariant(99)));
        wrappedTriggers[2] = wrappedEntry;
        mixed.insert(QStringLiteral("dragActivationTriggers"), wrappedTriggers);
        mixed.insert(QStringLiteral("topWrapped"), QVariant::fromValue(QDBusVariant(QStringLiteral("hello"))));

        const QVariantMap unwrapped = DBusVariantUtils::convertDbusArgument(QVariant(mixed)).toMap();
        QCOMPARE(unwrapped.value(QStringLiteral("topWrapped")).toString(), QStringLiteral("hello"));
        const QVariantList outTriggers = unwrapped.value(QStringLiteral("dragActivationTriggers")).toList();
        QCOMPARE(outTriggers.size(), 4);
        QCOMPARE(outTriggers.at(2).toMap().value(QStringLiteral("modifier")).toInt(), 99);
        QCOMPARE(outTriggers.at(0).toMap().value(QStringLiteral("modifier")).toInt(), 1);
        QCOMPARE(unwrapped.value(QStringLiteral("tilingDefaults")).toMap(),
                 plainMap.value(QStringLiteral("tilingDefaults")).toMap());
    }

    void parseParentPidFromStatusEdgeCases()
    {
        using detail::parseParentPidFromStatus;

        const std::string_view normal =
            "Name:\tkwin_wayland\n"
            "Umask:\t0022\n"
            "State:\tS (sleeping)\n"
            "Tgid:\t4321\n"
            "Ngid:\t0\n"
            "Pid:\t4321\n"
            "PPid:\t1234\n"
            "TracerPid:\t0\n";
        QCOMPARE(parseParentPidFromStatus(normal), 1234u);

        // Trailing spaces, CRLF, and EOF without newline.
        QCOMPARE(parseParentPidFromStatus("PPid:  9876  \r\n"), 9876u);
        QCOMPARE(parseParentPidFromStatus("Pid:\t1\nPPid:\t42"), 42u);

        // Malformed, missing, signed, prefix lookalike, and overflowing values.
        QCOMPARE(parseParentPidFromStatus(""), 0u);
        QCOMPARE(parseParentPidFromStatus("Name:\tfoo\nPid:\t1\n"), 0u);
        QCOMPARE(parseParentPidFromStatus("MyPPid:\t123\n"), 0u);
        QCOMPARE(parseParentPidFromStatus("PPid:\t\n"), 0u);
        QCOMPARE(parseParentPidFromStatus("PPid:\t-5\n"), 0u);
        QCOMPARE(parseParentPidFromStatus("PPid:\t+5\n"), 0u);
        QCOMPARE(parseParentPidFromStatus("PPid:\t12abc\n"), 0u);
        QCOMPARE(parseParentPidFromStatus("PPid:\t99999999999999999999\n"), 0u);
    }

    void controlAdaptorReentrantDetachInQuitHandler()
    {
        DodBusHost host;
        PhosphorEngineRuntime::ControlService service(nullptr, nullptr, nullptr, nullptr, &host);
        auto* control = new ControlAdaptor(&service, &host);

        // Capture a heap-owned std::string inside the handler, call detach()
        // which clears m_quitHandler, then read the capture. Under ASan this
        // fails immediately if quit() invokes m_quitHandler without copying it.
        std::string payload(128, 'q');
        std::string observed;
        control->setQuitHandler([control, payload, &observed]() {
            control->detach();
            observed = payload;
        });

        control->quit();
        QCOMPARE(observed.size(), std::size_t{128});
    }

    void zeroSteadyStateAllocations()
    {
#if PLACEMENTDBUS_DOD_HAS_SANITIZER || !defined(__GLIBC__)
        QSKIP("Custom allocator interposition requires glibc without active sanitizers");
#else
        // Positive cross-DSO probes verify allocator interposition.
        // QObject allocates QObjectPrivate via operator new inside libQt6Core.so.
        // QByteArray::reserve allocates via malloc inside libQt6Core.so.
        {
            AllocSnapshot snap;
            {
                AllocScope probe;
                QObject obj;
                QByteArray bytes;
                bytes.reserve(256);
                bytes.append('x');
                snap = probe.snapshot();
            }
            QVERIFY2(snap.newCalls > 0, "Cross-DSO operator new interposition did not trigger");
            QVERIFY2(snap.mallocCalls > 0, "Cross-DSO malloc interposition did not trigger");
        }

        // 1. Plain QVariantMap, QVariantList, and scalar QVariants allocate 0 times.
        {
            const QVariant plainMap = makePlainSettingsMap();
            const QVariant plainList = QVariantList{1, 2, 3, QStringLiteral("act-main")};
            const QVariant vInt(42);
            const QVariant vBool(true);
            const QVariant vDouble(0.75);
            const QVariant vString(QStringLiteral("DP-1"));
            const QVariant vStrings(QStringList{QStringLiteral("a"), QStringLiteral("b")});
            const QVariant vBytes(QByteArrayLiteral("payload"));
            const QVariant vInvalid;

            // Warm up any one-time QMetaType IDs before counting.
            QVERIFY(DBusVariantUtils::convertDbusArgument(plainMap).isValid());

            int validHits = 0;
            AllocSnapshot snap;
            {
                AllocScope scope;
                for (int i = 0; i < 1000; ++i) {
                    validHits += DBusVariantUtils::convertDbusArgument(plainMap).isValid() ? 1 : 0;
                    validHits += DBusVariantUtils::convertDbusArgument(plainList).isValid() ? 1 : 0;
                    validHits += DBusVariantUtils::convertDbusArgument(vInt).isValid() ? 1 : 0;
                    validHits += DBusVariantUtils::convertDbusArgument(vBool).isValid() ? 1 : 0;
                    validHits += DBusVariantUtils::convertDbusArgument(vDouble).isValid() ? 1 : 0;
                    validHits += DBusVariantUtils::convertDbusArgument(vString).isValid() ? 1 : 0;
                    validHits += DBusVariantUtils::convertDbusArgument(vStrings).isValid() ? 1 : 0;
                    validHits += DBusVariantUtils::convertDbusArgument(vBytes).isValid() ? 1 : 0;
                    validHits += DBusVariantUtils::convertDbusArgument(vInvalid).isValid() ? 0 : 1;
                }
                snap = scope.snapshot();
            }
            QCOMPARE(validHits, 9000);
            QCOMPARE(snap.totalAllocs(), std::uint64_t{0});
        }

        // 2. WindowTrackingAdaptor::setWindowMetadata with plain extended map allocates 0 times.
        {
            QTemporaryDir tmpDir;
            QVERIFY(tmpDir.isValid());
            DodBusHost host;
            PhosphorZones::ZoneDetector detector(&host);
            PhosphorRules::RuleStore ruleStore(tmpDir.filePath(QStringLiteral("rules.json")), &host);
            PhosphorZones::LayoutRegistry layouts(&ruleStore, QStringLiteral("dod-layouts"), &host);
            PhosphorEngineRuntime::Settings settings(&host);
            PhosphorEngineRuntime::WindowTracker tracker(&layouts, &detector, nullptr, &settings, nullptr, nullptr,
                                                         &host);
            auto* adaptor = new WindowTrackingAdaptor(&tracker, &host);

            namespace Key = PhosphorProtocol::Service::WindowMetadataKey;
            QVariantMap extended;
            extended.insert(QString(Key::VirtualDesktops), QVariantList{1, 2, 3});
            extended.insert(QString(Key::Activities), QVariantList{QStringLiteral("act-main")});
            extended.insert(QStringLiteral("skipTaskbar"), false);

            const QString instanceId = QStringLiteral("win-1");
            const QString appId = QStringLiteral("org.example.editor");
            const QString desktopFile = QStringLiteral("org.example.editor.desktop");
            const QString title = QStringLiteral("Document.txt");
            const QString role = QStringLiteral("main");
            const QString activity = QStringLiteral("act-main");

            // Warm static key QStrings once.
            adaptor->setWindowMetadata(instanceId, appId, desktopFile, title, role, 1234, 1, activity, 0, extended);

            AllocSnapshot snap;
            {
                AllocScope scope;
                for (int i = 0; i < 1000; ++i) {
                    adaptor->setWindowMetadata(instanceId, appId, desktopFile, title, role, 1234, 1, activity, 0,
                                               extended);
                }
                snap = scope.snapshot();
            }
            QCOMPARE(snap.totalAllocs(), std::uint64_t{0});
        }

        // 3. Generic QDBusContext host fallback, wrapper check, and PPid parser allocate 0 times.
        {
            DodBusHost host;
            for (int i = 0; i < 14; ++i) {
                new QObject(&host);
            }
            auto* bridge = new CompositorBridgeAdaptor(&host);
            bridge->setInProcessCompositor(QStringLiteral("dod-comp"), QStringLiteral("1"), {});
            const QString caller = QStringLiteral(":1.99");
            const QString wrapped = QStringLiteral(".kwin_wayland_wrapper-wrapped");
            const std::string_view statusText =
                "Name:\tkwin_wayland\nState:\tS (sleeping)\nTgid:\t4321\nPid:\t4321\nPPid:\t1234\nTracerPid:\t0\n";

            int checksPassed = 0;
            AllocSnapshot snap;
            {
                AllocScope scope;
                for (int i = 0; i < 5000; ++i) {
                    checksPassed +=
                        DbusHelpers::admitCompositorReport(bridge, QLatin1StringView("reportModifierState")) ? 1 : 0;
                    checksPassed += (DbusHelpers::busContext(bridge) == nullptr) ? 1 : 0;
                    checksPassed +=
                        (!DbusHelpers::busCallerOf(bridge, QLatin1StringView("reportModifierState")).has_value()) ? 1
                                                                                                                  : 0;
                    checksPassed += (!DbusHelpers::isBridgeCaller(bridge, caller)) ? 1 : 0;
                    checksPassed += OverlayAdaptor::isKwinWaylandWrapper(wrapped) ? 1 : 0;
                    checksPassed += (detail::parseParentPidFromStatus(statusText) == 1234u) ? 1 : 0;
                }
                snap = scope.snapshot();
            }
            QCOMPARE(checksPassed, 30000);
            QCOMPARE(snap.totalAllocs(), std::uint64_t{0});
        }

        // 4. Real PlacementDBusHost O(1) fast path allocates 0 times.
        {
            PhosphorEngineRuntime::EngineRuntime::Platform platform;
            platform.layerShell = std::make_unique<StubLayerShellTransport>();
            platform.useGeometrySensors = false;
            PhosphorEngineRuntime::EngineRuntime runtime(std::move(platform));
            QVERIFY(runtime.init());

            HostOptions options;
            options.mode = HostMode::InProcessCompositor;
            options.inProcessCompositorName = QStringLiteral("dod-comp");
            options.inProcessCompositorVersion = QStringLiteral("1");
            PlacementDBusHost host(&runtime, std::move(options));
            QVERIFY(host.windowTrackingAdaptor() != nullptr);

            const QString caller = QStringLiteral(":1.99");
            int checksPassed = 0;
            AllocSnapshot snap;
            {
                AllocScope scope;
                for (int i = 0; i < 5000; ++i) {
                    checksPassed += DbusHelpers::admitCompositorReport(host.windowTrackingAdaptor(),
                                                                       QLatin1StringView("setFrameGeometry"))
                        ? 1
                        : 0;
                    checksPassed += (DbusHelpers::busContext(host.windowTrackingAdaptor()) == nullptr) ? 1 : 0;
                    checksPassed += (!DbusHelpers::isBridgeCaller(host.windowTrackingAdaptor(), caller)) ? 1 : 0;
                }
                snap = scope.snapshot();
            }
            QCOMPARE(checksPassed, 15000);
            QCOMPARE(snap.totalAllocs(), std::uint64_t{0});
            host.detach();
        }
#endif
    }
};

QTEST_MAIN(PlacementDBusDodTest)
#include "test_placement_dbus_dod.moc"
