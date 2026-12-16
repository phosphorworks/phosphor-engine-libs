// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "config/jsongrouppath.h"
#include "helpers/IsolatedConfigGuard.h"
#include "pages/pagekeys.h"
#include "placementsettingsnamespace.h"
#include "rules/matchexpressiontreemodel.h"
#include "rules/rulemodel.h"
#include "services/algorithmservice.h"
#include "services/stagingservice.h"

#include <PhosphorEngineRules/ActionParams.h>
#include <PhosphorEngineRules/ActionTypes.h>
#include <PhosphorEngineRuntime/Constants.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorFsLoader/WatchedDirectorySet.h>
#include <PhosphorRules/FieldRegistry.h>
#include <PhosphorRules/MatchExpression.h>
#include <PhosphorRules/Rule.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorTiles/AlgorithmRegistry.h>
#include <PhosphorTiles/ScriptedAlgorithmLoader.h>

#include <QFile>
#include <QJsonObject>
#include <QList>
#include <QModelIndex>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QTest>
#include <QUuid>
#include <QVariantList>
#include <QVariantMap>

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <new>

using namespace PhosphorPlacementSettings;
using namespace PhosphorRules;
using namespace PhosphorEngineRules;

#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__) || defined(__SANITIZE_LEAK__)                        \
    || defined(__SANITIZE_UNDEFINED__)
#define PLACEMENTSETTINGS_DOD_HAS_SANITIZER 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer) || __has_feature(memory_sanitizer)             \
    || __has_feature(leak_sanitizer) || __has_feature(undefined_behavior_sanitizer)
#define PLACEMENTSETTINGS_DOD_HAS_SANITIZER 1
#else
#define PLACEMENTSETTINGS_DOD_HAS_SANITIZER 0
#endif
#else
#define PLACEMENTSETTINGS_DOD_HAS_SANITIZER 0
#endif

#if !defined(Q_MOC_RUN) && !PLACEMENTSETTINGS_DOD_HAS_SANITIZER && defined(__GLIBC__)
namespace {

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
        : m_prevCounting(t_countAllocs)
        , m_prevNew(t_newCalls)
        , m_prevMalloc(t_mallocCalls)
        , m_prevBytes(t_allocBytes)
    {
        t_newCalls = 0;
        t_mallocCalls = 0;
        t_allocBytes = 0;
        t_countAllocs = true;
    }

    ~AllocScope() noexcept
    {
        if (!m_finished) {
            (void)finish();
        }
    }

    AllocScope(const AllocScope&) = delete;
    AllocScope& operator=(const AllocScope&) = delete;
    AllocScope(AllocScope&&) = delete;
    AllocScope& operator=(AllocScope&&) = delete;

