// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRules/PhosphorEngineRules.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorRules/RuleSet.h>

#include <QList>
#include <QString>
#include <QTest>
#include <QUuid>

#include <array>
#include <cstddef>
#include <cstdint>

using namespace PhosphorEngineRules;
using namespace PhosphorRules;

namespace {

QList<Rule> makeSampleRules()
{
    QList<Rule> rules;
    rules.reserve(16);
    rules.append(ContextRuleBridge::makeAssignmentRule(QStringLiteral("DP-1"), QStringLiteral("DP-1"), 0, QString(),
                                                       QStringLiteral("snapping"), QStringLiteral("layout-a"),
                                                       QString(), 300, QString()));
    rules.append(ContextRuleBridge::makeAssignmentRule(QStringLiteral("DP-1 · Desktop 1"), QStringLiteral("DP-1"), 1,
                                                       QString(), QStringLiteral("autotile"), QString(),
                                                       QStringLiteral("bsp"), 310, QString()));
    rules.append(ContextRuleBridge::makeAssignmentRule(QStringLiteral("DP-1 · Desktop 2"), QStringLiteral("DP-1"), 2,
                                                       QString(), QStringLiteral("scrolling"), QString(), QString(),
                                                       311, QStringLiteral("scroll-1")));
    rules.append(ContextRuleBridge::makeAssignmentRule(
        QStringLiteral("DP-2 · Desktop 3 · Activity"), QStringLiteral("DP-2"), 3, QStringLiteral("act-work"),
        QStringLiteral("snapping"), QStringLiteral("layout-b"), QString(), 320, QString()));
    rules.append(ContextRuleBridge::makeDisableRule(QStringLiteral("Autotile off · DP-1 · Desktop 2"),
                                                    QStringLiteral("DP-1"), 2, QString(), QStringLiteral("autotile"),
                                                    330));

    // Window rules (exclusions and placement)
    for (int i = 0; i < 6; ++i) {
        Rule r;
        r.id = QUuid::createUuid();
        r.name = QStringLiteral("app-%1").arg(i);
        r.enabled = true;
        r.priority = 100 + i;
        r.match = MatchExpression::makeLeaf(Field::AppId, Operator::AppIdMatches,
                                            QStringLiteral("org.example.app%1").arg(i % 4));
        RuleAction a;
        a.type = QString(i % 2 == 0 ? ActionType::ExcludePlacement : ActionType::Float);
        r.actions.append(a);
        rules.append(r);
    }
    return rules;
}

} // namespace

class EngineRulesBenchmarkTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        registerAllActions(ActionRegistry::instance());
        registerPlacementFields(FieldRegistry::instance());
    }

    void contextRuleIdsAndNamesBurst()
    {
        const std::array<QString, 4> screens = {QStringLiteral("DP-1"), QStringLiteral("DP-2"),
                                                QStringLiteral("HDMI-A-1"), QStringLiteral("eDP-1")};
        const QString activity = QStringLiteral("work-activity-1");
        const QString mode = QStringLiteral("autotile");

        uint64_t acc = 0;
        QBENCHMARK {
            uint64_t iterAcc = 0;
            for (int i = 0; i < 2000; ++i) {
                const QString& s = screens[static_cast<std::size_t>(i & 3)];
                const int d = (i % 4);
                const QUuid aId = ContextRuleBridge::assignmentRuleIdFor(s, d, d == 3 ? activity : QString());
                const QUuid dId = ContextRuleBridge::disableRuleIdFor(s, d, QString(), mode);
                const QString name = ContextRuleBridge::contextRuleName(s, d, d == 3 ? activity : QString());
                iterAcc += static_cast<uint64_t>(aId.data1) ^ static_cast<uint64_t>(dId.data1)
                    ^ static_cast<uint64_t>(name.size());
            }
            acc = iterAcc;
        }
        QVERIFY(acc != 0);
    }

    void contextClassifyAndDisableModeBurst()
    {
        const QList<Rule> rules = makeSampleRules();
        uint64_t acc = 0;
        QBENCHMARK {
            uint64_t iterAcc = 0;
            for (int i = 0; i < 2000; ++i) {
                for (const Rule& rule : rules) {
                    const auto axis = ContextRuleBridge::contextAxisFor(rule.match);
                    const auto mode = ContextRuleBridge::disableRuleMode(rule);
                    iterAcc += static_cast<uint64_t>(axis) + (mode ? static_cast<uint64_t>(mode->size()) : 0u);
                }
            }
            acc = iterAcc;
        }
        QVERIFY(acc != 0);
    }

    void remapContextRulesNoopAndMoveBurst()
    {
        const QList<Rule> rules = makeSampleRules();
        ContextRuleBridge::ContextRemap noopRemap;
        noopRemap.desktop = [](int d) {
            return d;
        };
        ContextRuleBridge::ContextRemap shiftRemap;
        shiftRemap.desktop = [](int d) {
            return d == 2 ? 4 : d;
        };

        uint64_t acc = 0;
        QBENCHMARK {
            uint64_t iterAcc = 0;
            for (int i = 0; i < 500; ++i) {
                const auto noChange = ContextRuleBridge::remapContextRules(rules, noopRemap);
                const auto shifted = ContextRuleBridge::remapContextRules(rules, shiftRemap);
                iterAcc += (noChange ? 1u : 0u) + (shifted ? static_cast<uint64_t>(shifted->size()) : 0u);
            }
            acc = iterAcc;
        }
        QVERIFY(acc > 0);
    }

    void exclusionSlicesAndPatternsBurst()
    {
        RuleSet set;
        set.setRules(makeSampleRules());
        uint64_t acc = 0;
        QBENCHMARK {
            uint64_t iterAcc = 0;
            for (int i = 0; i < 1000; ++i) {
                iterAcc += static_cast<uint64_t>(ExclusionRules::excludeRulesFrom(set).count());
                iterAcc += static_cast<uint64_t>(ExclusionRules::excludePlacementRulesFrom(set).count());
                iterAcc += static_cast<uint64_t>(ExclusionRules::applicationExcludePatternsFrom(set).size());
            }
            acc = iterAcc;
        }
        QVERIFY(acc > 0);
    }

    void placementFieldsAndRegistrationBurst()
    {
        ActionRegistry& reg = ActionRegistry::instance();
        uint64_t acc = 0;
        QBENCHMARK {
            uint64_t iterAcc = 0;
            for (int i = 0; i < 100; ++i) {
                iterAcc += static_cast<uint64_t>(placementFieldDefinitions().size());
                registerAllActions(reg);
                iterAcc += static_cast<uint64_t>(reg.registeredTypes().size());
            }
            acc = iterAcc;
        }
        QVERIFY(acc > 0);
    }
};

QTEST_GUILESS_MAIN(EngineRulesBenchmarkTest)
#include "test_enginerules_benchmark.moc"
