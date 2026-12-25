// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/// A client that sends the rules moves no windows itself. The runtime moves the
/// snapped windows to the zones of the new layout, also when the edit ends a
/// layout switch for the session.

#include <PhosphorEngineRules/ActionTypes.h>
#include <PhosphorEngineRules/ContextRuleBridge.h>
#include <PhosphorEngineRules/MatchFields.h>
#include <PhosphorEngineRules/Registration.h>
#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/LayoutService.h>
#include <PhosphorEngineRuntime/RuleService.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/SnapService.h>
#include <PhosphorEngineRuntime/WindowTracker.h>
#include <PhosphorLayer/ILayerShellTransport.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorPlacement/WindowTrackingService.h>
#include <PhosphorProtocol/ServiceConstants.h>
#include <PhosphorProtocol/WindowTypeEnum.h>
#include <PhosphorRules/FieldRegistry.h>
#include <PhosphorRules/Rule.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorScreens/IPhysicalScreenSource.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/Zone.h>

#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QUuid>
#include <QtTest/QtTest>

#include <memory>

namespace OutsideRuleEditTest {

using PhosphorEngineRuntime::EngineRuntime;
using PhosphorRules::Rule;
using PhosphorScreens::PhysicalScreen;
using PhosphorZones::Layout;
using PhosphorZones::LayoutRegistry;
namespace Bridge = PhosphorEngineRules::ContextRuleBridge;

const QString kScreen = QStringLiteral("Acme:DisplayA:1001");

class OneScreenSource final : public PhosphorScreens::IPhysicalScreenSource
{
    Q_OBJECT
public:
    QVector<PhysicalScreen> screens() const override
    {
        return {primaryScreen()};
    }
    PhysicalScreen primaryScreen() const override
    {
        return PhysicalScreen{
            .name = QStringLiteral("DP-1"),
            .identifier = kScreen,
            .geometry = QRect(0, 0, 2560, 1440),
            .qscreen = nullptr,
        };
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
        return 1;
    }
    void removeCompositorLostCallback(CompositorLostCookie) override
    {
    }
};

} // namespace OutsideRuleEditTest

using namespace OutsideRuleEditTest;

class TestOutsideRuleEdit : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_dir;
    std::unique_ptr<EngineRuntime> m_runtime;
    Layout* m_saved = nullptr;
    Layout* m_switched = nullptr;
    Layout* m_next = nullptr;
    Rule m_rule;

    LayoutRegistry* layouts() const
    {
        return m_runtime->layoutManager();
    }

    Layout* addLayout(const QString& name, qreal width) const
    {
        auto* const layout = new Layout(name, layouts());
        auto* const zone = new PhosphorZones::Zone(layout);
        zone->setRelativeGeometry(QRectF(0, 0, width, 1));
        zone->setZoneNumber(1);
        layout->addZone(zone);
        layouts()->addLayout(layout);
        return layout;
    }

    /// The rule that gives the screen @p layout on @p desktop.
    Rule assignment(const Layout* layout, int desktop) const
    {
        Rule rule =
            Bridge::makeAssignmentRule(QStringLiteral("Saved"), kScreen, desktop, QString(), QStringLiteral("snapping"),
                                       layout->id().toString(), QString(), 100, QString());
        rule.id = m_rule.id;
        return rule;
    }

    /// Send the whole rule set, as the rules page of a settings app does.
    bool send(const QList<Rule>& rules) const
    {
        QJsonArray list;
        for (const Rule& rule : rules) {
            list.append(rule.toJson());
        }
        return m_runtime->ruleService()->setAllRules(
            QString::fromUtf8(QJsonDocument(QJsonObject{{QStringLiteral("rules"), list}}).toJson()));
    }

    Layout* shown() const
    {
        return layouts()->layoutForScreen(kScreen, 1, QString());
    }

    void switchForTheSession(int desktop) const
    {
        const LayoutRegistry::LayoutSwitchScope layoutSwitch(layouts());
        layouts()->assignLayoutById(kScreen, desktop, QString(), m_switched->id().toString());
    }

    /// The zone that holds the window. Each layout has one zone.
    QString windowZone() const
    {
        return m_runtime->windowTracker()->service()->zoneForWindow(QStringLiteral("org.example.app|w1"));
    }

    static QString zoneOf(const Layout* layout)
    {
        return layout->zones().constFirst()->id().toString();
    }