    [[nodiscard]] AllocSnapshot finish() noexcept
    {
        if (!m_finished) {
            m_finished = true;
            m_snapshot = {t_newCalls, t_mallocCalls, t_allocBytes};
            t_countAllocs = m_prevCounting;
            t_newCalls = m_prevNew + (m_prevCounting ? m_snapshot.newCalls : 0);
            t_mallocCalls = m_prevMalloc + (m_prevCounting ? m_snapshot.mallocCalls : 0);
            t_allocBytes = m_prevBytes + (m_prevCounting ? m_snapshot.totalBytes : 0);
        }
        return m_snapshot;
    }

private:
    bool m_prevCounting = false;
    bool m_finished = false;
    std::uint64_t m_prevNew = 0;
    std::uint64_t m_prevMalloc = 0;
    std::uint64_t m_prevBytes = 0;
    AllocSnapshot m_snapshot{};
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
    if (t_countAllocs && (size > 0 || ptr == nullptr)) {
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

__attribute__((visibility("default"))) void* aligned_alloc(std::size_t alignment, std::size_t size) noexcept
{
    if (t_countAllocs) {
        ++t_mallocCalls;
        t_allocBytes += size;
    }
    return __libc_memalign(alignment, size);
}

__attribute__((visibility("default"))) void* memalign(std::size_t alignment, std::size_t size) noexcept
{
    if (t_countAllocs) {
        ++t_mallocCalls;
        t_allocBytes += size;
    }
    return __libc_memalign(alignment, size);
}

__attribute__((visibility("default"))) void free(void* ptr) noexcept
{
    __libc_free(ptr);
}
} // extern "C"

namespace {

void* allocNewImpl(std::size_t size, std::size_t alignment, bool nothrow)
{
    const std::size_t req = size == 0 ? 1 : size;
    if (t_countAllocs) {
        ++t_newCalls;
        t_allocBytes += req;
    }
    void* ptr = nullptr;
    if (alignment > alignof(std::max_align_t)) {
        const std::size_t effAlign = alignment < sizeof(void*) ? sizeof(void*) : alignment;
        ptr = __libc_memalign(effAlign, req);
    } else {
        ptr = __libc_malloc(req);
    }
    if (!ptr && !nothrow) {
        std::abort();
    }
    return ptr;
}

} // namespace

__attribute__((visibility("default"))) void* operator new(std::size_t size)
{
    return allocNewImpl(size, alignof(std::max_align_t), false);
}
__attribute__((visibility("default"))) void* operator new[](std::size_t size)
{
    return allocNewImpl(size, alignof(std::max_align_t), false);
}
__attribute__((visibility("default"))) void* operator new(std::size_t size, const std::nothrow_t&) noexcept
{
    return allocNewImpl(size, alignof(std::max_align_t), true);
}
__attribute__((visibility("default"))) void* operator new[](std::size_t size, const std::nothrow_t&) noexcept
{
    return allocNewImpl(size, alignof(std::max_align_t), true);
}
__attribute__((visibility("default"))) void* operator new(std::size_t size, std::align_val_t al)
{
    return allocNewImpl(size, static_cast<std::size_t>(al), false);
}
__attribute__((visibility("default"))) void* operator new[](std::size_t size, std::align_val_t al)
{
    return allocNewImpl(size, static_cast<std::size_t>(al), false);
}
__attribute__((visibility("default"))) void* operator new(std::size_t size, std::align_val_t al,
                                                          const std::nothrow_t&) noexcept
{
    return allocNewImpl(size, static_cast<std::size_t>(al), true);
}
__attribute__((visibility("default"))) void* operator new[](std::size_t size, std::align_val_t al,
                                                            const std::nothrow_t&) noexcept
{
    return allocNewImpl(size, static_cast<std::size_t>(al), true);
}

__attribute__((visibility("default"))) void operator delete(void* ptr) noexcept
{
    __libc_free(ptr);
}
__attribute__((visibility("default"))) void operator delete[](void* ptr) noexcept
{
    __libc_free(ptr);
}
__attribute__((visibility("default"))) void operator delete(void* ptr, std::size_t) noexcept
{
    __libc_free(ptr);
}
__attribute__((visibility("default"))) void operator delete[](void* ptr, std::size_t) noexcept
{
    __libc_free(ptr);
}
__attribute__((visibility("default"))) void operator delete(void* ptr, std::align_val_t) noexcept
{
    __libc_free(ptr);
}
__attribute__((visibility("default"))) void operator delete[](void* ptr, std::align_val_t) noexcept
{
    __libc_free(ptr);
}
__attribute__((visibility("default"))) void operator delete(void* ptr, std::size_t, std::align_val_t) noexcept
{
    __libc_free(ptr);
}
__attribute__((visibility("default"))) void operator delete[](void* ptr, std::size_t, std::align_val_t) noexcept
{
    __libc_free(ptr);
}
#endif

namespace {

QVariantMap makeLeafJson(const QString& field, const QString& op, const QVariant& value)
{
    return QVariantMap{
        {QStringLiteral("field"), field},
        {QStringLiteral("op"), op},
        {QStringLiteral("value"), value},
    };
}

Rule makeRule(const QString& name, const MatchExpression& match, const QString& actionType)
{
    Rule rule;
    rule.id = QUuid::createUuid();
    rule.name = name;
    rule.priority = 100;
    rule.match = match;
    RuleAction action;
    action.type = actionType;
    rule.actions = {action};
    return rule;
}

} // namespace

class PlacementSettingsDodTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void allocationProbeDetectsLibraryAllocations()
    {
#if PLACEMENTSETTINGS_DOD_HAS_SANITIZER || !defined(__GLIBC__)
        QSKIP("Allocator interposition is disabled under sanitizers or non-glibc");
#else
        QVariantMap tree{
            {QStringLiteral("all"),
             QVariantList {
                 makeLeafJson(QStringLiteral("appId"), QStringLiteral("equals"), QStringLiteral("editor")),
                 QVariantMap{
                     {QStringLiteral("any"),
                      QVariantList {
                          makeLeafJson(QStringLiteral("title"), QStringLiteral("contains"), QStringLiteral("Prefs")),
                      }},
                 },
             }},
        };

