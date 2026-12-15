// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The rules of each desktop when KWin's desktop list changes. The rules of a
// desktop that is absent after the change stay in the rule store, so that they
// apply again when the desktop is back. A smaller desktop set at start-up must
// not delete them. The session layout switches and the desktops that each
// layout is allowed on follow their desktops in the same renumber.

#include <PhosphorEngineRuntime/DesktopLayoutRemap.h>
#include <PhosphorEngineRuntime/DesktopRuleRemap.h>

#include <PhosphorEngineRules/ActionTypes.h>
#include <PhosphorEngineRules/ContextRuleBridge.h>
#include <PhosphorEngineRules/Registration.h>
#include <PhosphorRules/MatchExpression.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/Zone.h>

#include <QDir>
#include <QRectF>
#include <QTemporaryDir>
#include <QTest>
#include <QUuid>

#include <memory>

using PhosphorEngine::DesktopRemap;
using PhosphorRules::Rule;
namespace CRB = PhosphorEngineRules::ContextRuleBridge;

namespace {

const QString Screen = QStringLiteral("DP-1");

QStringList ids(const char* letters)
{
    QStringList out;
    for (const char* c = letters; *c; ++c) {
        out.append(QString(QLatin1Char(*c)));
    }
    return out;
}

/// The disable rule and the mode rule of one desktop.
QList<Rule> desktopRules(int desktop)
{
    return {
        CRB::makeDisableRule(QString(), Screen, desktop, QString(), QStringLiteral("snapping"), CRB::kContextBandBase),
        CRB::makeAssignmentRule(QString(), Screen, desktop, QString(), QStringLiteral("autotile"), QString(),
                                QStringLiteral("bsp"), CRB::kContextBandBase, QString()),
    };
}

/// A window rule that floats every window on @p desktop.
Rule floatOnDesktop(int desktop)
{
    Rule rule;
    rule.id = QUuid::createUuid();
    rule.name = QStringLiteral("Float on a desktop");
    rule.priority = 500;
    rule.match = PhosphorRules::MatchExpression::makeLeaf(PhosphorRules::Field::VirtualDesktop,
                                                          PhosphorRules::Operator::Equals, desktop);
    PhosphorRules::RuleAction action;
    action.type = QString(PhosphorEngineRules::ActionType::Float);
    rule.actions.append(action);
    return rule;
}

/// A layout registry over a rule store in a temporary directory, with two
/// layouts.
struct Registry
{
    QTemporaryDir dir;
    std::unique_ptr<PhosphorRules::RuleStore> store;
    std::unique_ptr<PhosphorZones::LayoutRegistry> registry;
    PhosphorZones::Layout* first = nullptr;
    PhosphorZones::Layout* second = nullptr;
    bool dirsMade = false;

    Registry()
    {
        store = std::make_unique<PhosphorRules::RuleStore>(dir.path() + QStringLiteral("/rules.json"));
        registry = std::make_unique<PhosphorZones::LayoutRegistry>(
            store.get(), QStringLiteral("phosphor-engine-runtime-test/layouts"));
        const QString layoutDir = dir.path() + QStringLiteral("/layouts");
        dirsMade = dir.isValid() && QDir().mkpath(layoutDir);
        registry->setLayoutDirectory(layoutDir);
        registry->setSessionOnlyLayoutSwitchProvider([]() {
            return true;
        });
        first = addLayout(QStringLiteral("First"));
        second = addLayout(QStringLiteral("Second"));
    }

    PhosphorZones::Layout* addLayout(const QString& name)
    {
        auto* layout = new PhosphorZones::Layout(name);
        auto* zone = new PhosphorZones::Zone();
        zone->setRelativeGeometry(QRectF(0, 0, 1, 1));
        layout->addZone(zone);
        registry->addLayout(layout);
        return layout;
    }
};

} // namespace

