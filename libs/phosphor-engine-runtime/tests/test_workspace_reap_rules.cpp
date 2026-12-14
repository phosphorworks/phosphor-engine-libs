// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// Dynamic workspaces reap an empty desktop on their own. When the reaped
// desktop is not the last one, the next desktop takes its number, and the
// renumber drops the context settings of the reaped desktop
// (renumberDesktopRules). The reaper must not destroy the user's
// configuration in this way, so it keeps each desktop that a context setting
// names. These cases run the reconciler, a rule store and the rule renumber
// together, wired as the runtime wires them (keepDesktopsThatRulesName).

#include <PhosphorEngineRuntime/DesktopRuleRemap.h>
#include <PhosphorEngineRuntime/WorkspaceRuleKeep.h>

#include <PhosphorEngine/DesktopRemap.h>
#include <PhosphorEngineRules/ActionTypes.h>
#include <PhosphorEngineRules/ContextRuleBridge.h>
#include <PhosphorEngineRules/Registration.h>
#include <PhosphorRules/MatchExpression.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorWorkspaces/WorkspaceReconciler.h>

#include <QHash>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QUuid>

#include <memory>

using PhosphorEngine::DesktopRemap;
using PhosphorRules::Rule;
using PhosphorWorkspaces::WorkspaceReconciler;
namespace CRB = PhosphorEngineRules::ContextRuleBridge;

namespace {

const QString Screen = QStringLiteral("DP-1");

QString desktopId(int n)
{
    return QStringLiteral("00000000-0000-4000-8000-%1").arg(n, 12, 10, QLatin1Char('0'));
}

/// The ledger never expires in these cases, and the destroy debounce is
/// short. A wait for a removal stops as soon as it lands, so its bound is
/// generous for a loaded runner.
constexpr int LedgerMs = 10000;
constexpr int DebounceMs = 30;
constexpr int WaitMs = 5000;

/// The scrolling mode of desktop @p desktop on the screen.
Rule scrollingOn(int desktop)
{
    return CRB::makeAssignmentRule(QString(), Screen, desktop, QString(), QStringLiteral("scrolling"), QString(),
                                   QString(), CRB::kContextBandBase, QString());
}

/// One screen with desktops d1 to d4. The screen shows d2, which holds a
/// window. d4 is the trailing empty. d1 and d3 are empty and not shown, so
/// both are surplus. d3 has no context setting in any case, so its removal
/// shows that the destroy sweep ran.
struct World
{
    QTemporaryDir dir;
    std::unique_ptr<PhosphorRules::RuleStore> store;
    QStringList ids{desktopId(1), desktopId(2), desktopId(3), desktopId(4)};
    // Destroyed in reverse order: the connection goes first, then the
    // reconciler, then what its predicate reads.
    WorkspaceReconciler rec;
    QObject wiring;

    /// The rule store with @p rules, wired to the reaper as the runtime does.
    bool wire(const QList<Rule>& rules)
    {
        if (!dir.isValid()) {
            return false;
        }
        store = std::make_unique<PhosphorRules::RuleStore>(dir.filePath(QStringLiteral("rules.json")));
        if (!store->setAllRules(rules)) {
            return false;
        }
        PhosphorEngineRuntime::keepDesktopsThatRulesName(
            rec, *store,
            [this]() {
                return ids;
            },
            &wiring);
        return true;
    }

    QList<Rule> rules() const
    {
        return store->ruleSet().rules();
    }

    bool adopt()
    {
        rec.setTimeouts(LedgerMs, DebounceMs);
        rec.onScreenOrderChanged({Screen});
        rec.setFocusedScreen(Screen);
        rec.onPopulationChanged(desktopId(2), 1);
        QHash<QString, QString> current;
        current.insert(Screen, desktopId(2));
        return rec.adoptAll(ids, current);
    }