        AllocSnapshot snap;
        {
            AllocScope scope;
            MatchExpressionTreeModel model;
            model.setMatchJson(tree);
            const QModelIndex root = model.index(0, 0, {});
            const QModelIndex anyIdx = model.index(1, 0, root);
            const QModelIndex leafIdx = model.index(0, 0, anyIdx);
            (void)model.data(leafIdx, MatchExpressionTreeModel::AncestorIsLastChildRole);
            snap = scope.finish();
        }
        QVERIFY2(snap.newCalls > 0, "Interposer did not observe operator new in MatchExpressionTreeModel");
        QVERIFY2(snap.mallocCalls > 0, "Interposer did not observe malloc in MatchExpressionTreeModel");
#endif
    }

    void matchExpressionTreeModelFlatStructureAndZeroAllocReads()
    {
        QVariantMap tree{
            {QStringLiteral("all"),
             QVariantList{
                 QVariantMap{
                     {QStringLiteral("any"),
                      QVariantList{
                          makeLeafJson(QStringLiteral("title"), QStringLiteral("contains"), QStringLiteral("A")),
                          makeLeafJson(QStringLiteral("title"), QStringLiteral("contains"), QStringLiteral("B")),
                      }},
                 },
                 QVariantMap{
                     {QStringLiteral("none"),
                      QVariantList{
                          makeLeafJson(QStringLiteral("windowClass"), QStringLiteral("equals"), QStringLiteral("C")),
                      }},
                 },
             }},
        };

        MatchExpressionTreeModel model;
        QCOMPARE(model.rowCount({}), 0);
        model.setMatchJson(tree);
        QCOMPARE(model.rowCount({}), 1);

        const QModelIndex root = model.index(0, 0, {});
        QVERIFY(root.isValid());
        QCOMPARE(model.parent(root), QModelIndex());
        QCOMPARE(model.data(root, MatchExpressionTreeModel::KindRole).toString(), QStringLiteral("all"));
        QCOMPARE(model.data(root, MatchExpressionTreeModel::DepthRole).toInt(), 0);
        QCOMPARE(model.data(root, MatchExpressionTreeModel::IsLastChildRole).toBool(), true);
        QCOMPARE(model.data(root, MatchExpressionTreeModel::HasChildrenRole).toBool(), true);
        QCOMPARE(model.data(root, MatchExpressionTreeModel::AncestorIsLastChildRole).toList(), QVariantList());

        const QModelIndex anyIdx = model.index(0, 0, root);
        const QModelIndex noneIdx = model.index(1, 0, root);
        QCOMPARE(model.parent(anyIdx), root);
        QCOMPARE(model.parent(noneIdx), root);
        QCOMPARE(model.data(anyIdx, MatchExpressionTreeModel::IsLastChildRole).toBool(), false);
        QCOMPARE(model.data(noneIdx, MatchExpressionTreeModel::IsLastChildRole).toBool(), true);

        const QModelIndex leafA = model.index(0, 0, anyIdx);
        const QModelIndex leafB = model.index(1, 0, anyIdx);
        const QModelIndex leafC = model.index(0, 0, noneIdx);
        QCOMPARE(model.parent(leafA), anyIdx);
        QCOMPARE(model.parent(leafB), anyIdx);
        QCOMPARE(model.parent(leafC), noneIdx);
        QCOMPARE(model.data(leafA, MatchExpressionTreeModel::DepthRole).toInt(), 2);
        QCOMPARE(model.data(leafA, MatchExpressionTreeModel::AncestorIsLastChildRole).toList(),
                 (QVariantList{false, false}));
        QCOMPARE(model.data(leafB, MatchExpressionTreeModel::AncestorIsLastChildRole).toList(),
                 (QVariantList{false, true}));
        QCOMPARE(model.data(leafC, MatchExpressionTreeModel::AncestorIsLastChildRole).toList(),
                 (QVariantList{true, true}));
        QCOMPARE(model.data(leafC, Qt::DisplayRole).toString(), QStringLiteral("windowClass equals C"));

        // Foreign model indices must be rejected even when internalId collides.
        MatchExpressionTreeModel otherModel;
        otherModel.setMatchJson(tree);
        const QModelIndex foreignRoot = otherModel.index(0, 0, {});
        QVERIFY(foreignRoot.isValid());
        QCOMPARE(model.data(foreignRoot, MatchExpressionTreeModel::KindRole), QVariant());
        QCOMPARE(model.rowCount(foreignRoot), 0);
        QCOMPARE(model.parent(foreignRoot), QModelIndex());

        // Warm roleNames() static once before measuring steady-state reads.
        QVERIFY(!model.roleNames().isEmpty());

#if !PLACEMENTSETTINGS_DOD_HAS_SANITIZER && defined(__GLIBC__)
        AllocSnapshot snap;
        std::uint64_t acc = 0;
        {
            AllocScope scope;
            for (int i = 0; i < 200; ++i) {
                acc += static_cast<std::uint64_t>(model.roleNames().size());
                const QModelIndex r = model.index(0, 0, {});
                const QModelIndex a = model.index(0, 0, r);
                const QModelIndex b = model.index(1, 0, a);
                acc += model.parent(b).isValid() ? 1u : 0u;
                acc += static_cast<std::uint64_t>(model.data(b, MatchExpressionTreeModel::KindRole).toString().size());
                acc += static_cast<std::uint64_t>(
                    model.data(b, MatchExpressionTreeModel::FieldWireRole).toString().size());
                acc +=
                    static_cast<std::uint64_t>(model.data(b, MatchExpressionTreeModel::OpWireRole).toString().size());
                acc += model.data(b, MatchExpressionTreeModel::IsLastChildRole).toBool() ? 1u : 0u;
                acc += static_cast<std::uint64_t>(model.data(b, MatchExpressionTreeModel::DepthRole).toInt());
                acc += static_cast<std::uint64_t>(
                    model.data(b, MatchExpressionTreeModel::AncestorIsLastChildRole).toList().size());
                acc += model.data(a, MatchExpressionTreeModel::HasChildrenRole).toBool() ? 1u : 0u;
            }
            snap = scope.finish();
        }
        QVERIFY(acc > 0);
        QCOMPARE(snap.totalAllocs(), std::uint64_t(0));
#endif
    }

