// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// A desktop move that the daemon decides and the compositor applies later
// must name the desktop by its stable id. Dynamic workspaces remove an empty
// desktop, and the compositor then renumbers every desktop after it. A move
// sent by number, or a number latched for later, then names the desktop that
// took the number. These cases run a headless runtime over a desktop backend
// that can remove a desktop as the compositor does.

#include <PhosphorEngine/PlacementEngineBase.h>
#include <PhosphorEngine/WindowRegistry.h>
#include <PhosphorEngineRules/ActionParams.h>
#include <PhosphorEngineRules/ActionTypes.h>
#include <PhosphorEngineRules/ContextRuleBridge.h>
#include <PhosphorEngineRules/MatchFields.h>
#include <PhosphorEngineRules/Registration.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/DesktopRuleRemap.h>
#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/IWorkspaceHost.h>
#include <PhosphorEngineRuntime/LayoutService.h>
#include <PhosphorEngineRuntime/RuleService.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/SnapService.h>
#include <PhosphorEngineRuntime/TilingService.h>
#include <PhosphorEngineRuntime/WindowTracker.h>
#include <PhosphorLayer/ILayerShellTransport.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorPlacement/WindowTrackingService.h>
#include <PhosphorProtocol/ServiceConstants.h>
#include <PhosphorProtocol/WindowTypeEnum.h>
#include <PhosphorRules/FieldRegistry.h>
#include <PhosphorRules/MatchExpression.h>
#include <PhosphorRules/Rule.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorRules/RuleSet.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorScreens/IPhysicalScreenSource.h>
#include <PhosphorSnapEngine/PlacementDirective.h>
#include <PhosphorSnapEngine/SnapEngine.h>
#include <PhosphorWorkspaces/IVirtualDesktopBackend.h>
#include <PhosphorWorkspaces/VirtualDesktopManager.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/Zone.h>

#include <QCoreApplication>
#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRect>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QUuid>

#include <memory>
#include <optional>

namespace DesktopIdMovesTest {

using PhosphorEngineRuntime::EngineRuntime;
using PhosphorEngineRuntime::LayoutService;
using PhosphorEngineRuntime::WindowTracker;
using PhosphorScreens::PhysicalScreen;
namespace MetaKey = PhosphorProtocol::Service::WindowMetadataKey;

const QString kScreen = QStringLiteral("Acme:DisplayA:1001");
const QString kAppId = QStringLiteral("org.example.mover");
const QString kInstance = QStringLiteral("mover-1");
const QString kWindowId = kAppId + QLatin1Char('|') + kInstance;

QString desktopId(int n)
{
    return QStringLiteral("desktop-%1").arg(n);
}

class FakeScreenSource final : public PhosphorScreens::IPhysicalScreenSource
{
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

/// The compositor's desktops, desktop-1 to desktop-N, with a removal that
/// sends the change signals in the compositor's order.
class RemovableDesktopBackend final : public PhosphorWorkspaces::IVirtualDesktopBackend
{
public:
    explicit RemovableDesktopBackend(int count)
    {
        for (int i = 1; i <= count; ++i) {
            m_snapshot.desktops.append(PhosphorWorkspaces::DesktopEntry{.position = i - 1,
                                                                        .id = desktopId(i),
                                                                        .name = QStringLiteral("Desktop %1").arg(i)});
        }
        m_snapshot.currentId = desktopId(1);
        m_snapshot.rows = 1;
    }

    /// Remove the desktop with @p id: each desktop after it at its new
    /// position, the removal, then the count that closes the change. False
    /// for an id the backend does not have.
    bool removeDesktopNow(const QString& id)
    {
        qsizetype removedAt = -1;
        for (qsizetype i = 0; i < m_snapshot.desktops.size(); ++i) {
            if (m_snapshot.desktops.at(i).id == id) {
                removedAt = i;
            }
        }
        if (removedAt < 0) {
            return false;
        }
        m_snapshot.desktops.removeAt(removedAt);
        if (m_snapshot.currentId == id) {
            m_snapshot.currentId = m_snapshot.desktops.value(qMin(removedAt, m_snapshot.desktops.size() - 1)).id;
        }
        for (qsizetype i = removedAt; i < m_snapshot.desktops.size(); ++i) {
            m_snapshot.desktops[i].position = int(i);
            Q_EMIT desktopDataChanged(m_snapshot.desktops.at(i).id, int(i), m_snapshot.desktops.at(i).name);
        }
        Q_EMIT desktopRemoved(id);
        Q_EMIT countChanged(int(m_snapshot.desktops.size()));
        return true;
    }

    bool connectToSource() override
    {
        return true;
    }
    bool isReachable() const override
    {
        return true;
    }
    void subscribe() override
    {
    }
    void unsubscribe() override
    {
    }
    std::optional<Snapshot> readSnapshot() override
    {
        return m_snapshot;
    }
    void readSnapshotAsync(SnapshotCallback done) override
    {
        ++reads;
        if (holdReads) {
            return; // a read that the compositor has not answered yet
        }
        if (done) {
            done(failReads ? std::nullopt : std::optional<Snapshot>(m_snapshot));
        }
    }

    /// Leaves every read unanswered, so a change that a signal began stays
    /// pending.
    bool holdReads = false;
    /// Answers every read with nothing usable, so the manager retries and
    /// then gives the change up.
    bool failReads = false;
    /// The reads asked for so far.
    int reads = 0;
    void setCurrentDesktop(const QString& id) override
    {
        m_snapshot.currentId = id;
        Q_EMIT currentChanged(id);
    }
    void createDesktop(uint, const QString&, AnswerCallback done) override
    {
        if (done) {
            done(false);
        }
    }
    void removeDesktop(const QString&, AnswerCallback done) override
    {
        if (done) {
            done(false);
        }
    }
    void setDesktopName(const QString&, const QString&) override
    {
    }

private:
    Snapshot m_snapshot;
};

/// A host that runs dynamic workspaces, with per-output desktops already on.
class WorkspaceHost : public PhosphorEngineRuntime::IWorkspaceHost
{
public:
    bool supportsDynamicWorkspaces() const override
    {
        return !ownDynamicWorkspaces;
    }
    bool runsOwnDynamicWorkspaces() const override
    {
        return ownDynamicWorkspaces;
    }
    bool perOutputDesktopsConfigured() const override
    {
        return true;
    }
    bool perOutputDesktopsConsented() const override
    {
        return true;
    }
    bool enablePerOutputDesktops() override
    {
        return true;
    }
    void perOutputDesktopsConsentUsed() override
    {
    }
    bool stockDesktopShortcutsTakeoverWanted() const override
    {
        return false;
    }
    void takeOverStockDesktopShortcuts() override
    {
    }
    void restoreStockDesktopShortcuts() override
    {
    }

    bool ownDynamicWorkspaces = false;
};

/// A started headless runtime over three desktops, and the backend it owns.
struct World
{
    RemovableDesktopBackend* desktops = nullptr;
    std::unique_ptr<EngineRuntime> runtime;
    bool started = false;

