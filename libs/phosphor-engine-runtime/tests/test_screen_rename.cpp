// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The configuration of an output when its id flips between its bare
// and its connector-qualified spelling, as it does when a monitor of the same
// model connects or leaves. The output stays connected, so its rules (modes,
// layouts, disable switches, window rules that name it) and its per-screen
// settings follow the new id, as its virtual screen configuration does.

#include <PhosphorEngineRuntime/ConfigBackends.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/ScreenRenameHold.h>
#include <PhosphorEngineRuntime/ScreenRuleRename.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/SettingsInterfaces.h>

#include <PhosphorEngineRules/ActionParams.h>
#include <PhosphorEngineRules/ActionTypes.h>
#include <PhosphorEngineRules/ContextRuleBridge.h>
#include <PhosphorEngineRules/Registration.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorRules/MatchExpression.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorRules/RuleStore.h>

#include <QDir>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QUuid>

#include <algorithm>
#include <memory>

using PhosphorEngineRuntime::renameScreenRules;
using PhosphorEngineRuntime::ScreenRenameHold;
using PhosphorEngineRuntime::Settings;
using PhosphorRules::Rule;
namespace CRB = PhosphorEngineRules::ContextRuleBridge;

namespace {

const QString Bare = QStringLiteral("TST:Twin:1");
const QString Qualified = QStringLiteral("TST:Twin:1/DP-2");
const QString Sibling = QStringLiteral("TST:Twin:10");

QString vs(const QString& screenId, int index)
{
    return screenId + QStringLiteral("/vs:") + QString::number(index);
}

/// The disable rule and the mode rule of one context.
QList<Rule> contextRules(const QString& screen, int desktop)
{
    return {
        CRB::makeDisableRule(QString(), screen, desktop, QString(), QStringLiteral("snapping"), CRB::kContextBandBase),
        CRB::makeAssignmentRule(QString(), screen, desktop, QString(), QStringLiteral("autotile"), QString(),
                                QStringLiteral("bsp"), CRB::kContextBandBase, QString()),
    };
}

/// A window rule that floats every window on @p screen.
Rule floatOnScreen(const QString& screen)
{
    Rule rule;
    rule.id = QUuid::createUuid();
    rule.name = QStringLiteral("Float on a monitor");
    rule.priority = 500;
    rule.match = PhosphorRules::MatchExpression::makeLeaf(PhosphorRules::Field::ScreenId,
                                                          PhosphorRules::Operator::Equals, screen);
    PhosphorRules::RuleAction action;
    action.type = QString(PhosphorEngineRules::ActionType::Float);
    rule.actions.append(action);
    return rule;
}

/// A window rule that sets the inner gap of @p screen to @p px.
Rule gapOnScreen(const QString& screen, int px)
{
    Rule rule = floatOnScreen(screen);
    rule.name = QStringLiteral("Gap on a monitor");
    rule.actions.clear();
    PhosphorRules::RuleAction action;
    action.type = QString(PhosphorEngineRules::ActionType::SetInnerGap);
    action.params.insert(PhosphorEngineRules::ActionParam::Value, px);
    rule.actions.append(action);
    return rule;
}

/// @p rules sorted by id.
QList<Rule> sortedById(QList<Rule> rules)
{
    std::sort(rules.begin(), rules.end(), [](const Rule& a, const Rule& b) {
        return a.id.toString() < b.id.toString();
    });
    return rules;
}

} // namespace

class TestScreenRename : public QObject
{
    Q_OBJECT

    std::unique_ptr<QTemporaryDir> m_home;

private Q_SLOTS:
    void initTestCase()
    {
        PhosphorEngineRules::registerAllActions(PhosphorRules::ActionRegistry::instance());
        PhosphorPaths::setAppDirectoryName(QStringLiteral("phosphor-engine-runtime-test"));
    }

    // Each case reads and writes its own empty config.json: the default
    // backend's file, in a fresh XDG home.
    void init()
    {
        m_home = std::make_unique<QTemporaryDir>();
        QVERIFY(m_home->isValid());
        for (const char* variable : {"XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_STATE_HOME", "XDG_CACHE_HOME"}) {
            const QString root = m_home->filePath(QString::fromLatin1(variable));
            QVERIFY(QDir().mkpath(root));
            qputenv(variable, QFile::encodeName(root));
        }
    }