    void ruleModelHotCacheZeroAllocAndRevisionInvalidation()
    {
        Rule r1 = makeRule(QStringLiteral("Monitor"),
                           MatchExpression::makeLeaf(Field::ScreenId, Operator::Equals, QStringLiteral("DP-1")),
                           QString(ActionType::SetEngineMode));
        r1.actions[0].params.insert(ActionParam::Mode, QStringLiteral("autotile"));
        Rule r2 = makeRule(QStringLiteral("App"),
                           MatchExpression::makeLeaf(Field::AppId, Operator::AppIdMatches, QStringLiteral("editor")),
                           QString(ActionType::Float));

        // Build a deep > 32-node match tree to verify heap spill in iterative walkers.
        QList<MatchExpression> leaves;
        for (int i = 0; i < 40; ++i) {
            leaves.append(MatchExpression::makeLeaf(Field::ScreenId, Operator::Equals,
                                                    QString(QStringLiteral("DP-") + QString::number(i))));
        }
        Rule deepRule =
            makeRule(QStringLiteral("Deep"), MatchExpression::makeAll(leaves), QString(ActionType::SetEngineMode));
        deepRule.actions[0].params.insert(ActionParam::Mode, QStringLiteral("snapping"));

        RuleModel model;
        model.setRules({r1, r2, deepRule});
        QCOMPARE(model.rowCount(), 3);
        QCOMPARE(model.data(model.index(2, 0), RuleModel::ConditionCountRole).toInt(), 40);
        QCOMPARE(RuleModel::screenIdsOf(deepRule.match).size(), 40);
        QCOMPARE(RuleModel::screenIdsOf(deepRule.match).first(), QStringLiteral("DP-0"));
        QCOMPARE(RuleModel::screenIdsOf(deepRule.match).last(), QStringLiteral("DP-39"));

        // Verify CRUD keeps m_rowById and m_hot synchronized.
        QVERIFY(model.moveRule(deepRule.id, r1.id));
        QCOMPARE(model.data(model.index(0, 0), RuleModel::ConditionCountRole).toInt(), 40);
        QVERIFY(model.contains(deepRule.id));
        QVERIFY(model.removeRule(r2.id));
        QVERIFY(!model.contains(r2.id));
        QVERIFY(model.addRuleAt(r2, 1));
        QCOMPARE(model.ruleById(r2.id).name, QStringLiteral("App"));

        // Warm roleNames() static and QMetaType registration for Section once
        // before measuring steady-state reads.
        QVERIFY(!model.roleNames().isEmpty());
        QCOMPARE(model.data(model.index(0, 0), RuleModel::SectionRole).value<RuleModel::Section>(),
                 RuleModel::Section::Monitor);

#if !PLACEMENTSETTINGS_DOD_HAS_SANITIZER && defined(__GLIBC__)
        AllocSnapshot snap;
        std::uint64_t acc = 0;
        {
            AllocScope scope;
            for (int iter = 0; iter < 200; ++iter) {
                acc += static_cast<std::uint64_t>(model.roleNames().size());
                for (int row = 0; row < 3; ++row) {
                    const QModelIndex idx = model.index(row, 0);
                    acc += static_cast<std::uint64_t>(model.data(idx, RuleModel::IdRole).toString().size());
                    acc += model.data(idx, RuleModel::EnabledRole).toBool() ? 1u : 0u;
                    acc += static_cast<std::uint64_t>(model.data(idx, RuleModel::PriorityRole).toInt());
                    acc += static_cast<std::uint64_t>(model.data(idx, RuleModel::SectionRole).toInt());
                    acc += static_cast<std::uint64_t>(model.data(idx, RuleModel::ConditionCountRole).toInt());
                    acc += static_cast<std::uint64_t>(model.data(idx, RuleModel::ActionCountRole).toInt());
                    acc += model.data(idx, RuleModel::IsCompositeRole).toBool() ? 1u : 0u;
                    acc += static_cast<std::uint64_t>(model.data(idx, RuleModel::ValidationIssueCountRole).toInt());
                    acc +=
                        static_cast<std::uint64_t>(model.data(idx, RuleModel::InertAnimationActionCountRole).toInt());
                    acc += model.data(idx, RuleModel::ManagedRole).toBool() ? 1u : 0u;
                }
                acc += model.contains(r1.id) ? 1u : 0u;
                acc += model.contains(r2.id) ? 1u : 0u;
                acc += model.contains(deepRule.id) ? 1u : 0u;
            }
            snap = scope.finish();
        }
        QVERIFY(acc > 0);
        QCOMPARE(snap.totalAllocs(), std::uint64_t(0));
#endif

        // Dynamic ActionRegistry mutation must invalidate m_hot automatically.
        const QString customType = QStringLiteral("test.dod.contextAction");
        Rule customRule =
            makeRule(QStringLiteral("Custom"),
                     MatchExpression::makeLeaf(Field::ScreenId, Operator::Equals, QStringLiteral("DP-1")), customType);
        model.setRules({customRule});
        // Before registration, unknown action defaults to Window domain -> Advanced.
        QCOMPARE(model.data(model.index(0, 0), RuleModel::SectionRole).value<RuleModel::Section>(),
                 RuleModel::Section::Advanced);

        ActionDescriptor desc;
        desc.type = customType;
        desc.domain = ActionDomain::Context;
        auto& registry = ActionRegistry::instance();
        registry.registerAction(desc);
        auto cleanup = qScopeGuard([&]() {
            registry.unregisterAction(customType);
        });
        QCOMPARE(model.data(model.index(0, 0), RuleModel::SectionRole).value<RuleModel::Section>(),
                 RuleModel::Section::Monitor);

        // Dynamic FieldRegistry and EvaluatorScope mutations must also bump
        // revisions and invalidate m_hot automatically.
        const quint64 fieldRevBefore = FieldRegistry::instance().revision();
        const Field customField = static_cast<Field>(static_cast<int>(FirstRegisteredField) + 200);
        FieldDefinition fdef;
        fdef.field = customField;
        fdef.wire = QStringLiteral("testDodField");
        fdef.source = FieldSource::Context;
        QVERIFY(FieldRegistry::instance().registerField(fdef));
        auto cleanupField = qScopeGuard([&]() {
            FieldRegistry::instance().unregisterField(customField);
        });
        QVERIFY(FieldRegistry::instance().revision() > fieldRevBefore);
        Rule fieldRule =
            makeRule(QStringLiteral("CustomField"),
                     MatchExpression::makeLeaf(customField, Operator::Equals, QStringLiteral("x")), customType);
        model.setRules({fieldRule});
        QCOMPARE(model.data(model.index(0, 0), RuleModel::SectionRole).value<RuleModel::Section>(),
                 RuleModel::Section::Monitor);
        // Unregistering the field drops it from Context so Section shifts back
        // to Application on the next read without any RuleModel mutator call.
        QVERIFY(FieldRegistry::instance().unregisterField(customField));
        QCOMPARE(model.data(model.index(0, 0), RuleModel::SectionRole).value<RuleModel::Section>(),
                 RuleModel::Section::Application);

        const quint64 actionRevBefore = registry.revision();
        EvaluatorScope scope;
        scope.name = QStringLiteral("test.dod.scope");
        scope.terminalTypes = {QString(ActionType::Exclude)};
        scope.domain = ActionDomain::Window;
        registry.registerEvaluatorScope(scope);
        auto cleanupScope = qScopeGuard([&]() {
            registry.unregisterEvaluatorScope(scope.name);
        });
        QVERIFY(registry.revision() > actionRevBefore);
    }

