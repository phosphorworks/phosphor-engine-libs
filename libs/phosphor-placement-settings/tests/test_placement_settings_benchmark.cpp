// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "config/jsongrouppath.h"
#include "pages/pagekeys.h"
#include "rules/matchexpressiontreemodel.h"
#include "rules/rulemodel.h"
#include "services/stagingservice.h"

#include <PhosphorEngineRules/ActionParams.h>
#include <PhosphorEngineRules/ActionTypes.h>
#include <PhosphorRules/MatchExpression.h>
#include <PhosphorRules/Rule.h>
#include <PhosphorRules/RuleAction.h>

#include <QJsonObject>
#include <QList>
#include <QModelIndex>
#include <QString>
#include <QStringList>
#include <QTest>
#include <QUuid>
#include <QVariantList>
#include <QVariantMap>

#include <cstdint>
#include <utility>
#include <vector>

using namespace PhosphorPlacementSettings;
using namespace PhosphorRules;
using namespace PhosphorEngineRules;

namespace {

QVariantMap makeLeafJson(const QString& field, const QString& op, const QVariant& value)
{
    return QVariantMap{
        {QStringLiteral("field"), field},
        {QStringLiteral("op"), op},
        {QStringLiteral("value"), value},
    };
}

QVariantMap makeNestedTreeJson()
{
    QVariantList deepAny;
    for (int i = 0; i < 6; ++i) {
        deepAny.append(makeLeafJson(QStringLiteral("title"), QStringLiteral("contains"),
                                    QString(QStringLiteral("Dialog-") + QString::number(i))));
    }
    QVariantList midNone;
    for (int i = 0; i < 4; ++i) {
        midNone.append(makeLeafJson(QStringLiteral("windowClass"), QStringLiteral("equals"),
                                    QString(QStringLiteral("skip-") + QString::number(i))));
    }
    QVariantList midAll;
    midAll.append(makeLeafJson(QStringLiteral("appId"), QStringLiteral("appIdMatches"), QStringLiteral("editor")));
    midAll.append(QVariantMap{{QStringLiteral("any"), deepAny}});
    midAll.append(QVariantMap{{QStringLiteral("none"), midNone}});

    QVariantList secondAny;
    for (int i = 0; i < 5; ++i) {
        secondAny.append(makeLeafJson(QStringLiteral("screenId"), QStringLiteral("equals"),
                                      QString(QStringLiteral("DP-") + QString::number(i + 1))));
    }

    QVariantList rootAll;
    rootAll.append(QVariantMap{{QStringLiteral("all"), midAll}});
    rootAll.append(QVariantMap{{QStringLiteral("any"), secondAny}});
    rootAll.append(makeLeafJson(QStringLiteral("isFloating"), QStringLiteral("equals"), false));
    return QVariantMap{{QStringLiteral("all"), rootAll}};
}

QList<Rule> buildMixedRuleSet(int count)
{
    QList<Rule> rules;
    rules.reserve(count);
    for (int i = 0; i < count; ++i) {
        Rule rule;
        rule.id = QUuid::createUuid();
        rule.name = QStringLiteral("Rule ") + QString::number(i);
        rule.enabled = (i % 5) != 0;
        rule.priority = 100 + i;
        switch (i % 4) {
        case 0: {
            rule.match = MatchExpression::makeAll({
                MatchExpression::makeLeaf(Field::ScreenId, Operator::Equals,
                                          QString(QStringLiteral("DP-") + QString::number((i % 3) + 1))),
                MatchExpression::makeLeaf(Field::VirtualDesktop, Operator::Equals, (i % 4) + 1),
            });
            RuleAction a;
            a.type = QString(ActionType::SetEngineMode);
            a.params.insert(ActionParam::Mode, QStringLiteral("autotile"));
            rule.actions = {a};
            break;
        }
        case 1: {
            rule.match = MatchExpression::makeLeaf(Field::AppId, Operator::AppIdMatches,
                                                   QString(QStringLiteral("app-") + QString::number(i)));
            RuleAction a;
            a.type = QString(ActionType::Float);
            rule.actions = {a};
            break;
        }
        case 2: {
            rule.match = MatchExpression::makeLeaf(Field::WindowClass, Operator::Contains,
                                                   QString(QStringLiteral("cls-") + QString::number(i)));
            RuleAction a;
            a.type = QString(ActionType::OverrideAnimationShader);
            a.params.insert(ActionParam::Event, QStringLiteral("window.appearance.open"));
            a.params.insert(ActionParam::EffectId, QStringLiteral("dissolve"));
            rule.actions = {a};
            break;
        }
        default: {
            const MatchExpression any = MatchExpression::makeAny({
                MatchExpression::makeLeaf(Field::Title, Operator::Contains, QStringLiteral("Prefs")),
                MatchExpression::makeLeaf(Field::ScreenId, Operator::Equals, QStringLiteral("HDMI-A-1")),
            });
            const MatchExpression excluded = MatchExpression::makeNone({
                MatchExpression::makeLeaf(Field::ScreenId, Operator::Equals, QStringLiteral("eDP-1")),
            });
            rule.match = MatchExpression::makeAll({
                MatchExpression::makeLeaf(Field::AppId, Operator::AppIdMatches, QStringLiteral("tool")),
                any,
                excluded,
            });
            RuleAction a;
            a.type = QString(ActionType::Float);
            rule.actions = {a};
            break;
        }
        }
        rules.append(std::move(rule));
    }
    return rules;
}

uint64_t walkTreeModel(const MatchExpressionTreeModel& model)
{
    uint64_t acc = static_cast<uint64_t>(model.roleNames().size());
    std::vector<QModelIndex> stack;
    stack.reserve(32);
    const int topRows = model.rowCount({});
    for (int r = 0; r < topRows; ++r) {
        stack.push_back(model.index(r, 0, {}));
    }
    while (!stack.empty()) {
        const QModelIndex idx = stack.back();
        stack.pop_back();
        acc += static_cast<uint64_t>(model.data(idx, MatchExpressionTreeModel::KindRole).toString().size());
        acc += static_cast<uint64_t>(model.data(idx, MatchExpressionTreeModel::FieldWireRole).toString().size());
        acc += static_cast<uint64_t>(model.data(idx, MatchExpressionTreeModel::OpWireRole).toString().size());
        acc += model.data(idx, MatchExpressionTreeModel::IsLastChildRole).toBool() ? 1u : 0u;
        acc += static_cast<uint64_t>(model.data(idx, MatchExpressionTreeModel::DepthRole).toInt());
        acc +=
            static_cast<uint64_t>(model.data(idx, MatchExpressionTreeModel::AncestorIsLastChildRole).toList().size());
        acc += model.data(idx, MatchExpressionTreeModel::HasChildrenRole).toBool() ? 1u : 0u;
        const QModelIndex p = model.parent(idx);
        acc += p.isValid() ? 1u : 0u;
        const int childCount = model.rowCount(idx);
        for (int c = childCount - 1; c >= 0; --c) {
            stack.push_back(model.index(c, 0, idx));
        }
    }
    return acc;
}

} // namespace

class PlacementSettingsBenchmarkTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void matchExpressionTreeModelReadBurst()
    {
        MatchExpressionTreeModel model;
        model.setMatchJson(makeNestedTreeJson());

        uint64_t acc = 0;
        QBENCHMARK {
            uint64_t iterAcc = 0;
            for (int i = 0; i < 2000; ++i) {
                iterAcc += walkTreeModel(model);
            }
            acc = iterAcc;
        }
        QVERIFY(acc > 0);
    }

    void matchExpressionTreeModelRebuildBurst()
    {
        const QVariantMap treeA = makeNestedTreeJson();
        QVariantMap treeB = treeA;
        QVariantList kids = treeB.value(QStringLiteral("all")).toList();
        kids.append(makeLeafJson(QStringLiteral("isSnapped"), QStringLiteral("equals"), true));
        treeB.insert(QStringLiteral("all"), kids);

        MatchExpressionTreeModel model;
        uint64_t acc = 0;
        QBENCHMARK {
            uint64_t iterAcc = 0;
            for (int i = 0; i < 1000; ++i) {
                model.setMatchJson((i & 1) == 0 ? treeA : treeB);
                iterAcc += static_cast<uint64_t>(model.rowCount(model.index(0, 0, {})));
            }
            acc = iterAcc;
        }
        QVERIFY(acc > 0);
    }

    void ruleModelDataAndLookupBurst()
    {
        const QList<Rule> rules = buildMixedRuleSet(64);
        RuleModel model;
        model.setRules(rules);

        uint64_t acc = 0;
        QBENCHMARK {
            uint64_t iterAcc = 0;
            for (int iter = 0; iter < 200; ++iter) {
                iterAcc += static_cast<uint64_t>(model.roleNames().size());
                for (int r = 0; r < rules.size(); ++r) {
                    const QModelIndex idx = model.index(r, 0);
                    iterAcc += static_cast<uint64_t>(model.data(idx, RuleModel::IdRole).toString().size());
                    iterAcc += model.data(idx, RuleModel::EnabledRole).toBool() ? 1u : 0u;
                    iterAcc += static_cast<uint64_t>(model.data(idx, RuleModel::PriorityRole).toInt());
                    iterAcc += static_cast<uint64_t>(model.data(idx, RuleModel::SectionRole).toInt());
                    iterAcc += static_cast<uint64_t>(model.data(idx, RuleModel::ConditionCountRole).toInt());
                    iterAcc += static_cast<uint64_t>(model.data(idx, RuleModel::ActionCountRole).toInt());
                    iterAcc += model.data(idx, RuleModel::IsCompositeRole).toBool() ? 1u : 0u;
                    iterAcc += static_cast<uint64_t>(model.data(idx, RuleModel::ValidationIssueCountRole).toInt());
                    iterAcc += static_cast<uint64_t>(model.data(idx, RuleModel::InertAnimationActionCountRole).toInt());
                    iterAcc += model.data(idx, RuleModel::ManagedRole).toBool() ? 1u : 0u;
                    iterAcc += model.contains(rules.at(r).id) ? 1u : 0u;
                }
            }
            acc = iterAcc;
        }
        QVERIFY(acc > 0);
    }

    void ruleModelSectionAndScreenIdsBurst()
    {
        const QList<Rule> rules = buildMixedRuleSet(64);
        uint64_t acc = 0;
        QBENCHMARK {
            uint64_t iterAcc = 0;
            for (int iter = 0; iter < 1000; ++iter) {
                for (const Rule& rule : rules) {
                    iterAcc += static_cast<uint64_t>(RuleModel::sectionFor(rule));
                    iterAcc += static_cast<uint64_t>(RuleModel::screenIdsOf(rule.match).size());
                }
            }
            acc = iterAcc;
        }
        QVERIFY(acc > 0);
    }

    void stagingServiceLookupAndRenumberBurst()
    {
        StagingService staging;
        const QStringList screens = {QStringLiteral("DP-1"), QStringLiteral("DP-2"), QStringLiteral("HDMI-A-1")};
        const QString act;
        for (int s = 0; s < screens.size(); ++s) {
            for (int d = 1; d <= 4; ++d) {
                staging.stageAssignmentEntry(screens.at(s), d, act, 1, QStringLiteral("layout-") + QString::number(d),
                                             QStringLiteral("bsp"));
            }
        }
        for (int slot = 1; slot <= 9; ++slot) {
            staging.stageQuickSlot(QuickSlotModeSnapping, slot, QStringLiteral("snap-") + QString::number(slot));
        }

        QString slotVal;
        uint64_t acc = 0;
        QBENCHMARK {
            uint64_t iterAcc = 0;
            for (int i = 0; i < 20000; ++i) {
                const QString& screen = screens.at(i % 3);
                const int desktop = (i % 4) + 1;
                const auto* entry = staging.stagedAssignmentFor(screen, desktop, act);
                iterAcc += (entry && entry->stagedMode.has_value()) ? 1u : 0u;
                if (staging.stagedQuickSlot(QuickSlotModeSnapping, (i % 9) + 1, slotVal)) {
                    iterAcc += static_cast<uint64_t>(slotVal.size());
                }
            }
            for (int r = 0; r < 100; ++r) {
                // Swap desktops 1 <-> 2 in place twice to return to original state.
                staging.renumberDesktops([](int d) {
                    return d == 1 ? 2 : (d == 2 ? 1 : d);
                });
                staging.renumberDesktops([](int d) {
                    return d == 1 ? 2 : (d == 2 ? 1 : d);
                });
            }
            acc = iterAcc;
        }
        QVERIFY(acc > 0);
    }

    void jsonGroupPathLookupAndMutateBurst()
    {
        QJsonObject leaf;
        leaf.insert(QStringLiteral("durationMs"), 250);
        QJsonObject root;
        const QStringList segs = {QStringLiteral("Placement"), QStringLiteral("Scrolling"),
                                  QStringLiteral("Animations"), QStringLiteral("Fade")};
        setGroupAtSegments(root, segs, leaf);
        const QString dotPath = QStringLiteral("Placement.Scrolling.Animations.Fade");

        uint64_t acc = 0;
        QBENCHMARK {
            uint64_t iterAcc = 0;
            for (int i = 0; i < 5000; ++i) {
                const QJsonObject obj = groupObjectAtPath(root, dotPath);
                iterAcc += static_cast<uint64_t>(obj.value(QStringLiteral("durationMs")).toInt());
            }
            for (int i = 0; i < 1000; ++i) {
                setGroupAtSegments(root, segs, leaf);
                ++iterAcc;
            }
            acc = iterAcc;
        }
        QVERIFY(acc > 0);
    }
};

QTEST_GUILESS_MAIN(PlacementSettingsBenchmarkTest)
#include "test_placement_settings_benchmark.moc"