    World()
    {
        EngineRuntime::Platform platform;
        platform.layerShell = std::make_unique<StubLayerShellTransport>();
        platform.physicalScreens = std::make_unique<FakeScreenSource>();
        auto backend = std::make_unique<RemovableDesktopBackend>(3);
        desktops = backend.get();
        platform.desktops = std::move(backend);
        platform.useGeometrySensors = false;
        runtime = std::make_unique<EngineRuntime>(std::move(platform));
    }

    ~World()
    {
        if (started) {
            runtime->stop();
        }
    }

    bool start()
    {
        if (!runtime->init()) {
            return false;
        }
        runtime->start();
        started = true;
        runtime->windowTracker()->seedScreenDesktop(kScreen, 1);
        return runtime->ruleService()->setAllRules(QStringLiteral("{\"rules\":[]}"));
    }

    WindowTracker* tracker() const
    {
        return runtime->windowTracker();
    }

    /// A layout with @p count columns of the same width.
    PhosphorZones::Layout* addColumns(int count) const
    {
        PhosphorZones::LayoutRegistry* const layouts = runtime->layoutManager();
        auto* const layout = new PhosphorZones::Layout(QStringLiteral("Columns %1").arg(count), layouts);
        for (int i = 0; i < count; ++i) {
            auto* const zone = new PhosphorZones::Zone(QRectF(qreal(i) / count, 0, 1.0 / count, 1), layout);
            zone->setZoneNumber(i + 1);
            layout->addZone(zone);
        }
        layouts->addLayout(layout);
        return layout;
    }

    /// Switch the three modes on, with @p layout as the default.
    PhosphorEngineRuntime::Settings* useAllModes(const PhosphorZones::Layout* layout) const
    {
        PhosphorEngineRuntime::Settings* const settings = runtime->settings();
        settings->setSnappingEnabled(true);
        settings->setAutotileEnabled(true);
        settings->setScrollingEnabled(true);
        settings->setDefaultLayoutId(layout->id().toString());
        return settings;
    }

    /// Every frame that the window gets in a batch while @p change runs.
    template<typename Change>
    QList<QRect> framesDuring(Change change) const
    {
        QList<QRect> frames;
        QObject receiver;
        QObject::connect(tracker(), &WindowTracker::applyGeometriesBatch, &receiver,
                         [&frames](const PhosphorProtocol::WindowGeometryList& windows) {
                             for (const auto& entry : windows) {
                                 if (entry.windowId == kWindowId) {
                                     frames.append(QRect(entry.x, entry.y, entry.width, entry.height));
                                 }
                             }
                         });
        change();
        QTest::qWait(50);
        return frames;
    }

    /// The window, on @p desktop of the screen. A @p span starts with that desktop.
    void pushWindow(int desktop = 1, bool minimized = false, const QList<int>& span = {}) const
    {
        QVariantMap extended;
        if (span.size() > 1) {
            extended.insert(QString(MetaKey::VirtualDesktops), QVariantList(span.cbegin(), span.cend()));
        }
        extended.insert(QString(MetaKey::IsMinimized), minimized);
        extended.insert(QString(MetaKey::Width), 800);
        extended.insert(QString(MetaKey::Height), 600);
        extended.insert(QString(MetaKey::PositionX), 100);
        extended.insert(QString(MetaKey::PositionY), 100);
        tracker()->setWindowMetadata(kInstance, kAppId, kAppId, QStringLiteral("Mover"), QString(), 100, desktop,
                                     QString(), static_cast<int>(PhosphorProtocol::WindowType::Normal), extended);
        tracker()->setFrameGeometry(kWindowId, 100, 100, 800, 600);
    }

    /// A rule for the window with one action of @p type and @p params.
    bool addRule(QLatin1StringView type, const QJsonObject& params) const
    {
        PhosphorRules::Rule rule;
        rule.id = QUuid::createUuid();
        rule.name = QStringLiteral("Route the mover");
        rule.enabled = true;
        rule.priority = 10;
        rule.match = PhosphorRules::MatchExpression::makeLeaf(PhosphorRules::Field::AppId,
                                                              PhosphorRules::Operator::Equals, kAppId);
        PhosphorRules::RuleAction action;
        action.type = QString(type);
        action.params = params;
        rule.actions.append(action);
        return runtime->ruleService()->addRule(
            QString::fromUtf8(QJsonDocument(rule.toJson()).toJson(QJsonDocument::Compact)));
    }

    /// Remove desktop @p n of the three. Removing desktop-1 renumbers
    /// desktop-2 to 1 and desktop-3 to 2.
    bool removeDesktop(int n = 1) const
    {
        const bool removed = desktops->removeDesktopNow(desktopId(n));
        QCoreApplication::processEvents();
        return removed;
    }
};

/// The one move in @p spy, as (desktop id, number, output).
struct Move
{
    QString desktopId;
    int desktop = 0;
    QString screenId;
};

/// The one move in @p spy. Fails the test when there is not exactly one, or
/// when it names another window.
#define TAKE_ONLY_MOVE(spy, move)                                                                                      \
    QCOMPARE((spy).count(), 1);                                                                                        \
    QCOMPARE((spy).first().at(0).toString(), kWindowId);                                                               \
    (move) = Move                                                                                                      \
    {                                                                                                                  \
        (spy).first().at(1).toString(), (spy).first().at(2).toInt(), (spy).first().at(3).toString()                    \
    }

} // namespace DesktopIdMovesTest

using namespace DesktopIdMovesTest;

class TestDesktopIdMoves : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_dataDir;
    std::unique_ptr<QTemporaryDir> m_xdgDir;

private Q_SLOTS:
    void initTestCase()
    {
        QVERIFY(m_dataDir.isValid());
        qputenv("XDG_DATA_DIRS", m_dataDir.path().toUtf8());
        PhosphorPaths::setAppDirectoryName(QStringLiteral("test-desktop-id-moves"));
        PhosphorEngineRules::registerAllActions(PhosphorRules::ActionRegistry::instance());
        PhosphorEngineRules::registerPlacementFields(PhosphorRules::FieldRegistry::instance());
    }

    void init()
    {
        m_xdgDir = std::make_unique<QTemporaryDir>();
        QVERIFY(m_xdgDir->isValid());
        const QString root = m_xdgDir->path();
        for (const char* sub : {"config", "data", "state", "cache"}) {
            QVERIFY(QDir().mkpath(root + QLatin1Char('/') + QLatin1String(sub)));
        }
        qputenv("XDG_CONFIG_HOME", (root + QStringLiteral("/config")).toUtf8());
        qputenv("XDG_DATA_HOME", (root + QStringLiteral("/data")).toUtf8());
        qputenv("XDG_STATE_HOME", (root + QStringLiteral("/state")).toUtf8());
        qputenv("XDG_CACHE_HOME", (root + QStringLiteral("/cache")).toUtf8());
    }

    void cleanup()
    {
        m_xdgDir.reset();
    }