    void stagingServiceDenseTablesZeroAllocAndRenumber()
    {
        StagingService staging;
        const QString screenA = QStringLiteral("DP-1");
        const QString screenB = QStringLiteral("DP-2");
        const QString act;
        staging.stageAssignmentEntry(screenA, 1, act, 1, QStringLiteral("lay-1"), QStringLiteral("bsp"));
        staging.stageAssignmentEntry(screenA, 2, act, 2, QStringLiteral("lay-2"), QStringLiteral("monocle"));
        staging.stageAssignmentEntry(screenB, 1, act, 1, QStringLiteral("lay-3"), QStringLiteral("bsp"));
        staging.stageQuickSlot(QuickSlotModeSnapping, 1, QStringLiteral("slot-1"));
        staging.stageQuickSlot(QuickSlotModeTiling, 2, QStringLiteral("slot-2"));

        // Non-injective collision dedup keeps last mapped value without duplicates.
        {
            StagingService dedup;
            dedup.stageAssignmentEntry(screenA, 1, act, 1, QStringLiteral("first"), QStringLiteral("bsp"));
            dedup.stageAssignmentEntry(screenA, 2, act, 2, QStringLiteral("second"), QStringLiteral("monocle"));
            QVERIFY(dedup.renumberDesktops([](int) {
                return 1;
            }));
            const auto* entry = dedup.stagedAssignmentFor(screenA, 1, act);
            QVERIFY(entry != nullptr);
            QCOMPARE(entry->stagedMode.value(), 2);
            QCOMPARE(dedup.stagedAssignmentFor(screenA, 2, act), nullptr);
        }

        // Dropping a desktop removes its staged entry cleanly.
        {
            StagingService drop;
            drop.stageAssignmentEntry(screenA, 1, act, 1, QStringLiteral("a"), QStringLiteral("bsp"));
            drop.stageAssignmentEntry(screenA, 2, act, 2, QStringLiteral("b"), QStringLiteral("bsp"));
            QVERIFY(drop.renumberDesktops([](int d) {
                return d == 1 ? 0 : 1;
            }));
            const auto* remaining = drop.stagedAssignmentFor(screenA, 1, act);
            QVERIFY(remaining != nullptr);
            QCOMPARE(remaining->stagedMode.value(), 2);
            QCOMPARE(drop.stagedAssignmentFor(screenA, 2, act), nullptr);
        }

#if !PLACEMENTSETTINGS_DOD_HAS_SANITIZER && defined(__GLIBC__)
        QString slotVal;
        AllocSnapshot snap;
        std::uint64_t acc = 0;
        {
            AllocScope scope;
            for (int i = 0; i < 500; ++i) {
                const auto* a = staging.stagedAssignmentFor(screenA, 1, act);
                const auto* b = staging.stagedAssignmentFor(screenB, 1, act);
                acc += (a && b) ? 1u : 0u;
                if (staging.stagedQuickSlot(QuickSlotModeSnapping, 1, slotVal)) {
                    acc += static_cast<std::uint64_t>(slotVal.size());
                }
                acc += staging.hasPendingAssignments() ? 1u : 0u;
                acc += staging.hasStagedQuickSlots(QuickSlotModeTiling) ? 1u : 0u;
            }
            staging.renumberDesktops([](int d) {
                return d == 1 ? 2 : (d == 2 ? 1 : d);
            });
            staging.renumberDesktops([](int d) {
                return d == 1 ? 2 : (d == 2 ? 1 : d);
            });
            snap = scope.finish();
        }
        QVERIFY(acc > 0);
        QCOMPARE(snap.totalAllocs(), std::uint64_t(0));
#endif
    }