class TestDesktopRuleRemap : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        PhosphorEngineRules::registerAllActions(PhosphorRules::ActionRegistry::instance());
    }

    /// A session with one desktop, after a session with four (no desktop id in
    /// common): the rules of desktops 2 and 4 stay as they are.
    void smallerDesktopSetKeepsTheRulesOfAbsentDesktops()
    {
        const QList<Rule> rules = desktopRules(1) + desktopRules(2) + desktopRules(4) + QList<Rule>{floatOnDesktop(4)};
        const auto remapped =
            PhosphorEngineRuntime::renumberDesktopRules(rules, DesktopRemap::fromIds(ids("ABCD"), ids("X")));
        QVERIFY(!remapped);
    }

    /// The last desktop removed: its number is free, so its rules stay, and
    /// its window rule stays on.
    void lastDesktopRemovedKeepsItsRules()
    {
        const QList<Rule> rules = desktopRules(4) + QList<Rule>{floatOnDesktop(4)};
        QVERIFY(!PhosphorEngineRuntime::renumberDesktopRules(rules, DesktopRemap::removal(4, 4)));
    }

    /// A desktop in the middle removed: the next desktop takes its number and
    /// its rules, and the removed desktop's context rules go.
    void middleDesktopRemovedMovesTheRest()
    {
        const QList<Rule> rules = desktopRules(2) + desktopRules(4);
        const auto remapped = PhosphorEngineRuntime::renumberDesktopRules(rules, DesktopRemap::removal(2, 4));
        QVERIFY(remapped);
        QCOMPARE(remapped->size(), 2);
        for (const Rule& rule : *remapped) {
            QVERIFY(CRB::matchIsExactContext(rule.match, Screen, 3, QString()));
        }
    }

    /// Two desktops removed while the daemon was down: the first number is
    /// taken by the next desktop, the third number is free.
    void twoRemovedKeepsTheFreeNumber()
    {
        const QList<Rule> rules = desktopRules(1) + desktopRules(3);
        const auto remapped =
            PhosphorEngineRuntime::renumberDesktopRules(rules, DesktopRemap::fromIds(ids("ABCD"), ids("BD")));
        QVERIFY(remapped);
        QCOMPARE(remapped->size(), 2);
        for (const Rule& rule : *remapped) {
            QVERIFY(CRB::matchIsExactContext(rule.match, Screen, 3, QString()));
        }
    }

    /// A renumber that moves the rules keeps the session layout switch of a
    /// desktop that only moved, and moves it with its desktop. Desktop 1 of 4
    /// is removed, so desktop 3 is desktop 2 now. Its saved assignment and its
    /// session switch are both on desktop 2 after the renumber.
    void renumberKeepsTheSessionSwitchOfAMovedDesktop()
    {
        Registry r;
        QVERIFY(r.dirsMade);
        r.registry->assignLayout(Screen, 3, QString(), r.first);
        {
            const PhosphorZones::LayoutRegistry::LayoutSwitchScope layoutSwitch(r.registry.get());
            r.registry->assignLayout(Screen, 3, QString(), r.second);
        }
        // The session switch of the removed desktop goes with it.
        {
            const PhosphorZones::LayoutRegistry::LayoutSwitchScope layoutSwitch(r.registry.get());
            r.registry->assignLayout(Screen, 1, QString(), r.first);
        }
        const DesktopRemap remap = DesktopRemap::removal(1, 4);
        const auto rules = PhosphorEngineRuntime::renumberDesktopRules(r.store->ruleSet().rules(), remap);
        QVERIFY(rules);

        PhosphorEngineRuntime::renumberRulesAndSessionLayer(r.store.get(), r.registry.get(), remap, rules,
                                                            /*moveSessionLayer=*/true);

        QCOMPARE(r.registry->sessionAssignmentCount(), 1);
        QVERIFY(r.registry->hasSessionAssignment(Screen, 2, QString()));
        QCOMPARE(r.registry->layoutForScreen(Screen, 2, QString()), r.second);
        QCOMPARE(r.registry->exactContextEntry(Screen, 2, QString()).snappingLayout, r.first->id().toString());
    }

    /// The late start-up renumber leaves the session layer as it is: a session
    /// switch is made in the live numbering. The rule write does not drop it.
    void lateRenumberLeavesTheSessionLayer()
    {
        Registry r;
        QVERIFY(r.dirsMade);
        r.registry->assignLayout(Screen, 3, QString(), r.first);
        {
            const PhosphorZones::LayoutRegistry::LayoutSwitchScope layoutSwitch(r.registry.get());
            r.registry->assignLayout(Screen, 2, QString(), r.second);
        }
        const DesktopRemap remap = DesktopRemap::removal(1, 4);
        const auto rules = PhosphorEngineRuntime::renumberDesktopRules(r.store->ruleSet().rules(), remap);
        QVERIFY(rules);

        PhosphorEngineRuntime::renumberRulesAndSessionLayer(r.store.get(), r.registry.get(), remap, rules,
                                                            /*moveSessionLayer=*/false);

        QVERIFY(r.registry->hasSessionAssignment(Screen, 2, QString()));
        QCOMPARE(r.registry->layoutForScreen(Screen, 2, QString()), r.second);
        QCOMPARE(r.registry->exactContextEntry(Screen, 2, QString()).snappingLayout, r.first->id().toString());
    }

    /// "This layout on desktop 3" follows desktop 3 when desktop 1 goes. The
    /// entry of a removed desktop goes when another desktop holds its number
    /// now, as its context rules do, and stays when its number is free.
    void allowedDesktopsFollowTheirDesktops()
    {
        Registry r;
        QVERIFY(r.dirsMade);
        r.first->setAllowedDesktops({3});
        r.second->setAllowedDesktops({1, 4});

        QCOMPARE(PhosphorEngineRuntime::renumberLayoutAllowedDesktops(*r.registry, DesktopRemap::removal(1, 4)), 2);
        QCOMPARE(r.first->allowedDesktops(), QList<int>{2});
        QCOMPARE(r.second->allowedDesktops(), QList<int>{3});

        // The last desktop removed: its number is free, so the entry stays.
        r.first->setAllowedDesktops({4});
        QCOMPARE(PhosphorEngineRuntime::renumberLayoutAllowedDesktops(*r.registry, DesktopRemap::removal(4, 4)), 0);
        QCOMPARE(r.first->allowedDesktops(), QList<int>{4});
    }

    /// The late start-up renumber moves only the allowed desktops that are
    /// as start-up found them. A layout changed since keeps its list, which
    /// is in the live numbering already.
    void lateRenumberMovesOnlyUnchangedAllowedDesktops()
    {
        Registry r;
        QVERIFY(r.dirsMade);
        r.first->setAllowedDesktops({3});
        r.second->setAllowedDesktops({3});
        const QHash<QUuid, QList<int>> startup{{r.first->id(), {3}}, {r.second->id(), {3}}};
        r.second->setAllowedDesktops({4});

        QCOMPARE(PhosphorEngineRuntime::renumberLayoutAllowedDesktops(
                     *r.registry, DesktopRemap::removal(1, 4),
                     PhosphorEngineRuntime::unchangedStartupAllowedDesktops(startup)),
                 1);
        QCOMPARE(r.first->allowedDesktops(), QList<int>{2});
        QCOMPARE(r.second->allowedDesktops(), QList<int>{4});
    }
};

QTEST_GUILESS_MAIN(TestDesktopRuleRemap)
#include "test_desktop_rule_remap.moc"