    // The settings app asks the daemon whether a renumber holds the window
    // rules. Without dynamic workspaces it does not, and the source the daemon
    // sets is the answer.
    void ruleService_answersWhetherWindowRulesAreHeld()
    {
        World world;
        QVERIFY(world.start());
        QVERIFY(!world.runtime->ruleService()->windowRulesHeldOnRenumber());

        PhosphorEngineRuntime::RuleService service(nullptr);
        QVERIFY(!service.windowRulesHeldOnRenumber());
        service.setWindowRulesHeldSource([] {
            return true;
        });
        QVERIFY(service.windowRulesHeldOnRenumber());
    }

    // The answer is what the last renumber did, not what the daemon runs now:
    // the settings app asks after it hears the renumber, and the workspace
    // controller can start or stop between the two.
    void ruleService_answersForTheLastRenumber()
    {
        WorkspaceHost host;
        World world;
        world.runtime->setWorkspaceHost(&host);
        QVERIFY(world.start());
        world.runtime->settings()->setWorkspacesEnabled(true);
        PhosphorEngineRuntime::RuleService* const rules = world.runtime->ruleService();

        QVERIFY(world.removeDesktop(1));
        QVERIFY(rules->windowRulesHeldOnRenumber());

        world.runtime->settings()->setWorkspacesEnabled(false);
        QVERIFY(rules->windowRulesHeldOnRenumber());

        QVERIFY(world.removeDesktop(2));
        QVERIFY(!rules->windowRulesHeldOnRenumber());
    }

    // A host with its own dynamic workspaces removes desktops as windows close.
    // The window rules keep the desktop they name, and stay on.
    void hostWithOwnDynamicWorkspaces_holdsTheWindowRules()
    {
        WorkspaceHost host;
        host.ownDynamicWorkspaces = true;
        World world;
        world.runtime->setWorkspaceHost(&host);
        QVERIFY(world.start());

        QVERIFY(world.removeDesktop(1));
        QVERIFY(world.runtime->ruleService()->windowRulesHeldOnRenumber());

        host.ownDynamicWorkspaces = false;
        QVERIFY(world.removeDesktop(2));
        QVERIFY(!world.runtime->ruleService()->windowRulesHeldOnRenumber());
    }

    // Another program saves rules while the host holds the reload of the files.
    // Then a desktop goes, and the others get new numbers. The rules of the
    // runtime and the ones that wait in the file both move, and the runtime
    // reads the ones of the file only after the release.
    void renumber_movesTheRulesThatWaitInTheFile()
    {
        const auto ruleFor = [](const QString& layout, int desktop) {
            return PhosphorEngineRules::ContextRuleBridge::makeAssignmentRule(
                layout, kScreen, desktop, QString(), QStringLiteral("snapping"), layout, QString(), 10, QString());
        };
        const auto summary = [](const QList<PhosphorRules::Rule>& rules) {
            QStringList out;
            for (const PhosphorRules::Rule& rule : rules) {
                out.append(
                    QStringLiteral("%1 on %2").arg(rule.name).arg(PhosphorEngineRuntime::contextSettingDesktop(rule)));
            }
            out.sort();
            return out;
        };
        World world;
        QVERIFY(world.start());
        const QString path = PhosphorEngineRuntime::ConfigDefaults::rulesFilePath();
        const auto current = [&world, &summary] {
            const QJsonObject json =
                QJsonDocument::fromJson(world.runtime->ruleService()->getAllRules().toUtf8()).object();
            const auto set = PhosphorRules::RuleSet::fromJson(json);
            return set ? summary(set->rules()) : QStringList{QStringLiteral("broken")};
        };
        QVERIFY(PhosphorRules::RuleStore(path).setAllRules({ruleFor(QStringLiteral("own"), 2)}));
        world.runtime->reloadChangedFiles();
        QCOMPARE(current(), QStringList{QStringLiteral("own on 2")});
        world.runtime->setFileReloadEnabled(false);
        QVERIFY(PhosphorRules::RuleStore(path).setAllRules(
            {ruleFor(QStringLiteral("saved"), 2), ruleFor(QStringLiteral("saved"), 3)}));

        QVERIFY(world.removeDesktop(1));
        QCOMPARE(current(), QStringList{QStringLiteral("own on 1")});
        const QStringList saved{QStringLiteral("saved on 1"), QStringLiteral("saved on 2")};
        QCOMPARE(summary(PhosphorRules::RuleStore(path).ruleSet().rules()), saved);

        world.runtime->setFileReloadEnabled(true);
        QCOMPARE(current(), saved);
    }

    // The shell's move names the desktop by the id it has when the daemon
    // takes the request, in the numbering of that moment.
    void shellMove_namesTheDesktopById()
    {
        World world;
        QVERIFY(world.start());
        world.pushWindow();

        QSignalSpy moves(world.tracker(), &WindowTracker::windowWorkspaceMoveRequested);
        world.tracker()->moveWindowToDesktop(kWindowId, 3);
        Move move;
        TAKE_ONLY_MOVE(moves, move);
        QCOMPARE(move.desktopId, desktopId(3));
        QCOMPARE(move.desktop, 3);
        QVERIFY(move.screenId.isEmpty()); // the desktop leg only

        // After the renumber, number 2 is desktop-3.
        QVERIFY(world.removeDesktop());
        QCOMPARE(world.runtime->virtualDesktopManager()->desktopIds(), QStringList({desktopId(2), desktopId(3)}));
        moves.clear();
        world.tracker()->moveWindowToDesktop(kWindowId, 2);
        TAKE_ONLY_MOVE(moves, move);
        QCOMPARE(move.desktopId, desktopId(3));
        QCOMPARE(move.desktop, 2);
    }

    // An outside rule edit records the layout of the screen, and the shown
    // desktop goes before the reconcile. The screen shows the next desktop,
    // whose windows have their own layout already.
    void ruleEditThenRemovedDesktop_appliesNothing()
    {
        World world;
        QVERIFY(world.start());
        PhosphorZones::LayoutRegistry* const layouts = world.runtime->layoutManager();
        const QString first = QStringLiteral("autotile:bsp");
        const QString second = QStringLiteral("autotile:grid");
        layouts->assignLayoutById(kScreen, 1, QString(), first);
        layouts->assignLayoutById(kScreen, 2, QString(), second);
        QTest::qWait(50);
        QCOMPARE(layouts->assignmentIdForScreen(kScreen, 1, QString()), first);

        QSignalSpy applied(world.runtime->layoutService(), &LayoutService::assignmentChangesApplied);
        QVERIFY(world.addRule(PhosphorEngineRules::ActionType::Float, {}));
        QVERIFY(world.desktops->removeDesktopNow(desktopId(1)));
        QCOMPARE(layouts->assignmentIdForScreen(kScreen, 1, QString()), second);
        QTest::qWait(50);
        QCOMPARE(applied.count(), 0);
    }

    // Tiling goes off while the screen shows another desktop. The snapped
    // window of the first desktop goes to the layout that this desktop has
    // then, and a desktop that still scrolls keeps its window.
    void tilingOff_laysOutADesktopOutOfView_data()
    {
        QTest::addColumn<bool>("scrolls");
        QTest::newRow("zones") << false;
        QTest::newRow("scrolling") << true;
    }