    void cleanup()
    {
        m_home.reset();
    }

    void contextRulesFollowTheOutput_data()
    {
        QTest::addColumn<QString>("oldId");
        QTest::addColumn<QString>("newId");
        QTest::addColumn<bool>("virtualScreen");
        QTest::newRow("bare to qualified") << Bare << Qualified << false;
        QTest::newRow("qualified to bare") << Qualified << Bare << false;
        QTest::newRow("bare to qualified, virtual screen") << Bare << Qualified << true;
        QTest::newRow("qualified to bare, virtual screen") << Qualified << Bare << true;
    }

    /// Each context rule of the output moves to the new id, with the id and
    /// the generated name that the bridge gives the new context. The result
    /// is the rule set the output would have had under the new id.
    void contextRulesFollowTheOutput()
    {
        QFETCH(QString, oldId);
        QFETCH(QString, newId);
        QFETCH(bool, virtualScreen);
        const QString from = virtualScreen ? vs(oldId, 1) : oldId;
        const QString to = virtualScreen ? vs(newId, 1) : newId;
        const QList<Rule> rules = contextRules(from, 0) + contextRules(from, 2) + contextRules(Sibling, 2);

        const auto renamed = renameScreenRules(rules, oldId, newId);

        QVERIFY(renamed);
        QCOMPARE(sortedById(*renamed),
                 sortedById(contextRules(to, 0) + contextRules(to, 2) + contextRules(Sibling, 2)));
    }

    /// A window rule that names the output follows it, with its id and name.
    void windowRuleFollowsTheOutput()
    {
        const Rule rule = floatOnScreen(Bare);
        const auto renamed = renameScreenRules({rule}, Bare, Qualified);
        QVERIFY(renamed);
        QCOMPARE(renamed->size(), 1);
        QCOMPARE(renamed->first().id, rule.id);
        QCOMPARE(renamed->first().name, rule.name);
        QCOMPARE(renamed->first().match, floatOnScreen(Qualified).match);
    }

    /// A screen leaf inside an Any or a None group follows the output too.
    /// The other leaves and the kind of each group stay.
    void nestedScreenLeavesFollowTheOutput()
    {
        using PhosphorRules::Field;
        using PhosphorRules::MatchExpression;
        using PhosphorRules::Operator;
        const auto leaf = [](const QString& screen) {
            return MatchExpression::makeLeaf(Field::ScreenId, Operator::Equals, screen);
        };
        const MatchExpression other = MatchExpression::makeLeaf(Field::ScreenId, Operator::Equals, Sibling);
        Rule rule = floatOnScreen(Bare);
        rule.match = MatchExpression::makeAny({other, MatchExpression::makeNone({leaf(Bare)})});

        const auto renamed = renameScreenRules({rule}, Bare, Qualified);

        QVERIFY(renamed);
        QCOMPARE(renamed->first().match,
                 MatchExpression::makeAny({other, MatchExpression::makeNone({leaf(Qualified)})}));
    }

    /// Another output, also one whose id only shares the prefix, and a rule
    /// in connector form keep their rules: nothing changes.
    void otherOutputsKeepTheirRules()
    {
        const QList<Rule> rules =
            contextRules(Sibling, 1) + contextRules(QStringLiteral("DP-1"), 1) + QList<Rule>{floatOnScreen(Sibling)};
        QVERIFY(!renameScreenRules(rules, Bare, Qualified));
    }

    /// A context rule left under the new id from an earlier time gives way to
    /// the rule that the output used until now.
    void movedRuleReplacesAStaleRuleUnderTheNewId()
    {
        QList<Rule> stale = contextRules(Qualified, 1);
        stale[1] = CRB::makeAssignmentRule(QString(), Qualified, 1, QString(), QStringLiteral("scrolling"), QString(),
                                           QString(), CRB::kContextBandBase, QString());
        const auto renamed = renameScreenRules(stale + contextRules(Bare, 1), Bare, Qualified);
        QVERIFY(renamed);
        QCOMPARE(sortedById(*renamed), sortedById(contextRules(Qualified, 1)));
    }

