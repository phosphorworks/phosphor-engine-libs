// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRules/PhosphorEngineRules.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorRules/RuleSet.h>

#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTest>
#include <QUuid>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <new>
#include <tuple>

#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
#define ENGINERULES_DOD_HAS_SANITIZER 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer) || __has_feature(memory_sanitizer)             \
    || __has_feature(leak_sanitizer)
#define ENGINERULES_DOD_HAS_SANITIZER 1
#else
#define ENGINERULES_DOD_HAS_SANITIZER 0
#endif
#else
#define ENGINERULES_DOD_HAS_SANITIZER 0
#endif

#if !defined(Q_MOC_RUN) && !ENGINERULES_DOD_HAS_SANITIZER
#include <dlfcn.h>

namespace {

thread_local bool t_countAllocs = false;
thread_local uint64_t t_newCount = 0;
thread_local uint64_t t_mallocCount = 0;
thread_local uint64_t t_allocBytes = 0;

struct AllocScope
{
    uint64_t newCount = 0;
    uint64_t mallocCount = 0;
    uint64_t totalCount = 0;
    uint64_t bytes = 0;

    AllocScope()
    {
        t_newCount = 0;
        t_mallocCount = 0;
        t_allocBytes = 0;
        t_countAllocs = true;
    }

    ~AllocScope()
    {
        t_countAllocs = false;
    }

    void finish()
    {
        t_countAllocs = false;
        newCount = t_newCount;
        mallocCount = t_mallocCount;
        totalCount = t_newCount + t_mallocCount;
        bytes = t_allocBytes;
    }
};

using MallocFn = void* (*)(std::size_t);
using CallocFn = void* (*)(std::size_t, std::size_t);
using ReallocFn = void* (*)(void*, std::size_t);
using PosixMemalignFn = int (*)(void**, std::size_t, std::size_t);
using FreeFn = void (*)(void*);

MallocFn g_realMalloc = nullptr;
CallocFn g_realCalloc = nullptr;
ReallocFn g_realRealloc = nullptr;
PosixMemalignFn g_realPosixMemalign = nullptr;
FreeFn g_realFree = nullptr;
std::atomic<int> g_initState{0};
thread_local bool t_resolving = false;

alignas(std::max_align_t) unsigned char g_bootstrapBuf[65536];
std::atomic<std::size_t> g_bootstrapOff{0};

void* bootstrapAllocAligned(std::size_t bytes, std::size_t alignment) noexcept
{
    if (bytes == 0) {
        bytes = 1;
    }
    if (alignment < alignof(std::max_align_t)) {
        alignment = alignof(std::max_align_t);
    }
    if (bytes > sizeof(g_bootstrapBuf)) {
        return nullptr;
    }
    const auto base = reinterpret_cast<std::uintptr_t>(g_bootstrapBuf);
    std::size_t off = g_bootstrapOff.load(std::memory_order_relaxed);
    for (;;) {
        const std::size_t rem = static_cast<std::size_t>((base + off) % alignment);
        const std::size_t pad = rem == 0 ? 0 : (alignment - rem);
        if (pad > sizeof(g_bootstrapBuf) - off) {
            return nullptr;
        }
        const std::size_t alignedOff = off + pad;
        if (alignedOff > sizeof(g_bootstrapBuf) - bytes) {
            return nullptr;
        }
        if (g_bootstrapOff.compare_exchange_weak(off, alignedOff + bytes, std::memory_order_relaxed)) {
            return g_bootstrapBuf + alignedOff;
        }
    }
}

void* bootstrapAlloc(std::size_t bytes) noexcept
{
    return bootstrapAllocAligned(bytes, alignof(std::max_align_t));
}

bool isBootstrapPtr(const void* ptr) noexcept
{
    const auto p = reinterpret_cast<std::uintptr_t>(ptr);
    const auto lo = reinterpret_cast<std::uintptr_t>(g_bootstrapBuf);
    return p >= lo && p < lo + sizeof(g_bootstrapBuf);
}

void ensureRealAllocators() noexcept
{
    if (g_initState.load(std::memory_order_acquire) == 2) {
        return;
    }
    int expected = 0;
    if (g_initState.compare_exchange_strong(expected, 1, std::memory_order_acq_rel)) {
        t_resolving = true;
        g_realMalloc = reinterpret_cast<MallocFn>(dlsym(RTLD_NEXT, "malloc"));
        g_realCalloc = reinterpret_cast<CallocFn>(dlsym(RTLD_NEXT, "calloc"));
        g_realRealloc = reinterpret_cast<ReallocFn>(dlsym(RTLD_NEXT, "realloc"));
        g_realPosixMemalign = reinterpret_cast<PosixMemalignFn>(dlsym(RTLD_NEXT, "posix_memalign"));
        g_realFree = reinterpret_cast<FreeFn>(dlsym(RTLD_NEXT, "free"));
        t_resolving = false;
        if (!g_realMalloc || !g_realCalloc || !g_realRealloc || !g_realPosixMemalign || !g_realFree) {
            std::abort();
        }
        g_initState.store(2, std::memory_order_release);
    } else {
        while (g_initState.load(std::memory_order_acquire) != 2) { }
    }
}

__attribute__((constructor(101))) void preResolveAllocators() noexcept
{
    ensureRealAllocators();
}

bool verifyCrossDsoAllocBaseline()
{
    AllocScope baseline;
    // QObject constructs QObjectPrivate via operator new inside libQt6Core.so,
    // exercising cross-DSO operator new interposition alongside Qt malloc.
    QObject dsoObjectProbe;
    QStringList qtProbe;
    qtProbe.reserve(16);
    qtProbe.push_back(QString::number(dsoObjectProbe.children().size() + 42));
    baseline.finish();
    if (qtProbe.size() != 1) {
        QTest::qFail("Cross-DSO allocation probe did not execute expected setup", __FILE__, __LINE__);
        return false;
    }
    if (baseline.newCount == 0) {
        QTest::qFail("Cross-DSO allocation counter did not observe operator new", __FILE__, __LINE__);
        return false;
    }
    if (baseline.mallocCount == 0) {
        QTest::qFail("Cross-DSO allocation counter did not observe malloc", __FILE__, __LINE__);
        return false;
    }
    return true;
}

} // namespace

