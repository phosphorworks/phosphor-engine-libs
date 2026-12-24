// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The golden test of the rule vocabulary. data/rules-golden/rules.json is a
// rules file with one rule for each registered action type, written by the
// library tree before the vocabulary moved. expected.json records what that
// tree did with it: the descriptor of each type, the slots that each query
// resolves under each terminal scope, and the validation codes of each rule.
// A change to where the vocabulary lives must leave all of this as it is, so
// that the rules files of users keep loading and give the same result.
// One value is newer: the default weight of the tab labels is 600, not 700.

#include <PhosphorEngineRules/MatchFields.h>
#include <PhosphorEngineRules/Registration.h>
#include <PhosphorRules/FieldRegistry.h>
#include <PhosphorRules/MatchExpression.h>
#include <PhosphorRules/MatchTypes.h>
#include <PhosphorRules/Rule.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorRules/RuleEvaluator.h>
#include <PhosphorRules/RuleSet.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorRules/WindowQuery.h>

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>

using namespace PhosphorRules;

namespace {

QString goldenPath(const QString& name)
{
    return QStringLiteral(PHOSPHOR_RULES_GOLDEN_DIR "/") + name;
}

QJsonObject readObject(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    return QJsonDocument::fromJson(file.readAll()).object();
}

QJsonArray sorted(QStringList list)
{
    std::sort(list.begin(), list.end());
    return QJsonArray::fromStringList(list);
}

QJsonObject descriptorSnapshot(const ActionDescriptor& d)
{
    QJsonArray params;
    for (const ParamSchema& p : d.params) {
        QJsonObject o{{QStringLiteral("key"), p.key}, {QStringLiteral("kind"), p.kind}};
        if (p.min) {
            o.insert(QStringLiteral("min"), *p.min);
        }
        if (p.max) {
            o.insert(QStringLiteral("max"), *p.max);
        }
        if (p.scale) {
            o.insert(QStringLiteral("scale"), *p.scale);
        }
        if (p.defaultDisplay) {
            o.insert(QStringLiteral("defaultDisplay"), *p.defaultDisplay);
        }
        if (!p.enumWireValues.isEmpty()) {
            o.insert(QStringLiteral("enum"), QJsonArray::fromStringList(p.enumWireValues));
        }
        params.append(o);
    }
    return QJsonObject{
        {QStringLiteral("domain"),
         d.domain == ActionDomain::Context ? QStringLiteral("context") : QStringLiteral("window")},
        {QStringLiteral("terminal"), d.terminal},
        {QStringLiteral("allowedKeys"), sorted(d.allowedKeys)},
        {QStringLiteral("params"), params},
        {QStringLiteral("userAuthorable"), d.userAuthorable},
        {QStringLiteral("category"), d.category},
        {QStringLiteral("displayOrder"), d.displayOrder},
        {QStringLiteral("tags"), sorted(d.tags)},
    };
}

/// The queries the snapshot resolves: three windowless contexts and windows of
/// eleven apps, each on one of the three screens.
QList<QPair<QString, WindowQuery>> goldenQueries()
{
    const QStringList screens{QStringLiteral("DP-1"), QStringLiteral("DP-2"), QStringLiteral("HDMI-1")};
    const QStringList modes{QStringLiteral("snapping"), QStringLiteral("tiling"), QStringLiteral("scrolling")};
    QStringList apps{QStringLiteral("org.example.alpha"), QStringLiteral("org.example.beta"),
                     QStringLiteral("org.example.gamma")};
    // One app for each exclusion: a rule with the exclusion alone, and a rule
    // with the exclusion beside every other action.
    for (const QLatin1StringView terminal :
         {QLatin1StringView("exclude"), QLatin1StringView("excludeAnimations"), QLatin1StringView("excludeDecorations"),
          QLatin1StringView("excludePlacement")}) {
        apps.append(QStringLiteral("org.example.excluded-") + terminal);
        apps.append(QStringLiteral("org.example.mixed-") + terminal);
    }
    QList<QPair<QString, WindowQuery>> out;
    for (int s = 0; s < screens.size(); ++s) {
        WindowQuery context;
        context.screenId = screens.at(s);
        context.virtualDesktop = s + 1;
        context.registeredValues.insert(PhosphorEngineRules::MatchField::Mode, modes.at(s));
        out.append({QStringLiteral("context:") + screens.at(s), context});
        for (int a = 0; a < apps.size(); ++a) {
            WindowQuery window = context;
            window.appId = apps.at(a);
            window.windowClass = apps.at(a);
            window.title = QStringLiteral("Window");
            window.registeredValues.insert(PhosphorEngineRules::MatchField::IsFloating, false);
            out.append({QStringLiteral("window:") + apps.at(a) + QLatin1Char('@') + screens.at(s), window});
        }
    }
    return out;
}

QJsonObject resolvedSnapshot(const ResolvedActions& resolved)
{
    QJsonObject slots;
    const QStringList filled = resolved.filledSlots();
    for (const QString& slot : filled) {
        slots.insert(slot, resolved.slot(slot)->toJson());
    }
    return QJsonObject{{QStringLiteral("excluded"), resolved.isExcluded()}, {QStringLiteral("slots"), slots}};
}

/// What a rule set does: the descriptor of every registered type, the
/// resolution of every golden query under each terminal scope that a consumer
/// sets, and the validation codes of every rule.
QJsonObject evaluationSnapshot(const RuleSet& set)
{
    const ActionRegistry& registry = ActionRegistry::instance();
    QJsonObject descriptors;
    QStringList types = registry.registeredTypes();
    std::sort(types.begin(), types.end());
    for (const QString& type : std::as_const(types)) {
        descriptors.insert(type, descriptorSnapshot(*registry.descriptor(type)));
    }

    // The terminal scopes, by their wire strings so that this file needs no
    // vocabulary header: every terminal (no scope), the blanket exclusion
    // alone, and the two scoped exclusions with it.
    const QList<QPair<QString, QSet<QString>>> scopes{
        {QStringLiteral("all"), {}},
        {QStringLiteral("exclude"), {QStringLiteral("exclude")}},
        {QStringLiteral("excludePlacement"), {QStringLiteral("exclude"), QStringLiteral("excludePlacement")}},
        {QStringLiteral("excludeAnimations"), {QStringLiteral("exclude"), QStringLiteral("excludeAnimations")}},
    };
    QJsonObject resolutions;
    for (const auto& [scopeName, scope] : scopes) {
        RuleEvaluator evaluator(set);
        if (!scope.isEmpty()) {
            evaluator.setTerminalActionScope(scope);
        }
        QJsonObject perQuery;
        for (const auto& [name, query] : goldenQueries()) {
            perQuery.insert(name, resolvedSnapshot(evaluator.resolve(query)));
        }
        resolutions.insert(scopeName, perQuery);
    }

    QJsonObject issues;
    for (const Rule& rule : set.rules()) {
        QJsonArray codes;
        const QList<ValidationIssue> list = rule.validationIssues();
        for (const ValidationIssue& issue : list) {
            codes.append(QJsonObject{{QStringLiteral("code"), static_cast<int>(issue.code)},
                                     {QStringLiteral("action"), issue.actionIndex}});
        }
        issues.insert(rule.name, codes);
    }

    return QJsonObject{{QStringLiteral("descriptors"), descriptors},
                       {QStringLiteral("resolutions"), resolutions},
                       {QStringLiteral("validation"), issues}};
}

int actionCount(const QJsonObject& rulesFile)
{
    int count = 0;
    const QJsonArray rules = rulesFile.value(QStringLiteral("rules")).toArray();
    for (const QJsonValue& rule : rules) {
        count += rule.toObject().value(QStringLiteral("actions")).toArray().size();
    }
    return count;
}

int actionCount(const RuleSet& set)
{
    int count = 0;
    for (const Rule& rule : set.rules()) {
        count += rule.actions.size();
    }
    return count;
}

} // namespace