    /// The same with a rule that the bridge did not mint, on either side: the
    /// kind of setting and the tuple decide, not the id.
    void movedHandBuiltRuleReplacesAStaleRuleOfTheSameKind()
    {
        const auto handBuilt = [](const QString& screen, const char* algorithm) {
            Rule rule = CRB::makeAssignmentRule(QString(), screen, 1, QString(), QStringLiteral("autotile"), QString(),
                                                QString::fromLatin1(algorithm), CRB::kContextBandBase, QString());
            rule.id = QUuid::createUuid();
            rule.name = QStringLiteral("My tiling");
            return rule;
        };
        const Rule staleMinted = contextRules(Qualified, 1).at(1);
        const Rule movedHandBuilt = handBuilt(Bare, "bsp");
        auto renamed = renameScreenRules({staleMinted, movedHandBuilt}, Bare, Qualified);
        QVERIFY(renamed);
        QCOMPARE(renamed->size(), 1);
        QCOMPARE(renamed->first().id, movedHandBuilt.id);
        QCOMPARE(renamed->first().match, handBuilt(Qualified, "bsp").match);

        const Rule staleHandBuilt = handBuilt(Qualified, "columns");
        const Rule movedMinted = contextRules(Bare, 1).at(1);
        renamed = renameScreenRules({staleHandBuilt, movedMinted}, Bare, Qualified);
        QVERIFY(renamed);
        QCOMPARE(*renamed, QList<Rule>{contextRules(Qualified, 1).at(1)});

        // A disable switch is another kind of setting and stays.
        const Rule staleDisable = contextRules(Qualified, 1).at(0);
        renamed = renameScreenRules({staleDisable, movedHandBuilt}, Bare, Qualified);
        QVERIFY(renamed);
        QCOMPARE(renamed->size(), 2);

        // So is a context setting of another domain, such as a gap of the
        // tuple, built by hand.
        Rule handBuiltGap;
        handBuiltGap.id = QUuid::createUuid();
        handBuiltGap.name = QStringLiteral("My gap");
        handBuiltGap.priority = CRB::kContextBandBase;
        handBuiltGap.match = CRB::makeContextMatch(Qualified, 1, QString());
        handBuiltGap.actions = gapOnScreen(Qualified, 7).actions;
        renamed = renameScreenRules({handBuiltGap, movedHandBuilt}, Bare, Qualified);
        QVERIFY(renamed);
        QCOMPARE(renamed->size(), 2);
        QCOMPARE(renamed->first(), handBuiltGap);
    }

    /// Every context setting of the tuple gets the new tuple's generated name
    /// and minted id, not only an assignment or a disable switch.
    void otherContextSettingsGetTheNewName()
    {
        Rule gap;
        gap.id = QUuid::createUuid();
        gap.name = CRB::contextRuleName(Bare, 1, QString());
        gap.priority = CRB::kContextBandBase;
        gap.match = CRB::makeContextMatch(Bare, 1, QString());
        gap.actions = gapOnScreen(Bare, 7).actions;
        // A minted assignment whose assignment actions the user took away.
        Rule emptied = contextRules(Bare, 2).at(1);
        emptied.actions = gap.actions;

        const auto renamed = renameScreenRules({gap, emptied}, Bare, Qualified);
        QVERIFY(renamed);
        QCOMPARE(renamed->size(), 2);
        QCOMPARE(renamed->at(0).name, CRB::contextRuleName(Qualified, 1, QString()));
        QCOMPARE(renamed->at(0).id, gap.id);
        QCOMPARE(renamed->at(1).id, CRB::assignmentRuleIdFor(Qualified, 2, QString()));
    }