private Q_SLOTS:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        qputenv("XDG_DATA_DIRS", m_dir.path().toUtf8());
        PhosphorPaths::setAppDirectoryName(QStringLiteral("test-outside-rule-edit"));
        PhosphorEngineRules::registerAllActions(PhosphorRules::ActionRegistry::instance());
        PhosphorEngineRules::registerPlacementFields(PhosphorRules::FieldRegistry::instance());
    }

    void init()
    {
        const QString root = m_dir.path() + QLatin1Char('/') + QUuid::createUuid().toString(QUuid::WithoutBraces);
        for (const char* name : {"XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_STATE_HOME", "XDG_CACHE_HOME"}) {
            const QString dir = root + QLatin1Char('/') + QLatin1String(name);
            QVERIFY(QDir().mkpath(dir));
            qputenv(name, dir.toUtf8());
        }
        EngineRuntime::Platform platform;
        platform.layerShell = std::make_unique<StubLayerShellTransport>();
        platform.physicalScreens = std::make_unique<OneScreenSource>();
        platform.useGeometrySensors = false;
        m_runtime = std::make_unique<EngineRuntime>(std::move(platform));
        QVERIFY(m_runtime->init());
        m_runtime->start();
        m_runtime->settings()->setSnappingEnabled(true);
        m_runtime->settings()->setSessionOnlyLayoutSwitches(true);
        m_saved = addLayout(QStringLiteral("Saved"), 0.5);
        m_switched = addLayout(QStringLiteral("Switched"), 0.3);
        m_next = addLayout(QStringLiteral("Next"), 0.7);
        // The layout of a screen without a rule.
        m_runtime->settings()->setDefaultLayoutId(m_next->id().toString());
        m_rule.id = QUuid::createUuid();
        m_rule = assignment(m_saved, 1);
        QVERIFY(send({m_rule}));
        QTest::qWait(50);
        QCOMPARE(shown(), m_saved);
    }

    void cleanup()
    {
        m_runtime->stop();
        m_runtime.reset();
    }

    void windowsMoveToTheNewLayout_data()
    {
        // The desktop of the session switch, 0 for every desktop, or -1 for no switch.
        QTest::addColumn<int>("switchedDesktop");
        QTest::addColumn<QString>("edit");
        for (const int desktop : {-1, 0, 1}) {
            for (const char* edit : {"other layout", "other layout and gap", "removed", "moved"}) {
                QTest::addRow("switch of desktop %d, %s", desktop, edit) << desktop << QString::fromLatin1(edit);
            }
        }
    }

    void windowsMoveToTheNewLayout()
    {
        QFETCH(int, switchedDesktop);
        QFETCH(QString, edit);
        const bool session = switchedDesktop >= 0;
        if (session) {
            switchForTheSession(switchedDesktop);
        }
        QTest::qWait(50);
        QCOMPARE(layouts()->sessionAssignmentCount(), session ? 1 : 0);
        const Layout* const before = session ? m_switched : m_saved;
        QCOMPARE(shown(), before);

        namespace Key = PhosphorProtocol::Service::WindowMetadataKey;
        const QString app = QStringLiteral("org.example.app");
        const QString window = app + QStringLiteral("|w1");
        auto* const tracker = m_runtime->windowTracker();
        tracker->setWindowMetadata(QStringLiteral("w1"), app, app, QStringLiteral("Text"), QString(), 100, 1, QString(),
                                   static_cast<int>(PhosphorProtocol::WindowType::Normal),
                                   {{QString(Key::Width), 800}, {QString(Key::Height), 600}});
        tracker->setFrameGeometry(window, 100, 100, 800, 600);
        m_runtime->snapService()->windowSnapped(window, zoneOf(before), kScreen);
        QCOMPARE(windowZone(), zoneOf(before));
        QTest::qWait(50);

        const QSignalSpy moves(tracker, &PhosphorEngineRuntime::WindowTracker::applyGeometriesBatch);
        const QSignalSpy applied(m_runtime->layoutService(),
                                 &PhosphorEngineRuntime::LayoutService::assignmentChangesApplied);
        QList<Rule> rules;
        if (edit.startsWith(QLatin1String("other layout"))) {
            rules.append(assignment(m_next, 1));
        }
        if (edit == QLatin1String("moved")) {
            rules.append(assignment(m_saved, 2));
        }
        if (edit.endsWith(QLatin1String("gap"))) {
            Rule gap;
            gap.id = QUuid::createUuid();
            gap.name = QStringLiteral("Gap");
            gap.priority = 1;
            gap.match = m_rule.match;
            PhosphorRules::RuleAction action;
            action.type = QString(PhosphorEngineRules::ActionType::SetInnerGap);
            action.params.insert(QStringLiteral("value"), 20);
            gap.actions.append(action);
            rules.append(gap);
        }
        // An edit of a gap rule also restates the snapped windows 100 ms later.
        const int expectedMoves = edit.endsWith(QLatin1String("gap")) ? 2 : 1;
        QVERIFY(send(rules));
        QTRY_COMPARE(moves.count(), expectedMoves);
        QTest::qWait(150);
        QCOMPARE(layouts()->sessionAssignmentCount(), 0);
        QCOMPARE(shown(), m_next);
        QCOMPARE(windowZone(), zoneOf(m_next));
        QCOMPARE(applied.count(), 1);
        QCOMPARE(moves.count(), expectedMoves);
    }

    /// The writer of an assignment moves the windows itself.
    void assignmentOfTheRegistryIsNotAppliedAgain()
    {
        switchForTheSession(0);
        QTest::qWait(50);
        const QSignalSpy applied(m_runtime->layoutService(),
                                 &PhosphorEngineRuntime::LayoutService::assignmentChangesApplied);
        layouts()->assignLayoutById(kScreen, 1, QString(), m_next->id().toString());
        QCOMPARE(layouts()->sessionAssignmentCount(), 0);
        QCOMPARE(shown(), m_next);
        QTest::qWait(100);
        QCOMPARE(applied.count(), 0);
    }

    /// A rule that is no assignment comes with a master switch. The settings lay
    /// the screen out.
    void masterSwitchWithAnotherRuleIsNotAppliedAgain()
    {
        QSignalSpy applied(m_runtime->layoutService(), &PhosphorEngineRuntime::LayoutService::assignmentChangesApplied);
        Rule gap = m_rule;
        gap.id = QUuid::createUuid();
        PhosphorRules::RuleAction action;
        action.type = QString(PhosphorEngineRules::ActionType::SetInnerGap);
        action.params.insert(QStringLiteral("value"), 20);
        gap.actions = {action};
        const QString before = layouts()->assignmentIdForScreen(kScreen, 1, QString());
        QVERIFY(send({m_rule, gap}));
        m_runtime->settings()->setAutotileEnabled(true);
        m_runtime->settings()->setSnappingEnabled(false);
        QVERIFY(layouts()->assignmentIdForScreen(kScreen, 1, QString()) != before);
        QTest::qWait(100);
        QCOMPARE(applied.count(), 0);
    }
};

QTEST_MAIN(TestOutsideRuleEdit)
#include "test_outside_rule_edit.moc"