extern "C" {

__attribute__((visibility("default"))) void* malloc(std::size_t size) noexcept
{
    if (g_initState.load(std::memory_order_acquire) != 2) {
        if (t_resolving) {
            return bootstrapAlloc(size);
        }
        ensureRealAllocators();
    }
    if (t_countAllocs) {
        ++t_mallocCount;
        t_allocBytes += size;
    }
    return g_realMalloc(size);
}

__attribute__((visibility("default"))) void* calloc(std::size_t nmemb, std::size_t size) noexcept
{
    if (g_initState.load(std::memory_order_acquire) != 2) {
        if (t_resolving) {
            if (nmemb != 0 && size > sizeof(g_bootstrapBuf) / nmemb) {
                return nullptr;
            }
            const std::size_t total = nmemb * size;
            void* p = bootstrapAlloc(total);
            if (p && total > 0) {
                std::memset(p, 0, total);
            }
            return p;
        }
        ensureRealAllocators();
    }
    if (t_countAllocs) {
        ++t_mallocCount;
        t_allocBytes += nmemb * size;
    }
    return g_realCalloc(nmemb, size);
}

__attribute__((visibility("default"))) void* realloc(void* ptr, std::size_t size) noexcept
{
    if (g_initState.load(std::memory_order_acquire) != 2) {
        if (t_resolving) {
            if (size == 0) {
                return nullptr;
            }
            void* fresh = bootstrapAlloc(size);
            if (fresh && ptr && isBootstrapPtr(ptr)) {
                const auto avail = static_cast<std::size_t>(static_cast<const unsigned char*>(fresh)
                                                            - static_cast<const unsigned char*>(ptr));
                std::memmove(fresh, ptr, size < avail ? size : avail);
            }
            return fresh;
        }
        ensureRealAllocators();
    }
    if (isBootstrapPtr(ptr)) {
        if (size == 0) {
            return nullptr;
        }
        if (t_countAllocs) {
            ++t_mallocCount;
            t_allocBytes += size;
        }
        void* fresh = g_realMalloc(size);
        if (fresh) {
            const auto avail = static_cast<std::size_t>((g_bootstrapBuf + sizeof(g_bootstrapBuf))
                                                        - static_cast<const unsigned char*>(ptr));
            std::memcpy(fresh, ptr, size < avail ? size : avail);
        }
        return fresh;
    }
    if (t_countAllocs && (size > 0 || ptr == nullptr)) {
        ++t_mallocCount;
        t_allocBytes += size;
    }
    return g_realRealloc(ptr, size);
}

__attribute__((visibility("default"))) int posix_memalign(void** memptr, std::size_t alignment,
                                                          std::size_t size) noexcept
{
    if (g_initState.load(std::memory_order_acquire) != 2) {
        if (t_resolving) {
            void* p = bootstrapAllocAligned(size, alignment);
            if (!p) {
                return 12;
            }
            *memptr = p;
            return 0;
        }
        ensureRealAllocators();
    }
    if (t_countAllocs) {
        ++t_mallocCount;
        t_allocBytes += size;
    }
    const bool prevCounting = t_countAllocs;
    t_countAllocs = false;
    const int rc = g_realPosixMemalign(memptr, alignment, size);
    t_countAllocs = prevCounting;
    return rc;
}

__attribute__((visibility("default"))) void free(void* ptr) noexcept
{
    if (!ptr || isBootstrapPtr(ptr)) {
        return;
    }
    if (g_initState.load(std::memory_order_acquire) != 2) {
        if (t_resolving) {
            return;
        }
        ensureRealAllocators();
    }
    g_realFree(ptr);
}

} // extern "C"