    /// A rule that routes windows to the output, or to a virtual screen of it,
    /// routes them to the new id. A route to another output stays.
    void routesToTheOutputFollowIt()
    {
        const auto route = [](const QString& target) {
            Rule rule;
            rule.id = QUuid::createUuid();
            rule.name = QStringLiteral("Mail to a monitor");
            rule.priority = 500;
            rule.match = PhosphorRules::MatchExpression::makeLeaf(
                PhosphorRules::Field::AppId, PhosphorRules::Operator::Equals, QStringLiteral("org.example.mail"));
            PhosphorRules::RuleAction action;
            action.type = QString(PhosphorEngineRules::ActionType::RouteToScreen);
            action.params.insert(PhosphorEngineRules::ActionParam::TargetScreenId, target);
            rule.actions.append(action);
            return rule;
        };
        const Rule toOutput = route(Bare);
        const Rule toVirtual = route(vs(Bare, 1));
        const Rule toSibling = route(Sibling);
        const auto renamed = renameScreenRules({toOutput, toVirtual, toSibling}, Bare, Qualified);
        QVERIFY(renamed);
        const auto targetOf = [](const Rule& rule) {
            return rule.actions.first().params.value(PhosphorEngineRules::ActionParam::TargetScreenId).toString();
        };
        QCOMPARE(renamed->size(), 3);
        QCOMPARE(targetOf(renamed->at(0)), Qualified);
        QCOMPARE(renamed->at(0).id, toOutput.id);
        QCOMPARE(targetOf(renamed->at(1)), vs(Qualified, 1));
        QCOMPARE(renamed->at(2), toSibling);
    }

    /// The per-screen overrides of the output and its virtual screens follow
    /// the new id in each of the four stores, and each store says that it
    /// changed. A moved gap is a change for snapping too. Another output keeps
    /// its own, and the flip back returns them.
    void perScreenSettingsFollowTheOutput()
    {
        const auto backend = PhosphorEngineRuntime::createDefaultConfigBackend();
        Settings settings(backend.get(), nullptr, nullptr, nullptr);
        stageAllStores(settings, Bare);
        stageAllStores(settings, vs(Bare, 1));
        settings.setPerScreenAutotileSetting(Sibling, masterCountKey(), 4);
        const PerScreen before = PerScreen::of(settings, Bare);
        const PerScreen beforeVirtual = PerScreen::of(settings, vs(Bare, 1));
        const PerScreen sibling = PerScreen::of(settings, Sibling);
        QVERIFY(before.allSet());
        QVERIFY(beforeVirtual.allSet());
        QSignalSpy zoneSelector(&settings, &Settings::perScreenZoneSelectorSettingsChanged);
        QSignalSpy stripSelector(&settings, &Settings::perScreenScrollingZoneSelectorSettingsChanged);
        QSignalSpy autotile(&settings, &Settings::perScreenAutotileSettingsChanged);
        QSignalSpy snapping(&settings, &Settings::perScreenSnappingSettingsChanged);
        QSignalSpy scrolling(&settings, &Settings::perScreenScrollingSettingsChanged);
        QSignalSpy changed(&settings, &Settings::settingsChanged);

        ScreenRenameHold::renamePerScreenSettings(settings, Bare, Qualified);

        QCOMPARE(PerScreen::of(settings, Qualified), before);
        QCOMPARE(PerScreen::of(settings, vs(Qualified, 1)), beforeVirtual);
        QCOMPARE(PerScreen::of(settings, Bare), PerScreen{});
        QCOMPARE(PerScreen::of(settings, vs(Bare, 1)), PerScreen{});
        QCOMPARE(PerScreen::of(settings, Sibling), sibling);
        for (const QSignalSpy* spy : {&zoneSelector, &stripSelector, &autotile, &snapping, &scrolling, &changed}) {
            QCOMPARE(spy->size(), 1);
        }

        ScreenRenameHold::renamePerScreenSettings(settings, Qualified, Bare);
        QCOMPARE(PerScreen::of(settings, Bare), before);
    }

    /// A moved tiling override with no gap in it is no change for snapping,
    /// and a flip that moves nothing says nothing.
    void snappingHearsOnlyOfAMovedGap()
    {
        const auto backend = PhosphorEngineRuntime::createDefaultConfigBackend();
        Settings settings(backend.get(), nullptr, nullptr, nullptr);
        settings.setPerScreenAutotileSetting(Bare, masterCountKey(), 3);
        QSignalSpy autotile(&settings, &Settings::perScreenAutotileSettingsChanged);
        QSignalSpy snapping(&settings, &Settings::perScreenSnappingSettingsChanged);
        QSignalSpy changed(&settings, &Settings::settingsChanged);

        ScreenRenameHold::renamePerScreenSettings(settings, Bare, Qualified);
        QCOMPARE(autotile.size(), 1);
        QCOMPARE(snapping.size(), 0);

        ScreenRenameHold::renamePerScreenSettings(settings, Sibling, QStringLiteral("TST:Other:2"));
        QCOMPARE(autotile.size(), 1);
        QCOMPARE(changed.size(), 1);
    }