    void tilingOff_laysOutADesktopOutOfView()
    {
        QFETCH(bool, scrolls);
        World world;
        QVERIFY(world.start());
        PhosphorZones::LayoutRegistry* const layouts = world.runtime->layoutManager();
        PhosphorEngineRuntime::Settings* const settings = world.runtime->settings();
        const PhosphorZones::Layout* const before = world.addColumns(1);
        const PhosphorZones::Layout* const after = world.addColumns(1);
        world.useAllModes(before);
        world.pushWindow();
        const QString zoneBefore = before->zones().constFirst()->id().toString();
        world.runtime->snapService()->windowSnapped(kWindowId, zoneBefore, kScreen);
        const auto zone = [&world] {
            return world.tracker()->service()->zoneForWindow(kWindowId);
        };
        QCOMPARE(zone(), zoneBefore);

        layouts->assignLayoutById(kScreen, 1, QString(),
                                  scrolls ? QStringLiteral("scrolling:") : QStringLiteral("autotile:bsp"));
        layouts->assignLayoutById(kScreen, 2, QString(), QStringLiteral("autotile:bsp"));
        world.runtime->virtualDesktopManager()->updateScreenDesktop(kScreen, 2);
        QTest::qWait(50);
        QVERIFY(!world.tracker()->snapEngine()->isActiveOnScreen(kScreen));

        settings->setDefaultLayoutId(after->id().toString());
        QSignalSpy batches(world.tracker(), &WindowTracker::applyGeometriesBatch);
        settings->setAutotileEnabled(false);
        QVERIFY(world.tracker()->snapEngine()->isActiveOnScreen(kScreen));
        QTest::qWait(50);
        QCOMPARE(batches.count(), scrolls ? 0 : 1);
        QCOMPARE(zone(), scrolls ? zoneBefore : after->zones().constFirst()->id().toString());
    }

    // The screen shows desktop 1, which keeps its mode. The other one goes off,
    // and only a desktop out of view leaves it.
    void modeOff_laysOutADesktopOutOfView_data()
    {
        QTest::addColumn<bool>("scrolls");
        QTest::addColumn<bool>("snapped");
        QTest::addColumn<QList<int>>("span");
        QTest::addColumn<QString>("inView");
        QTest::addColumn<bool>("minimized");
        for (const bool scrolls : {false, true}) {
            const char* const mode = scrolls ? "scrolls" : "tiles";
            const QString other = scrolls ? QStringLiteral("autotile:bsp") : QStringLiteral("scrolling:");
            for (const bool snapped : {true, false}) {
                const char* const zone = snapped ? "on a zone" : "never on a zone";
                QTest::addRow("%s, %s", mode, zone) << scrolls << snapped << QList<int>{2} << other << false;
                QTest::addRow("%s, %s, minimized", mode, zone) << scrolls << snapped << QList<int>{2} << other << true;
                QTest::addRow("%s, %s, on two desktops", mode, zone)
                    << scrolls << snapped << QList<int>{2, 3} << other << false;
                QTest::addRow("%s, %s, also in view", mode, zone)
                    << scrolls << snapped << QList<int>{2, 1} << other << false;
            }
        }
        for (const bool snapped : {true, false}) {
            QTest::addRow("scrolls, %s, behind a screen that nothing runs", snapped ? "on a zone" : "never on a zone")
                << true << snapped << QList<int>{2} << QStringLiteral("autotile:none") << false;
        }
    }

    void modeOff_laysOutADesktopOutOfView()
    {
        QFETCH(bool, scrolls);
        QFETCH(bool, snapped);
        QFETCH(QList<int>, span);
        QFETCH(QString, inView);
        QFETCH(bool, minimized);
        const bool isInView = span.contains(1);
        const QString outOfView = scrolls ? QStringLiteral("scrolling:") : QStringLiteral("autotile:bsp");
        World world;
        QVERIFY(world.start());
        PhosphorZones::LayoutRegistry* const layouts = world.runtime->layoutManager();
        const PhosphorZones::Layout* const before = world.addColumns(2);
        const PhosphorZones::Layout* const after = world.addColumns(3);
        PhosphorEngineRuntime::Settings* const settings = world.useAllModes(before);
        PhosphorWorkspaces::VirtualDesktopManager* const desktops = world.runtime->virtualDesktopManager();
        PhosphorPlacement::WindowTrackingService* const windows = world.tracker()->service();
        layouts->assignLayoutById(kScreen, 1, QString(), inView);
        desktops->updateScreenDesktop(kScreen, 2);
        QTest::qWait(50);
        world.pushWindow(2, false, span);
        const QRect freeFrame(100, 100, 800, 600);
        windows->recordFreeGeometry(kWindowId, kScreen, freeFrame, true);
        if (snapped) {
            world.runtime->snapService()->windowSnapped(kWindowId, before->zones().at(1)->id().toString(), kScreen);
            QCOMPARE(windows->zoneForWindow(kWindowId), before->zones().at(1)->id().toString());
        }
        for (const int desktop : span) {
            if (desktop != 1) {
                layouts->assignLayoutById(kScreen, desktop, QString(), outOfView);
            }
        }
        QTest::qWait(50);
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        const PhosphorEngine::PlacementEngineBase* tiling = world.runtime->autotileEngine();
        if (scrolls) {
            tiling = world.runtime->scrollEngine();
        }
        QTest::qWait(50);
        QVERIFY(tiling->stateForContext(kScreen, 2, QString()));
        QCOMPARE(tiling->stateForContext(kScreen, 2, QString())->tiledWindowCount(), 1);
        desktops->updateScreenDesktop(kScreen, 1);
        QTest::qWait(50);
        if (minimized) {
            world.pushWindow(2, true, span);
        }

        settings->setDefaultLayoutId(after->id().toString());
        const QSignalSpy moves(world.tracker(), &WindowTracker::applyGeometryRequested);
        const QList<QRect> frames = world.framesDuring([settings, scrolls] {
            if (scrolls) {
                settings->setScrollingEnabled(false);
            } else {
                settings->setAutotileEnabled(false);
            }
        });
        // Desktop 1 keeps its mode, and the place of a window that is on it.
        QVERIFY(!world.tracker()->snapEngine()->isActiveOnScreen(kScreen));
        QCOMPARE(frames.size(), isInView ? 0 : 1);
        QCOMPARE(moves.count(), 0);
        if (isInView) {
            // Nothing moves.
        } else if (snapped) {
            const QString zone = after->zones().at(1)->id().toString();
            QCOMPARE(windows->zoneForWindow(kWindowId), zone);
            QCOMPARE(frames.constFirst(), windows->resolveZoneGeometry({zone}, kScreen));
        } else {
            QCOMPARE(frames.constFirst(), freeFrame);
            QVERIFY(!windows->isWindowSnapped(kWindowId));
        }
        for (const int desktop : {2, 3}) {
            const PhosphorEngine::IPlacementState* const left = tiling->stateForContext(kScreen, desktop, QString());
            QCOMPARE(left ? left->windowCount() : 0, 0);
        }
    }