    void jsonGroupPathZeroAllocLookupAndDeepSpill()
    {
        QJsonObject leaf;
        leaf.insert(QStringLiteral("v"), 42);
        QJsonObject root;
        const QStringList deepSegs = {
            QStringLiteral("L0"), QStringLiteral("L1"), QStringLiteral("L2"), QStringLiteral("L3"),
            QStringLiteral("L4"), QStringLiteral("L5"), QStringLiteral("L6"), QStringLiteral("L7"),
            QStringLiteral("L8"), QStringLiteral("L9"),
        };
        // 10 segments > 8 inline entries exercises heap spill in collectChain.
        setGroupAtSegments(root, deepSegs, leaf);
        const QString deepDot = deepSegs.join(QLatin1Char('.'));
        QCOMPARE(groupObjectAtPath(root, deepDot).value(QStringLiteral("v")).toInt(), 42);

#if !PLACEMENTSETTINGS_DOD_HAS_SANITIZER && defined(__GLIBC__)
        AllocSnapshot snap;
        std::uint64_t acc = 0;
        {
            AllocScope scope;
            for (int i = 0; i < 500; ++i) {
                const QJsonObject found = groupObjectAtPath(root, deepDot);
                acc += static_cast<std::uint64_t>(found.value(QStringLiteral("v")).toInt());
            }
            snap = scope.finish();
        }
        QCOMPARE(acc, std::uint64_t(500 * 42));
        QCOMPARE(snap.totalAllocs(), std::uint64_t(0));
#endif

        removeGroupAtSegments(root, deepSegs);
        QVERIFY(root.isEmpty());
    }