__attribute__((visibility("default"))) void* operator new(std::size_t size)
{
    if (g_initState.load(std::memory_order_acquire) != 2) {
        if (t_resolving) {
            void* p = bootstrapAlloc(size);
            if (!p) {
                std::abort();
            }
            return p;
        }
        ensureRealAllocators();
    }
    if (t_countAllocs) {
        ++t_newCount;
        t_allocBytes += size;
    }
    void* ptr = g_realMalloc(size == 0 ? 1 : size);
    if (!ptr) {
        std::abort();
    }
    return ptr;
}

__attribute__((visibility("default"))) void* operator new[](std::size_t size)
{
    return ::operator new(size);
}

__attribute__((visibility("default"))) void* operator new(std::size_t size, const std::nothrow_t&) noexcept
{
    if (g_initState.load(std::memory_order_acquire) != 2) {
        if (t_resolving) {
            return bootstrapAlloc(size);
        }
        ensureRealAllocators();
    }
    if (t_countAllocs) {
        ++t_newCount;
        t_allocBytes += size;
    }
    return g_realMalloc(size == 0 ? 1 : size);
}

__attribute__((visibility("default"))) void* operator new[](std::size_t size, const std::nothrow_t&) noexcept
{
    return ::operator new(size, std::nothrow);
}

__attribute__((visibility("default"))) void* operator new(std::size_t size, std::align_val_t alignment)
{
    const std::size_t align = std::max(static_cast<std::size_t>(alignment), sizeof(void*));
    if (g_initState.load(std::memory_order_acquire) != 2) {
        if (t_resolving) {
            void* p = bootstrapAllocAligned(size, align);
            if (!p) {
                std::abort();
            }
            return p;
        }
        ensureRealAllocators();
    }
    if (t_countAllocs) {
        ++t_newCount;
        t_allocBytes += size;
    }
    void* ptr = nullptr;
    const bool prevCounting = t_countAllocs;
    t_countAllocs = false;
    const int rc = g_realPosixMemalign(&ptr, align, size == 0 ? 1 : size);
    t_countAllocs = prevCounting;
    if (rc != 0) {
        std::abort();
    }
    return ptr;
}

__attribute__((visibility("default"))) void* operator new[](std::size_t size, std::align_val_t alignment)
{
    return ::operator new(size, alignment);
}