    /// During a screen rename, the signals of the moved overrides and of a
    /// gap rule write wait for the outermost ScreenRenameHold::end, and then go
    /// once each. Outside a rename, a gap rule write signals at once.
    void heldSignalsWaitForTheEndOfTheRename()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        PhosphorRules::RuleStore store(dir.filePath(QStringLiteral("rules.json")));
        store.load();
        const auto backend = PhosphorEngineRuntime::createDefaultConfigBackend();
        Settings settings(backend.get(), nullptr, &store, nullptr);
        stageAllStores(settings, Bare);
        QSignalSpy zoneSelector(&settings, &Settings::perScreenZoneSelectorSettingsChanged);
        QSignalSpy stripSelector(&settings, &Settings::perScreenScrollingZoneSelectorSettingsChanged);
        QSignalSpy autotile(&settings, &Settings::perScreenAutotileSettingsChanged);
        QSignalSpy snapping(&settings, &Settings::perScreenSnappingSettingsChanged);
        QSignalSpy scrolling(&settings, &Settings::perScreenScrollingSettingsChanged);
        QSignalSpy changed(&settings, &Settings::settingsChanged);
        const QList<QSignalSpy*> spies{&zoneSelector, &stripSelector, &autotile, &snapping, &scrolling, &changed};

        ScreenRenameHold::begin(settings);
        ScreenRenameHold::begin(settings);
        store.setAllRules({gapOnScreen(Qualified, 9)});
        ScreenRenameHold::renamePerScreenSettings(settings, Bare, Qualified);
        ScreenRenameHold::end(settings);
        for (const QSignalSpy* spy : spies) {
            QCOMPARE(spy->size(), 0);
        }
        QCOMPARE(PerScreen::of(settings, Bare), PerScreen{});

        ScreenRenameHold::end(settings);
        for (const QSignalSpy* spy : spies) {
            QCOMPARE(spy->size(), 1);
        }

        // An unpaired end holds and sends nothing.
        ScreenRenameHold::end(settings);
        QCOMPARE(changed.size(), 1);