    void algorithmServiceSlugifyAndBareBaseNameEdgeCases()
    {
        TestHelpers::IsolatedConfigGuard guard;
        const QByteArray oldDataDirs = qgetenv("XDG_DATA_DIRS");
        qputenv("XDG_DATA_DIRS", guard.dataPath().toUtf8());
        const auto restoreDataDirs = qScopeGuard([&oldDataDirs]() {
            if (oldDataDirs.isEmpty()) {
                qunsetenv("XDG_DATA_DIRS");
            } else {
                qputenv("XDG_DATA_DIRS", oldDataDirs);
            }
        });

        PhosphorTiles::AlgorithmRegistry registry(nullptr);
        PhosphorTiles::ScriptedAlgorithmLoader loader(scriptedAlgorithmSubdir(), &registry);
        loader.scanAndRegister(PhosphorFsLoader::LiveReload::Off);
        Settings settings;
        AlgorithmService service(settings, registry, loader);

        // Slugification edge cases: leading digits/hyphens, punctuation runs,
        // trailing hyphens, all-invalid fallback, and non-ASCII Kelvin sign.
        QCOMPARE(service.createNewAlgorithm(QStringLiteral("12-3col-2--"), QStringLiteral("blank"), {}),
                 QStringLiteral("col-2"));
        QCOMPARE(service.createNewAlgorithm(QStringLiteral("  My---Cool  Algo!!  "), QStringLiteral("blank"), {}),
                 QStringLiteral("my-cool-algo"));
        QCOMPARE(service.createNewAlgorithm(QStringLiteral("123-456"), QStringLiteral("blank"), {}),
                 QStringLiteral("untitled-algorithm"));
        QCOMPARE(service.createNewAlgorithm(QStringLiteral("--a_b.c--"), QStringLiteral("blank"), {}),
                 QStringLiteral("a-b-c"));
        QCOMPARE(service.createNewAlgorithm(QStringLiteral("\u212Aelvin"), QStringLiteral("blank"), {}),
                 QStringLiteral("kelvin"));

        // Bare basename guard exercised directly via importAlgorithm() and
        // createNewAlgorithm() template validation.
        QTemporaryDir importDir;
        QVERIFY(importDir.isValid());
        const auto writeTempLuau = [&](const QString& fileName) {
            const QString path = importDir.filePath(fileName);
            QFile f(path);
            if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) {
                return QString();
            }
            const QByteArray body = QByteArrayLiteral(
                "return pluau.algorithm { metadata = { name = \"X\", id = "
                "\"x\" }, tile = function() return {} end }\n");
            if (f.write(body) != body.size()) {
                return QString();
            }
            return path;
        };