    // A float of the tiling mode ends with the mode, and the float after it is
    // told again. One from snapping comes back, also with no position to go to.
    void modeOff_tellsOfAFloatOutOfView_data()
    {
        QTest::addColumn<bool>("scrolls");
        QTest::addColumn<bool>("snapFloat");
        QTest::addColumn<bool>("hasPosition");
        for (const bool scrolls : {false, true}) {
            const char* const mode = scrolls ? "scrolls" : "tiles";
            QTest::addRow("%s, float of the mode", mode) << scrolls << false << true;
            QTest::addRow("%s, float of snapping", mode) << scrolls << true << true;
            QTest::addRow("%s, float of snapping with no position", mode) << scrolls << true << false;
        }
    }

    void modeOff_tellsOfAFloatOutOfView()
    {
        QFETCH(bool, scrolls);
        QFETCH(bool, snapFloat);
        QFETCH(bool, hasPosition);
        World world;
        QVERIFY(world.start());
        PhosphorZones::LayoutRegistry* const layouts = world.runtime->layoutManager();
        const PhosphorZones::Layout* const layout = world.addColumns(2);
        PhosphorEngineRuntime::Settings* const settings = world.useAllModes(layout);
        PhosphorWorkspaces::VirtualDesktopManager* const desktops = world.runtime->virtualDesktopManager();
        PhosphorPlacement::WindowTrackingService* const windows = world.tracker()->service();
        layouts->assignLayoutById(kScreen, 1, QString(),
                                  scrolls ? QStringLiteral("autotile:bsp") : QStringLiteral("scrolling:"));
        desktops->updateScreenDesktop(kScreen, 2);
        QTest::qWait(50);
        world.pushWindow(2);
        world.runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(1)->id().toString(), kScreen);
        if (snapFloat) {
            world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, true);
            QVERIFY(windows->isWindowFloating(kWindowId));
        }
        layouts->assignLayoutById(kScreen, 2, QString(),
                                  scrolls ? QStringLiteral("scrolling:") : QStringLiteral("autotile:bsp"));
        QTest::qWait(50);
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        QTest::qWait(50);
        QCOMPARE(windows->isWindowFloating(kWindowId), false);
        if (!snapFloat) {
            world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, true);
            QVERIFY(windows->isWindowFloating(kWindowId));
        }
        desktops->updateScreenDesktop(kScreen, 1);
        QTest::qWait(50);

        if (!hasPosition) {
            windows->clearFreeGeometry(kWindowId);
        }
        const auto record = windows->placementStore().peekExact(kWindowId);
        QVERIFY(record);
        QCOMPARE(record->freeGeometryFor(kScreen).isValid(), hasPosition);
        QSignalSpy floats(world.tracker(), &WindowTracker::windowFloatingChanged);
        if (scrolls) {
            settings->setScrollingEnabled(false);
        } else {
            settings->setAutotileEnabled(false);
        }
        QTest::qWait(50);
        QCOMPARE(windows->isWindowFloating(kWindowId), snapFloat);
        QVERIFY(!floats.isEmpty());
        QCOMPARE(floats.constLast().at(1).toBool(), snapFloat);
        if (!snapFloat) {
            QCOMPARE(windows->zoneForWindow(kWindowId), layout->zones().at(1)->id().toString());
            desktops->updateScreenDesktop(kScreen, 2);
            QTest::qWait(50);
            floats.clear();
            world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, true);
            QCOMPARE(floats.count(), 1);
            QCOMPARE(floats.at(0).at(1).toBool(), true);
        }
    }

    // Tiling that goes off and on again finds the order of a desktop out of view.
    void modeOffAndOn_keepsTheOrderOutOfView_data()
    {
        QTest::addColumn<QString>("inView");
        QTest::addColumn<bool>("scrolledBefore");
        QTest::newRow("behind a desktop that scrolls") << QStringLiteral("scrolling:") << false;
        QTest::newRow("behind a desktop that tiles") << QStringLiteral("autotile:bsp") << false;
        QTest::newRow("scrolled before") << QStringLiteral("autotile:bsp") << true;
    }

    void modeOffAndOn_keepsTheOrderOutOfView()
    {
        QFETCH(QString, inView);
        QFETCH(bool, scrolledBefore);
        World world;
        QVERIFY(world.start());
        PhosphorZones::LayoutRegistry* const layouts = world.runtime->layoutManager();
        PhosphorEngineRuntime::Settings* const settings = world.useAllModes(world.addColumns(3));
        PhosphorWorkspaces::VirtualDesktopManager* const desktops = world.runtime->virtualDesktopManager();
        PhosphorEngine::PlacementEngineBase* const tiling = world.runtime->autotileEngine();
        QVERIFY(tiling);
        layouts->assignLayoutById(kScreen, 1, QString(), inView);
        layouts->assignLayoutById(kScreen, 2, QString(),
                                  scrolledBefore ? QStringLiteral("scrolling:") : QStringLiteral("autotile:bsp"));
        desktops->updateScreenDesktop(kScreen, 2);
        QTest::qWait(50);
        QStringList ids;
        for (const QString& instance : {QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c")}) {
            const QString id = kAppId + QLatin1Char('|') + instance;
            ids.append(id);
            world.tracker()->setWindowMetadata(instance, kAppId, kAppId, instance, QString(), 100, 2, QString(),
                                               static_cast<int>(PhosphorProtocol::WindowType::Normal), {});
            world.tracker()->setFrameGeometry(id, 100, 100, 800, 600);
            world.runtime->tilingService()->windowOpened(id, kScreen, 0, 0);
        }
        QTest::qWait(50);
        if (scrolledBefore) {
            // The mode changes out of view.
            desktops->updateScreenDesktop(kScreen, 1);
            QTest::qWait(50);
            layouts->assignLayoutById(kScreen, 2, QString(), QStringLiteral("autotile:bsp"));
            QTest::qWait(50);
            desktops->updateScreenDesktop(kScreen, 2);
            for (const QString& id : std::as_const(ids)) {
                world.runtime->tilingService()->windowOpened(id, kScreen, 0, 0);
            }
            QTest::qWait(50);
        }
        QVERIFY(QMetaObject::invokeMethod(tiling, "swapWindows", ids.at(0), ids.at(2)));
        QTest::qWait(50);
        const QStringList order{ids.at(2), ids.at(1), ids.at(0)};
        QCOMPARE(tiling->managedWindowOrder(kScreen), order);
        desktops->updateScreenDesktop(kScreen, 1);
        QTest::qWait(50);

        settings->setScrollingEnabled(!scrolledBefore);
        settings->setAutotileEnabled(false);
        QTest::qWait(50);
        QVERIFY(!tiling->stateForContext(kScreen, 2, QString()));
        settings->setScrollingEnabled(true);
        settings->setAutotileEnabled(true);
        QTest::qWait(50);
        desktops->updateScreenDesktop(kScreen, 2);
        for (const QString& id : std::as_const(ids)) {
            world.runtime->tilingService()->windowOpened(id, kScreen, 0, 0);
        }
        QTest::qWait(50);
        QCOMPARE(tiling->managedWindowOrder(kScreen), order);
    }

    // Both tiling engines can keep a desktop whose mode changes out of view.
    // The order of its windows is that of the engine that had them last. The
    // desktop tiles at the end, because a strip also keeps its own order.
    void modeOff_keepsTheOrderOfTheLastEngine_data()
    {
        QTest::addColumn<QString>("firstMode");
        QTest::addColumn<bool>("hadWindows");
        QTest::addColumn<QString>("secondMode");
        QTest::addColumn<QString>("modeAtTheEnd");
        const QString tiles = QStringLiteral("autotile:bsp");
        const QString scrolls = QStringLiteral("scrolling:");
        QTest::newRow("tiled with no window, scrolled, tiles") << tiles << false << scrolls << tiles;
        QTest::newRow("tiled with the windows, scrolls") << tiles << true << scrolls << scrolls;
        QTest::newRow("scrolled with no window, tiled, scrolls") << scrolls << false << tiles << scrolls;
    }

    void modeOff_keepsTheOrderOfTheLastEngine()
    {
        QFETCH(QString, firstMode);
        QFETCH(bool, hadWindows);
        QFETCH(QString, secondMode);
        QFETCH(QString, modeAtTheEnd);
        const QString tiles = QStringLiteral("autotile:bsp");
        World world;
        QVERIFY(world.start());
        PhosphorZones::LayoutRegistry* const layouts = world.runtime->layoutManager();
        const PhosphorZones::Layout* const layout = world.addColumns(3);
        PhosphorEngineRuntime::Settings* const settings = world.useAllModes(layout);
        PhosphorWorkspaces::VirtualDesktopManager* const desktops = world.runtime->virtualDesktopManager();
        PhosphorEngine::PlacementEngineBase* const tiling = world.runtime->autotileEngine();
        PhosphorEngine::PlacementEngineBase* const scrolling = world.runtime->scrollEngine();
        const auto show = [desktops](int desktop) {
            desktops->updateScreenDesktop(kScreen, desktop);
            QTest::qWait(50);
        };
        const auto assign = [layouts](const QString& mode) {
            layouts->assignLayoutById(kScreen, 2, QString(), mode);
            QTest::qWait(50);
        };
        const auto open = [&world](const QStringList& ids) {
            for (const QString& id : ids) {
                world.runtime->tilingService()->windowOpened(id, kScreen, 0, 0);
                QTest::qWait(20);
            }
            QTest::qWait(50);
        };
        QStringList ids;
        for (const QString& instance :
             {QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c"), QStringLiteral("closed")}) {
            ids.append(kAppId + QLatin1Char('|') + instance);
            world.tracker()->setWindowMetadata(instance, kAppId, kAppId, instance, QString(), 100, 2, QString(),
                                               static_cast<int>(PhosphorProtocol::WindowType::Normal), {});
            world.tracker()->setFrameGeometry(ids.constLast(), 100, 100, 800, 600);
        }
        const QString closed = ids.takeLast();
        const PhosphorEngine::PlacementStateKey hidden{kScreen, 2, QString()};

        // An engine drops the old state of a desktop that comes into view when it runs the desktop before it.
        layouts->assignLayoutById(kScreen, 1, QString(), layout->id().toString());
        assign(firstMode);
        show(2);
        if (hadWindows) {
            open(QStringList(ids.crbegin(), ids.crend()));
        } else {
            open({closed});
            world.runtime->tilingService()->windowClosed(closed);
            QTest::qWait(50);
        }
        show(1);
        assign(secondMode);
        show(2);
        open(ids);
        PhosphorEngine::PlacementEngineBase* const last = secondMode == tiles ? tiling : scrolling;
        PhosphorEngine::PlacementEngineBase* const other = secondMode == tiles ? scrolling : tiling;
        const QStringList order = last->managedWindowOrder(kScreen);
        QCOMPARE(order.size(), 3);
        show(1);
        assign(modeAtTheEnd);
        QVERIFY(last->stateForContext(kScreen, 2, QString()));
        QVERIFY(other->stateForContext(kScreen, 2, QString()));
        QCOMPARE(last->managedWindowOrder(hidden), order);
        QCOMPARE(other->managedWindowOrder(hidden).isEmpty(), !hadWindows);
        QVERIFY(other->managedWindowOrder(hidden) != order);

        if (modeAtTheEnd == tiles) {
            settings->setAutotileEnabled(false);
        } else {
            settings->setScrollingEnabled(false);
        }
        QTest::qWait(50);
        QVERIFY(!tiling->stateForContext(kScreen, 2, QString()));
        QVERIFY(!scrolling->stateForContext(kScreen, 2, QString()));
        settings->setAutotileEnabled(true);
        assign(tiles);
        show(2);
        // In another order than the one before.
        open(QStringList(order.crbegin(), order.crend()));
        QCOMPARE(tiling->managedWindowOrder(kScreen), order);
    }

    // A new default layout comes with tiling off. Each window goes to the zone
    // of the same position, or free, and a layout with no zones moves nothing.
    void tilingOff_mapsTheZones_data()
    {
        QTest::addColumn<QList<int>>("held");
        QTest::addColumn<int>("zonesAfter"); // -1 keeps the layout
        QTest::addColumn<QList<int>>("expected"); // empty for the free position
        QTest::newRow("second zone") << QList<int>{1} << 3 << QList<int>{1};
        QTest::newRow("span") << QList<int>{1, 2} << 3 << QList<int>{1};
        QTest::newRow("span, same layout") << QList<int>{1, 2} << -1 << QList<int>{1, 2};
        QTest::newRow("fewer zones") << QList<int>{1} << 1 << QList<int>{};
        QTest::newRow("no zones") << QList<int>{1} << 0 << QList<int>{1};
    }

    void tilingOff_mapsTheZones()
    {
        QFETCH(QList<int>, held);
        QFETCH(int, zonesAfter);
        QFETCH(QList<int>, expected);
        World world;
        QVERIFY(world.start());
        const PhosphorZones::Layout* const before = world.addColumns(3);
        const PhosphorZones::Layout* const after = zonesAfter < 0 ? before : world.addColumns(zonesAfter);
        PhosphorEngineRuntime::Settings* const settings = world.useAllModes(before);
        const auto ids = [](const PhosphorZones::Layout* layout, const QList<int>& indices) {
            QStringList result;
            for (const int index : indices) {
                result.append(layout->zones().at(index)->id().toString());
            }
            return result;
        };
        world.pushWindow();
        const QRect freeFrame(100, 100, 800, 600);
        world.tracker()->service()->recordFreeGeometry(kWindowId, kScreen, freeFrame, true);
        world.runtime->snapService()->windowSnappedMultiZone(kWindowId, ids(before, held), kScreen);
        const auto zones = [&world] {
            return world.tracker()->service()->zonesForWindow(kWindowId);
        };
        QCOMPARE(zones(), ids(before, held));
        world.runtime->layoutManager()->assignLayoutById(kScreen, 1, QString(), QStringLiteral("autotile:bsp"));
        QTest::qWait(50);
        QVERIFY(!world.tracker()->snapEngine()->isActiveOnScreen(kScreen));

        settings->setDefaultLayoutId(after->id().toString());
        const QString lastUsed = world.tracker()->service()->lastUsedZoneId();
        const QList<QRect> frames = world.framesDuring([settings] {
            settings->setAutotileEnabled(false);
        });
        QVERIFY(world.tracker()->snapEngine()->isActiveOnScreen(kScreen));
        if (zonesAfter == 0) {
            QVERIFY(frames.isEmpty());
            QCOMPARE(zones(), ids(before, expected));
            return;
        }
        QCOMPARE(frames.size(), 1);
        QCOMPARE(zones(), ids(after, expected));
        QCOMPARE(frames.constFirst() == freeFrame, expected.isEmpty());
        // The user did not snap the window.
        if (!expected.isEmpty()) {
            QCOMPARE(world.tracker()->service()->lastUsedZoneId(), lastUsed);
        }
    }

    // Tiling goes off, and the new default has no zone for the window. It is
    // minimized, so it needs its free position later.
    void tilingOff_keepsTheFreePositionOfAMinimizedWindow()
    {
        World world;
        QVERIFY(world.start());
        const PhosphorZones::Layout* const before = world.addColumns(3);
        const PhosphorZones::Layout* const after = world.addColumns(1);
        PhosphorEngineRuntime::Settings* const settings = world.useAllModes(before);
        world.pushWindow();
        PhosphorPlacement::WindowTrackingService* const windows = world.tracker()->service();
        const QRect freeFrame(100, 100, 800, 600);
        windows->recordFreeGeometry(kWindowId, kScreen, freeFrame, true);
        world.runtime->snapService()->windowSnapped(kWindowId, before->zones().at(1)->id().toString(), kScreen);
        world.runtime->layoutManager()->assignLayoutById(kScreen, 1, QString(), QStringLiteral("autotile:bsp"));
        QTest::qWait(50);
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        QTest::qWait(50);
        world.pushWindow(1, true);
        QCOMPARE(windows->validatedUnmanagedGeometry(kWindowId, kScreen), std::optional<QRect>(freeFrame));

        settings->setDefaultLayoutId(after->id().toString());
        settings->setAutotileEnabled(false);
        QTest::qWait(50);
        QVERIFY(world.tracker()->snapEngine()->isActiveOnScreen(kScreen));
        QVERIFY(!windows->isWindowSnapped(kWindowId));
        QCOMPARE(windows->validatedUnmanagedGeometry(kWindowId, kScreen), std::optional<QRect>(freeFrame));
    }

    // The window was floated while its monitor tiled. Snapping on puts it back
    // on its zone, once.
    void snappingOn_movesAFloatedTileOnce()
    {
        World world;
        QVERIFY(world.start());
        const PhosphorZones::Layout* const layout = world.addColumns(2);
        PhosphorEngineRuntime::Settings* const settings = world.useAllModes(layout);
        world.pushWindow();
        const QString zone = layout->zones().at(1)->id().toString();
        world.runtime->snapService()->windowSnapped(kWindowId, zone, kScreen);
        settings->setSnappingEnabled(false);
        QTest::qWait(50);
        QVERIFY(!world.tracker()->snapEngine()->isActiveOnScreen(kScreen));
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        QTest::qWait(50);
        world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, true);
        QVERIFY(world.tracker()->service()->isWindowFloating(kWindowId));

        const QList<QRect> frames = world.framesDuring([settings] {
            settings->setSnappingEnabled(true);
        });
        QCOMPARE(frames.size(), 1);
        QCOMPARE(world.tracker()->service()->zoneForWindow(kWindowId), zone);
        QVERIFY(!world.tracker()->service()->isWindowFloating(kWindowId));
    }

    // Desktop 2 tiles by its own assignment, and desktop 1 by default. Snapping
    // on takes only desktop 1 off tiling, so the window on desktop 2 stays.
    void snappingOn_leavesADesktopThatTiles()
    {
        World world;
        QVERIFY(world.start());
        PhosphorEngineRuntime::Settings* const settings = world.useAllModes(world.addColumns(2));
        PhosphorZones::LayoutRegistry* const layouts = world.runtime->layoutManager();
        layouts->assignLayoutById(kScreen, 2, QString(), QStringLiteral("autotile:bsp"));
        world.runtime->virtualDesktopManager()->updateScreenDesktop(kScreen, 2);
        world.pushWindow(2);
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        QTest::qWait(50);
        // Tiling off and on keeps the order of the desktop.
        settings->setAutotileEnabled(false);
        QTest::qWait(50);
        settings->setAutotileEnabled(true);
        QTest::qWait(50);
        QCOMPARE(layouts->assignmentIdForScreen(kScreen, 2, QString()), QStringLiteral("autotile:bsp"));
        settings->setSnappingEnabled(false);
        world.runtime->virtualDesktopManager()->updateScreenDesktop(kScreen, 1);
        QTest::qWait(50);
        QVERIFY(!world.tracker()->snapEngine()->isActiveOnScreen(kScreen));
        PhosphorPlacement::WindowTrackingService* const windows = world.tracker()->service();
        const QRect freeFrame(100, 100, 800, 600);
        windows->recordFreeGeometry(kWindowId, kScreen, freeFrame, true);
        QCOMPARE(windows->validatedUnmanagedGeometry(kWindowId, kScreen), std::optional<QRect>(freeFrame));
        QVERIFY(!windows->isWindowFloating(kWindowId));

        const QList<QRect> frames = world.framesDuring([settings] {
            settings->setSnappingEnabled(true);
        });
        QVERIFY(world.tracker()->snapEngine()->isActiveOnScreen(kScreen));
        QVERIFY(frames.isEmpty());
        QCOMPARE(windows->validatedUnmanagedGeometry(kWindowId, kScreen), std::optional<QRect>(freeFrame));
    }

    // Between the compositor's first signal of a change and its commit, the
    // daemon numbers everything by the old list. A screen report in the new
    // numbering waits for the commit, so a move decided from a screen's
    // desktop names the desktop that the screen showed.
    void moveDuringAPendingChange_usesTheOldNumbering()
    {
        World world;
        QVERIFY(world.start());
        world.pushWindow();
        PhosphorWorkspaces::VirtualDesktopManager* vdm = world.runtime->virtualDesktopManager();
        vdm->updateScreenDesktop(kScreen, 3);

        // desktop-1 is going: desktop-2 and desktop-3 are at positions 0 and
        // 1 now, and the read that commits the change has no answer yet. The
        // compositor reports the screen on desktop-3 in the new numbering.
        world.desktops->holdReads = true;
        Q_EMIT world.desktops->desktopDataChanged(desktopId(2), 0, QString());
        Q_EMIT world.desktops->desktopDataChanged(desktopId(3), 1, QString());
        QCoreApplication::processEvents();
        vdm->updateScreenDesktop(kScreen, 2);
        QCOMPARE(vdm->currentDesktopForScreen(kScreen), 3);

        QSignalSpy moves(world.tracker(), &WindowTracker::windowWorkspaceMoveRequested);
        world.tracker()->moveWindowToDesktop(kWindowId, vdm->currentDesktopForScreen(kScreen));
        Move move;
        TAKE_ONLY_MOVE(moves, move);
        QCOMPARE(move.desktopId, desktopId(3));
    }

    // A change that the manager gives up keeps the screen report it held:
    // the report is in the compositor's numbering, which the next commit
    // brings in. If the abandon put it in the mirror, the next commit's map
    // would move it a second time.
    void abandonedChange_keepsTheHeldReportForTheNextCommit()
    {
        World world;
        QVERIFY(world.start());
        PhosphorWorkspaces::VirtualDesktopManager* vdm = world.runtime->virtualDesktopManager();
        vdm->updateScreenDesktop(kScreen, 1);
        QSignalSpy settled(vdm, &PhosphorWorkspaces::VirtualDesktopManager::desktopListChangeSettled);

        world.desktops->failReads = true;
        Q_EMIT world.desktops->desktopDataChanged(desktopId(2), 0, QString());
        vdm->updateScreenDesktop(kScreen, 2); // desktop-3, in the new numbering
        QTRY_COMPARE_WITH_TIMEOUT(settled.count(), 1, 10000);
        QCOMPARE(vdm->currentDesktopForScreen(kScreen), 1);
        // A report after the change was given up is in the compositor's
        // numbering too: desktop-3 again. The read it starts fails too, so
        // the report stays held.
        const int readsBefore = world.desktops->reads;
        vdm->updateScreenDesktop(kScreen, 2);
        QCOMPARE(world.desktops->reads, readsBefore + 1);
        QCOMPARE(vdm->currentDesktopForScreen(kScreen), 1);

        world.desktops->failReads = false;
        QVERIFY(world.removeDesktop(1));
        QCOMPARE(vdm->desktopIds(), QStringList({desktopId(2), desktopId(3)}));
        QCOMPARE(vdm->currentDesktopForScreen(kScreen), 2); // desktop-3
    }

    // After a change was given up, a report starts a read, and the commit of
    // that read applies the report. No desktop signal has to come.
    void abandonedChange_aReportStartsTheReadThatReleasesIt()
    {
        World world;
        QVERIFY(world.start());
        PhosphorWorkspaces::VirtualDesktopManager* vdm = world.runtime->virtualDesktopManager();
        vdm->updateScreenDesktop(kScreen, 1);
        QSignalSpy settled(vdm, &PhosphorWorkspaces::VirtualDesktopManager::desktopListChangeSettled);

        world.desktops->failReads = true;
        Q_EMIT world.desktops->desktopDataChanged(desktopId(2), 0, QString());
        QTRY_COMPARE_WITH_TIMEOUT(settled.count(), 1, 10000);

        world.desktops->failReads = false;
        const int readsBefore = world.desktops->reads;
        vdm->updateScreenDesktop(kScreen, 3);
        QCOMPARE(world.desktops->reads, readsBefore + 1); // held, so it asked for a read
        QCOMPARE(vdm->currentDesktopForScreen(kScreen), 3);
    }

    // An engine decides a cross-desktop move by number. The relay names the
    // desktop by its id in the same call, before a renumber can move it.
    void engineMove_isRelayedWithTheDesktopId()
    {
        World world;
        QVERIFY(world.start());
        world.pushWindow();
        for (PhosphorEngine::PlacementEngineBase* engine :
             {world.runtime->autotileEngine(), world.runtime->scrollEngine()}) {
            QVERIFY(engine);
            QSignalSpy moves(world.tracker(), &WindowTracker::windowWorkspaceMoveRequested);
            Q_EMIT engine->windowDesktopMoveRequested(kWindowId, 2);
            Move move;
            TAKE_ONLY_MOVE(moves, move);
            QCOMPARE(move.desktopId, desktopId(2));
            QCOMPARE(move.desktop, 2);
            QVERIFY(move.screenId.isEmpty());
        }
    }

    // A RouteToDesktop rule moves an opening window by the id of the desktop
    // it names.
    void routeToDesktop_namesTheDesktopById()
    {
        World world;
        QVERIFY(world.start());
        QVERIFY(world.addRule(PhosphorEngineRules::ActionType::RouteToDesktop,
                              {{QString(PhosphorEngineRules::ActionParam::TargetDesktop), 3}}));
        world.pushWindow();

        QSignalSpy moves(world.tracker(), &WindowTracker::windowWorkspaceMoveRequested);
        QVERIFY(world.tracker()->applyOpenDesktopRouting(kWindowId, kScreen));
        Move move;
        TAKE_ONLY_MOVE(moves, move);
        QCOMPARE(move.desktopId, desktopId(3));
        QCOMPARE(move.desktop, 3);
        QCOMPARE(world.tracker()->placementZonesByRule(kWindowId, kScreen).targetDesktop, 3);

        // desktop-3 is number 2 now. The re-announce moves nothing, and the
        // snap placement goes to desktop-3 at its new number, not to the
        // rule's number, which no desktop holds now.
        QVERIFY(world.removeDesktop(1));
        moves.clear();
        QVERIFY(world.tracker()->applyOpenDesktopRouting(kWindowId, kScreen));
        QCOMPARE(moves.count(), 0);
        QCOMPARE(world.tracker()->placementZonesByRule(kWindowId, kScreen).targetDesktop, 2);

        // desktop-3 goes too. The window went to the desktop that took its
        // place, so the latched route names no desktop.
        QVERIFY(world.removeDesktop(3));
        QVERIFY(world.tracker()->applyOpenDesktopRouting(kWindowId, kScreen));
        QCOMPARE(moves.count(), 0);
        QCOMPARE(world.tracker()->placementZonesByRule(kWindowId, kScreen).targetDesktop, 0);
    }

    // The routing verdict of an open is latched until the window closes, and
    // a re-announce publishes it again. After a renumber it must name the same
    // desktop, at its new number.
    void latchedOpenRoute_followsItsDesktopThroughARenumber()
    {
        World world;
        QVERIFY(world.start());
        // A declared workspace realized on desktop 3 of the screen.
        world.tracker()->setWorkspaceRouteResolver(
            [](const QString&, const QString&, const QString&, bool, QString* ownerScreen) {
                if (ownerScreen) {
                    *ownerScreen = kScreen;
                }
                return 3;
            });
        QVERIFY(
            world.addRule(PhosphorEngineRules::ActionType::RouteToWorkspace,
                          {{QString(PhosphorEngineRules::ActionParam::TargetWorkspaceName), QStringLiteral("Mail")}}));
        world.pushWindow();

        QVERIFY(world.tracker()->applyOpenDesktopRouting(kWindowId, kScreen));
        QCOMPARE(world.tracker()->placementZonesByRule(kWindowId, kScreen).targetDesktop, 3);

        // desktop-3 is number 2 now. The re-announce moves nothing and
        // publishes the latched verdict again.
        QVERIFY(world.removeDesktop());
        QSignalSpy moves(world.tracker(), &WindowTracker::windowWorkspaceMoveRequested);
        QVERIFY(world.tracker()->applyOpenDesktopRouting(kWindowId, kScreen));
        QCOMPARE(moves.count(), 0);
        QCOMPARE(world.tracker()->placementZonesByRule(kWindowId, kScreen).targetDesktop, 2);
    }
};

QTEST_MAIN(TestDesktopIdMoves)
#include "test_desktop_id_moves.moc"