        store.setAllRules({gapOnScreen(Qualified, 11)});
        QCOMPARE(snapping.size(), 2);
        QCOMPARE(changed.size(), 2);
    }

    /// The outermost begin reads what another process saved, before any
    /// store moves. That reload's settingsChanged waits for the end of the
    /// rename too. A property's own signal goes at once.
    void beginReadsTheDiskAndHoldsTheReload()
    {
        const auto backend = PhosphorEngineRuntime::createDefaultConfigBackend();
        Settings settings(backend.get(), nullptr, nullptr, nullptr);
        const bool initial = settings.zoneSpanEnabled();
        QVERIFY(settings.save());
        {
            const auto otherBackend = PhosphorEngineRuntime::createDefaultConfigBackend();
            Settings other(otherBackend.get(), nullptr, nullptr, nullptr);
            other.setZoneSpanEnabled(!initial);
            QVERIFY(other.save());
        }
        QSignalSpy property(&settings, &Settings::zoneSpanEnabledChanged);
        QSignalSpy changed(&settings, &Settings::settingsChanged);

        ScreenRenameHold::begin(settings);
        QCOMPARE(settings.zoneSpanEnabled(), !initial);
        QCOMPARE(property.size(), 1);
        QCOMPARE(changed.size(), 0);

        ScreenRenameHold::end(settings);
        QCOMPARE(changed.size(), 1);
    }

    /// The disable lists name the screen. The rule rename changes them, and
    /// the end of the rename says so once for each list that changed.
    void disableListsAnnounceTheRename()
    {
        using Mode = PhosphorZones::AssignmentEntry::Mode;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        PhosphorRules::RuleStore store(dir.filePath(QStringLiteral("rules.json")));
        store.load();
        const auto backend = PhosphorEngineRuntime::createDefaultConfigBackend();
        Settings settings(backend.get(), nullptr, &store, nullptr);
        settings.setDisabledMonitors(Mode::Autotile, {Bare, Sibling});
        QSignalSpy monitors(&settings, &Settings::disabledMonitorsChanged);
        QSignalSpy changed(&settings, &Settings::settingsChanged);

        ScreenRenameHold::begin(settings);
        const auto renamed = renameScreenRules(store.ruleSet().rules(), Bare, Qualified);
        QVERIFY(renamed);
        store.setAllRules(*renamed);
        // A disable-list write during the rename waits for the end too.
        settings.setDisabledMonitors(Mode::Snapping, {Sibling});
        QCOMPARE(monitors.size(), 0);
        QCOMPARE(changed.size(), 0);
        ScreenRenameHold::end(settings);

        QCOMPARE(monitors.size(), 2);
        QCOMPARE(monitors.at(0).first().value<Mode>(), Mode::Snapping);
        QCOMPARE(monitors.at(1).first().value<Mode>(), Mode::Autotile);
        QCOMPARE(changed.size(), 1);
        QStringList now = settings.disabledMonitors(Mode::Autotile);
        now.sort();
        QStringList expected{Qualified, Sibling};
        expected.sort();
        QCOMPARE(now, expected);

        // A rename that leaves the lists alone says nothing about them.
        ScreenRenameHold::begin(settings);
        ScreenRenameHold::end(settings);
        QCOMPARE(monitors.size(), 2);
        QCOMPARE(changed.size(), 1);
    }

    /// With unsaved local writes, the begin keeps them and reads nothing
    /// from the disk.
    void beginKeepsUnsavedWrites()
    {
        const auto backend = PhosphorEngineRuntime::createDefaultConfigBackend();
        Settings settings(backend.get(), nullptr, nullptr, nullptr);
        const bool initial = settings.zoneSpanEnabled();
        QVERIFY(settings.save());
        {
            const auto otherBackend = PhosphorEngineRuntime::createDefaultConfigBackend();
            Settings other(otherBackend.get(), nullptr, nullptr, nullptr);
            other.setZoneSpanEnabled(!initial);
            other.setToggleActivation(!other.toggleActivation());
            QVERIFY(other.save());
        }
        const bool toggle = settings.toggleActivation();
        settings.setShowZoneNumbers(!settings.showZoneNumbers());

        ScreenRenameHold::begin(settings);
        QCOMPARE(settings.toggleActivation(), toggle);
        ScreenRenameHold::end(settings);
    }

    /// A Settings object that goes while a hold is open takes its hold with
    /// it. A new object afterwards, even at the same address, holds nothing.
    void destroyedSettingsTakesItsHold()
    {
        const auto backend = PhosphorEngineRuntime::createDefaultConfigBackend();
        {
            Settings gone(backend.get(), nullptr, nullptr, nullptr);
            ScreenRenameHold::begin(gone);
            ScreenRenameHold::begin(gone);
        }
        for (int i = 0; i < 4; ++i) {
            Settings settings(backend.get(), nullptr, nullptr, nullptr);
            QSignalSpy changed(&settings, &Settings::settingsChanged);
            stageAllStores(settings, Bare);
            const qsizetype staged = changed.size();
            ScreenRenameHold::renamePerScreenSettings(settings, Bare, Qualified);
            QCOMPARE(changed.size(), staged + 1);
            ScreenRenameHold::renamePerScreenSettings(settings, Qualified, Bare);
            QCOMPARE(changed.size(), staged + 2);
        }
    }

    /// A named workspace pinned to the output or to a virtual screen of it
    /// keeps its pin under the new id. A pin to another output stays. The
    /// change is said once, with the hold of a rename.
    void namedWorkspacePinsFollowTheOutput()
    {
        using PhosphorEngineRuntime::ConfigDefaults;
        const auto backend = PhosphorEngineRuntime::createDefaultConfigBackend();
        Settings settings(backend.get(), nullptr, nullptr, nullptr);
        const auto entry = [](const QString& name, const QString& output) {
            return QVariantMap{{ConfigDefaults::namedEntryIdField(), QUuid::createUuid().toString()},
                               {ConfigDefaults::namedEntryNameField(), name},
                               {ConfigDefaults::namedEntryOutputField(), output}};
        };
        settings.setWorkspacesNamedEntries(
            {entry(QStringLiteral("Mail"), Bare), entry(QStringLiteral("Code"), vs(Bare, 1)),
             entry(QStringLiteral("Chat"), Sibling), entry(QStringLiteral("Free"), QString())});
        const auto pins = [&settings]() {
            QStringList out;
            for (const QVariant& value : settings.workspacesNamedEntries()) {
                out.append(value.toMap().value(ConfigDefaults::namedEntryOutputField()).toString());
            }
            return out;
        };
        QSignalSpy named(&settings, &Settings::workspacesNamedEntriesChanged);
        QSignalSpy changed(&settings, &Settings::settingsChanged);

        ScreenRenameHold::begin(settings);
        ScreenRenameHold::renamePerScreenSettings(settings, Bare, Qualified);
        QCOMPARE(named.size(), 0);
        QCOMPARE(changed.size(), 0);
        ScreenRenameHold::end(settings);

        QCOMPARE(pins(), (QStringList{Qualified, vs(Qualified, 1), Sibling, QString()}));
        QCOMPARE(named.size(), 1);
        QCOMPARE(changed.size(), 1);
    }

    /// After a save, a new settings object reads the overrides under the new
    /// id and none under the old one.
    void renamedSettingsSurviveASave()
    {
        PerScreen before;
        {
            const auto backend = PhosphorEngineRuntime::createDefaultConfigBackend();
            Settings settings(backend.get(), nullptr, nullptr, nullptr);
            stageAllStores(settings, Bare);
            before = PerScreen::of(settings, Bare);
            ScreenRenameHold::renamePerScreenSettings(settings, Bare, Qualified);
            QVERIFY(settings.save());
        }
        const auto backend = PhosphorEngineRuntime::createDefaultConfigBackend();
        Settings reloaded(backend.get(), nullptr, nullptr, nullptr);
        QCOMPARE(PerScreen::of(reloaded, Qualified), before);
        QCOMPARE(PerScreen::of(reloaded, Bare), PerScreen{});
    }