        QSignalSpy failedSpy(&service, &AlgorithmService::algorithmOperationFailed);
        for (const QString& badName : {QStringLiteral("bad space.luau"), QStringLiteral("bad.dot.luau"),
                                       QStringLiteral("caf\u00e9.luau"), QStringLiteral("trailing\n.luau")}) {
            const QString badPath = writeTempLuau(badName);
            QVERIFY(!badPath.isEmpty());
            failedSpy.clear();
            QVERIFY(!service.importAlgorithm(badPath));
            QCOMPARE(failedSpy.count(), 1);
            QVERIFY(
                failedSpy.at(0).at(0).toString().contains(QLatin1String("letters, digits, hyphens, and underscores")));
        }

        // Valid [A-Za-z0-9_-]+ basename passes isBareBaseName() and imports.
        const QString goodPath = writeTempLuau(QStringLiteral("Valid_Algo-1.luau"));
        QVERIFY(!goodPath.isEmpty());
        failedSpy.clear();
        QVERIFY(service.importAlgorithm(goodPath));
        QCOMPARE(failedSpy.count(), 0);

        // Template lookup also invokes isBareBaseName() and rejects traversal,
        // separators, trailing newline, and non-ASCII with "could not be used".
        for (const QString& badTemplate : {QStringLiteral("../evil"), QStringLiteral("sub/algo"),
                                           QStringLiteral("col-2\n"), QStringLiteral("caf\u00e9")}) {
            failedSpy.clear();
            QCOMPARE(service.createNewAlgorithm(QStringLiteral("FromBad"), badTemplate, {}), QString());
            QCOMPARE(failedSpy.count(), 1);
            QVERIFY(failedSpy.at(0).at(0).toString().contains(QLatin1String("could not be used")));
        }

        // Valid bare basename template ("col-2") passes isBareBaseName() and
        // clones cleanly.
        failedSpy.clear();
        QCOMPARE(service.createNewAlgorithm(QStringLiteral("Cloned From Col"), QStringLiteral("col-2"), {}),
                 QStringLiteral("cloned-from-col"));
        QCOMPARE(failedSpy.count(), 0);
    }
};

QTEST_GUILESS_MAIN(PlacementSettingsDodTest)
#include "test_placement_settings_dod.moc"