__attribute__((visibility("default"))) void* operator new(std::size_t size, std::align_val_t alignment,
                                                          const std::nothrow_t&) noexcept
{
    const std::size_t align = std::max(static_cast<std::size_t>(alignment), sizeof(void*));
    if (g_initState.load(std::memory_order_acquire) != 2) {
        if (t_resolving) {
            return bootstrapAllocAligned(size, align);
        }
        ensureRealAllocators();
    }
    if (t_countAllocs) {
        ++t_newCount;
        t_allocBytes += size;
    }
    void* ptr = nullptr;
    const bool prevCounting = t_countAllocs;
    t_countAllocs = false;
    const int rc = g_realPosixMemalign(&ptr, align, size == 0 ? 1 : size);
    t_countAllocs = prevCounting;
    if (rc != 0) {
        return nullptr;
    }
    return ptr;
}

__attribute__((visibility("default"))) void* operator new[](std::size_t size, std::align_val_t alignment,
                                                            const std::nothrow_t&) noexcept
{
    return ::operator new(size, alignment, std::nothrow);
}

__attribute__((visibility("default"))) void operator delete(void* ptr) noexcept
{
    if (!ptr || isBootstrapPtr(ptr)) {
        return;
    }
    if (g_initState.load(std::memory_order_acquire) != 2) {
        if (t_resolving) {
            return;
        }
        ensureRealAllocators();
    }
    g_realFree(ptr);
}

__attribute__((visibility("default"))) void operator delete[](void* ptr) noexcept
{
    ::operator delete(ptr);
}

__attribute__((visibility("default"))) void operator delete(void* ptr, std::size_t) noexcept
{
    ::operator delete(ptr);
}

__attribute__((visibility("default"))) void operator delete[](void* ptr, std::size_t) noexcept
{
    ::operator delete(ptr);
}

__attribute__((visibility("default"))) void operator delete(void* ptr, std::align_val_t) noexcept
{
    ::operator delete(ptr);
}

__attribute__((visibility("default"))) void operator delete[](void* ptr, std::align_val_t) noexcept
{
    ::operator delete(ptr);
}

__attribute__((visibility("default"))) void operator delete(void* ptr, std::size_t, std::align_val_t) noexcept
{
    ::operator delete(ptr);
}

__attribute__((visibility("default"))) void operator delete[](void* ptr, std::size_t, std::align_val_t) noexcept
{
    ::operator delete(ptr);
}
#endif

using namespace PhosphorEngineRules;
using namespace PhosphorRules;

#if !ENGINERULES_DOD_HAS_SANITIZER
namespace {

QList<Rule> makeSampleRules()
{
    QList<Rule> rules;
    rules.reserve(12);
    rules.append(ContextRuleBridge::makeAssignmentRule(QStringLiteral("DP-1"), QStringLiteral("DP-1"), 0, QString(),
                                                       QStringLiteral("snapping"), QStringLiteral("layout-a"),
                                                       QString(), 300, QString()));
    rules.append(ContextRuleBridge::makeAssignmentRule(QStringLiteral("DP-1 · Desktop 1"), QStringLiteral("DP-1"), 1,
                                                       QString(), QStringLiteral("autotile"), QString(),
                                                       QStringLiteral("bsp"), 310, QString()));
    rules.append(ContextRuleBridge::makeAssignmentRule(
        QStringLiteral("DP-2 · Desktop 3 · Activity"), QStringLiteral("DP-2"), 3, QStringLiteral("act-work"),
        QStringLiteral("snapping"), QStringLiteral("layout-b"), QString(), 320, QString()));
    rules.append(ContextRuleBridge::makeDisableRule(QStringLiteral("Autotile off · DP-1 · Desktop 2"),
                                                    QStringLiteral("DP-1"), 2, QString(), QStringLiteral("autotile"),
                                                    330));
    Rule windowRule;
    windowRule.id = QUuid::createUuid();
    windowRule.name = QStringLiteral("window-float");
    windowRule.enabled = true;
    windowRule.priority = 100;
    windowRule.match = MatchExpression::makeAll({
        MatchExpression::makeLeaf(Field::AppId, Operator::AppIdMatches, QStringLiteral("org.example.app")),
        MatchExpression::makeLeaf(Field::VirtualDesktop, Operator::Equals, 2),
    });
    RuleAction floatAction;
    floatAction.type = QString(ActionType::Float);
    windowRule.actions.append(floatAction);
    rules.append(windowRule);
    return rules;
}

} // namespace
#endif

class EngineRulesDodTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        registerAllActions(ActionRegistry::instance());
        registerPlacementFields(FieldRegistry::instance());
    }

    void ruleIdsAllocs()
    {
#if ENGINERULES_DOD_HAS_SANITIZER
        QSKIP("Allocation counter disabled under sanitizer");
#else
        if (!verifyCrossDsoAllocBaseline()) {
            return;
        }
        const QString screen = QStringLiteral("DP-1");
        const QString activity = QStringLiteral("act-work");
        const QString mode = QStringLiteral("autotile");
        (void)ContextRuleBridge::assignmentRuleIdFor(screen, 1, activity);

        // Compare directly against Qt's bare QUuid::createUuidV5(ns, QByteArrayView)
        // so we prove zero allocations outside Qt's internal SHA-1 hasher.
        const QByteArray sampleSeed("10:assignment4:DP-11:28:act-work");
        AllocScope qtBaseline;
        uint64_t qtAcc = 0;
        for (int i = 0; i < 2000; ++i) {
            qtAcc += static_cast<uint64_t>(
                QUuid::createUuidV5(ContextRuleBridge::detail::namespaceUuid(), QByteArrayView(sampleSeed)).data1);
        }
        qtBaseline.finish();
        QVERIFY(qtAcc != 0);

        uint64_t acc = 0;
        AllocScope scope;
        for (int i = 0; i < 1000; ++i) {
            acc += static_cast<uint64_t>(ContextRuleBridge::assignmentRuleIdFor(screen, 2, activity).data1);
            acc += static_cast<uint64_t>(ContextRuleBridge::disableRuleIdFor(screen, 2, QString(), mode).data1);
        }
        scope.finish();
        QVERIFY(acc != 0);
        qInfo("DOD ruleIds (2000): new=%llu malloc=%llu bytes=%llu (Qt createUuidV5 floor: total=%llu)",
              static_cast<unsigned long long>(scope.newCount), static_cast<unsigned long long>(scope.mallocCount),
              static_cast<unsigned long long>(scope.bytes), static_cast<unsigned long long>(qtBaseline.totalCount));
        QCOMPARE(scope.totalCount, qtBaseline.totalCount);
#endif
    }

    void classifyAndDisableModeAllocs()
    {
#if ENGINERULES_DOD_HAS_SANITIZER
        QSKIP("Allocation counter disabled under sanitizer");
#else
        if (!verifyCrossDsoAllocBaseline()) {
            return;
        }
        const QList<Rule> rules = makeSampleRules();

        uint64_t axisAcc = 0;
        AllocScope axisScope;
        for (int i = 0; i < 1000; ++i) {
            for (const Rule& rule : rules) {
                axisAcc += static_cast<uint64_t>(ContextRuleBridge::contextAxisFor(rule.match));
            }
        }
        axisScope.finish();
        QVERIFY(axisAcc != 0);
        qInfo("DOD contextAxisFor (5000): new=%llu malloc=%llu bytes=%llu",
              static_cast<unsigned long long>(axisScope.newCount),
              static_cast<unsigned long long>(axisScope.mallocCount), static_cast<unsigned long long>(axisScope.bytes));
        QCOMPARE(axisScope.totalCount, uint64_t(0));

        // Non-disable rules allocate zero. The single disable rule materializes 1 QString via QJsonValue::toString().
        uint64_t modeAcc = 0;
        AllocScope modeScope;
        for (int i = 0; i < 1000; ++i) {
            for (const Rule& rule : rules) {
                if (const auto m = ContextRuleBridge::disableRuleMode(rule)) {
                    modeAcc += static_cast<uint64_t>(m->size());
                }
            }
        }
        modeScope.finish();
        QVERIFY(modeAcc != 0);
        qInfo("DOD disableRuleMode (5000): new=%llu malloc=%llu bytes=%llu",
              static_cast<unsigned long long>(modeScope.newCount),
              static_cast<unsigned long long>(modeScope.mallocCount), static_cast<unsigned long long>(modeScope.bytes));
        QCOMPARE(modeScope.totalCount, uint64_t(1000));
#endif
    }

    void remapNoopAllocs()
    {
#if ENGINERULES_DOD_HAS_SANITIZER
        QSKIP("Allocation counter disabled under sanitizer");
#else
        if (!verifyCrossDsoAllocBaseline()) {
            return;
        }
        const QList<Rule> rules = makeSampleRules();
        ContextRuleBridge::ContextRemap noopRemap;
        noopRemap.desktop = [](int d) {
            return d;
        };
        uint64_t changes = 0;
        AllocScope scope;
        for (int i = 0; i < 500; ++i) {
            if (ContextRuleBridge::remapContextRules(rules, noopRemap).has_value()) {
                ++changes;
            }
        }
        scope.finish();
        QCOMPARE(changes, uint64_t(0));
        qInfo("DOD remapNoop (500): new=%llu malloc=%llu bytes=%llu", static_cast<unsigned long long>(scope.newCount),
              static_cast<unsigned long long>(scope.mallocCount), static_cast<unsigned long long>(scope.bytes));
        QCOMPARE(scope.totalCount, uint64_t(0));
#endif
    }

    void placementFieldDefinitionsAllocs()
    {
#if ENGINERULES_DOD_HAS_SANITIZER
        QSKIP("Allocation counter disabled under sanitizer");
#else
        if (!verifyCrossDsoAllocBaseline()) {
            return;
        }
        (void)placementFieldDefinitions();
        uint64_t count = 0;
        AllocScope scope;
        for (int i = 0; i < 1000; ++i) {
            count += static_cast<uint64_t>(placementFieldDefinitions().size());
        }
        scope.finish();
        QVERIFY(count > 0);
        qInfo("DOD placementFieldDefinitions (1000): new=%llu malloc=%llu bytes=%llu",
              static_cast<unsigned long long>(scope.newCount), static_cast<unsigned long long>(scope.mallocCount),
              static_cast<unsigned long long>(scope.bytes));
        QCOMPARE(scope.totalCount, uint64_t(0));
#endif
    }

    void excludeRulesEmptyAllocs()
    {
#if ENGINERULES_DOD_HAS_SANITIZER
        QSKIP("Allocation counter disabled under sanitizer");
#else
        if (!verifyCrossDsoAllocBaseline()) {
            return;
        }
        RuleSet emptyExcl;
        emptyExcl.setRules(makeSampleRules());
        uint64_t count = 0;
        AllocScope scope;
        for (int i = 0; i < 1000; ++i) {
            count += static_cast<uint64_t>(ExclusionRules::excludeRulesFrom(emptyExcl).count());
        }
        scope.finish();
        QCOMPARE(count, uint64_t(0));
        qInfo("DOD excludeRulesEmpty (1000): new=%llu malloc=%llu bytes=%llu",
              static_cast<unsigned long long>(scope.newCount), static_cast<unsigned long long>(scope.mallocCount),
              static_cast<unsigned long long>(scope.bytes));
        QCOMPARE(scope.totalCount, uint64_t(0));
#endif
    }

    void uuidParityAcrossAsciiLongAndNonAsciiInputs()
    {
        auto legacyAssign = [](const QString& s, int d, const QString& a) {
            const QString key = PhosphorRules::Detail::encodeSegment(QStringLiteral("assignment"))
                + PhosphorRules::Detail::encodeSegment(s) + PhosphorRules::Detail::encodeSegment(QString::number(d))
                + PhosphorRules::Detail::encodeSegment(a);
            return QUuid::createUuidV5(ContextRuleBridge::detail::namespaceUuid(), key);
        };
        auto legacyDisable = [](const QString& s, int d, const QString& a, const QString& m) {
            const QByteArray tag = QByteArray("disable-") + m.toUtf8();
            const QString family = QString::fromLatin1(tag.constData(), tag.size());
            const QString key = PhosphorRules::Detail::encodeSegment(family) + PhosphorRules::Detail::encodeSegment(s)
                + PhosphorRules::Detail::encodeSegment(QString::number(d)) + PhosphorRules::Detail::encodeSegment(a);
            return QUuid::createUuidV5(ContextRuleBridge::detail::namespaceUuid(), key);
        };

        const QString longScreen(300, QLatin1Char('A'));
        const QString nonAsciiScreen = QString::fromUtf8(
            "\xC3\x89"
            "cran-1");
        const QString nonAsciiActivity = QString::fromUtf8("activit\xC3\xA9-\xE2\x98\x85");
        const QString nonAsciiMode = QString::fromUtf8("mod\xC3\xA8");

        const std::array<std::tuple<QString, int, QString, QString>, 5> cases = {
            std::make_tuple(QStringLiteral("DP-1"), 0, QString(), QStringLiteral("snapping")),
            std::make_tuple(QStringLiteral("HDMI-A-1"), 12, QStringLiteral("act-work"), QStringLiteral("autotile")),
            std::make_tuple(QStringLiteral("eDP-1"), -3, QStringLiteral("a|b:c"), QStringLiteral("scrolling")),
            std::make_tuple(longScreen, 42, QStringLiteral("long-act"), QStringLiteral("autotile")),
            std::make_tuple(nonAsciiScreen, 5, nonAsciiActivity, nonAsciiMode),
        };
        for (const auto& [s, d, a, m] : cases) {
            QCOMPARE(ContextRuleBridge::assignmentRuleIdFor(s, d, a), legacyAssign(s, d, a));
            QCOMPARE(ContextRuleBridge::disableRuleIdFor(s, d, a, m), legacyDisable(s, d, a, m));
        }
    }

    void spillPathsPastStackBoundsStayExact()
    {
        // Spill FlatUuidSet and moved-flag buffer past 32 / 64 rules in remapContextRules.
        QList<Rule> manyRules;
        manyRules.reserve(72);
        for (int i = 1; i <= 70; ++i) {
            manyRules.append(ContextRuleBridge::makeAssignmentRule(
                ContextRuleBridge::contextRuleName(QStringLiteral("DP-1"), i, QString()), QStringLiteral("DP-1"), i,
                QString(), QStringLiteral("snapping"), QStringLiteral("layout-%1").arg(i), QString(), 300 + i,
                QString()));
        }
        ContextRuleBridge::ContextRemap remap;
        remap.desktop = [](int d) {
            return d + 1;
        };
        const auto remapped = ContextRuleBridge::remapContextRules(manyRules, remap);
        QVERIFY(remapped.has_value());
        QCOMPARE(remapped->size(), 70);
        for (int i = 0; i < 70; ++i) {
            QString sid;
            int desk = 0;
            QString act;
            QVERIFY(ContextRuleBridge::contextDimsOf(remapped->at(i).match, sid, desk, act));
            QCOMPARE(desk, i + 2);
        }

        // Spill applicationExcludePatternsFrom linear dedup past 32 distinct patterns.
        QList<Rule> exclRules;
        exclRules.reserve(80);
        for (int i = 0; i < 40; ++i) {
            for (int dup = 0; dup < 2; ++dup) {
                Rule r;
                r.id = QUuid::createUuid();
                r.name = QStringLiteral("excl-%1-%2").arg(i).arg(dup);
                r.enabled = true;
                r.match = MatchExpression::makeLeaf(Field::AppId, Operator::AppIdMatches,
                                                    QStringLiteral("  org.example.app%1  ").arg(i));
                RuleAction a;
                a.type = QString(ActionType::ExcludePlacement);
                r.actions.append(a);
                exclRules.append(r);
            }
        }
        RuleSet exclSet;
        exclSet.setRules(exclRules);
        const QStringList patterns = ExclusionRules::applicationExcludePatternsFrom(exclSet);
        QCOMPARE(patterns.size(), 40);
        QCOMPARE(patterns.first(), QStringLiteral("org.example.app0"));
        QCOMPARE(patterns.last(), QStringLiteral("org.example.app39"));

        // Spill pinsNonDimensionContextField past its 32-entry inline stack.
        QList<MatchExpression> children;
        children.reserve(40);
        for (int i = 0; i < 39; ++i) {
            children.append(MatchExpression::makeLeaf(Field::ScreenId, Operator::Equals, QStringLiteral("DP-1")));
        }
        children.append(MatchExpression::makeLeaf(MatchField::TiledWindowCount, Operator::GreaterThan, 2));
        const MatchExpression deep = MatchExpression::makeAll(children);
        QVERIFY(ContextRuleBridge::pinsNonDimensionContextField(deep));
    }
};

QTEST_GUILESS_MAIN(EngineRulesDodTest)
#include "test_enginerules_dod.moc"
