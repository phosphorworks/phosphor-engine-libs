// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The registration of the engine vocabulary, one domain at a time: each
// function registers its actions and scopes and nothing of another domain,
// the three together register every action exactly once, and the scopes
// select the actions that the engine and compositor evaluators resolve.

#include <PhosphorEngineRules/ActionTypes.h>
#include <PhosphorEngineRules/Registration.h>
#include <PhosphorEngineRules/Tags.h>
#include <PhosphorRules/RuleAction.h>

#include <QSet>
#include <QTest>

using namespace PhosphorRules;
using namespace PhosphorEngineRules;

namespace {

void clearRegistry()
{
    ActionRegistry& registry = ActionRegistry::instance();
    const QStringList types = registry.registeredTypes();
    for (const QString& type : types) {
        registry.unregisterAction(type);
    }
    const QList<EvaluatorScope> scopes = registry.evaluatorScopes();
    for (const EvaluatorScope& scope : scopes) {
        registry.unregisterEvaluatorScope(scope.name);
    }
}

QSet<QString> registeredSet()
{
    const QStringList types = ActionRegistry::instance().registeredTypes();
    return QSet<QString>(types.cbegin(), types.cend());
}

QSet<QString> scopeNames()
{
    QSet<QString> names;
    const QList<EvaluatorScope> scopes = ActionRegistry::instance().evaluatorScopes();
    for (const EvaluatorScope& scope : scopes) {
        names.insert(scope.name);
    }
    return names;
}

QSet<QString> registeredBy(void (*registerFn)(ActionRegistry&))
{
    clearRegistry();
    registerFn(ActionRegistry::instance());
    return registeredSet();
}

} // namespace

class TestRegistration : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void init()
    {
        clearRegistry();
    }

    void cleanupTestCase()
    {
        clearRegistry();
    }

    void placementRegistersOnlyPlacement()
    {
        registerPlacementActions(ActionRegistry::instance());
        const QSet<QString> types = registeredSet();
        QVERIFY(types.contains(QString(ActionType::SnapToZone)));
        QVERIFY(types.contains(QString(ActionType::RouteToScreen)));
        QVERIFY(types.contains(QString(ActionType::ExcludePlacement)));
        QVERIFY(types.contains(QString(ActionType::ExcludeOwnWorkspace)));
        QVERIFY(types.contains(QString(ActionType::Exclude)));
        QVERIFY(!types.contains(QString(ActionType::SetEngineMode)));
        QVERIFY(!types.contains(QString(ActionType::SetOpacity)));
        QCOMPARE(scopeNames(), (QSet<QString>{QString(Scope::All), QString(Scope::Placement)}));
    }

    void contextRegistersOnlyContext()
    {
        registerContextActions(ActionRegistry::instance());
        const QSet<QString> types = registeredSet();
        QVERIFY(types.contains(QString(ActionType::SetEngineMode)));
        QVERIFY(types.contains(QString(ActionType::SetOsdEnabled)));
        QVERIFY(types.contains(QString(ActionType::SetInnerGap)));
        QVERIFY(types.contains(QString(ActionType::Exclude)));
        QVERIFY(!types.contains(QString(ActionType::SnapToZone)));
        QVERIFY(!types.contains(QString(ActionType::SetBorderWidth)));
        QCOMPARE(scopeNames(), (QSet<QString>{QString(Scope::All), QString(Scope::Context)}));
    }

    void appearanceRegistersOnlyAppearance()
    {
        registerAppearanceActions(ActionRegistry::instance());
        const QSet<QString> types = registeredSet();
        QVERIFY(types.contains(QString(ActionType::SetOpacity)));
        QVERIFY(types.contains(QString(ActionType::OverrideAnimationShader)));
        QVERIFY(types.contains(QString(ActionType::ExcludeAnimations)));
        QVERIFY(types.contains(QString(ActionType::ExcludeDecorations)));
        QVERIFY(types.contains(QString(ActionType::KeepPlacement)));
        QVERIFY(types.contains(QString(ActionType::OpenFullscreen)));
        QVERIFY(!types.contains(QString(ActionType::SnapToZone)));
        QVERIFY(!types.contains(QString(ActionType::SetEngineMode)));
        QCOMPARE(scopeNames(),
                 (QSet<QString>{QString(Scope::All), QString(Scope::Appearance), QString(Scope::Verdict)}));
    }

    /// The three domains share only the blanket exclusion, and together they
    /// are everything that registerAllActions registers.
    void domainsPartitionTheVocabulary()
    {
        const QSet<QString> placement = registeredBy(&registerPlacementActions);
        const QSet<QString> context = registeredBy(&registerContextActions);
        const QSet<QString> appearance = registeredBy(&registerAppearanceActions);
        const QSet<QString> all = registeredBy(&registerAllActions);
        const QSet<QString> shared{QString(ActionType::Exclude)};

        QCOMPARE(QSet<QString>(placement).intersect(context), shared);
        QCOMPARE(QSet<QString>(placement).intersect(appearance), shared);
        QCOMPARE(QSet<QString>(context).intersect(appearance), shared);
        QCOMPARE(QSet<QString>(placement).unite(context).unite(appearance), all);
        QCOMPARE(all.size(), 116);
    }

    /// Each scope resolves exactly the actions of its evaluator: the
    /// placement scope the window actions that the compositor does not read,
    /// the appearance scope the Tag::Effect actions.
    void scopesSelectTheirEvaluatorsActions()
    {
        registerAllActions(ActionRegistry::instance());
        const ActionRegistry& registry = ActionRegistry::instance();
        const EvaluatorScope placement = *registry.evaluatorScope(QString(Scope::Placement));
        const EvaluatorScope appearance = *registry.evaluatorScope(QString(Scope::Appearance));
        const EvaluatorScope context = *registry.evaluatorScope(QString(Scope::Context));
        const QStringList types = registry.registeredTypes();
        for (const QString& type : types) {
            const ActionDescriptor d = *registry.descriptor(type);
            const RuleAction action{type, {}};
            const bool compositor =
                d.tags.contains(QString(Tag::Effect)) || d.tags.contains(QString(Tag::EffectVerdict));
            QCOMPARE(registry.scopeResolves(placement, action),
                     !d.terminal && d.domain == ActionDomain::Window && !compositor);
            QCOMPARE(registry.scopeResolves(appearance, action), !d.terminal && d.tags.contains(QString(Tag::Effect)));
            QCOMPARE(registry.scopeResolves(context, action), !d.terminal && d.domain == ActionDomain::Context);
        }
    }

    void registeringTwiceChangesNothing()
    {
        registerAllActions(ActionRegistry::instance());
        const QSet<QString> once = registeredSet();
        const QSet<QString> scopesOnce = scopeNames();
        registerAllActions(ActionRegistry::instance());
        QCOMPARE(registeredSet(), once);
        QCOMPARE(scopeNames(), scopesOnce);
    }
};

QTEST_GUILESS_MAIN(TestRegistration)
#include "test_registration.moc"