private:
    static QString masterCountKey()
    {
        return QString::fromLatin1(PhosphorEngineRuntime::PerScreenAutotileKey::MasterCount);
    }

    /// The four per-screen stores of one screen.
    struct PerScreen
    {
        QVariantMap zoneSelector;
        QVariantMap stripSelector;
        QVariantMap autotile;
        QVariantMap scrolling;

        static PerScreen of(const Settings& settings, const QString& screenId)
        {
            return {settings.getPerScreenZoneSelectorSettings(screenId),
                    settings.getPerScreenScrollingZoneSelectorSettings(screenId),
                    settings.getPerScreenAutotileSettings(screenId), settings.getPerScreenScrollingSettings(screenId)};
        }
        bool allSet() const
        {
            return !zoneSelector.isEmpty() && !stripSelector.isEmpty() && !autotile.isEmpty() && !scrolling.isEmpty();
        }
        bool operator==(const PerScreen&) const = default;
    };

    /// One override in each store of @p screenId, a gap among them.
    static void stageAllStores(Settings& settings, const QString& screenId)
    {
        using namespace PhosphorEngineRuntime;
        const QString maxRows = QString::fromLatin1(ZoneSelectorConfigKey::MaxRows);
        settings.setPerScreenZoneSelectorSetting(screenId, maxRows, 3);
        settings.setPerScreenScrollingZoneSelectorSetting(screenId,
                                                          QString::fromLatin1(ZoneSelectorConfigKey::Position), 2);
        settings.setPerScreenAutotileSetting(screenId, QString::fromLatin1(PerScreenAutotileKey::InnerGap), 12);
        settings.setPerScreenScrollingSetting(
            screenId, QString::fromLatin1(PerScreenScrollingKey::DefaultColumnWidthPresetIndex), 1);
    }
};

QTEST_MAIN(TestScreenRename)
#include "test_screen_rename.moc"