class TestRulesGolden : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    /// The vocabulary is registered as a host registers it. The data of this
    /// test does not change with the move: that is the point of it.
    void initTestCase()
    {
        PhosphorEngineRules::registerAllActions(ActionRegistry::instance());
        PhosphorEngineRules::registerPlacementFields(FieldRegistry::instance());
    }

    /// Every rule and every action of the golden file loads, and writing the
    /// set again gives the same JSON.
    void goldenFileLoadsAndRoundTrips()
    {
        const QJsonObject file = readObject(goldenPath(QStringLiteral("rules.json")));
        QVERIFY(!file.isEmpty());
        const auto set = RuleSet::loadFromFile(goldenPath(QStringLiteral("rules.json")));
        QVERIFY(set.has_value());
        QCOMPARE(set->rules().size(), file.value(QStringLiteral("rules")).toArray().size());
        QCOMPARE(actionCount(*set), actionCount(file));
        QCOMPARE(set->toJson(), file);
    }

    /// A store opened on the golden file and saved writes the same rules
    /// back, as the daemon does on every change.
    void storeSavesTheGoldenFileUnchanged()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("rules.json"));
        QVERIFY(QFile::copy(goldenPath(QStringLiteral("rules.json")), path));
        QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner);

        RuleStore store(path);
        store.load();
        QVERIFY(store.save());
        QCOMPARE(readObject(path), readObject(goldenPath(QStringLiteral("rules.json"))));
    }

    /// The descriptors, the resolutions and the validation codes are the ones
    /// that the tree before the move recorded.
    void evaluationMatchesTheRecordedSnapshot()
    {
        const auto set = RuleSet::loadFromFile(goldenPath(QStringLiteral("rules.json")));
        QVERIFY(set.has_value());
        const QJsonObject expected = readObject(goldenPath(QStringLiteral("expected.json")));
        QVERIFY(!expected.isEmpty());
        const QJsonObject actual = evaluationSnapshot(*set);
        for (const QString& section : expected.keys()) {
            const QJsonObject want = expected.value(section).toObject();
            const QJsonObject got = actual.value(section).toObject();
            for (const QString& key : want.keys()) {
                if (got.value(key) != want.value(key)) {
                    qWarning().noquote() << section << key
                                         << "\nwant:" << QJsonDocument(QJsonObject{{key, want.value(key)}}).toJson()
                                         << "got:" << QJsonDocument(QJsonObject{{key, got.value(key)}}).toJson();
                }
            }
            QCOMPARE(got.keys(), want.keys());
            QCOMPARE(got, want);
        }
        QCOMPARE(actual.keys(), expected.keys());
    }
};

QTEST_MAIN(TestRulesGolden)
#include "test_rules_golden.moc"