    /// Plays KWin for each removal the reconciler asks for, and moves the
    /// rules as the runtime does while dynamic workspaces run.
    void answerRemovals(QSignalSpy& removeSpy)
    {
        for (const QList<QVariant>& call : std::as_const(removeSpy)) {
            const QString removed = call.at(0).toString();
            const QStringList before = ids;
            ids.removeAll(removed);
            rec.onKwinDesktopRemoved(removed);
            rec.onDesktopListSettled(ids);
            if (const auto moved = PhosphorEngineRuntime::renumberDesktopRules(
                    rules(), DesktopRemap::fromIds(before, ids), PhosphorEngineRuntime::isContextSettingRule)) {
                store->setAllRules(*moved);
            }
        }
        removeSpy.clear();
    }
};

} // namespace

class TestWorkspaceReapRules : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        PhosphorEngineRules::registerAllActions(PhosphorRules::ActionRegistry::instance());
    }

    /// The user gave desktop 1 the scrolling mode. The reaper removes d3 and
    /// keeps d1, and the rule stays.
    void surplusDesktopWithAContextSettingStays()
    {
        World world;
        QVERIFY(world.wire({scrollingOn(1)}));
        QSignalSpy removeSpy(&world.rec, &WorkspaceReconciler::requestRemoveDesktop);
        QVERIFY(world.adopt());
        QTRY_COMPARE_WITH_TIMEOUT(removeSpy.count(), 1, WaitMs);
        QCOMPARE(removeSpy.constFirst().at(0).toString(), desktopId(3));
        world.answerRemovals(removeSpy);
        QTest::qWait(DebounceMs * 4);
        QCOMPARE(removeSpy.count(), 0);

        QCOMPARE(world.rules().size(), 1);
        QCOMPARE(world.ids, QStringList({desktopId(1), desktopId(2), desktopId(4)}));
        QVERIFY(CRB::matchIsExactContext(world.rules().constFirst().match, Screen, 1, QString()));
    }

    /// Without a context setting on desktop 1, the reaper removes d1 and d3
    /// as before.
    void surplusDesktopWithoutAContextSettingGoes()
    {
        World world;
        QVERIFY(world.wire({scrollingOn(2)}));
        QSignalSpy removeSpy(&world.rec, &WorkspaceReconciler::requestRemoveDesktop);
        QVERIFY(world.adopt());
        QTRY_COMPARE_WITH_TIMEOUT(removeSpy.count(), 2, WaitMs);
        QStringList removed{removeSpy.at(0).at(0).toString(), removeSpy.at(1).at(0).toString()};
        removed.sort();
        QCOMPARE(removed, QStringList({desktopId(1), desktopId(3)}));
        world.answerRemovals(removeSpy);

        // The rule of desktop 2 moved with it to number 1.
        QCOMPARE(world.ids, QStringList({desktopId(2), desktopId(4)}));
        QCOMPARE(world.rules().size(), 1);
        QVERIFY(CRB::matchIsExactContext(world.rules().constFirst().match, Screen, 1, QString()));
    }

    /// The user removes the rule of a kept desktop. The desktop is surplus
    /// again, and the reaper removes it.
    void removingTheSettingReleasesTheDesktop()
    {
        World world;
        QVERIFY(world.wire({scrollingOn(1)}));
        QSignalSpy removeSpy(&world.rec, &WorkspaceReconciler::requestRemoveDesktop);
        QVERIFY(world.adopt());
        QTRY_COMPARE_WITH_TIMEOUT(removeSpy.count(), 1, WaitMs);
        QCOMPARE(removeSpy.constFirst().at(0).toString(), desktopId(3));
        world.answerRemovals(removeSpy);

        QVERIFY(world.store->setAllRules({}));
        QTRY_COMPARE_WITH_TIMEOUT(removeSpy.count(), 1, WaitMs);
        QCOMPARE(removeSpy.constFirst().at(0).toString(), desktopId(1));
    }

    /// The rule names desktop 3. The reaper removes d1, so d3 takes number 2
    /// and its rule moves with it. The reaper then keeps d3 under its new
    /// number. d5 holds a window until d1 is gone. Its removal after that
    /// shows that the sweep ran after the renumber.
    void keptDesktopFollowsItsNewNumber()
    {
        World world;
        world.ids = {desktopId(1), desktopId(2), desktopId(3), desktopId(5), desktopId(4)};
        QVERIFY(world.wire({scrollingOn(3)}));
        QSignalSpy removeSpy(&world.rec, &WorkspaceReconciler::requestRemoveDesktop);
        world.rec.onPopulationChanged(desktopId(5), 1);
        QVERIFY(world.adopt());
        QTRY_COMPARE_WITH_TIMEOUT(removeSpy.count(), 1, WaitMs);
        QCOMPARE(removeSpy.constFirst().at(0).toString(), desktopId(1));
        world.answerRemovals(removeSpy);

        world.rec.onPopulationChanged(desktopId(5), 0);
        QTRY_VERIFY_WITH_TIMEOUT(!removeSpy.isEmpty(), WaitMs);
        QCOMPARE(removeSpy.count(), 1);
        QCOMPARE(removeSpy.constFirst().at(0).toString(), desktopId(5));
        world.answerRemovals(removeSpy);

        QCOMPARE(world.ids, QStringList({desktopId(2), desktopId(3), desktopId(4)}));
        QCOMPARE(world.rules().size(), 1);
        QVERIFY(CRB::matchIsExactContext(world.rules().constFirst().match, Screen, 2, QString()));
    }

    /// Which rules keep a desktop: every context setting that the renumber
    /// drops with a removed desktop, and no window rule.
    void contextSettingsNameDesktop_data()
    {
        QTest::addColumn<Rule>("rule");
        QTest::addColumn<bool>("keeps");

        Rule disabled = scrollingOn(1);
        disabled.enabled = false;
        QTest::newRow("assignment") << scrollingOn(1) << true;
        QTest::newRow("disabled assignment") << disabled << true;
        QTest::newRow("other screen") << CRB::makeAssignmentRule(QString(), QStringLiteral("HDMI-1"), 1, QString(),
                                                                 QStringLiteral("scrolling"), QString(), QString(),
                                                                 CRB::kContextBandBase, QString())
                                      << true;
        QTest::newRow("activity") << CRB::makeAssignmentRule(QString(), Screen, 1, QStringLiteral("activity-a"),
                                                             QStringLiteral("scrolling"), QString(), QString(),
                                                             CRB::kContextBandBase, QString())
                                  << true;
        QTest::newRow("disable switch") << CRB::makeDisableRule(QString(), Screen, 1, QString(),
                                                                QStringLiteral("snapping"), CRB::kContextBandBase)
                                        << true;
        QTest::newRow("other desktop") << scrollingOn(2) << false;
        QTest::newRow("every desktop") << scrollingOn(0) << false;

        Rule floating;
        floating.id = QUuid::createUuid();
        floating.name = QStringLiteral("Float on a desktop");
        floating.priority = 500;
        floating.match = PhosphorRules::MatchExpression::makeLeaf(PhosphorRules::Field::VirtualDesktop,
                                                                  PhosphorRules::Operator::Equals, 1);
        PhosphorRules::RuleAction action;
        action.type = QString(PhosphorEngineRules::ActionType::Float);
        floating.actions.append(action);
        QTest::newRow("window rule") << floating << false;
    }

    void contextSettingsNameDesktop()
    {
        QFETCH(Rule, rule);
        QFETCH(bool, keeps);
        QCOMPARE(PhosphorEngineRuntime::contextSettingsNameDesktop({rule}, 1), keeps);
    }
};

QTEST_GUILESS_MAIN(TestWorkspaceReapRules)
#include "test_workspace_reap_rules.moc"
