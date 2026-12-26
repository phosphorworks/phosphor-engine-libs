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
#include <PhosphorScreens/Manager.h>
#include <PhosphorScreens/ScreenIdentity.h>
#include <PhosphorScreens/VirtualScreen.h>
#include <PhosphorScrollEngine/ScrollEngine.h>
#include <PhosphorSnapEngine/PlacementDirective.h>
#include <PhosphorSnapEngine/SnapEngine.h>
#include <PhosphorSnapEngine/SnapState.h>
#include <PhosphorTileEngine/AutotileEngine.h>
#include <PhosphorWorkspaces/IVirtualDesktopBackend.h>
#include <PhosphorWorkspaces/VirtualDesktopManager.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/ScrollingTemplateStore.h>
#include <PhosphorZones/Zone.h>

#include <QAbstractEventDispatcher>
#include <QThread>
#include <QDeadlineTimer>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRect>
#include <QScreen>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QUuid>

#include <algorithm>
#include <array>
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
    explicit FakeScreenSource(const QString& screenId)
        : m_screenId(screenId)
    {
    }
    QVector<PhysicalScreen> screens() const override
    {
        return m_second.isValid() ? QVector<PhysicalScreen>{primaryScreen(), m_second}
                                  : QVector<PhysicalScreen>{primaryScreen()};
    }

    /// Connect a second monitor of the same model. The first one gets a new id, with its connector.
    /// Returns that id.
    QString connectSameModel()
    {
        m_second = primaryScreen();
        m_second.name = QStringLiteral("DP-2");
        m_second.identifier = m_screenId + QStringLiteral("/DP-2");
        m_second.geometry.translate(m_second.geometry.width(), 0);
        m_screenId += QStringLiteral("/DP-1");
        Q_EMIT screenAdded(m_second);
        return m_screenId;
    }

    PhysicalScreen primaryScreen() const override
    {
        return PhysicalScreen{
            .name = QStringLiteral("DP-1"),
            .identifier = m_screenId,
            .geometry = QRect(0, 0, 2560, 1440),
            .qscreen = nullptr,
        };
    }

private:
    QString m_screenId;
    PhysicalScreen m_second;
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

    /// Add a desktop at the end.
    void appendDesktopNow()
    {
        const int position = int(m_snapshot.desktops.size());
        const PhosphorWorkspaces::DesktopEntry entry{.position = position,
                                                     .id = desktopId(position + 1),
                                                     .name = QStringLiteral("Desktop %1").arg(position + 1)};
        m_snapshot.desktops.append(entry);
        Q_EMIT desktopCreated(entry.id, entry.position, entry.name);
        Q_EMIT countChanged(position + 1);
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

/// The monitor @p screenId in two parts of the same size.
PhosphorScreens::VirtualScreenConfig twoParts(const QString& screenId)
{
    PhosphorScreens::VirtualScreenConfig split;
    split.physicalScreenId = screenId;
    for (int i = 0; i < 2; ++i) {
        split.screens.append(PhosphorScreens::VirtualScreenDef{
            .id = screenId + QStringLiteral("/vs:%1").arg(i),
            .physicalScreenId = screenId,
            .displayName = QStringLiteral("Part %1").arg(i),
            .region = QRectF(i * 0.5, 0.0, 0.5, 1.0),
            .index = i,
        });
    }
    return split;
}

/// The runtimes that run now, for settle().
QList<const EngineRuntime*>& liveRuntimes()
{
    static QList<const EngineRuntime*> runtimes;
    return runtimes;
}

/// Runs the event loop until no work is left: no event, no timer that is due, and no zone geometry that a thread
/// computes. A timer with a time of its own does not count. A test that needs one waits for its effect.
void settle()
{
    const QDeadlineTimer limit(5000);
    for (int quietTurns = 0; quietTurns < 3 && !limit.hasExpired();) {
        const bool hadWork = QCoreApplication::eventDispatcher()->processEvents(QEventLoop::AllEvents);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        const bool isIdle = std::ranges::all_of(liveRuntimes(), &EngineRuntime::isLayoutComputeIdle);
        if (!isIdle) {
            QThread::yieldCurrentThread();
        }
        quietTurns = hadWork || !isIdle ? 0 : quietTurns + 1;
    }
    QVERIFY(!limit.hasExpired());
}

/// The delays that a test gives to the minimize policy.
constexpr int kPolicyDelayMs = 20;

void waitForPolicy()
{
    QTest::qWait(2 * kPolicyDelayMs);
    settle();
}

/// A started headless runtime over three desktops, and the backend it owns.
struct World
{
    RemovableDesktopBackend* desktops = nullptr;
    FakeScreenSource* screens = nullptr;
    std::unique_ptr<EngineRuntime> runtime;
    bool started = false;

    explicit World(const QString& screenId = kScreen)
    {
        EngineRuntime::Platform platform;
        platform.layerShell = std::make_unique<StubLayerShellTransport>();
        auto screenSource = std::make_unique<FakeScreenSource>(screenId);
        screens = screenSource.get();
        platform.physicalScreens = std::move(screenSource);
        auto backend = std::make_unique<RemovableDesktopBackend>(3);
        desktops = backend.get();
        platform.desktops = std::move(backend);
        platform.useGeometrySensors = false;
        runtime = std::make_unique<EngineRuntime>(std::move(platform));
        liveRuntimes().append(runtime.get());
    }

    ~World()
    {
        liveRuntimes().removeOne(runtime.get());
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
            auto* const zone = new PhosphorZones::Zone(layout);
            zone->setRelativeGeometry(QRectF(qreal(i) / count, 0, 1.0 / count, 1));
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
        settle();
        return frames;
    }

    /// The last tile of the window in the engine of @p mode.
    QRect managedRect(const QString& mode) const
    {
        return mode == QLatin1String("scrolling:") ? runtime->scrollEngine()->lastManagedRect(kWindowId)
                                                   : runtime->autotileEngine()->lastManagedRect(kWindowId);
    }

    void showDesktop(int desktop) const
    {
        runtime->virtualDesktopManager()->updateScreenDesktop(kScreen, desktop);
        settle();
    }

    void openWindow() const
    {
        runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        settle();
    }

    /// The window, on @p desktop of the screen. A @p span starts with that desktop.
    void pushWindow(int desktop = 1, bool minimized = false, const QList<int>& span = {}, bool sticky = false,
                    bool fullscreen = false) const
    {
        QVariantMap extended;
        if (sticky) {
            tracker()->setWindowSticky(kWindowId, true);
            extended.insert(QString(MetaKey::IsSticky), true);
        }
        if (span.size() > 1) {
            extended.insert(QString(MetaKey::VirtualDesktops), QVariantList(span.cbegin(), span.cend()));
        }
        extended.insert(QString(MetaKey::IsMinimized), minimized);
        extended.insert(QString(MetaKey::IsFullscreen), fullscreen);
        extended.insert(QString(MetaKey::Width), 800);
        extended.insert(QString(MetaKey::Height), 600);
        extended.insert(QString(MetaKey::PositionX), 100);
        extended.insert(QString(MetaKey::PositionY), 100);
        tracker()->setWindowMetadata(kInstance, kAppId, kAppId, QStringLiteral("Mover"), QString(), 100, desktop,
                                     QString(), static_cast<int>(PhosphorProtocol::WindowType::Normal), extended);
        tracker()->setFrameGeometry(kWindowId, 100, 100, 800, 600);
    }

    /// A rule that gives the desktops that match @p match the layout @p layout.
    bool addLayoutRule(const PhosphorRules::MatchExpression& match, const PhosphorZones::Layout* layout) const
    {
        PhosphorRules::Rule rule;
        rule.id = QUuid::createUuid();
        rule.name = QStringLiteral("Layout of a desktop");
        rule.enabled = true;
        rule.priority = 1000000;
        rule.match = match;
        PhosphorRules::RuleAction mode;
        mode.type = QString(PhosphorEngineRules::ActionType::SetEngineMode);
        mode.params = QJsonObject{{QString(PhosphorEngineRules::ActionParam::Mode), QStringLiteral("snapping")}};
        PhosphorRules::RuleAction snapping;
        snapping.type = QString(PhosphorEngineRules::ActionType::SetSnappingLayout);
        snapping.params = QJsonObject{{QString(PhosphorEngineRules::ActionParam::LayoutId), layout->id().toString()}};
        rule.actions = {mode, snapping};
        return runtime->ruleService()->addRule(
            QString::fromUtf8(QJsonDocument(rule.toJson()).toJson(QJsonDocument::Compact)));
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

/// How a desktop out of view leaves its tiling mode.
enum class Leaves {
    ModeOff,
    Assignment,
    SessionSwitch,
    Rule,
    CountRule, ///< a rule on the count of tiles, which goes with the engine
};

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
        const QString algorithms = m_dataDir.path() + QStringLiteral("/phosphor-works/algorithms");
        QVERIFY(QDir().mkpath(algorithms));
        QVERIFY(QFile::copy(QStringLiteral(PHOSPHOR_ENGINE_DATA_DIR "/algorithms/bsp.luau"),
                            algorithms + QStringLiteral("/bsp.luau")));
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
        settle();
        QCOMPARE(layouts->assignmentIdForScreen(kScreen, 1, QString()), first);

        QSignalSpy applied(world.runtime->layoutService(), &LayoutService::assignmentChangesApplied);
        QVERIFY(world.addRule(PhosphorEngineRules::ActionType::Float, {}));
        QVERIFY(world.desktops->removeDesktopNow(desktopId(1)));
        QCOMPARE(layouts->assignmentIdForScreen(kScreen, 1, QString()), second);
        settle();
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
        settle();
        QVERIFY(!world.tracker()->snapEngine()->isActiveOnScreen(kScreen));

        settings->setDefaultLayoutId(after->id().toString());
        QSignalSpy batches(world.tracker(), &WindowTracker::applyGeometriesBatch);
        settings->setAutotileEnabled(false);
        QVERIFY(world.tracker()->snapEngine()->isActiveOnScreen(kScreen));
        settle();
        QCOMPARE(batches.count(), scrolls ? 0 : 1);
        QCOMPARE(zone(), scrolls ? zoneBefore : after->zones().constFirst()->id().toString());
    }

    // The screen shows desktop 1, which keeps its mode. Only a desktop out of
    // view leaves the other mode: the mode goes off, or the desktop gets a layout.
    void desktopOutOfView_isLaidOutWhenItLeavesTiling_data()
    {
        QTest::addColumn<bool>("scrolls");
        QTest::addColumn<bool>("snapped");
        QTest::addColumn<QList<int>>("span");
        QTest::addColumn<QString>("inView");
        QTest::addColumn<bool>("minimized");
        QTest::addColumn<Leaves>("leaves");
        for (const auto& [leaves, how] : {std::pair{Leaves::ModeOff, "mode off"}, {Leaves::Assignment, "assignment"}}) {
            for (const bool scrolls : {false, true}) {
                const char* const mode = scrolls ? "scrolls" : "tiles";
                const QString other = scrolls ? QStringLiteral("autotile:bsp") : QStringLiteral("scrolling:");
                for (const bool snapped : {true, false}) {
                    const char* const zone = snapped ? "on a zone" : "never on a zone";
                    QTest::addRow("%s, %s, %s", how, mode, zone)
                        << scrolls << snapped << QList<int>{2} << other << false << leaves;
                    QTest::addRow("%s, %s, %s, minimized", how, mode, zone)
                        << scrolls << snapped << QList<int>{2} << other << true << leaves;
                    QTest::addRow("%s, %s, %s, on two desktops", how, mode, zone)
                        << scrolls << snapped << QList<int>{2, 3} << other << false << leaves;
                    QTest::addRow("%s, %s, %s, also in view", how, mode, zone)
                        << scrolls << snapped << QList<int>{2, 1} << other << false << leaves;
                }
            }
            for (const bool snapped : {true, false}) {
                QTest::addRow("%s, scrolls, %s, behind a screen that nothing runs", how,
                              snapped ? "on a zone" : "never on a zone")
                    << true << snapped << QList<int>{2} << QStringLiteral("autotile:none") << false << leaves;
            }
        }
        for (const bool scrolls : {false, true}) {
            const char* const mode = scrolls ? "scrolls" : "tiles";
            const QString same = scrolls ? QStringLiteral("scrolling:") : QStringLiteral("autotile:bsp");
            QTest::addRow("assignment, %s, behind the same mode", mode)
                << scrolls << true << QList<int>{2} << same << false << Leaves::Assignment;
            QTest::addRow("switch for the session, %s", mode)
                << scrolls << true << QList<int>{2} << same << false << Leaves::SessionSwitch;
            QTest::addRow("rule, %s", mode) << scrolls << true << QList<int>{2} << same << false << Leaves::Rule;
            QTest::addRow("rule on the count, %s", mode)
                << scrolls << true << QList<int>{2} << same << false << Leaves::CountRule;
        }
    }

    void desktopOutOfView_isLaidOutWhenItLeavesTiling()
    {
        QFETCH(bool, scrolls);
        QFETCH(bool, snapped);
        QFETCH(QList<int>, span);
        QFETCH(QString, inView);
        QFETCH(bool, minimized);
        QFETCH(Leaves, leaves);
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
        settle();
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
        settle();
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        const PhosphorEngine::PlacementEngineBase* tiling = world.runtime->autotileEngine();
        if (scrolls) {
            tiling = world.runtime->scrollEngine();
        }
        settle();
        QVERIFY(tiling->stateForContext(kScreen, 2, QString()));
        QCOMPARE(tiling->stateForContext(kScreen, 2, QString())->tiledWindowCount(), 1);
        desktops->updateScreenDesktop(kScreen, 1);
        settle();
        if (minimized) {
            world.pushWindow(2, true, span);
        }

        settings->setDefaultLayoutId(after->id().toString());
        const QSignalSpy moves(world.tracker(), &WindowTracker::applyGeometryRequested);
        const QList<QRect> frames = world.framesDuring([&] {
            if (leaves == Leaves::ModeOff) {
                if (scrolls) {
                    settings->setScrollingEnabled(false);
                } else {
                    settings->setAutotileEnabled(false);
                }
                return;
            }
            if (leaves == Leaves::Rule) {
                QVERIFY(
                    world.addLayoutRule(PhosphorRules::MatchExpression::makeLeaf(PhosphorRules::Field::VirtualDesktop,
                                                                                 PhosphorRules::Operator::Equals, 2),
                                        after));
                return;
            }
            if (leaves == Leaves::CountRule) {
                QVERIFY(world.addLayoutRule(
                    PhosphorRules::MatchExpression::makeLeaf(PhosphorEngineRules::MatchField::TiledWindowCount,
                                                             PhosphorRules::Operator::GreaterThan, 0),
                    after));
                return;
            }
            settings->setSessionOnlyLayoutSwitches(leaves == Leaves::SessionSwitch);
            const PhosphorZones::LayoutRegistry::LayoutSwitchScope scope(leaves == Leaves::SessionSwitch ? layouts
                                                                                                         : nullptr);
            for (const int desktop : span) {
                if (desktop != 1) {
                    layouts->assignLayoutById(kScreen, desktop, QString(), after->id().toString());
                }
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

    // A desktop out of view changes from one tiling mode to the other, or to
    // the one that runs no engine. The engine of the old mode lets it go, so the
    // compositor announces its windows to the new one.
    void desktopOutOfView_leavesTheEngineOfItsOldMode_data()
    {
        QTest::addColumn<bool>("scrolls");
        QTest::addColumn<QString>("after");
        QTest::newRow("tiles, then scrolls") << false << QStringLiteral("scrolling:");
        QTest::newRow("scrolls, then tiles") << true << QStringLiteral("autotile:bsp");
        QTest::newRow("tiles, then nothing runs") << false << QStringLiteral("autotile:none");
        QTest::newRow("scrolls, then nothing runs") << true << QStringLiteral("autotile:none");
    }

    void desktopOutOfView_leavesTheEngineOfItsOldMode()
    {
        QFETCH(bool, scrolls);
        QFETCH(QString, after);
        World world;
        QVERIFY(world.start());
        PhosphorZones::LayoutRegistry* const layouts = world.runtime->layoutManager();
        const PhosphorZones::Layout* const layout = world.addColumns(2);
        world.useAllModes(layout);
        PhosphorWorkspaces::VirtualDesktopManager* const desktops = world.runtime->virtualDesktopManager();
        PhosphorEngine::PlacementEngineBase* const tiling = world.runtime->autotileEngine();
        PhosphorEngine::PlacementEngineBase* const scrolling = world.runtime->scrollEngine();
        PhosphorEngine::PlacementEngineBase* const before = scrolls ? scrolling : tiling;
        PhosphorEngine::PlacementEngineBase* const other = scrolls ? tiling : scrolling;
        layouts->assignLayoutById(kScreen, 1, QString(), layout->id().toString());
        layouts->assignLayoutById(kScreen, 2, QString(),
                                  scrolls ? QStringLiteral("scrolling:") : QStringLiteral("autotile:bsp"));
        desktops->updateScreenDesktop(kScreen, 2);
        settle();
        QStringList ids;
        for (const QString& instance : {QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c")}) {
            ids.append(kAppId + QLatin1Char('|') + instance);
            world.tracker()->setWindowMetadata(instance, kAppId, kAppId, instance, QString(), 100, 2, QString(),
                                               static_cast<int>(PhosphorProtocol::WindowType::Normal), {});
            world.tracker()->setFrameGeometry(ids.constLast(), 100, 100, 800, 600);
            world.runtime->tilingService()->windowOpened(ids.constLast(), kScreen, 0, 0);
            settle();
        }
        settle();
        const QStringList order = before->managedWindowOrder(kScreen);
        QCOMPARE(order.size(), 3);
        desktops->updateScreenDesktop(kScreen, 1);
        settle();

        QSignalSpy released(world.runtime->tilingService(),
                            &PhosphorEngineRuntime::TilingService::windowsReleasedFromTiling);
        layouts->assignLayoutById(kScreen, 2, QString(), after);
        settle();
        QVERIFY(!before->stateForContext(kScreen, 2, QString()));
        QCOMPARE(released.count(), 1);
        QStringList releasedIds = released.at(0).at(0).toStringList();
        releasedIds.sort();
        QCOMPARE(releasedIds, ids);

        desktops->updateScreenDesktop(kScreen, 2);
        settle();
        // In another order than the one before.
        for (auto it = order.crbegin(); it != order.crend(); ++it) {
            world.runtime->tilingService()->windowOpened(*it, kScreen, 0, 0);
        }
        settle();
        const bool runs = after != QLatin1String("autotile:none");
        QCOMPARE(other->managedWindowOrder(kScreen), runs ? order : QStringList());
    }

    // A window on several desktops has a place on each one that tiles or
    // scrolls. The compositor announces it one time only.
    void windowOnTwoDesktops_hasAPlaceInBothModes_data()
    {
        QTest::addColumn<bool>("scrollsFirst");
        QTest::addColumn<bool>("floats");
        QTest::newRow("tiles, then scrolls") << false << false;
        QTest::newRow("scrolls, then tiles") << true << false;
        QTest::newRow("floats on the tiling desktop") << false << true;
        QTest::newRow("floats on the scrolling desktop") << true << true;
    }

    void windowOnTwoDesktops_hasAPlaceInBothModes()
    {
        QFETCH(bool, scrollsFirst);
        QFETCH(bool, floats);
        World world;
        QVERIFY(world.start());
        PhosphorZones::LayoutRegistry* const layouts = world.runtime->layoutManager();
        world.useAllModes(world.addColumns(2));
        PhosphorWorkspaces::VirtualDesktopManager* const desktops = world.runtime->virtualDesktopManager();
        const PhosphorPlacement::WindowTrackingService* const windows = world.tracker()->service();
        PhosphorEngine::PlacementEngineBase* const tiling = world.runtime->autotileEngine();
        PhosphorEngine::PlacementEngineBase* const scrolling = world.runtime->scrollEngine();
        const PhosphorEngine::PlacementEngineBase* const first = scrollsFirst ? scrolling : tiling;
        const PhosphorEngine::PlacementEngineBase* const second = scrollsFirst ? tiling : scrolling;
        const auto show = [desktops](int desktop) {
            desktops->updateScreenDesktop(kScreen, desktop);
            settle();
        };
        layouts->assignLayoutById(kScreen, 1, QString(),
                                  scrollsFirst ? QStringLiteral("scrolling:") : QStringLiteral("autotile:bsp"));
        layouts->assignLayoutById(kScreen, 2, QString(),
                                  scrollsFirst ? QStringLiteral("autotile:bsp") : QStringLiteral("scrolling:"));
        settle();
        world.pushWindow(1, false, {1, 2});
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        settle();
        if (floats) {
            world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, true);
            settle();
        }
        const PhosphorEngine::IPlacementState* const onFirst = first->stateForContext(kScreen, 1, QString());
        QVERIFY(onFirst);
        QVERIFY(onFirst->containsWindow(kWindowId));
        QCOMPARE(onFirst->isFloating(kWindowId), floats);

        for (int visit = 0; visit < 2; ++visit) {
            show(2);
            const PhosphorEngine::IPlacementState* const onSecond = second->stateForContext(kScreen, 2, QString());
            QVERIFY(onSecond);
            QVERIFY(onSecond->containsWindow(kWindowId));
            QCOMPARE(onSecond->isFloating(kWindowId), false);
            QCOMPARE(windows->isWindowFloating(kWindowId), false);
            show(1);
            QVERIFY(first->stateForContext(kScreen, 1, QString()));
            QVERIFY(first->stateForContext(kScreen, 1, QString())->containsWindow(kWindowId));
            QCOMPARE(windows->isWindowFloating(kWindowId), floats);
        }
        // It leaves desktop 2, and keeps its place on desktop 1.
        const QString tiles = world.runtime->tilingService()->currentTilesJson(kScreen);
        QVERIFY(floats || tiles.contains(kWindowId));
        world.pushWindow(1);
        settle();
        const PhosphorEngine::IPlacementState* const left = second->stateForContext(kScreen, 2, QString());
        QCOMPARE(left && left->containsWindow(kWindowId), false);
        QVERIFY(first->stateForContext(kScreen, 1, QString())->containsWindow(kWindowId));
        if (!floats) {
            QCOMPARE(world.runtime->tilingService()->currentTilesJson(kScreen), tiles);
        }
    }

    // The float of the desktop that the window leaves is not that of the one in view.
    void windowOnTwoDesktops_keepsItsFloatWhenItLeavesTheOther_data()
    {
        QTest::addColumn<bool>("scrollsFirst");
        QTest::newRow("leaves the scrolling desktop") << false;
        QTest::newRow("leaves the tiling desktop") << true;
    }

    void windowOnTwoDesktops_keepsItsFloatWhenItLeavesTheOther()
    {
        QFETCH(bool, scrollsFirst);
        World world;
        QVERIFY(world.start());
        PhosphorZones::LayoutRegistry* const layouts = world.runtime->layoutManager();
        world.useAllModes(world.addColumns(2));
        const PhosphorEngine::PlacementEngineBase* const first =
            scrollsFirst ? world.runtime->scrollEngine() : world.runtime->autotileEngine();
        const QString tiles = QStringLiteral("autotile:bsp");
        const QString scrolls = QStringLiteral("scrolling:");
        layouts->assignLayoutById(kScreen, 1, QString(), scrollsFirst ? scrolls : tiles);
        layouts->assignLayoutById(kScreen, 2, QString(), scrollsFirst ? tiles : scrolls);
        settle();
        world.pushWindow(1, false, {1, 2});
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        settle();
        for (const int desktop : {1, 2, 1}) {
            world.runtime->virtualDesktopManager()->updateScreenDesktop(kScreen, desktop);
            settle();
            world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, true);
            settle();
        }
        const QSignalSpy told(world.tracker(), &WindowTracker::windowFloatingChanged);
        world.pushWindow(1);
        settle();
        QVERIFY(first->stateForContext(kScreen, 1, QString())->isFloating(kWindowId));
        QVERIFY(world.tracker()->service()->isWindowFloating(kWindowId));
        QCOMPARE(told.count(), 0);
    }

    // A window is minimized on one desktop and restored on another one. It
    // floats on the first one only for the time that it is minimized.
    void windowOnTwoDesktops_isATileAgainWhereItWasMinimized_data()
    {
        QTest::addColumn<QString>("minimizedOn");
        QTest::addColumn<QString>("restoredOn");
        QTest::addColumn<bool>("hadPlace");
        QTest::addColumn<bool>("userFloat");
        const QString tiles = QStringLiteral("autotile:bsp");
        const QString scrolls = QStringLiteral("scrolling:");
        for (const bool hadPlace : {false, true}) {
            const char* const place = hadPlace ? "had a place there" : "had no place there";
            QTest::addRow("tiles, restored where it scrolls, %s", place) << tiles << scrolls << hadPlace << false;
            QTest::addRow("scrolls, restored where it tiles, %s", place) << scrolls << tiles << hadPlace << false;
            QTest::addRow("tiles, restored where it tiles, %s", place) << tiles << tiles << hadPlace << false;
            QTest::addRow("scrolls, restored where it scrolls, %s", place) << scrolls << scrolls << hadPlace << false;
        }
        QTest::newRow("floats by the user, tiles") << tiles << scrolls << true << true;
        QTest::newRow("floats by the user, scrolls") << scrolls << tiles << true << true;
    }

    void windowOnTwoDesktops_isATileAgainWhereItWasMinimized()
    {
        QFETCH(QString, minimizedOn);
        QFETCH(QString, restoredOn);
        QFETCH(bool, hadPlace);
        QFETCH(bool, userFloat);
        World world;
        QVERIFY(world.start());
        PhosphorZones::LayoutRegistry* const layouts = world.runtime->layoutManager();
        world.useAllModes(world.addColumns(2));
        const auto engineOf = [&world](const QString& mode) -> const PhosphorEngine::PlacementEngineBase* {
            if (mode == QLatin1String("scrolling:")) {
                return world.runtime->scrollEngine();
            }
            return world.runtime->autotileEngine();
        };
        const auto floatsOn = [&](int desktop) {
            const PhosphorEngine::IPlacementState* const state =
                engineOf(desktop == 1 ? minimizedOn : restoredOn)->stateForContext(kScreen, desktop, QString());
            return state && state->containsWindow(kWindowId) ? std::optional(state->isFloating(kWindowId))
                                                             : std::nullopt;
        };
        const auto show = [&world](int desktop) {
            world.runtime->virtualDesktopManager()->updateScreenDesktop(kScreen, desktop);
            settle();
        };
        layouts->assignLayoutById(kScreen, 1, QString(), minimizedOn);
        layouts->assignLayoutById(kScreen, 2, QString(), restoredOn);
        settle();
        world.pushWindow(1, false, {1, 2});
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        settle();
        if (hadPlace) {
            show(2);
            show(1);
        }
        if (userFloat) {
            world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, true);
            settle();
        }
        world.pushWindow(1, true, {1, 2});
        world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, true);
        settle();
        QCOMPARE(floatsOn(1), std::optional(true));

        show(2);
        world.pushWindow(1, false, {1, 2});
        world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, false);
        settle();
        QCOMPARE(floatsOn(2), std::optional(false));
        QCOMPARE(world.tracker()->service()->isWindowFloating(kWindowId), false);
        show(1);
        QCOMPARE(floatsOn(1), std::optional(userFloat));
        QCOMPARE(world.tracker()->service()->isWindowFloating(kWindowId), userFloat);
    }

    // A desktop that is only passed while the window is minimized gets no float that stays.
    void minimizedWindow_floatsOnNoDesktopItPassed_data()
    {
        QTest::addColumn<QString>("mode");
        QTest::addColumn<int>("restoredOn");
        for (const int restoredOn : {1, 2, 3}) {
            QTest::addRow("tiles, restored on %d", restoredOn) << QStringLiteral("autotile:bsp") << restoredOn;
            QTest::addRow("scrolls, restored on %d", restoredOn) << QStringLiteral("scrolling:") << restoredOn;
        }
    }

    void minimizedWindow_floatsOnNoDesktopItPassed()
    {
        QFETCH(QString, mode);
        QFETCH(int, restoredOn);
        World world;
        QVERIFY(world.start());
        world.useAllModes(world.addColumns(2));
        const PhosphorEngine::PlacementEngineBase* engine = world.runtime->autotileEngine();
        if (mode == QLatin1String("scrolling:")) {
            engine = world.runtime->scrollEngine();
        }
        const auto show = [&world](int desktop) {
            world.runtime->virtualDesktopManager()->updateScreenDesktop(kScreen, desktop);
            settle();
        };
        for (const int desktop : {1, 2, 3}) {
            world.runtime->layoutManager()->assignLayoutById(kScreen, desktop, QString(), mode);
        }
        settle();
        world.pushWindow(1, false, {1, 2, 3});
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        settle();
        world.pushWindow(1, true, {1, 2, 3});
        world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, true);
        settle();
        show(2);
        show(restoredOn);
        world.pushWindow(1, false, {1, 2, 3});
        world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, false);
        settle();
        for (const int desktop : {1, 2, 3}) {
            show(desktop);
            const PhosphorEngine::IPlacementState* const state = engine->stateForContext(kScreen, desktop, QString());
            QVERIFY2(state && state->containsWindow(kWindowId), qPrintable(QString::number(desktop)));
            QVERIFY2(!state->isFloating(kWindowId), qPrintable(QString::number(desktop)));
        }
    }

    // The user floated the window on desktop 2 of the same engine. The engine
    // remembers that float when the one of the minimized window ends.
    void minimizedWindow_keepsTheFloatOfAnotherDesktop_data()
    {
        QTest::addColumn<bool>("scrolls");
        QTest::newRow("tiles") << false;
        QTest::newRow("scrolls") << true;
    }

    void minimizedWindow_keepsTheFloatOfAnotherDesktop()
    {
        QFETCH(bool, scrolls);
        World world;
        QVERIFY(world.start());
        world.useAllModes(world.addColumns(2));
        const PhosphorEngine::PlacementEngineBase* const engine =
            scrolls ? world.runtime->scrollEngine() : world.runtime->autotileEngine();
        const auto show = [&world](int desktop) {
            world.runtime->virtualDesktopManager()->updateScreenDesktop(kScreen, desktop);
            settle();
        };
        for (const int desktop : {1, 2}) {
            world.runtime->layoutManager()->assignLayoutById(
                kScreen, desktop, QString(), scrolls ? QStringLiteral("scrolling:") : QStringLiteral("autotile:bsp"));
        }
        settle();
        world.pushWindow(1, false, {1, 2});
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        settle();
        show(2);
        world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, true);
        settle();
        show(1);
        world.pushWindow(1, true, {1, 2});
        world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, true);
        settle();
        QVERIFY(engine->isModeSpecificFloated(kWindowId));
        // The float of the minimize is not one of the user, although the record names that of desktop 2.
        const auto minimized = engine->capturePlacement(kWindowId);
        QVERIFY(minimized && !minimized->slotFor(engine->engineId()).isUserFloat());
        show(2);
        world.pushWindow(1, false, {1, 2});
        settle();
        QVERIFY(!engine->stateForContext(kScreen, 1, QString())->isFloating(kWindowId));
        QVERIFY(engine->stateForContext(kScreen, 2, QString())->isFloating(kWindowId));
        QVERIFY(engine->isModeSpecificFloated(kWindowId));
        // It is still the float of the user.
        const auto placement = engine->capturePlacement(kWindowId);
        QVERIFY(placement);
        QVERIFY(placement->slotFor(engine->engineId()).isUserFloat());
    }

    // Only the user ends a float of the user. The window floats on desktop 2, is minimized on desktop 1 and is
    // restored on desktop 2. It floats there again, and has its place on desktop 1 again.
    void minimize_endsNoFloatOfTheUser_data()
    {
        QTest::addColumn<QString>("minimizedOn");
        QTest::addColumn<QString>("floatsOn");
        QTest::addColumn<bool>("isPolicy");
        const QList<std::pair<const char*, QString>> modes{{"snaps", QString()},
                                                           {"tiles", QStringLiteral("autotile:bsp")},
                                                           {"scrolls", QStringLiteral("scrolling:")}};
        for (const auto& [first, firstMode] : modes) {
            for (const auto& [second, secondMode] : modes) {
                QTest::addRow("%s, floats where it %s", first, second) << firstMode << secondMode << false;
                QTest::addRow("%s, floats where it %s, policy", first, second) << firstMode << secondMode << true;
            }
        }
    }

    void minimize_endsNoFloatOfTheUser()
    {
        QFETCH(QString, minimizedOn);
        QFETCH(QString, floatsOn);
        QFETCH(bool, isPolicy);
        World world;
        QVERIFY(world.start());
        const PhosphorZones::Layout* const layout = world.addColumns(2);
        world.useAllModes(layout);
        world.tracker()->setMinimizeFloatPolicy(isPolicy, 0, 0);
        const auto show = [&world](int desktop) {
            world.runtime->virtualDesktopManager()->updateScreenDesktop(kScreen, desktop);
            settle();
        };
        const auto modeOf = [&](int desktop) {
            return desktop == 1 ? minimizedOn : floatsOn;
        };
        const auto stateOn = [&](int desktop) -> const PhosphorEngine::IPlacementState* {
            const PhosphorEngine::PlacementEngineBase* engine = world.tracker()->snapEngine();
            if (modeOf(desktop) == QLatin1String("scrolling:")) {
                engine = world.runtime->scrollEngine();
            } else if (!modeOf(desktop).isEmpty()) {
                engine = world.runtime->autotileEngine();
            }
            return engine->stateForContext(kScreen, desktop, QString());
        };
        const auto isFloatingOn = [&](int desktop) {
            const PhosphorEngine::IPlacementState* const state = stateOn(desktop);
            return state && state->containsWindow(kWindowId) ? std::optional(state->isFloating(kWindowId))
                                                             : std::nullopt;
        };
        const auto place = [&](int desktop) {
            if (modeOf(desktop).isEmpty()) {
                world.runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(1)->id().toString(), kScreen);
            } else if (!isFloatingOn(desktop)) {
                // The compositor announces a window that no tiling engine has.
                world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
            }
            settle();
        };
        for (const int desktop : {1, 2}) {
            if (!modeOf(desktop).isEmpty()) {
                world.runtime->layoutManager()->assignLayoutById(kScreen, desktop, QString(), modeOf(desktop));
            }
        }
        settle();
        world.pushWindow(1, false, {1, 2});
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        settle();
        const bool hasNeighbor = !minimizedOn.isEmpty();
        if (hasNeighbor) {
            // It fills the space while the window is minimized.
            const QString neighbor = kAppId + QStringLiteral("|neighbor");
            world.tracker()->setWindowMetadata(QStringLiteral("neighbor"), kAppId, kAppId, QString(), QString(), 101, 1,
                                               QString(), static_cast<int>(PhosphorProtocol::WindowType::Normal), {});
            world.tracker()->setFrameGeometry(neighbor, 0, 0, 800, 600);
            world.runtime->tilingService()->windowOpened(neighbor, kScreen, 0, 0);
            settle();
            QCOMPARE(stateOn(1)->tiledWindowCount(), 2);
        }
        place(1);
        QCOMPARE(isFloatingOn(1), std::optional(false));
        show(2);
        place(2);
        QCOMPARE(isFloatingOn(2), std::optional(false));
        world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, true);
        settle();
        QCOMPARE(isFloatingOn(2), std::optional(true));
        show(1);
        QCOMPARE(isFloatingOn(1), std::optional(false));
        QCOMPARE(isFloatingOn(2), std::optional(true));

        world.pushWindow(1, true, {1, 2});
        if (!isPolicy) {
            world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, true);
        }
        settle();
        QCOMPARE(isFloatingOn(1), std::optional(true));
        QVERIFY(!hasNeighbor || stateOn(1)->tiledWindowCount() == 1);
        QCOMPARE(isFloatingOn(2), std::optional(true));
        show(2);
        QCOMPARE(isFloatingOn(2), std::optional(true));
        world.pushWindow(1, false, {1, 2});
        // The compositor asks again while the window floats.
        for (int i = 0; !isPolicy && i < 3; ++i) {
            world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, false);
            settle();
        }
        settle();
        QCOMPARE(isFloatingOn(2), std::optional(true));
        QVERIFY(world.tracker()->isWindowFloating(kWindowId));
        // It is no float of the minimize that a restart of the compositor would leave out.
        QVERIFY(world.tracker()->getFloatingWindows().contains(kWindowId));
        show(1);
        QCOMPARE(isFloatingOn(1), std::optional(false));
        QVERIFY(!hasNeighbor || stateOn(1)->tiledWindowCount() == 2);
        QVERIFY(!world.tracker()->isWindowFloating(kWindowId));
        show(2);
        QCOMPARE(isFloatingOn(2), std::optional(true));

        // The user ends the float.
        world.tracker()->setWindowFloating(kWindowId, false);
        settle();
        QCOMPARE(isFloatingOn(2), std::optional(false));
        QVERIFY(!world.tracker()->isWindowFloating(kWindowId));
    }

    // All desktops snap. The user floats the window on desktop 2 and minimizes it on desktop 1. That float stays also
    // when the minimize ends in an unusual way.
    void snapping_keepsTheFloatOfTheUser_data()
    {
        QTest::addColumn<QString>("what");
        for (const char* const what : {"late request", "minimized again", "left the desktop", "moved the desktop"}) {
            QTest::addRow("%s", what) << QString::fromLatin1(what);
        }
    }

    void snapping_keepsTheFloatOfTheUser()
    {
        QFETCH(QString, what);
        World world;
        QVERIFY(world.start());
        const PhosphorZones::Layout* const layout = world.addColumns(2);
        world.useAllModes(layout);
        world.tracker()->setMinimizeFloatPolicy(false, 0, 0);
        const auto show = [&world](int desktop) {
            world.runtime->virtualDesktopManager()->updateScreenDesktop(kScreen, desktop);
            settle();
        };
        const auto stateOn = [&](int desktop) {
            return static_cast<const PhosphorSnapEngine::SnapState*>(
                std::as_const(*world.tracker()->snapEngine()).stateForContext(kScreen, desktop, QString()));
        };
        const auto requestFloat = [&](bool floating) {
            world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, floating);
            settle();
        };
        const QString zoneId = layout->zones().at(1)->id().toString();
        world.pushWindow(1, false, {1, 2});
        world.runtime->snapService()->windowSnapped(kWindowId, zoneId, kScreen);
        settle();
        show(2);
        world.runtime->snapService()->windowSnapped(kWindowId, zoneId, kScreen);
        requestFloat(true);
        show(1);
        QVERIFY(stateOn(1)->isWindowSnapped(kWindowId));
        QVERIFY(stateOn(2)->isFloating(kWindowId));
        world.pushWindow(1, true, {1, 2});
        requestFloat(true);
        QVERIFY(stateOn(1)->isMinimizeFloat(kWindowId));
        QVERIFY(!stateOn(2)->isMinimizeFloat(kWindowId));

        QList<int> desktops{1, 2};
        if (what == QLatin1String("left the desktop")) {
            desktops = {2};
        } else if (what == QLatin1String("moved the desktop")) {
            desktops = {2, 3};
        }
        if (desktops != QList<int>{1, 2}) {
            world.pushWindow(desktops.first(), true, desktops);
            settle();
        }
        if (desktops.contains(3)) {
            QVERIFY(stateOn(3) && stateOn(3)->isMinimizeFloat(kWindowId));
        }
        show(2);
        world.pushWindow(desktops.first(), false, desktops);
        if (what == QLatin1String("minimized again")) {
            world.pushWindow(desktops.first(), true, desktops);
            requestFloat(true);
            world.pushWindow(desktops.first(), false, desktops);
        }
        requestFloat(false);
        QVERIFY(stateOn(2)->isFloating(kWindowId));
        QVERIFY(!stateOn(2)->isMinimizeFloat(kWindowId));
        QVERIFY(!world.tracker()->service()->isSuspensionFloat(kWindowId));
        const int other = desktops.last() == 3 ? 3 : 1;
        if (desktops.contains(other)) {
            show(other);
            QCOMPARE(stateOn(other)->zonesForWindow(kWindowId), QStringList{zoneId});
            const QSignalSpy moves(world.tracker(), &PhosphorEngineRuntime::WindowTracker::applyGeometryRequested);
            requestFloat(false);
            QCOMPARE(stateOn(other)->zonesForWindow(kWindowId), QStringList{zoneId});
            QCOMPARE(moves.count(), 0);
            show(2);
            QVERIFY(stateOn(2)->isFloating(kWindowId));
        }
    }

    // The compositor asks for the float of a minimize, or for its end, while the screen shows a desktop that the window
    // is not on.
    void minimize_ofAWindowOutOfView_data()
    {
        QTest::addColumn<QString>("windowMode");
        QTest::addColumn<QString>("shownMode");
        QTest::addColumn<bool>("isEndOutOfView");
        const QList<std::pair<const char*, QString>> modes{{"snaps", QString()},
                                                           {"tiles", QStringLiteral("autotile:bsp")},
                                                           {"scrolls", QStringLiteral("scrolling:")}};
        for (const auto& [first, firstMode] : modes) {
            for (const auto& [second, secondMode] : modes) {
                QTest::addRow("%s, shown %s", first, second) << firstMode << secondMode << false;
                QTest::addRow("%s, shown %s, end out of view", first, second) << firstMode << secondMode << true;
            }
        }
    }

    void minimize_ofAWindowOutOfView()
    {
        QFETCH(QString, windowMode);
        QFETCH(QString, shownMode);
        QFETCH(bool, isEndOutOfView);
        World world;
        QVERIFY(world.start());
        const PhosphorZones::Layout* const layout = world.addColumns(2);
        world.useAllModes(layout);
        world.tracker()->setMinimizeFloatPolicy(false, 0, 0);
        const auto show = [&world](int desktop) {
            world.runtime->virtualDesktopManager()->updateScreenDesktop(kScreen, desktop);
            settle();
        };
        const PhosphorEngine::PlacementEngineBase* engine = world.tracker()->snapEngine();
        if (windowMode == QLatin1String("scrolling:")) {
            engine = world.runtime->scrollEngine();
        } else if (!windowMode.isEmpty()) {
            engine = world.runtime->autotileEngine();
        }
        const auto isFloatingOn = [&](int desktop) {
            const PhosphorEngine::IPlacementState* const state = engine->stateForContext(kScreen, desktop, QString());
            return state && state->containsWindow(kWindowId) ? std::optional(state->isFloating(kWindowId))
                                                             : std::nullopt;
        };
        const auto requestFloat = [&](bool floating) {
            world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, floating);
            settle();
        };
        // The window is on desktops 2 and 3, and it floats on 3.
        for (const int desktop : {2, 3}) {
            if (!windowMode.isEmpty()) {
                world.runtime->layoutManager()->assignLayoutById(kScreen, desktop, QString(), windowMode);
            }
        }
        if (!shownMode.isEmpty()) {
            world.runtime->layoutManager()->assignLayoutById(kScreen, 1, QString(), shownMode);
        }
        const auto place = [&] {
            if (windowMode.isEmpty()) {
                world.runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(1)->id().toString(), kScreen);
                settle();
            }
        };
        show(2);
        world.pushWindow(2, false, {2, 3});
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        settle();
        place();
        show(3);
        place();
        requestFloat(true);
        show(2);
        QCOMPARE(isFloatingOn(2), std::optional(false));
        QCOMPARE(isFloatingOn(3), std::optional(true));

        world.pushWindow(2, true, {2, 3});
        show(1);
        requestFloat(true);
        if (!isEndOutOfView) {
            show(2);
        }
        world.pushWindow(2, false, {2, 3});
        requestFloat(false);
        requestFloat(false);
        QCOMPARE(isFloatingOn(3), std::optional(true));
        show(2);
        requestFloat(false);
        QCOMPARE(isFloatingOn(2), std::optional(false));
        QVERIFY(!world.tracker()->isWindowFloating(kWindowId));
        QVERIFY(!world.tracker()->service()->isSuspensionFloat(kWindowId));
        show(3);
        requestFloat(false);
        QCOMPARE(isFloatingOn(3), std::optional(true));
        show(1);
        for (const PhosphorEngine::PlacementEngineBase* other :
             std::array<const PhosphorEngine::PlacementEngineBase*, 3>{
                 world.tracker()->snapEngine(), world.runtime->autotileEngine(), world.runtime->scrollEngine()}) {
            const PhosphorEngine::IPlacementState* const state = other->stateForContext(kScreen, 1, QString());
            QVERIFY(!state || !state->containsWindow(kWindowId));
        }
    }

    // The user floats a window that is minimized. The end of the minimize does not end that float.
    void minimizedWindow_floatOfTheUserStays_data()
    {
        QTest::addColumn<QString>("mode");
        QTest::newRow("snaps") << QString();
        QTest::newRow("tiles") << QStringLiteral("autotile:bsp");
        QTest::newRow("scrolls") << QStringLiteral("scrolling:");
    }

    void minimizedWindow_floatOfTheUserStays()
    {
        QFETCH(QString, mode);
        World world;
        QVERIFY(world.start());
        const PhosphorZones::Layout* const layout = world.addColumns(2);
        world.useAllModes(layout);
        world.tracker()->setMinimizeFloatPolicy(false, 0, 0);
        if (!mode.isEmpty()) {
            world.runtime->layoutManager()->assignLayoutById(kScreen, 1, QString(), mode);
        }
        settle();
        world.pushWindow(1);
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        settle();
        if (mode.isEmpty()) {
            world.runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(1)->id().toString(), kScreen);
        }
        QVERIFY(!world.tracker()->isWindowFloating(kWindowId));
        world.pushWindow(1, true);
        world.tracker()->setWindowFloating(kWindowId, true);
        settle();
        QVERIFY(world.tracker()->isWindowFloating(kWindowId));
        world.pushWindow(1, false);
        world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, false);
        settle();
        QVERIFY(world.tracker()->isWindowFloating(kWindowId));
        QVERIFY(world.tracker()->getFloatingWindows().contains(kWindowId));
        world.tracker()->setWindowFloating(kWindowId, false);
        settle();
        QVERIFY(!world.tracker()->isWindowFloating(kWindowId));
    }

    // The window is on two desktops with the same mode and is minimized on desktop 1. The user floats it, and it is
    // restored on desktop 2.
    void minimizedWindow_floatOfTheUserStaysOnItsDesktop_data()
    {
        minimizedWindow_floatOfTheUserStays_data();
    }

    void minimizedWindow_floatOfTheUserStaysOnItsDesktop()
    {
        QFETCH(QString, mode);
        World world;
        QVERIFY(world.start());
        const PhosphorZones::Layout* const layout = world.addColumns(2);
        world.useAllModes(layout);
        world.tracker()->setMinimizeFloatPolicy(false, 0, 0);
        const auto show = [&world](int desktop) {
            world.runtime->virtualDesktopManager()->updateScreenDesktop(kScreen, desktop);
            settle();
        };
        if (!mode.isEmpty()) {
            for (const int desktop : {1, 2}) {
                world.runtime->layoutManager()->assignLayoutById(kScreen, desktop, QString(), mode);
            }
        }
        settle();
        world.pushWindow(1, false, {1, 2});
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        settle();
        for (const int desktop : {2, 1}) {
            show(desktop);
            if (mode.isEmpty()) {
                world.runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(1)->id().toString(), kScreen);
            }
        }
        world.pushWindow(1, true, {1, 2});
        world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, true);
        world.tracker()->setWindowFloating(kWindowId, true);
        settle();
        show(2);
        world.pushWindow(1, false, {1, 2});
        world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, false);
        settle();
        QVERIFY(!world.tracker()->isWindowFloating(kWindowId));
        show(1);
        QVERIFY(world.tracker()->isWindowFloating(kWindowId));
    }

    // The user floats the window on desktop 2, which has another mode for a time. The window is minimized on desktop 1
    // while desktop 2 gets its mode back, and it is restored on desktop 1.
    void minimize_keepsAFloatThatComesBack_data()
    {
        QTest::addColumn<QString>("mode");
        QTest::newRow("tiles") << QStringLiteral("autotile:bsp");
        QTest::newRow("scrolls") << QStringLiteral("scrolling:");
    }

    void minimize_keepsAFloatThatComesBack()
    {
        QFETCH(QString, mode);
        World world;
        QVERIFY(world.start());
        const PhosphorZones::Layout* const layout = world.addColumns(2);
        world.useAllModes(layout);
        world.tracker()->setMinimizeFloatPolicy(false, 0, 0);
        const auto show = [&world](int desktop) {
            world.runtime->virtualDesktopManager()->updateScreenDesktop(kScreen, desktop);
            settle();
        };
        const auto setMode = [&world](int desktop, const QString& id) {
            world.runtime->layoutManager()->assignLayoutById(kScreen, desktop, QString(), id);
            settle();
        };
        setMode(1, mode);
        setMode(2, mode);
        world.pushWindow(1, false, {1, 2});
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        settle();
        show(2);
        world.tracker()->setWindowFloating(kWindowId, true);
        settle();
        show(1);
        setMode(2, layout->id().toString());
        world.pushWindow(1, true, {1, 2});
        world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, true);
        settle();
        setMode(2, mode);
        show(2);
        show(1);
        world.pushWindow(1, false, {1, 2});
        world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, false);
        settle();
        QVERIFY(!world.tracker()->isWindowFloating(kWindowId));
        show(2);
        QVERIFY(world.tracker()->isWindowFloating(kWindowId));
    }

    // Desktop 1 changes to snapping while the window floats on desktop 2. The engine keeps what belongs to the window,
    // and the compositor hears of the float when desktop 2 is shown.
    void modeChange_keepsTheValuesOfTheWindow_data()
    {
        minimize_keepsAFloatThatComesBack_data();
    }

    void modeChange_keepsTheValuesOfTheWindow()
    {
        QFETCH(QString, mode);
        World world;
        QVERIFY(world.start());
        const PhosphorZones::Layout* const layout = world.addColumns(2);
        world.useAllModes(layout);
        PhosphorEngine::PlacementEngineBase* engine = world.runtime->autotileEngine();
        if (mode == QLatin1String("scrolling:")) {
            engine = world.runtime->scrollEngine();
        }
        const auto show = [&world](int desktop) {
            world.runtime->virtualDesktopManager()->updateScreenDesktop(kScreen, desktop);
            settle();
        };
        for (const int desktop : {1, 2}) {
            world.runtime->layoutManager()->assignLayoutById(kScreen, desktop, QString(), mode);
        }
        settle();
        world.pushWindow(1, false, {1, 2});
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 300, 200);
        settle();
        show(2);
        world.tracker()->setWindowFloating(kWindowId, true);
        settle();
        show(1);
        QCOMPARE(engine->windowMinimumSize(kWindowId), QSize(300, 200));
        bool toldFloating = false;
        connect(world.tracker(), &WindowTracker::windowFloatingChanged, this,
                [&toldFloating](const QString& windowId, bool floating) {
                    if (windowId == kWindowId) {
                        toldFloating = floating;
                    }
                });
        world.runtime->layoutManager()->assignLayoutById(kScreen, 1, QString(), layout->id().toString());
        settle();
        QCOMPARE(engine->windowMinimumSize(kWindowId), QSize(300, 200));
        QVERIFY(engine->isModeSpecificFloated(kWindowId));
        // A window without a zone comes back from scrolling as a float of snapping.
        world.runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(1)->id().toString(), kScreen);
        settle();
        QVERIFY(!toldFloating);
        show(2);
        QVERIFY(toldFloating);
    }

    // The screen gets a new id while a window is minimized. The places of the minimize follow it.
    void minimize_followsARenamedScreen_data()
    {
        minimize_keepsAFloatThatComesBack_data();
    }

    void minimize_followsARenamedScreen()
    {
        QFETCH(QString, mode);
        World world;
        QVERIFY(world.start());
        world.useAllModes(world.addColumns(2));
        world.tracker()->setMinimizeFloatPolicy(false, 0, 0);
        const PhosphorEngine::PlacementEngineBase* engine = world.runtime->autotileEngine();
        if (mode == QLatin1String("scrolling:")) {
            engine = world.runtime->scrollEngine();
        }
        for (const int desktop : {1, 2}) {
            world.runtime->layoutManager()->assignLayoutById(kScreen, desktop, QString(), mode);
        }
        settle();
        world.pushWindow(1, false, {1, 2});
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        settle();
        world.pushWindow(1, true, {1, 2});
        world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, true);
        settle();
        world.runtime->virtualDesktopManager()->updateScreenDesktop(kScreen, 2);
        settle();
        const QString renamed = world.screens->connectSameModel();
        settle();
        const PhosphorEngine::IPlacementState* const state = engine->stateForContext(renamed, 1, QString());
        QVERIFY(state && state->isFloating(kWindowId));
        world.pushWindow(1, false, {1, 2});
        world.tracker()->setWindowFloatingForScreen(kWindowId, renamed, false);
        QVERIFY(!state->isFloating(kWindowId));
    }

    // The user floats the window, and a rule floats it too when the desktop scrolls again. It stays the user's float.
    void modeChange_aRuleTakesNoFloatOfTheUser()
    {
        World world;
        QVERIFY(world.start());
        const PhosphorZones::Layout* const layout = world.addColumns(2);
        world.useAllModes(layout);
        const PhosphorEngine::PlacementEngineBase* const engine = world.runtime->scrollEngine();
        const auto setMode = [&world](int desktop, const QString& id) {
            world.runtime->layoutManager()->assignLayoutById(kScreen, desktop, QString(), id);
            settle();
        };
        setMode(1, QStringLiteral("scrolling:"));
        setMode(2, QStringLiteral("scrolling:"));
        world.pushWindow(1, false, {1, 2});
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        settle();
        world.runtime->virtualDesktopManager()->updateScreenDesktop(kScreen, 2);
        settle();
        world.tracker()->setWindowFloating(kWindowId, true);
        settle();
        setMode(2, layout->id().toString());
        QVERIFY(world.addRule(PhosphorEngineRules::ActionType::Float, {}));
        setMode(2, QStringLiteral("scrolling:"));
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        settle();
        const auto placement = engine->capturePlacement(kWindowId);
        QVERIFY(placement && placement->virtualDesktop == 2);
        QVERIFY(placement->slotFor(engine->engineId()).isUserFloat());
    }

    // The window has a place on desktop 1 and floats on desktop 2. Desktop 2 snaps for a time.
    void modeChange_givesTheFloatBack_data()
    {
        QTest::addColumn<QString>("mode");
        QTest::addColumn<bool>("isInView");
        QTest::addColumn<bool>("hasLeft");
        QTest::addColumn<bool>("isFocusFirst");
        for (const char* mode : {"autotile:bsp", "scrolling:"}) {
            QTest::addRow("%s in view", mode) << QString::fromLatin1(mode) << true << false << false;
            QTest::addRow("%s in view, focus first", mode) << QString::fromLatin1(mode) << true << false << true;
            QTest::addRow("%s out of view", mode) << QString::fromLatin1(mode) << false << false << false;
            QTest::addRow("%s left the desktop for a time", mode)
                << QString::fromLatin1(mode) << false << true << false;
        }
    }

    void modeChange_givesTheFloatBack()
    {
        QFETCH(QString, mode);
        QFETCH(bool, isInView);
        QFETCH(bool, hasLeft);
        QFETCH(bool, isFocusFirst);
        World world;
        QVERIFY(world.start());
        world.useAllModes(world.addColumns(2));
        const PhosphorEngine::PlacementEngineBase* engine = world.runtime->autotileEngine();
        if (mode == QLatin1String("scrolling:")) {
            engine = world.runtime->scrollEngine();
        }
        const auto floatsOn = [&](int desktop) {
            const PhosphorEngine::IPlacementState* const state = engine->stateForContext(kScreen, desktop, QString());
            return state && state->containsWindow(kWindowId) ? std::optional(state->isFloating(kWindowId))
                                                             : std::nullopt;
        };
        for (const int desktop : {1, 2}) {
            world.runtime->layoutManager()->assignLayoutById(kScreen, desktop, QString(), mode);
        }
        settle();
        world.pushWindow(1, false, {1, 2});
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        settle();
        world.runtime->virtualDesktopManager()->updateScreenDesktop(kScreen, 2);
        settle();
        world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, true);
        settle();
        QCOMPARE(floatsOn(1), std::optional(false));
        QCOMPARE(floatsOn(2), std::optional(true));
        if (!isInView) {
            world.runtime->virtualDesktopManager()->updateScreenDesktop(kScreen, 1);
            settle();
        }
        world.runtime->layoutManager()->assignLayoutById(
            kScreen, 2, QString(), world.runtime->layoutManager()->layouts().first()->id().toString());
        settle();
        QCOMPARE(floatsOn(2), std::nullopt);
        QCOMPARE(floatsOn(1), std::optional(false));
        // The prune of a desktop that goes away asks for these.
        QVERIFY(engine->desktopsWithActiveState().contains(2));
        if (hasLeft) {
            for (const QList<int>& desktops : {QList<int>{1}, QList<int>{1, 2}}) {
                world.pushWindow(1, false, desktops);
                settle();
            }
        }
        world.runtime->layoutManager()->assignLayoutById(kScreen, 2, QString(), mode);
        settle();
        world.runtime->virtualDesktopManager()->updateScreenDesktop(kScreen, 2);
        settle();
        if (isFocusFirst) {
            world.runtime->tilingService()->notifyWindowFocused(kWindowId, kScreen);
            settle();
        }
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        settle();
        // The place on a desktop that the window left is gone.
        QCOMPARE(floatsOn(2), std::optional(!hasLeft));
        QCOMPARE(engine->isModeSpecificFloated(kWindowId), !hasLeft);
        QCOMPARE(floatsOn(1), std::optional(false));
    }

    // The window was in a zone of desktop 2, and it is a tile there now. When desktop 2 snaps again, a float of the
    // user on desktop 1 changes nothing for it: the same zone and the same frames as without the float.
    void modeOff_doesNotSeeTheFloatOfAnotherDesktop_data()
    {
        QTest::addColumn<QString>("mode");
        QTest::addRow("tiles") << QStringLiteral("autotile:bsp");
        QTest::addRow("scrolls") << QStringLiteral("scrolling:");
    }

    void modeOff_doesNotSeeTheFloatOfAnotherDesktop()
    {
        QFETCH(QString, mode);
        QList<int> zones[2];
        QList<QRect> frames[2];
        QList<bool> told[2];
        for (const int floats : {0, 1}) {
            cleanup();
            init();
            World world;
            QVERIFY(world.start());
            const PhosphorZones::Layout* const layout = world.addColumns(3);
            world.useAllModes(layout);
            const PhosphorEngine::PlacementEngineBase* engine = world.runtime->autotileEngine();
            if (mode == QLatin1String("scrolling:")) {
                engine = world.runtime->scrollEngine();
            }
            const auto show = [&world](int desktop) {
                world.runtime->virtualDesktopManager()->updateScreenDesktop(kScreen, desktop);
                settle();
            };
            const auto assign = [&world](int desktop, const QString& id) {
                world.runtime->layoutManager()->assignLayoutById(kScreen, desktop, QString(), id);
                settle();
            };
            assign(1, mode);
            assign(2, layout->id().toString());
            world.pushWindow(1, false, {1, 2});
            show(2);
            world.runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(1)->id().toString(), kScreen);
            settle();
            assign(2, mode);
            world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
            settle();
            show(1);
            world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
            settle();
            if (floats == 1) {
                world.tracker()->setWindowFloating(kWindowId, true);
                settle();
            }
            show(2);
            const PhosphorEngine::IPlacementState* const first = engine->stateForContext(kScreen, 1, QString());
            const PhosphorEngine::IPlacementState* const second = engine->stateForContext(kScreen, 2, QString());
            QVERIFY(first && first->containsWindow(kWindowId));
            QCOMPARE(first->isFloating(kWindowId), floats == 1);
            QVERIFY(second && second->containsWindow(kWindowId) && !second->isFloating(kWindowId));
            QObject receiver;
            QObject::connect(world.tracker(), &WindowTracker::windowFloatingChanged, &receiver,
                             [&told, floats](const QString& windowId, bool isFloating) {
                                 if (windowId == kWindowId) {
                                     told[floats].append(isFloating);
                                 }
                             });
            frames[floats] = world.framesDuring([&] {
                assign(2, layout->id().toString());
            });
            // Each run has zones with new ids, so the numbers tell.
            const QStringList held = world.tracker()->service()->zonesForWindow(kWindowId);
            for (const PhosphorZones::Zone* const zone : layout->zones()) {
                if (held.contains(zone->id().toString())) {
                    zones[floats].append(zone->zoneNumber());
                }
            }
        }
        QVERIFY(!zones[0].isEmpty());
        QCOMPARE(zones[1], zones[0]);
        QCOMPARE(frames[1], frames[0]);
        QCOMPARE(told[1], told[0]);
    }

    // The window floats on desktop 2 at a place of the user, and has a tile or a zone on desktop 1. It has one frame
    // for all its desktops, so desktop 2 gives the place back when it comes into view. A window that floats on both
    // desktops stays where it is.
    void floatInView_getsItsPlaceBack_data()
    {
        QTest::addColumn<QString>("first");
        QTest::addColumn<QString>("second");
        QTest::addColumn<QString>("visit");
        const QString tiles = QStringLiteral("autotile:bsp");
        const QString scrolls = QStringLiteral("scrolling:");
        const QString answered = QStringLiteral("answered");
        QTest::newRow("tiles") << tiles << tiles << answered;
        QTest::newRow("scrolls") << scrolls << scrolls << answered;
        QTest::newRow("tile, then snapping") << tiles << QString() << answered;
        QTest::newRow("zone, then tiles") << QString() << tiles << answered;
        QTest::newRow("zone, then scrolls") << QString() << scrolls << answered;
        QTest::newRow("zone, then snapping") << QString() << QString() << answered;
        QTest::newRow("tiles, the client is slow") << tiles << tiles << QStringLiteral("slow");
        for (const auto& [name, mode] :
             {std::pair{"tiles", tiles}, std::pair{"scrolls", scrolls}, std::pair{"snapping", QString()}}) {
            QTest::addRow("%s, minimized", name) << tiles << mode << QStringLiteral("minimized");
            QTest::addRow("%s, maximized", name) << tiles << mode << QStringLiteral("maximized");
            QTest::addRow("%s, by a third desktop", name) << tiles << mode << QStringLiteral("third");
        }
        for (const auto& [name, mode] : {std::pair{"tiles", tiles}, std::pair{"snapping", QString()}}) {
            // The state starts on desktop 2, before the place is saved, and ends on desktop 1.
            QTest::addRow("%s, minimized there", name) << tiles << mode << QStringLiteral("minimized there");
            QTest::addRow("%s, maximized there", name) << tiles << mode << QStringLiteral("maximized there");
        }
        QTest::newRow("snapping, the client is slow") << tiles << QString() << QStringLiteral("slow");
        // The border of a float is thinner than that of a tile, so the same content has another frame.
        for (const char* const border : {"border", "border, plain report"}) {
            QTest::addRow("tiles, %s", border) << tiles << tiles << QString::fromLatin1(border);
            QTest::addRow("scrolls, %s", border) << scrolls << scrolls << QString::fromLatin1(border);
            QTest::addRow("tile, then snapping, %s", border) << tiles << QString() << QString::fromLatin1(border);
            QTest::addRow("zone, then tiles, %s", border) << QString() << tiles << QString::fromLatin1(border);
            QTest::addRow("zone, then snapping, %s", border) << QString() << QString() << QString::fromLatin1(border);
        }
        // The client did not answer the tile yet, so only the border changed there and back.
        QTest::newRow("tiles, slow, border") << tiles << tiles << QStringLiteral("slow, border");
        QTest::newRow("scrolls, slow, border") << scrolls << scrolls << QStringLiteral("slow, border");
        QTest::newRow("tiles, slow, border, in the center") << tiles << tiles << QStringLiteral("slow, border, center");
        QTest::newRow("tile, then snapping, slow, border") << tiles << QString() << QStringLiteral("slow, border");
        QTest::newRow("tiles, floats on both") << tiles << tiles << QStringLiteral("floats");
        QTest::newRow("scrolls, floats on both") << scrolls << scrolls << QStringLiteral("floats");
    }

    void floatInView_getsItsPlaceBack()
    {
        QFETCH(QString, first);
        QFETCH(QString, second);
        QFETCH(QString, visit);
        World world;
        QVERIFY(world.start());
        const PhosphorZones::Layout* const layout = world.addColumns(2);
        world.useAllModes(layout);
        const auto place = [&](int desktop, const QString& mode) {
            world.runtime->layoutManager()->assignLayoutById(kScreen, desktop, QString(),
                                                             mode.isEmpty() ? layout->id().toString() : mode);
            world.showDesktop(desktop);
            if (mode.isEmpty()) {
                world.runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(1)->id().toString(), kScreen);
                settle();
            } else {
                world.openWindow();
            }
        };
        const auto setFloating = [&world] {
            world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, true);
            settle();
        };
        world.pushWindow(1, false, {1, 2});
        place(1, first);
        if (visit == QLatin1String("floats")) {
            setFloating();
        }
        place(2, second);
        setFloating();
        QVERIFY(world.tracker()->service()->isWindowFloating(kWindowId));
        // The user moves it, and goes to desktop 1 before anything is saved.
        // In the center of a tile that fills the screen, a border looks like the answer of a client with its own size.
        const QRect own =
            visit.endsWith(QLatin1String("center")) ? QRect(610, 290, 700, 500) : QRect(300, 200, 700, 500);
        world.tracker()->setFrameGeometry(kWindowId, own.x(), own.y(), own.width(), own.height());
        QList<QRect> placed;
        bool isAnnounced = true;
        QObject receiver;
        QObject::connect(world.tracker(), &WindowTracker::applyGeometryRequested, &receiver,
                         [&](const QString& windowId, int x, int y, int width, int height) {
                             if (windowId == kWindowId) {
                                 QVERIFY(isAnnounced);
                                 placed.append(QRect(x, y, width, height));
                             }
                         });
        const bool startsThere = visit.endsWith(QLatin1String("there"));
        const auto setState = [&world](bool isMinimized, bool isMaximized) {
            world.tracker()->setWindowMetadata(kInstance, kAppId, kAppId, QStringLiteral("Mover"), QString(), 100, 1,
                                               QString(), static_cast<int>(PhosphorProtocol::WindowType::Normal),
                                               {{QString(MetaKey::VirtualDesktops), QVariantList{1, 2}},
                                                {QString(MetaKey::IsMinimized), isMinimized},
                                                {QString(MetaKey::IsMaximized), isMaximized}});
            settle();
        };
        if (startsThere) {
            const bool isMaximize = visit.startsWith(QLatin1String("maximized"));
            setState(!isMaximize, isMaximize);
            if (isMaximize) {
                world.tracker()->setFrameGeometry(kWindowId, 0, 0, 1920, 1080);
            }
        }
        const bool isByThird = visit == QLatin1String("third");
        if (isByThird) {
            // The window is not there, and its first desktop tiles.
            world.showDesktop(3);
        }
        world.showDesktop(1);
        if (startsThere) {
            setState(false, false);
        }
        QCOMPARE(world.tracker()->service()->isWindowFloating(kWindowId), visit == QLatin1String("floats"));
        const QRect managed = first.isEmpty()
            ? world.tracker()->service()->resolveZoneGeometry({layout->zones().at(1)->id().toString()}, kScreen)
            : world.managedRect(first);
        // A window that floats on both desktops has no tile.
        QVERIFY(managed.isValid() || visit == QLatin1String("floats"));
        const auto pushState = [&](bool isMinimized, bool isMaximized) {
            world.tracker()->setFrameGeometry(kWindowId, managed.x(), managed.y(), managed.width(), managed.height());
            setState(isMinimized, isMaximized);
        };
        const bool isSlowWithBorder = visit.startsWith(QLatin1String("slow, border"));
        const bool isMinimized = visit == QLatin1String("minimized");
        const bool isMaximized = visit == QLatin1String("maximized");
        if (isMinimized || isMaximized) {
            pushState(isMinimized, isMaximized);
        } else if (isSlowWithBorder) {
            world.tracker()->restateFrameGeometry(kWindowId, own.x() - 1, own.y() - 1, own.width() + 2,
                                                  own.height() + 2);
        } else if (visit != QLatin1String("floats") && visit != QLatin1String("slow")) {
            world.tracker()->setFrameGeometry(kWindowId, managed.x(), managed.y(), managed.width(), managed.height());
        }
        if (isByThird) {
            world.showDesktop(3);
            QVERIFY2(placed.isEmpty(), "the window is not on this desktop");
        }
        // The compositor judges a place by the screens that it knows as managed.
        QObject::connect(world.runtime->tilingService(), &PhosphorEngineRuntime::TilingService::managedScreensChanged,
                         &receiver, [&isAnnounced] {
                             isAnnounced = true;
                         });
        // From one snapping desktop to another, the managed screens stay the same and are not told again.
        const bool leavesSnapping = isByThird || first.isEmpty();
        isAnnounced = leavesSnapping && second.isEmpty();
        // The compositor gives the window the border of a float when it hears of the float, before the place comes. A
        // plain report tells of a move, and the place where the user moved a window is its own.
        const bool isPlainReport = visit == QLatin1String("border, plain report");
        int borders = 0;
        const bool changesBorder = visit.contains(QLatin1String("border"));
        if (changesBorder) {
            const auto changeBorder = [&] {
                if (borders > 0 || !world.tracker()->service()->isWindowFloating(kWindowId)) {
                    return;
                }
                ++borders;
                const QRect frame = isSlowWithBorder ? own : managed.adjusted(1, 1, -1, -1);
                const auto report =
                    isPlainReport ? &WindowTracker::setFrameGeometry : &WindowTracker::restateFrameGeometry;
                (world.tracker()->*report)(kWindowId, frame.x(), frame.y(), frame.width(), frame.height());
            };
            // From a zone to a tiling desktop, the managed screens tell of it.
            QObject::connect(world.tracker(), &WindowTracker::windowFloatingChanged, &receiver, changeBorder);
            QObject::connect(world.runtime->tilingService(),
                             &PhosphorEngineRuntime::TilingService::managedScreensChanged, &receiver, changeBorder);
        }
        world.showDesktop(2);
        QCOMPARE(borders, changesBorder ? 1 : 0);
        QVERIFY(world.tracker()->service()->isWindowFloating(kWindowId));
        const bool isOwed = isMinimized || isMaximized;
        const bool isLeft = isOwed || isPlainReport || visit == QLatin1String("floats");
        QCOMPARE(placed, isLeft ? QList<QRect>{} : QList<QRect>{own});
        if (isSlowWithBorder) {
            QVERIFY2(!world.tracker()->isSettledManagedFrame(kWindowId, own), "the place of the user is no tile");
            // The client draws the size of the tile only now.
            world.tracker()->setFrameGeometry(kWindowId, managed.x(), managed.y(), managed.width(), managed.height());
            QVERIFY2(world.tracker()->isSettledManagedFrame(kWindowId, managed), "the tile is no place of the user");
        }
        if (isOwed) {
            pushState(false, false);
            QCOMPARE(placed, QList<QRect>{own});
        }
    }

    // The window floats on both desktops. The user moves it, maximizes it, and ends that on the other desktop. No tile
    // moved it, so it goes back where the compositor puts it.
    void maximizedFloat_getsNoOldPlace_data()
    {
        QTest::addColumn<QString>("mode");
        QTest::newRow("tiles") << QStringLiteral("autotile:bsp");
        QTest::newRow("scrolls") << QStringLiteral("scrolling:");
    }

    void maximizedFloat_getsNoOldPlace()
    {
        QFETCH(QString, mode);
        World world;
        QVERIFY(world.start());
        world.useAllModes(world.addColumns(2));
        for (const int desktop : {1, 2}) {
            world.runtime->layoutManager()->assignLayoutById(kScreen, desktop, QString(), mode);
        }
        settle();
        world.pushWindow(1, false, {1, 2});
        for (const int desktop : {1, 2}) {
            world.showDesktop(desktop);
            world.openWindow();
            world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, true);
            settle();
        }
        world.tracker()->setFrameGeometry(kWindowId, 40, 50, 700, 500);
        world.showDesktop(1);
        world.tracker()->setFrameGeometry(kWindowId, 300, 200, 700, 500);
        const auto setMaximized = [&world](bool isMaximized) {
            world.tracker()->setWindowMetadata(kInstance, kAppId, kAppId, QStringLiteral("Mover"), QString(), 100, 1,
                                               QString(), static_cast<int>(PhosphorProtocol::WindowType::Normal),
                                               {{QString(MetaKey::VirtualDesktops), QVariantList{1, 2}},
                                                {QString(MetaKey::IsMinimized), false},
                                                {QString(MetaKey::IsMaximized), isMaximized}});
        };
        setMaximized(true);
        world.tracker()->setFrameGeometry(kWindowId, 0, 0, 1920, 1080);
        settle();
        QList<QRect> placed;
        QObject receiver;
        QObject::connect(world.tracker(), &WindowTracker::applyGeometryRequested, &receiver,
                         [&placed](const QString&, int x, int y, int width, int height) {
                             placed.append(QRect(x, y, width, height));
                         });
        world.showDesktop(2);
        QVERIFY(world.tracker()->service()->isWindowFloating(kWindowId));
        // The state comes before the frame.
        setMaximized(false);
        settle();
        QCOMPARE(placed, QList<QRect>{});
    }

    // The user floats the window on desktop 3, and desktop 3 snaps for a time. Then desktop 2 goes, or the screen gets
    // a new id. The float follows.
    void modeChange_givesTheFloatBackAfterARenumber_data()
    {
        QTest::addColumn<QString>("mode");
        QTest::addColumn<bool>("isRename");
        for (const auto& [name, mode] :
             {std::pair{"tiles", QStringLiteral("autotile:bsp")}, std::pair{"scrolls", QStringLiteral("scrolling:")}}) {
            QTest::addRow("%s, a desktop goes", name) << mode << false;
            QTest::addRow("%s, the screen gets a new id", name) << mode << true;
        }
    }

    void modeChange_givesTheFloatBackAfterARenumber()
    {
        QFETCH(QString, mode);
        QFETCH(bool, isRename);
        World world;
        QVERIFY(world.start());
        const PhosphorZones::Layout* const layout = world.addColumns(2);
        world.useAllModes(layout);
        PhosphorEngine::PlacementEngineBase* engine = world.runtime->autotileEngine();
        if (mode == QLatin1String("scrolling:")) {
            engine = world.runtime->scrollEngine();
        }
        const auto assign = [&](const QString& screenId, int desktop, const QString& id) {
            world.runtime->layoutManager()->assignLayoutById(screenId, desktop, QString(), id);
            settle();
        };
        const auto show = [&world](int desktop) {
            world.runtime->virtualDesktopManager()->updateScreenDesktop(kScreen, desktop);
            settle();
        };
        assign(kScreen, 1, mode);
        assign(kScreen, 3, mode);
        world.pushWindow(1, false, {1, 3});
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        settle();
        show(3);
        world.tracker()->setWindowFloating(kWindowId, true);
        settle();
        show(1);
        assign(kScreen, 3, layout->id().toString());
        QVERIFY(!engine->stateForContext(kScreen, 3, QString()));
        QString screenId = kScreen;
        const int desktop = isRename ? 3 : 2;
        if (isRename) {
            screenId = world.screens->connectSameModel();
        } else {
            QVERIFY(world.removeDesktop(2));
            world.pushWindow(1, false, {1, 2});
        }
        settle();
        // The desktop has the mode again, and the window gets its place there.
        const PhosphorEngine::IPlacementState* const first = engine->stateForContext(screenId, 1, QString());
        QVERIFY(first && first->containsWindow(kWindowId));
        assign(screenId, desktop, mode);
        world.runtime->virtualDesktopManager()->updateScreenDesktop(screenId, desktop);
        settle();
        world.runtime->tilingService()->windowOpened(kWindowId, screenId, 0, 0);
        settle();
        const PhosphorEngine::IPlacementState* const state = engine->stateForContext(screenId, desktop, QString());
        QVERIFY(state && state->isFloating(kWindowId));
    }

    // The user floats the window on desktop 1. Desktop 2 snaps, and then it changes to the mode of desktop 1. The
    // window gets a place there and keeps the float on desktop 1.
    void modeChange_keepsTheFloatOfAnotherDesktop_data()
    {
        QTest::addColumn<QString>("mode");
        QTest::addColumn<bool>("isFloat");
        for (const bool isFloat : {false, true}) {
            const char* const what = isFloat ? "float" : "place";
            QTest::addRow("tiles, %s", what) << QStringLiteral("autotile:bsp") << isFloat;
            QTest::addRow("scrolls, %s", what) << QStringLiteral("scrolling:") << isFloat;
        }
    }

    void modeChange_keepsTheFloatOfAnotherDesktop()
    {
        QFETCH(QString, mode);
        QFETCH(bool, isFloat);
        World world;
        QVERIFY(world.start());
        const PhosphorZones::Layout* const layout = world.addColumns(2);
        world.useAllModes(layout);
        const PhosphorEngine::PlacementEngineBase* engine = world.runtime->autotileEngine();
        if (mode == QLatin1String("scrolling:")) {
            engine = world.runtime->scrollEngine();
        }
        const auto floatsOn = [&](int desktop) {
            const PhosphorEngine::IPlacementState* const state = engine->stateForContext(kScreen, desktop, QString());
            return state && state->containsWindow(kWindowId) ? std::optional(state->isFloating(kWindowId))
                                                             : std::nullopt;
        };
        const auto show = [&world](int desktop) {
            world.runtime->virtualDesktopManager()->updateScreenDesktop(kScreen, desktop);
            settle();
        };
        world.runtime->layoutManager()->assignLayoutById(kScreen, 1, QString(), mode);
        settle();
        world.pushWindow(1, false, {1, 2});
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        settle();
        if (isFloat) {
            world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, true);
            settle();
        }
        QCOMPARE(floatsOn(1), std::optional(isFloat));
        show(2);
        world.runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(1)->id().toString(), kScreen);
        settle();
        QCOMPARE(floatsOn(1), std::optional(isFloat));
        world.runtime->layoutManager()->assignLayoutById(kScreen, 2, QString(), mode);
        settle();
        // The compositor announces the windows of a screen again after such a change.
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        settle();
        QCOMPARE(floatsOn(2), std::optional(false));
        QCOMPARE(floatsOn(1), std::optional(isFloat));
        show(1);
        QCOMPARE(floatsOn(1), std::optional(isFloat));
    }

    // The window is minimized on a desktop that snaps, so no tiling engine has it in view. A desktop that is shown for
    // the first time then takes it as a float, and that float ends too.
    void minimizedWindow_floatsOnNoNewDesktop_data()
    {
        QTest::addColumn<bool>("scrolls");
        QTest::newRow("tiles") << false;
        QTest::newRow("scrolls") << true;
    }

    void minimizedWindow_floatsOnNoNewDesktop()
    {
        QFETCH(bool, scrolls);
        World world;
        QVERIFY(world.start());
        world.useAllModes(world.addColumns(2));
        const PhosphorEngine::PlacementEngineBase* const engine =
            scrolls ? world.runtime->scrollEngine() : world.runtime->autotileEngine();
        const auto show = [&world](int desktop) {
            world.runtime->virtualDesktopManager()->updateScreenDesktop(kScreen, desktop);
            settle();
        };
        for (const int desktop : {1, 2}) {
            world.runtime->layoutManager()->assignLayoutById(
                kScreen, desktop, QString(), scrolls ? QStringLiteral("scrolling:") : QStringLiteral("autotile:bsp"));
        }
        settle();
        world.pushWindow(1, false, {1, 2, 3});
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        settle();
        show(3);
        QVERIFY(!engine->isActiveOnScreen(kScreen));
        world.pushWindow(1, true, {1, 2, 3});
        world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, true);
        settle();
        show(2);
        show(1);
        world.pushWindow(1, false, {1, 2, 3});
        world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, false);
        settle();
        for (const int desktop : {1, 2}) {
            show(desktop);
            const PhosphorEngine::IPlacementState* const state = engine->stateForContext(kScreen, desktop, QString());
            QVERIFY2(state && state->containsWindow(kWindowId), qPrintable(QString::number(desktop)));
            QVERIFY2(!state->isFloating(kWindowId), qPrintable(QString::number(desktop)));
        }
    }

    // The user floated the window on desktop 1, which tiles. A minimize on a desktop that scrolls still ends, also
    // after a look at a third desktop.
    void minimizePolicy_endsPastAHiddenFloatOfTheUser()
    {
        World world;
        QVERIFY(world.start());
        world.useAllModes(world.addColumns(2));
        world.tracker()->setMinimizeFloatPolicy(true, 0, 0);
        const auto show = [&world](int desktop) {
            world.runtime->virtualDesktopManager()->updateScreenDesktop(kScreen, desktop);
            settle();
        };
        world.runtime->layoutManager()->assignLayoutById(kScreen, 1, QString(), QStringLiteral("autotile:bsp"));
        for (const int desktop : {2, 3}) {
            world.runtime->layoutManager()->assignLayoutById(kScreen, desktop, QString(), QStringLiteral("scrolling:"));
        }
        settle();
        world.pushWindow(1, false, {1, 2, 3});
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        settle();
        world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, true);
        settle();
        const auto floatsOn = [](const PhosphorEngine::PlacementEngineBase* engine, int desktop) {
            const PhosphorEngine::IPlacementState* const state = engine->stateForContext(kScreen, desktop, QString());
            return state && state->isFloating(kWindowId);
        };
        const PhosphorEngine::PlacementEngineBase* const scrolling = world.runtime->scrollEngine();
        show(2);
        show(3);
        show(2);
        QVERIFY(!floatsOn(scrolling, 2));
        QVERIFY(!floatsOn(scrolling, 3));
        world.pushWindow(1, true, {1, 2, 3});
        settle();
        QVERIFY(floatsOn(scrolling, 2));
        show(3);
        show(2);
        world.pushWindow(1, false, {1, 2, 3});
        settle();
        QVERIFY(!floatsOn(scrolling, 2));
        QVERIFY(floatsOn(world.runtime->autotileEngine(), 1));
    }

    // The policy goes off while a window is minimized, before that takes effect, or in the grace of the restore. The
    // window gets its place back when it is shown again, and the next minimize floats nothing.
    void minimizePolicy_offLeavesNoFloat_data()
    {
        QTest::addColumn<QString>("mode");
        QTest::addColumn<QString>("when");
        for (const auto& [name, mode] :
             {std::pair{"snaps", QString()}, std::pair{"tiles", QStringLiteral("autotile:bsp")},
              std::pair{"scrolls", QStringLiteral("scrolling:")}}) {
            for (const char* const when : {"debounce", "minimized", "grace", "minimized again in the grace"}) {
                QTest::addRow("%s, %s", name, when) << mode << QString::fromLatin1(when);
            }
        }
    }

    void minimizePolicy_offLeavesNoFloat()
    {
        QFETCH(QString, mode);
        QFETCH(QString, when);
        World world;
        QVERIFY(world.start());
        const PhosphorZones::Layout* const layout = world.addColumns(2);
        world.useAllModes(layout);
        const bool isDebounce = when == QLatin1String("debounce");
        world.tracker()->setMinimizeFloatPolicy(true, isDebounce ? kPolicyDelayMs : 0, kPolicyDelayMs);
        if (!mode.isEmpty()) {
            world.runtime->layoutManager()->assignLayoutById(kScreen, 1, QString(), mode);
            settle();
        }
        world.pushWindow();
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        if (mode.isEmpty()) {
            world.runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(1)->id().toString(), kScreen);
        }
        settle();
        const auto floats = [&world] {
            return world.tracker()->isWindowFloating(kWindowId);
        };
        QVERIFY(!floats());

        world.pushWindow(1, true);
        QCOMPARE(floats(), !isDebounce);
        if (when.contains(QLatin1String("grace"))) {
            world.pushWindow(1, false);
            QVERIFY(floats());
        }
        world.tracker()->setMinimizeFloatPolicy(false, 0, kPolicyDelayMs);
        if (when == QLatin1String("minimized again in the grace")) {
            world.pushWindow(1, true);
        }
        waitForPolicy();
        if (isDebounce) {
            QVERIFY2(!floats(), "a minimize that waited must not start after the policy went off");
        }
        world.pushWindow(1, false);
        waitForPolicy();
        QVERIFY(!floats());
        QVERIFY(!world.tracker()->service()->isSuspensionFloat(kWindowId));
        const PhosphorEngine::PlacementEngineBase* engine = world.tracker()->snapEngine();
        if (!mode.isEmpty()) {
            engine = mode == QLatin1String("scrolling:")
                ? static_cast<const PhosphorEngine::PlacementEngineBase*>(world.runtime->scrollEngine())
                : world.runtime->autotileEngine();
        }
        QVERIFY(engine->isWindowTracked(kWindowId));
        if (mode.isEmpty()) {
            QCOMPARE(world.tracker()->service()->zoneForWindow(kWindowId), layout->zones().at(1)->id().toString());
        }

        world.pushWindow(1, true);
        waitForPolicy();
        QVERIFY(!floats());
    }

    // A minimized window gives its space away in each case, and gets its place back when it is shown again. Only a
    // float that a client asks for in the meantime stays.
    void minimizePolicy_givesThePlaceBack_data()
    {
        QTest::addColumn<QString>("mode");
        QTest::addColumn<QString>("when");
        for (const auto& [name, mode] :
             {std::pair{"snaps", QString()}, std::pair{"tiles", QStringLiteral("autotile:bsp")},
              std::pair{"scrolls", QStringLiteral("scrolling:")}}) {
            for (const char* const when : {"full screen", "out of view", "the user ends its float"}) {
                QTest::addRow("%s, %s", name, when) << mode << QString::fromLatin1(when);
            }
        }
        for (const char* const when :
             {"a client toggles its float", "a client ends its float", "a client snaps it", "a client floats it"}) {
            QTest::addRow("snaps, %s", when) << QString() << QString::fromLatin1(when);
        }
    }

    void minimizePolicy_givesThePlaceBack()
    {
        QFETCH(QString, mode);
        QFETCH(QString, when);
        World world;
        QVERIFY(world.start());
        const PhosphorZones::Layout* const layout = world.addColumns(2);
        world.useAllModes(layout);
        world.tracker()->setMinimizeFloatPolicy(true, 0, 0);
        const auto show = [&world](int desktop) {
            world.runtime->virtualDesktopManager()->updateScreenDesktop(kScreen, desktop);
            settle();
        };
        const PhosphorEngine::PlacementEngineBase* engine = world.tracker()->snapEngine();
        if (!mode.isEmpty()) {
            world.runtime->layoutManager()->assignLayoutById(kScreen, 2, QString(), mode);
            engine = mode == QLatin1String("scrolling:")
                ? static_cast<const PhosphorEngine::PlacementEngineBase*>(world.runtime->scrollEngine())
                : world.runtime->autotileEngine();
        }
        show(2);
        world.pushWindow(2);
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        const QString zoneId = layout->zones().at(1)->id().toString();
        if (mode.isEmpty()) {
            world.runtime->snapService()->windowSnapped(kWindowId, zoneId, kScreen);
        }
        settle();
        const auto hasPlace = [&] {
            const PhosphorEngine::IPlacementState* const state = engine->stateForContext(kScreen, 2, QString());
            return state && state->containsWindow(kWindowId) && !state->isFloating(kWindowId);
        };
        QVERIFY(hasPlace());

        const bool isFullscreen = when == QLatin1String("full screen");
        if (isFullscreen) {
            world.pushWindow(2, false, {}, false, true);
            QVERIFY(hasPlace());
        } else if (when == QLatin1String("out of view")) {
            show(1);
        }
        world.pushWindow(2, true, {}, false, isFullscreen);
        settle();
        if (when == QLatin1String("out of view")) {
            show(2);
        } else if (when == QLatin1String("the user ends its float")) {
            world.tracker()->setWindowFloating(kWindowId, true);
            world.tracker()->setWindowFloating(kWindowId, false);
            settle();
        } else if (when == QLatin1String("a client toggles its float")) {
            world.runtime->snapService()->toggleFloatForWindow(kWindowId, kScreen);
            settle();
        } else if (when == QLatin1String("a client ends its float")) {
            world.runtime->snapService()->setWindowFloat(kWindowId, false);
            settle();
        } else if (when == QLatin1String("a client snaps it")) {
            world.runtime->snapService()->moveWindowToZoneOnScreen(kWindowId, zoneId, kScreen);
            settle();
        } else if (when == QLatin1String("a client floats it")) {
            world.runtime->snapService()->setWindowFloat(kWindowId, true);
            settle();
        }
        QVERIFY(!hasPlace());

        world.pushWindow(2, false, {}, false, isFullscreen);
        settle();
        if (when == QLatin1String("a client floats it")) {
            QVERIFY(!hasPlace());
            QVERIFY(world.tracker()->isWindowFloating(kWindowId));
            QVERIFY(!world.tracker()->service()->isSuspensionFloat(kWindowId));
            return;
        }
        QVERIFY(hasPlace());
        QVERIFY(!world.tracker()->service()->isSuspensionFloat(kWindowId));
        if (mode.isEmpty()) {
            QCOMPARE(world.tracker()->service()->zoneForWindow(kWindowId), zoneId);
        }
    }

    // The desktop goes from one mode to the other and back, each time while the window is minimized. The compositor
    // tells of the open windows again after the restore. A saved float that the user ended does not come back.
    void minimizePolicy_givesAPlaceInTheNewMode_data()
    {
        QTest::addColumn<QString>("first");
        QTest::addColumn<QString>("second");
        QTest::addColumn<bool>("floatedBefore");
        const QList<std::pair<const char*, QString>> modes{{"snaps", QString()},
                                                           {"tiles", QStringLiteral("autotile:bsp")},
                                                           {"scrolls", QStringLiteral("scrolling:")}};
        for (const auto& [firstName, first] : modes) {
            for (const auto& [secondName, second] : modes) {
                if (first == second) {
                    continue;
                }
                QTest::addRow("%s, then %s", firstName, secondName) << first << second << false;
                QTest::addRow("%s, then %s, floated before", firstName, secondName) << first << second << true;
            }
        }
    }

    void minimizePolicy_givesAPlaceInTheNewMode()
    {
        QFETCH(QString, first);
        QFETCH(QString, second);
        QFETCH(bool, floatedBefore);
        World world;
        QVERIFY(world.start());
        const PhosphorZones::Layout* const layout = world.addColumns(2);
        world.useAllModes(layout);
        world.tracker()->setMinimizeFloatPolicy(true, 0, 0);
        const QString zoneId = layout->zones().at(1)->id().toString();
        const auto assign = [&](const QString& id) {
            using Mode = PhosphorZones::AssignmentEntry::Mode;
            const Mode mode = id.isEmpty()          ? Mode::Snapping
                : id == QLatin1String("scrolling:") ? Mode::Scrolling
                                                    : Mode::Autotile;
            QVERIFY(
                world.runtime->layoutService()->chooseMode(kScreen, 1, QString(), static_cast<int>(mode),
                                                           mode == Mode::Autotile ? QStringLiteral("bsp") : QString()));
            settle();
        };
        const auto hasPlace = [&](const QString& mode) {
            const PhosphorEngine::PlacementEngineBase* engine = world.tracker()->snapEngine();
            if (!mode.isEmpty()) {
                engine = mode == QLatin1String("scrolling:")
                    ? static_cast<const PhosphorEngine::PlacementEngineBase*>(world.runtime->scrollEngine())
                    : world.runtime->autotileEngine();
            }
            const PhosphorEngine::IPlacementState* const state = engine->stateForContext(kScreen, 1, QString());
            return state && state->containsWindow(kWindowId) && !state->isFloating(kWindowId)
                && (!mode.isEmpty() || world.tracker()->service()->zoneForWindow(kWindowId) == zoneId);
        };
        // A window gets no zone by itself.
        const auto arrive = [&](const QString& mode, bool isNewThere) {
            world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
            if (isNewThere && mode.isEmpty()) {
                world.runtime->snapService()->windowSnapped(kWindowId, zoneId, kScreen);
            }
            settle();
        };
        assign(first);
        world.pushWindow();
        arrive(first, true);
        QVERIFY(hasPlace(first));
        if (floatedBefore) {
            world.tracker()->setWindowFloating(kWindowId, true);
            settle();
            world.tracker()->saveStateNow();
            world.tracker()->setWindowFloating(kWindowId, false);
            settle();
            QVERIFY(hasPlace(first));
        }
        bool isNewThere = true;
        for (const QString& mode : {second, first, second}) {
            world.pushWindow(1, true);
            settle();
            assign(mode);
            QVERIFY(!hasPlace(mode));
            world.pushWindow(1, false);
            settle();
            arrive(mode, std::exchange(isNewThere, false));
            QVERIFY2(hasPlace(mode), qPrintable(mode));
            QVERIFY(!world.tracker()->isWindowFloating(kWindowId));
            QVERIFY(!world.tracker()->service()->isSuspensionFloat(kWindowId));
        }
    }

    // The screen stays on desktop 1 while all its windows are on all desktops. A window of desktop 2 ends that, and the
    // next desktop then gets the state with the minimized window.
    void minimizePolicy_givesThePlaceBackAfterAPin_data()
    {
        QTest::addColumn<QString>("mode");
        QTest::newRow("tiles") << QStringLiteral("autotile:bsp");
        QTest::newRow("scrolls") << QStringLiteral("scrolling:");
    }

    void minimizePolicy_givesThePlaceBackAfterAPin()
    {
        QFETCH(QString, mode);
        World world;
        QVERIFY(world.start());
        world.useAllModes(world.addColumns(2));
        world.tracker()->setMinimizeFloatPolicy(true, 0, 0);
        for (const int desktop : {1, 2, 3}) {
            world.runtime->layoutManager()->assignLayoutById(kScreen, desktop, QString(), mode);
        }
        settle();
        const auto show = [&world](int desktop) {
            world.runtime->virtualDesktopManager()->updateScreenDesktop(kScreen, desktop);
            settle();
        };
        const PhosphorEngine::PlacementEngineBase* const engine = mode == QLatin1String("scrolling:")
            ? static_cast<const PhosphorEngine::PlacementEngineBase*>(world.runtime->scrollEngine())
            : world.runtime->autotileEngine();
        world.pushWindow(1, false, {}, true);
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        settle();
        show(2);
        QCOMPARE(engine->stickyPinnedDesktopForScreen(kScreen), 1);
        world.pushWindow(2, true, {}, true);
        settle();

        const QString other = kAppId + QStringLiteral("|other");
        world.tracker()->setWindowMetadata(QStringLiteral("other"), kAppId, kAppId, QStringLiteral("Other"), QString(),
                                           100, 2, QString(), static_cast<int>(PhosphorProtocol::WindowType::Normal),
                                           {{QString(MetaKey::IsMinimized), false}});
        world.tracker()->setFrameGeometry(other, 100, 100, 800, 600);
        world.runtime->tilingService()->windowOpened(other, kScreen, 0, 0);
        settle();
        show(3);
        const auto floats = [engine] {
            const PhosphorEngine::IPlacementState* const state = engine->stateForContext(kScreen, 3, QString());
            return state && state->containsWindow(kWindowId) ? std::optional(state->isFloating(kWindowId))
                                                             : std::nullopt;
        };
        QCOMPARE(floats(), std::optional(true));

        world.pushWindow(3, false, {}, true);
        settle();
        QCOMPARE(floats(), std::optional(false));
        QVERIFY(!world.tracker()->service()->isSuspensionFloat(kWindowId));
    }

    // The engine floats the window on two desktops, for example by a rule. A minimize ends no such float, and a desktop
    // that changes its mode in the meantime records it.
    void minimizePolicy_keepsAFloatOfTheEngine_data()
    {
        QTest::addColumn<QString>("mode");
        QTest::addColumn<QString>("other");
        for (const bool changesMode : {false, true}) {
            const char* const text = changesMode ? ", the desktop changes its mode" : "";
            const QString tiles = QStringLiteral("autotile:bsp");
            const QString scrolls = QStringLiteral("scrolling:");
            QTest::addRow("tiles%s", text) << tiles << (changesMode ? scrolls : QString());
            QTest::addRow("scrolls%s", text) << scrolls << (changesMode ? tiles : QString());
        }
    }

    void minimizePolicy_keepsAFloatOfTheEngine()
    {
        QFETCH(QString, mode);
        QFETCH(QString, other);
        World world;
        QVERIFY(world.start());
        world.useAllModes(world.addColumns(2));
        world.tracker()->setMinimizeFloatPolicy(true, 0, 0);
        const auto show = [&world](int desktop) {
            world.runtime->virtualDesktopManager()->updateScreenDesktop(kScreen, desktop);
            settle();
        };
        for (const int desktop : {1, 2}) {
            world.runtime->layoutManager()->assignLayoutById(kScreen, desktop, QString(), mode);
        }
        world.pushWindow(1, false, {1, 2});
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        settle();
        world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, true);
        const bool scrolls = mode == QLatin1String("scrolling:");
        const PhosphorEngine::PlacementEngineBase* const engine = scrolls
            ? static_cast<const PhosphorEngine::PlacementEngineBase*>(world.runtime->scrollEngine())
            : world.runtime->autotileEngine();
        if (scrolls) {
            qobject_cast<PhosphorScrollEngine::ScrollEngine*>(world.runtime->scrollEngine())
                ->markEngineFloat(kWindowId);
        } else {
            qobject_cast<PhosphorTileEngine::AutotileEngine*>(world.runtime->autotileEngine())
                ->markEngineFloat(kWindowId);
        }
        show(2);
        const auto floats = [engine] {
            const PhosphorEngine::IPlacementState* const state = engine->stateForContext(kScreen, 2, QString());
            return state && state->isFloating(kWindowId);
        };
        QVERIFY(floats());

        show(1);
        world.pushWindow(1, true, {1, 2});
        settle();
        show(2);
        QVERIFY(floats());
        if (!other.isEmpty()) {
            world.runtime->layoutManager()->assignLayoutById(kScreen, 2, QString(), other);
            settle();
            const auto record = world.tracker()->service()->placementStore().peekExact(kWindowId);
            QVERIFY(record);
            const PhosphorEngine::EngineSlot slot = record->slotFor(engine->engineId());
            QCOMPARE(slot.state, QString(PhosphorEngine::WindowPlacement::stateFloating()));
            QVERIFY(slot.engineDecided);
            return;
        }
        world.pushWindow(1, false, {1, 2});
        settle();
        QVERIFY(floats());
        QVERIFY(!world.tracker()->service()->isSuspensionFloat(kWindowId));
    }

    // The window is a tile on desktop 1, and the engine floats it on desktop 2. The user floats it on desktop 1 while
    // it is minimized, so its place there stays noted. The restore on desktop 2 must not end the float of the engine.
    void minimizePolicy_keepsTheFloatOfAnotherDesktop_data()
    {
        QTest::addColumn<bool>("scrolls");
        QTest::newRow("tiles") << false;
        QTest::newRow("scrolls") << true;
    }

    void minimizePolicy_keepsTheFloatOfAnotherDesktop()
    {
        QFETCH(bool, scrolls);
        World world;
        QVERIFY(world.start());
        world.useAllModes(world.addColumns(2));
        world.tracker()->setMinimizeFloatPolicy(true, 0, 0);
        const auto show = [&world](int desktop) {
            world.runtime->virtualDesktopManager()->updateScreenDesktop(kScreen, desktop);
            settle();
        };
        for (const int desktop : {1, 2}) {
            world.runtime->layoutManager()->assignLayoutById(
                kScreen, desktop, QString(), scrolls ? QStringLiteral("scrolling:") : QStringLiteral("autotile:bsp"));
        }
        const PhosphorEngine::PlacementEngineBase* const engine = scrolls
            ? static_cast<const PhosphorEngine::PlacementEngineBase*>(world.runtime->scrollEngine())
            : world.runtime->autotileEngine();
        const auto floats = [engine](int desktop) {
            const PhosphorEngine::IPlacementState* const state = engine->stateForContext(kScreen, desktop, QString());
            return state && state->containsWindow(kWindowId) ? std::optional(state->isFloating(kWindowId))
                                                             : std::nullopt;
        };
        world.pushWindow(1, false, {1, 2});
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        settle();
        show(2);
        world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, true);
        if (scrolls) {
            qobject_cast<PhosphorScrollEngine::ScrollEngine*>(world.runtime->scrollEngine())
                ->markEngineFloat(kWindowId);
        } else {
            qobject_cast<PhosphorTileEngine::AutotileEngine*>(world.runtime->autotileEngine())
                ->markEngineFloat(kWindowId);
        }
        settle();
        show(1);
        QCOMPARE(floats(1), std::optional(false));
        QCOMPARE(floats(2), std::optional(true));

        world.pushWindow(1, true, {1, 2});
        settle();
        QCOMPARE(floats(1), std::optional(true));
        world.tracker()->setWindowFloating(kWindowId, true);
        settle();
        show(2);
        QVERIFY(world.tracker()->service()->isSuspensionFloat(kWindowId));
        world.pushWindow(1, false, {1, 2});
        settle();
        QCOMPARE(floats(2), std::optional(true));
        QCOMPARE(floats(1), std::optional(true));
        QVERIFY(!world.tracker()->service()->isSuspensionFloat(kWindowId));
    }

    // The runtime floats and tiles the minimized window itself, with no call of the compositor.
    void minimizePolicy_keepsThePlaceOnEachDesktop_data()
    {
        QTest::addColumn<bool>("scrollsFirst");
        QTest::addColumn<int>("grace");
        QTest::addColumn<bool>("leavesInTheGrace");
        for (const bool scrollsFirst : {false, true}) {
            const char* const first = scrollsFirst ? "scrolls" : "tiles";
            QTest::addRow("%s, restored on the other desktop", first) << scrollsFirst << 0 << false;
            QTest::addRow("%s, the desktop changes in the grace", first) << scrollsFirst << kPolicyDelayMs << true;
        }
    }

    void minimizePolicy_keepsThePlaceOnEachDesktop()
    {
        QFETCH(bool, scrollsFirst);
        QFETCH(int, grace);
        QFETCH(bool, leavesInTheGrace);
        World world;
        QVERIFY(world.start());
        world.useAllModes(world.addColumns(2));
        world.tracker()->setMinimizeFloatPolicy(true, 0, grace);
        PhosphorZones::LayoutRegistry* const layouts = world.runtime->layoutManager();
        const PhosphorEngine::PlacementEngineBase* const tiling = world.runtime->autotileEngine();
        const PhosphorEngine::PlacementEngineBase* const scrolling = world.runtime->scrollEngine();
        const PhosphorEngine::PlacementEngineBase* const first = scrollsFirst ? scrolling : tiling;
        const PhosphorEngine::PlacementEngineBase* const second = scrollsFirst ? tiling : scrolling;
        const QString tiles = QStringLiteral("autotile:bsp");
        const QString scrolls = QStringLiteral("scrolling:");
        layouts->assignLayoutById(kScreen, 1, QString(), scrollsFirst ? scrolls : tiles);
        layouts->assignLayoutById(kScreen, 2, QString(), scrollsFirst ? tiles : scrolls);
        settle();
        world.pushWindow(1, false, {1, 2});
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        settle();
        world.pushWindow(1, true, {1, 2});
        settle();
        QVERIFY(first->stateForContext(kScreen, 1, QString())->isFloating(kWindowId));
        if (leavesInTheGrace) {
            world.pushWindow(1, false, {1, 2});
        }
        world.runtime->virtualDesktopManager()->updateScreenDesktop(kScreen, 2);
        if (!leavesInTheGrace) {
            settle();
            world.pushWindow(1, false, {1, 2});
        }
        waitForPolicy();
        for (const PhosphorEngine::IPlacementState* const state :
             {first->stateForContext(kScreen, 1, QString()), second->stateForContext(kScreen, 2, QString())}) {
            QVERIFY(state);
            QVERIFY(state->containsWindow(kWindowId));
            QVERIFY(!state->isFloating(kWindowId));
        }
    }

    // The engine of the desktop in view has the window only on desktop 1, and
    // the user floats it on desktop 3. So no float ends at the restore.
    void minimizedWindow_getsAPlaceWhereItIsRestored()
    {
        World world;
        QVERIFY(world.start());
        world.useAllModes(world.addColumns(2));
        const auto show = [&world](int desktop) {
            world.runtime->virtualDesktopManager()->updateScreenDesktop(kScreen, desktop);
            settle();
        };
        PhosphorZones::LayoutRegistry* const layouts = world.runtime->layoutManager();
        layouts->assignLayoutById(kScreen, 1, QString(), QStringLiteral("autotile:bsp"));
        layouts->assignLayoutById(kScreen, 2, QString(), QStringLiteral("autotile:bsp"));
        layouts->assignLayoutById(kScreen, 3, QString(), QStringLiteral("scrolling:"));
        settle();
        world.pushWindow(1, false, {1, 2, 3});
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        settle();
        show(3);
        world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, true);
        world.pushWindow(1, true, {1, 2, 3});
        show(2);
        world.pushWindow(1, false, {1, 2, 3});
        settle();
        const PhosphorEngine::IPlacementState* const inView = world.runtime->autotileEngine()->stateForScreen(kScreen);
        QVERIFY(inView);
        QVERIFY(inView->containsWindow(kWindowId));
        QVERIFY(world.runtime->scrollEngine()->stateForContext(kScreen, 3, QString())->isFloating(kWindowId));
    }

    // A float that is normal, or that became normal, does not end when the
    // window is minimized and restored on another desktop.
    void normalFloat_staysWhenTheWindowIsRestoredElsewhere_data()
    {
        QTest::addColumn<bool>("wasMinimized");
        QTest::newRow("made while the last minimize is not over") << false;
        QTest::newRow("of a minimized window that the user floated") << true;
    }

    void normalFloat_staysWhenTheWindowIsRestoredElsewhere()
    {
        QFETCH(bool, wasMinimized);
        World world;
        QVERIFY(world.start());
        world.useAllModes(world.addColumns(2));
        world.tracker()->setMinimizeFloatPolicy(true, 0, kPolicyDelayMs);
        const auto show = [&world](int desktop) {
            world.runtime->virtualDesktopManager()->updateScreenDesktop(kScreen, desktop);
            settle();
        };
        PhosphorZones::LayoutRegistry* const layouts = world.runtime->layoutManager();
        layouts->assignLayoutById(kScreen, 1, QString(), QStringLiteral("autotile:bsp"));
        layouts->assignLayoutById(kScreen, 2, QString(), QStringLiteral("scrolling:"));
        settle();
        world.pushWindow(1, false, {1, 2});
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        settle();
        if (wasMinimized) {
            world.pushWindow(1, true, {1, 2});
            settle();
            world.pushWindow(1, false, {1, 2});
            // As when the user floats the window in the grace.
            world.tracker()->service()->clearSuspensionFloat(kWindowId);
        } else {
            world.tracker()->service()->markSuspensionFloat(kWindowId);
            world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, true);
        }
        waitForPolicy();
        const auto floatsOnFirst = [&world] {
            return world.runtime->autotileEngine()->stateForContext(kScreen, 1, QString())->isFloating(kWindowId);
        };
        QVERIFY(floatsOnFirst());
        show(2);
        world.pushWindow(1, true, {1, 2});
        settle();
        world.pushWindow(1, false, {1, 2});
        waitForPolicy();
        QVERIFY(floatsOnFirst());
    }

    // The desktop in view goes. The one that follows it was never shown, and
    // only the other engine has the window, on the last desktop.
    void windowOnAllDesktops_getsAPlaceOnTheDesktopAfterARemovedOne()
    {
        World world;
        QVERIFY(world.start());
        world.useAllModes(world.addColumns(2));
        PhosphorZones::LayoutRegistry* const layouts = world.runtime->layoutManager();
        layouts->assignLayoutById(kScreen, 1, QString(), QStringLiteral("autotile:bsp"));
        layouts->assignLayoutById(kScreen, 2, QString(), QStringLiteral("autotile:bsp"));
        layouts->assignLayoutById(kScreen, 3, QString(), QStringLiteral("scrolling:"));
        settle();
        world.pushWindow(1, false, {1, 2, 3});
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        settle();
        for (const int desktop : {3, 1}) {
            world.runtime->virtualDesktopManager()->updateScreenDesktop(kScreen, desktop);
            settle();
        }
        QVERIFY(world.runtime->scrollEngine()->stateForContext(kScreen, 3, QString())->containsWindow(kWindowId));
        QVERIFY(world.removeDesktop(1));
        settle();
        const PhosphorEngine::IPlacementState* const inView = world.runtime->autotileEngine()->stateForScreen(kScreen);
        QVERIFY(inView);
        QVERIFY(inView->containsWindow(kWindowId));
    }

    // All windows of the screen are on all desktops, so its engine keeps it on
    // one desktop. That ends on a desktop with another mode.
    void onlyWindowsOnAllDesktops_keepTheirPlaces_data()
    {
        QTest::addColumn<bool>("scrollsFirst");
        QTest::addColumn<bool>("snapsSecond");
        QTest::newRow("tiles, then scrolls") << false << false;
        QTest::newRow("tiles, then snaps") << false << true;
        QTest::newRow("scrolls, then tiles") << true << false;
        QTest::newRow("scrolls, then snaps") << true << true;
    }

    void onlyWindowsOnAllDesktops_keepTheirPlaces()
    {
        QFETCH(bool, scrollsFirst);
        QFETCH(bool, snapsSecond);
        World world;
        QVERIFY(world.start());
        const PhosphorZones::Layout* const layout = world.addColumns(2);
        world.useAllModes(layout);
        const auto show = [&world](int desktop) {
            world.runtime->virtualDesktopManager()->updateScreenDesktop(kScreen, desktop);
            settle();
        };
        const PhosphorEngine::PlacementEngineBase* const tiling = world.runtime->autotileEngine();
        const PhosphorEngine::PlacementEngineBase* const scrolling = world.runtime->scrollEngine();
        const PhosphorEngine::PlacementEngineBase* const first = scrollsFirst ? scrolling : tiling;
        const PhosphorEngine::PlacementEngineBase* const second = scrollsFirst ? tiling : scrolling;
        const QString tiles = QStringLiteral("autotile:bsp");
        const QString scrolls = QStringLiteral("scrolling:");
        const auto hasTile = [](const PhosphorEngine::PlacementEngineBase* engine, int desktop) {
            const PhosphorEngine::IPlacementState* const state = engine->stateForContext(kScreen, desktop, QString());
            return state && state->containsWindow(kWindowId) && !state->isFloating(kWindowId);
        };
        PhosphorZones::LayoutRegistry* const layouts = world.runtime->layoutManager();
        // The first report of a screen is no switch.
        show(1);
        layouts->assignLayoutById(kScreen, 1, QString(), scrollsFirst ? scrolls : tiles);
        layouts->assignLayoutById(kScreen, 2, QString(),
                                  snapsSecond        ? layout->id().toString()
                                      : scrollsFirst ? tiles
                                                     : scrolls);
        settle();
        world.pushWindow(1, false, {}, true);
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        settle();
        QVERIFY(hasTile(first, 1));
        for (int round = 0; round < 2; ++round) {
            show(2);
            QVERIFY(hasTile(first, 1));
            QCOMPARE(hasTile(second, 2), !snapsSecond);
            show(1);
            QVERIFY(hasTile(first, 1));
            QCOMPARE(hasTile(second, 2), !snapsSecond);
        }
    }

    // Desktop 1 gets a snapping layout while its engine keeps the screen on it.
    void desktopThatSnapsNow_leavesItsEngineAtTheSwitch_data()
    {
        QTest::addColumn<bool>("scrolls");
        QTest::newRow("tiles") << false;
        QTest::newRow("scrolls") << true;
    }

    void desktopThatSnapsNow_leavesItsEngineAtTheSwitch()
    {
        QFETCH(bool, scrolls);
        World world;
        QVERIFY(world.start());
        const PhosphorZones::Layout* const layout = world.addColumns(2);
        world.useAllModes(layout);
        const auto show = [&world](int desktop) {
            world.runtime->virtualDesktopManager()->updateScreenDesktop(kScreen, desktop);
        };
        const PhosphorEngine::PlacementEngineBase* const engine =
            scrolls ? world.runtime->scrollEngine() : world.runtime->autotileEngine();
        const auto holds = [engine](int desktop) {
            const PhosphorEngine::IPlacementState* const state = engine->stateForContext(kScreen, desktop, QString());
            return state && state->containsWindow(kWindowId);
        };
        const QString mode = scrolls ? QStringLiteral("scrolling:") : QStringLiteral("autotile:bsp");
        PhosphorZones::LayoutRegistry* const layouts = world.runtime->layoutManager();
        show(1);
        layouts->assignLayoutById(kScreen, 1, QString(), mode);
        layouts->assignLayoutById(kScreen, 2, QString(), mode);
        layouts->assignLayoutById(kScreen, 3, QString(), layout->id().toString());
        settle();
        world.pushWindow(1, false, {}, true);
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        settle();
        show(2);
        settle();
        QCOMPARE(engine->stickyPinnedDesktopForScreen(kScreen), 1);
        QVERIFY(holds(1));
        layouts->assignLayoutById(kScreen, 1, QString(), layout->id().toString());
        settle();
        QVERIFY(holds(1));
        show(3);
        settle();
        QVERIFY(!holds(1));
        show(1);
        settle();
        QVERIFY(!holds(1));
    }

    // The engine keeps the screen on desktop 1 while desktop 2 is shown, and
    // desktop 2 gets another mode. Desktop 1 has its order when it is shown again.
    void desktopThatIsKept_keepsItsOrder_data()
    {
        QTest::addColumn<bool>("scrolls");
        QTest::addColumn<bool>("snapsAfter");
        QTest::newRow("tiles, then snaps") << false << true;
        QTest::newRow("tiles, then scrolls") << false << false;
        QTest::newRow("scrolls, then snaps") << true << true;
        QTest::newRow("scrolls, then tiles") << true << false;
    }

    void desktopThatIsKept_keepsItsOrder()
    {
        QFETCH(bool, scrolls);
        QFETCH(bool, snapsAfter);
        World world;
        QVERIFY(world.start());
        const PhosphorZones::Layout* const layout = world.addColumns(3);
        world.useAllModes(layout);
        PhosphorZones::LayoutRegistry* const layouts = world.runtime->layoutManager();
        const auto show = [&world](int desktop) {
            world.runtime->virtualDesktopManager()->updateScreenDesktop(kScreen, desktop);
            settle();
        };
        const auto open = [&world](const QStringList& ids) {
            for (const QString& id : ids) {
                world.runtime->tilingService()->windowOpened(id, kScreen, 0, 0);
                settle();
            }
            settle();
        };
        PhosphorEngine::PlacementEngineBase* const engine =
            scrolls ? world.runtime->scrollEngine() : world.runtime->autotileEngine();
        const QString tiles = QStringLiteral("autotile:bsp");
        const QString strip = QStringLiteral("scrolling:");
        show(1);
        layouts->assignLayoutById(kScreen, 1, QString(), scrolls ? strip : tiles);
        layouts->assignLayoutById(kScreen, 2, QString(), scrolls ? strip : tiles);
        settle();
        QStringList ids;
        for (const QString& instance : {QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c")}) {
            ids.append(kAppId + QLatin1Char('|') + instance);
            world.tracker()->setWindowSticky(ids.constLast(), true);
            world.tracker()->setWindowMetadata(
                instance, kAppId, kAppId, instance, QString(), 100, 1, QString(),
                static_cast<int>(PhosphorProtocol::WindowType::Normal),
                {{QString(MetaKey::IsSticky), true}, {QString(MetaKey::IsMinimized), false}});
            world.tracker()->setFrameGeometry(ids.constLast(), 100, 100, 800, 600);
        }
        open(ids);
        const QStringList order = engine->managedWindowOrder(kScreen);
        QCOMPARE(order.size(), 3);
        show(2);
        QCOMPARE(engine->stickyPinnedDesktopForScreen(kScreen), 1);

        const QString otherMode = scrolls ? tiles : strip;
        layouts->assignLayoutById(kScreen, 2, QString(), snapsAfter ? layout->id().toString() : otherMode);
        settle();
        // The compositor announces released windows again, in an order of its own.
        const QStringList again(order.crbegin(), order.crend());
        if (!snapsAfter) {
            open(again);
        }
        show(1);
        open(again);
        QCOMPARE(engine->managedWindowOrder(kScreen), order);
    }

    // Desktop 1 keeps its strip while desktop 2 is shown. A window that closes
    // and opens after that is a new one, so it goes next to the active column.
    void stripThatIsKept_getsNoOldOrder()
    {
        World world;
        QVERIFY(world.start());
        const PhosphorZones::Layout* const layout = world.addColumns(3);
        world.useAllModes(layout);
        PhosphorZones::LayoutRegistry* const layouts = world.runtime->layoutManager();
        PhosphorEngine::PlacementEngineBase* const scrolling = world.runtime->scrollEngine();
        const auto show = [&world](int desktop) {
            world.runtime->virtualDesktopManager()->updateScreenDesktop(kScreen, desktop);
            settle();
        };
        const auto open = [&world](const QString& instance) {
            const QString id = kAppId + QLatin1Char('|') + instance;
            world.tracker()->setWindowSticky(id, true);
            world.tracker()->setWindowMetadata(
                instance, kAppId, kAppId, instance, QString(), 100, 1, QString(),
                static_cast<int>(PhosphorProtocol::WindowType::Normal),
                {{QString(MetaKey::IsSticky), true}, {QString(MetaKey::IsMinimized), false}});
            world.tracker()->setFrameGeometry(id, 100, 100, 800, 600);
            world.runtime->tilingService()->windowOpened(id, kScreen, 0, 0);
            settle();
            return id;
        };
        show(1);
        layouts->assignLayoutById(kScreen, 1, QString(), QStringLiteral("scrolling:"));
        layouts->assignLayoutById(kScreen, 2, QString(), layout->id().toString());
        settle();
        const QString a = open(QStringLiteral("a"));
        const QString b = open(QStringLiteral("b"));
        const QString c = open(QStringLiteral("c"));
        QCOMPARE(scrolling->managedWindowOrder(kScreen), (QStringList{a, b, c}));
        show(2);
        show(1);
        QCOMPARE(scrolling->managedWindowOrder(kScreen), (QStringList{a, b, c}));
        world.runtime->tilingService()->windowClosed(a);
        settle();
        open(QStringLiteral("a"));
        QCOMPARE(scrolling->managedWindowOrder(kScreen), (QStringList{b, c, a}));
    }

    // The desktop where the window is restored snaps, so no tiling engine gets the window there.
    void windowOnTwoDesktops_isATileAgainAfterItIsRestoredWhereItSnaps_data()
    {
        QTest::addColumn<bool>("scrolls");
        QTest::newRow("tiles") << false;
        QTest::newRow("scrolls") << true;
    }

    void windowOnTwoDesktops_isATileAgainAfterItIsRestoredWhereItSnaps()
    {
        QFETCH(bool, scrolls);
        World world;
        QVERIFY(world.start());
        PhosphorZones::LayoutRegistry* const layouts = world.runtime->layoutManager();
        const PhosphorZones::Layout* const layout = world.addColumns(2);
        world.useAllModes(layout);
        const PhosphorEngine::PlacementEngineBase* const engine =
            scrolls ? world.runtime->scrollEngine() : world.runtime->autotileEngine();
        const auto show = [&world](int desktop) {
            world.runtime->virtualDesktopManager()->updateScreenDesktop(kScreen, desktop);
            settle();
        };
        layouts->assignLayoutById(kScreen, 1, QString(),
                                  scrolls ? QStringLiteral("scrolling:") : QStringLiteral("autotile:bsp"));
        layouts->assignLayoutById(kScreen, 2, QString(), layout->id().toString());
        settle();
        world.pushWindow(1, false, {1, 2});
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        settle();
        world.pushWindow(1, true, {1, 2});
        world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, true);
        settle();
        show(2);
        world.pushWindow(1, false, {1, 2});
        world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, false);
        settle();
        show(1);
        const PhosphorEngine::IPlacementState* const state = engine->stateForContext(kScreen, 1, QString());
        QVERIFY(state);
        QVERIFY(state->containsWindow(kWindowId));
        QCOMPARE(state->isFloating(kWindowId), false);
    }

    void windowOnTwoDesktops_getsItsPlaceWhenItIsNoLongerMinimized()
    {
        World world;
        QVERIFY(world.start());
        PhosphorZones::LayoutRegistry* const layouts = world.runtime->layoutManager();
        world.useAllModes(world.addColumns(2));
        layouts->assignLayoutById(kScreen, 1, QString(), QStringLiteral("autotile:bsp"));
        layouts->assignLayoutById(kScreen, 2, QString(), QStringLiteral("scrolling:"));
        settle();
        world.pushWindow(1, false, {1, 2});
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        settle();
        world.pushWindow(1, true, {1, 2});
        world.runtime->virtualDesktopManager()->updateScreenDesktop(kScreen, 2);
        settle();
        const PhosphorEngine::PlacementEngineBase* const scrolling = world.runtime->scrollEngine();
        const PhosphorEngine::IPlacementState* const before = scrolling->stateForContext(kScreen, 2, QString());
        QCOMPARE(before && before->containsWindow(kWindowId), false);

        world.pushWindow(1, false, {1, 2});
        settle();
        const PhosphorEngine::IPlacementState* const strip = scrolling->stateForContext(kScreen, 2, QString());
        QVERIFY(strip);
        QVERIFY(strip->containsWindow(kWindowId));
        QCOMPARE(strip->isFloating(kWindowId), false);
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
        settle();
        world.pushWindow(2);
        world.runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(1)->id().toString(), kScreen);
        if (snapFloat) {
            world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, true);
            QVERIFY(windows->isWindowFloating(kWindowId));
        }
        layouts->assignLayoutById(kScreen, 2, QString(),
                                  scrolls ? QStringLiteral("scrolling:") : QStringLiteral("autotile:bsp"));
        settle();
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        settle();
        QCOMPARE(windows->isWindowFloating(kWindowId), false);
        if (!snapFloat) {
            world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, true);
            QVERIFY(windows->isWindowFloating(kWindowId));
        }
        desktops->updateScreenDesktop(kScreen, 1);
        settle();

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
        settle();
        QCOMPARE(windows->isWindowFloating(kWindowId), snapFloat);
        QVERIFY(!floats.isEmpty());
        QCOMPARE(floats.constLast().at(1).toBool(), snapFloat);
        if (!snapFloat) {
            QCOMPARE(windows->zoneForWindow(kWindowId), layout->zones().at(1)->id().toString());
            desktops->updateScreenDesktop(kScreen, 2);
            settle();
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
        settle();
        QStringList ids;
        for (const QString& instance : {QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c")}) {
            const QString id = kAppId + QLatin1Char('|') + instance;
            ids.append(id);
            world.tracker()->setWindowMetadata(instance, kAppId, kAppId, instance, QString(), 100, 2, QString(),
                                               static_cast<int>(PhosphorProtocol::WindowType::Normal), {});
            world.tracker()->setFrameGeometry(id, 100, 100, 800, 600);
            world.runtime->tilingService()->windowOpened(id, kScreen, 0, 0);
        }
        settle();
        if (scrolledBefore) {
            // The mode changes out of view.
            desktops->updateScreenDesktop(kScreen, 1);
            settle();
            layouts->assignLayoutById(kScreen, 2, QString(), QStringLiteral("autotile:bsp"));
            settle();
            desktops->updateScreenDesktop(kScreen, 2);
            for (const QString& id : std::as_const(ids)) {
                world.runtime->tilingService()->windowOpened(id, kScreen, 0, 0);
            }
            settle();
        }
        QVERIFY(QMetaObject::invokeMethod(tiling, "swapWindows", ids.at(0), ids.at(2)));
        settle();
        const QStringList order{ids.at(2), ids.at(1), ids.at(0)};
        QCOMPARE(tiling->managedWindowOrder(kScreen), order);
        desktops->updateScreenDesktop(kScreen, 1);
        settle();

        settings->setScrollingEnabled(!scrolledBefore);
        settings->setAutotileEnabled(false);
        settle();
        QVERIFY(!tiling->stateForContext(kScreen, 2, QString()));
        settings->setScrollingEnabled(true);
        settings->setAutotileEnabled(true);
        settle();
        desktops->updateScreenDesktop(kScreen, 2);
        for (const QString& id : std::as_const(ids)) {
            world.runtime->tilingService()->windowOpened(id, kScreen, 0, 0);
        }
        settle();
        QCOMPARE(tiling->managedWindowOrder(kScreen), order);
    }

    // Two tiling engines can have a desktop one after the other. The order of
    // its windows is that of the engine that had them last. The
    // desktop tiles at the end, because a strip also keeps its own order.
    void modeOff_keepsTheOrderOfTheLastEngine_data()
    {
        QTest::addColumn<QString>("firstMode");
        QTest::addColumn<bool>("hadWindows");
        QTest::addColumn<QString>("secondMode");
        QTest::addColumn<QString>("modeAtTheEnd");
        QTest::addColumn<bool>("isInOneTurn");
        const QString tiles = QStringLiteral("autotile:bsp");
        const QString scrolls = QStringLiteral("scrolling:");
        QTest::newRow("tiled with no window, scrolled, tiles") << tiles << false << scrolls << tiles << false;
        QTest::newRow("tiled with the windows, scrolls") << tiles << true << scrolls << scrolls << false;
        QTest::newRow("scrolled with no window, tiled, scrolls") << scrolls << false << tiles << scrolls << false;
        QTest::newRow("tiled with the windows, scrolls, in the turn of the switch")
            << tiles << true << scrolls << scrolls << true;
        QTest::newRow("tiled with no window, scrolls, in the turn of the switch")
            << tiles << false << scrolls << scrolls << true;
    }

    void modeOff_keepsTheOrderOfTheLastEngine()
    {
        QFETCH(QString, firstMode);
        QFETCH(bool, hadWindows);
        QFETCH(QString, secondMode);
        QFETCH(QString, modeAtTheEnd);
        QFETCH(bool, isInOneTurn);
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
            settle();
        };
        const auto assign = [layouts](const QString& mode) {
            layouts->assignLayoutById(kScreen, 2, QString(), mode);
            settle();
        };
        const auto open = [&world](const QStringList& ids) {
            for (const QString& id : ids) {
                world.runtime->tilingService()->windowOpened(id, kScreen, 0, 0);
                settle();
            }
            settle();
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
            settle();
        }
        show(1);
        if (isInOneTurn) {
            // The desktop is in view again before the reconcile that releases a desktop out of view.
            layouts->assignLayoutById(kScreen, 2, QString(), secondMode);
        } else {
            assign(secondMode);
        }
        show(2);
        open(ids);
        PhosphorEngine::PlacementEngineBase* const last = secondMode == tiles ? tiling : scrolling;
        PhosphorEngine::PlacementEngineBase* const other = secondMode == tiles ? scrolling : tiling;
        const QStringList order = last->managedWindowOrder(kScreen);
        QCOMPARE(order.size(), 3);
        show(1);
        if (!isInOneTurn) {
            assign(modeAtTheEnd);
        }
        const bool keepsMode = modeAtTheEnd == secondMode;
        QCOMPARE(last->stateForContext(kScreen, 2, QString()) != nullptr, keepsMode);
        QCOMPARE(last->managedWindowOrder(hidden), keepsMode ? order : QStringList());
        // Only the engine of its mode has a desktop out of view, also when the switch came before the reconcile.
        QVERIFY(!other->stateForContext(kScreen, 2, QString()));

        if (modeAtTheEnd == tiles) {
            settings->setAutotileEnabled(false);
        } else {
            settings->setScrollingEnabled(false);
        }
        settle();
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
        settle();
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
        settle();
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        settle();
        world.pushWindow(1, true);
        QCOMPARE(windows->validatedUnmanagedGeometry(kWindowId, kScreen), std::optional<QRect>(freeFrame));

        settings->setDefaultLayoutId(after->id().toString());
        settings->setAutotileEnabled(false);
        settle();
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
        settle();
        QVERIFY(!world.tracker()->snapEngine()->isActiveOnScreen(kScreen));
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        settle();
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
        settle();
        // Tiling off and on keeps the order of the desktop.
        settings->setAutotileEnabled(false);
        settle();
        settings->setAutotileEnabled(true);
        settle();
        QCOMPARE(layouts->assignmentIdForScreen(kScreen, 2, QString()), QStringLiteral("autotile:bsp"));
        settings->setSnappingEnabled(false);
        world.runtime->virtualDesktopManager()->updateScreenDesktop(kScreen, 1);
        settle();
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

    // The rules editor, a client or a new rule file can change the mode of a desktop out of view, or turn it off. A map
    // of that desktop reads it again only when a signal names the screen, because the states of the screens have only
    // the desktops in view.
    void ruleEditForAHiddenDesktop_isAnnounced()
    {
        namespace Bridge = PhosphorEngineRules::ContextRuleBridge;
        World world;
        QVERIFY(world.start());
        world.useAllModes(world.addColumns(2));
        PhosphorEngineRuntime::LayoutService* const layouts = world.runtime->layoutService();
        PhosphorEngineRuntime::RuleService* const rules = world.runtime->ruleService();
        settle();
        QCOMPARE(layouts->getModeForScreenDesktop(kScreen, 2), 0);

        QSignalSpy announced(layouts, &PhosphorEngineRuntime::LayoutService::screenLayoutChanged);
        const auto add = [rules](const PhosphorRules::Rule& rule) {
            return rules->addRule(QString::fromUtf8(QJsonDocument(rule.toJson()).toJson(QJsonDocument::Compact)));
        };
        const auto announcedDesktops = [&announced] {
            settle();
            QList<int> desktops;
            for (const QList<QVariant>& signal : std::as_const(announced)) {
                if (signal.at(0).toString() == kScreen) {
                    desktops.append(signal.at(2).toInt());
                }
            }
            announced.clear();
            return desktops;
        };

        const PhosphorRules::Rule off =
            Bridge::makeDisableRule(QStringLiteral("Off"), kScreen, 2, QString(), QStringLiteral("snapping"), 1000000);
        QVERIFY(add(off));
        QCOMPARE(announcedDesktops(), QList<int>{2});
        QCOMPARE(layouts->getModeForScreenDesktop(kScreen, 2), -1);
        QVERIFY(rules->removeRule(off.id.toString()));
        QCOMPARE(announcedDesktops(), QList<int>{2});
        QCOMPARE(layouts->getModeForScreenDesktop(kScreen, 2), 0);

        QVERIFY(
            add(Bridge::makeAssignmentRule(QStringLiteral("Tiles"), kScreen, 3, QString(), QStringLiteral("autotile"),
                                           QString(), QStringLiteral("bsp"), 1000000, QString())));
        QCOMPARE(announcedDesktops(), QList<int>{3});
        QCOMPARE(layouts->getModeForScreenDesktop(kScreen, 3), 1);

        // A desktop in view that goes off keeps its layout, so the signals for the layout in view do not tell it.
        QVERIFY(add(Bridge::makeDisableRule(QStringLiteral("Off"), kScreen, 1, QString(), QStringLiteral("snapping"),
                                            1000000)));
        QCOMPARE(announcedDesktops(), QList<int>{1});
        QCOMPARE(layouts->getModeForScreenDesktop(kScreen, 1), -1);

        // The template of a strip is its layout.
        PhosphorZones::ScrollingTemplate strip;
        strip.id = QUuid::createUuid();
        strip.name = QStringLiteral("Strip");
        strip.columns = {{0.6, 0}, {0.4, 1}};
        const QUuid stripId = world.runtime->layoutManager()->scrollingTemplateStore()->saveTemplate(strip);
        QVERIFY(!stripId.isNull());
        const auto scrolls = [](const QString& templateId) {
            return Bridge::makeAssignmentRule(QStringLiteral("Scrolls"), kScreen, 2, QString(),
                                              QStringLiteral("scrolling"), QString(), QString(), 1000000, templateId);
        };
        QVERIFY(add(scrolls(QString())));
        QCOMPARE(announcedDesktops(), QList<int>{2});
        QVERIFY(rules->updateRule(
            QString::fromUtf8(QJsonDocument(scrolls(stripId.toString()).toJson()).toJson(QJsonDocument::Compact))));
        QCOMPARE(announcedDesktops(), QList<int>{2});

        // A rule that moves to another desktop changes both.
        PhosphorRules::Rule moved = scrolls(stripId.toString());
        moved.match = Bridge::makeContextMatch(kScreen, 3, QString());
        QVERIFY(rules->updateRule(QString::fromUtf8(QJsonDocument(moved.toJson()).toJson(QJsonDocument::Compact))));
        QList<int> both = announcedDesktops();
        std::ranges::sort(both);
        QCOMPARE(both, (QList<int>{2, 3}));

        // The assignment tells about its own desktop, so an edit at the same time tells only about the other one.
        QVERIFY(rules->removeRule(Bridge::assignmentRuleIdFor(kScreen, 3, QString()).toString()));
        world.runtime->layoutManager()->assignLayoutById(kScreen, 2, QString(), QStringLiteral("autotile:bsp"));
        both = announcedDesktops();
        std::ranges::sort(both);
        QCOMPARE(both, (QList<int>{2, 3}));
        QVERIFY(add(Bridge::makeDisableRule(QStringLiteral("Off"), kScreen, 2, QString(), QStringLiteral("snapping"),
                                            1000000)));
        world.runtime->layoutManager()->assignLayoutById(kScreen, 2, QString(), QStringLiteral("autotile:columns"));
        QCOMPARE(announcedDesktops(), QList<int>{2});

        // A rule for a window changes no desktop, also not one that is new.
        world.desktops->appendDesktopNow();
        QTRY_COMPARE(world.runtime->virtualDesktopManager()->desktopCount(), 4);
        settle();
        announced.clear();
        QVERIFY(world.addRule(PhosphorEngineRules::ActionType::Float, {}));
        QCOMPARE(announcedDesktops(), QList<int>());
    }

    // A monitor with no data has the name of its connector as its id. The names of a part of it then have the id of the
    // monitor too, and a rule for this part still names only this part.
    void ruleEditForAPartOfAMonitorWithNoData_namesOnlyThisPart()
    {
        const QString connector = QStringLiteral("WL-1");
        QVERIFY(QGuiApplication::primaryScreen());
        QCOMPARE(QGuiApplication::primaryScreen()->name(), connector);
        World world(connector);
        QVERIFY(world.start());
        world.useAllModes(world.addColumns(2));
        QVERIFY(world.runtime->settings()->setVirtualScreenConfig(connector, twoParts(connector)));
        const QString left = connector + QStringLiteral("/vs:0"), right = connector + QStringLiteral("/vs:1");
        QTRY_COMPARE(world.runtime->screenManager()->effectiveScreenIds(), (QStringList{left, right}));
        QVERIFY(PhosphorScreens::ScreenIdentity::variantsFor(left).contains(connector));
        settle();

        QSignalSpy announced(world.runtime->layoutService(),
                             &PhosphorEngineRuntime::LayoutService::screenLayoutChanged);
        const auto edit = [&world, &announced](const QString& screenId, int desktop) {
            announced.clear();
            const PhosphorRules::Rule off = PhosphorEngineRules::ContextRuleBridge::makeDisableRule(
                QStringLiteral("Off"), screenId, desktop, QString(), QStringLiteral("snapping"), 1000000);
            world.runtime->ruleService()->addRule(
                QString::fromUtf8(QJsonDocument(off.toJson()).toJson(QJsonDocument::Compact)));
            settle();
            QStringList screens;
            for (const QList<QVariant>& signal : std::as_const(announced)) {
                screens.append(signal.at(0).toString());
            }
            screens.sort();
            return screens;
        };
        QCOMPARE(edit(left, 2), QStringList{left});
        QCOMPARE(edit(connector, 3), (QStringList{left, right}));
    }

    // A choice of a mode writes the assignment and the "off" lists. A client gets one signal for both, and it reads the
    // end of them. A choice that writes nothing sends none.
    void modeChoiceForAHiddenDesktop_isAnnouncedOnce()
    {
        using Mode = PhosphorZones::AssignmentEntry::Mode;
        World world;
        QVERIFY(world.start());
        PhosphorEngineRuntime::Settings* const settings = world.useAllModes(world.addColumns(2));
        PhosphorEngineRuntime::LayoutService* const layouts = world.runtime->layoutService();
        const auto turnOff = [settings] {
            return std::ranges::all_of(std::array{Mode::Snapping, Mode::Autotile, Mode::Scrolling}, [&](Mode mode) {
                return settings->setDisabledDesktops(mode, {kScreen + QStringLiteral("/3")});
            });
        };
        QStringList announced;
        connect(layouts, &PhosphorEngineRuntime::LayoutService::screenLayoutChanged, this,
                [&](const QString& screenId, const QString& layoutId, int desktop) {
                    const bool isOff = settings->isDesktopDisabled(Mode::Autotile, kScreen, 3)
                        || settings->isDesktopDisabled(Mode::Scrolling, kScreen, 3);
                    announced.append(QStringLiteral("%1/%2 %3%4")
                                         .arg(screenId)
                                         .arg(desktop)
                                         .arg(layoutId)
                                         .arg(isOff ? QStringLiteral(" off") : QString()));
                });
        const auto choose = [&](Mode mode) {
            settle();
            announced.clear();
            const bool isChosen = layouts->chooseMode(kScreen, 3, QString(), static_cast<int>(mode)).has_value();
            settle();
            return isChosen;
        };
        const auto once = [&] {
            return QStringList{kScreen + QStringLiteral("/3 ")
                               + world.runtime->layoutManager()->assignmentIdForScreen(kScreen, 3, QString())};
        };

        QVERIFY(turnOff());
        QVERIFY(choose(Mode::Autotile));
        QCOMPARE(world.runtime->layoutManager()->modeForScreen(kScreen, 3, QString()), Mode::Autotile);
        QCOMPARE(announced, once()); // The assignment and the lists
        QVERIFY(choose(Mode::Scrolling));
        QCOMPARE(announced, once()); // The assignment only
        QVERIFY(turnOff());
        QVERIFY(choose(Mode::Scrolling));
        QCOMPARE(announced, once()); // The lists only
        QVERIFY(choose(Mode::Scrolling));
        QCOMPARE(announced, QStringList());
        settings->setAutotileEnabled(false);
        QVERIFY(!choose(Mode::Autotile));
        QCOMPARE(announced, QStringList());
    }

    // An assignment of a monitor and an "off" entry with its connector apply to each part. The choice names each part
    // that changes, also one that it was not made for.
    void modeChoiceOnASplitMonitor_namesEachPartThatChanges()
    {
        using Mode = PhosphorZones::AssignmentEntry::Mode;
        const QString connector = QStringLiteral("WL-1");
        World world(connector);
        QVERIFY(world.start());
        PhosphorEngineRuntime::Settings* const settings = world.useAllModes(world.addColumns(2));
        QVERIFY(settings->setVirtualScreenConfig(connector, twoParts(connector)));
        const QString left = connector + QStringLiteral("/vs:0"), right = connector + QStringLiteral("/vs:1");
        QTRY_COMPARE(world.runtime->screenManager()->effectiveScreenIds(), (QStringList{left, right}));
        PhosphorEngineRuntime::LayoutService* const layouts = world.runtime->layoutService();
        const auto turnOff = [&] {
            return std::ranges::all_of(std::array{Mode::Snapping, Mode::Autotile, Mode::Scrolling}, [&](Mode mode) {
                return settings->setDisabledDesktops(mode, {connector + QStringLiteral("/3")})
                    && settings->isDesktopDisabled(mode, right, 3);
            });
        };
        const QSignalSpy announced(layouts, &PhosphorEngineRuntime::LayoutService::screenLayoutChanged);
        const auto choose = [&](const QString& screenId, Mode mode) {
            settle();
            const qsizetype first = announced.count();
            QStringList screens;
            if (!layouts->chooseMode(screenId, 3, QString(), static_cast<int>(mode))) {
                screens.append(QStringLiteral("refused"));
            }
            settle();
            for (const QList<QVariant>& signal : announced.sliced(first)) {
                screens.append(signal.at(0).toString());
            }
            screens.sort();
            return screens;
        };

        QCOMPARE(choose(connector, Mode::Autotile), (QStringList{connector, left, right}));
        QCOMPARE(choose(connector, Mode::Autotile), QStringList());
        // The choice ends a switch of this session for all desktops, so there is a signal for desktop 0 too.
        PhosphorZones::LayoutRegistry::AssignmentUpdate session;
        session.screenId = connector;
        session.entry.mode = Mode::Scrolling;
        world.runtime->layoutManager()->setSessionAssignmentEntries({session});
        QCOMPARE(world.runtime->layoutManager()->modeForScreen(right, 3, QString()), Mode::Scrolling);
        QCOMPARE(choose(connector, Mode::Autotile), (QStringList{connector, connector, left, left, right, right}));
        QVERIFY(turnOff());
        QCOMPARE(choose(left, Mode::Scrolling), (QStringList{left, right}));
        QVERIFY(!settings->isDesktopDisabled(Mode::Autotile, right, 3));
        QCOMPARE(choose(left, Mode::Autotile), QStringList{left});
        // The left part has an assignment of its own now, and it comes on with the monitor.
        QVERIFY(turnOff());
        QCOMPARE(choose(connector, Mode::Scrolling), (QStringList{connector, left, right}));
        QCOMPARE(world.runtime->layoutManager()->modeForScreen(left, 3, QString()), Mode::Autotile);
    }

    // The signal names the screens that exist: a rule can have no screen, or the monitor of virtual screens. An edit
    // during the save of a client is announced after that save.
    void ruleEditForAHiddenDesktop_namesEachScreen()
    {
        namespace Bridge = PhosphorEngineRules::ContextRuleBridge;
        using Contexts = QSet<QPair<QString, int>>;
        World world;
        QVERIFY(world.start());
        world.useAllModes(world.addColumns(2));
        PhosphorEngineRuntime::LayoutService* const layouts = world.runtime->layoutService();
        PhosphorEngineRuntime::RuleService* const rules = world.runtime->ruleService();
        settle();

        QSignalSpy signalsSent(layouts, &PhosphorEngineRuntime::LayoutService::screenLayoutChanged);
        const auto add = [rules](const PhosphorRules::Rule& rule) {
            return rules->addRule(QString::fromUtf8(QJsonDocument(rule.toJson()).toJson(QJsonDocument::Compact)));
        };
        const auto announced = [&signalsSent] {
            settle();
            Contexts contexts;
            for (const QList<QVariant>& signal : std::as_const(signalsSent)) {
                const QPair<QString, int> context(signal.at(0).toString(), signal.at(2).toInt());
                [&] {
                    QVERIFY2(!contexts.contains(context), "a context has two signals");
                }();
                contexts.insert(context);
            }
            signalsSent.clear();
            return contexts;
        };
        const auto off = [](const QString& screenId, int desktop) {
            return Bridge::makeDisableRule(QStringLiteral("Off"), screenId, desktop, QString(),
                                           QStringLiteral("snapping"), 1000000);
        };

        const QStringList screenIds = world.runtime->screenManager()->effectiveScreenIds();
        QVERIFY(screenIds.contains(kScreen));
        Contexts everyScreen;
        for (const QString& screenId : screenIds) {
            everyScreen.insert({screenId, 2});
        }
        QVERIFY(add(off(QString(), 2)));
        QCOMPARE(announced(), everyScreen);

        // A rule that takes the default layout away also changes the desktop.
        PhosphorRules::Rule noDefault = off(kScreen, 3);
        noDefault.id = QUuid::createUuid();
        PhosphorRules::RuleAction action;
        action.type = QString(PhosphorEngineRules::ActionType::DefaultLayoutAssignment);
        action.params.insert(QLatin1String("value"), false);
        noDefault.actions = {action};
        QVERIFY(add(noDefault));
        QCOMPARE(announced(), (Contexts{{kScreen, 3}}));

        layouts->setSaveBatchMode(true);
        QVERIFY(rules->removeRule(noDefault.id.toString()));
        QCOMPARE(announced(), Contexts{});
        layouts->setSaveBatchMode(false);
        QCOMPARE(announced(), (Contexts{{kScreen, 3}}));

        // An assignment of another activity does not apply now, so the last signal has the layout of the edited rule.
        PhosphorZones::LayoutRegistry* const registry = world.runtime->layoutManager();
        const QString here = registry->currentActivity();
        QVERIFY(add(Bridge::makeAssignmentRule(QStringLiteral("Tiles"), kScreen, 3, here, QStringLiteral("autotile"),
                                               QString(), QStringLiteral("bsp"), 1000000, QString())));
        registry->assignLayout(kScreen, 3, QStringLiteral("another-activity"), world.addColumns(3));
        settle();
        QVERIFY(!signalsSent.isEmpty());
        QCOMPARE(signalsSent.last().at(0).toString(), kScreen);
        QCOMPARE(signalsSent.last().at(2).toInt(), 3);
        QCOMPARE(signalsSent.last().at(1).toString(), registry->assignmentIdForScreen(kScreen, 3, here));

        // The end of a session switch of all desktops tells the layout with no activity. The last signal has the one
        // of the current activity.
        const QString work = QStringLiteral("work");
        registry->setCurrentActivity(work);
        registry->setSessionOnlyLayoutSwitchProvider([] {
            return true;
        });
        {
            const PhosphorZones::LayoutRegistry::LayoutSwitchScope layoutSwitch(registry);
            registry->assignLayoutById(kScreen, 0, QString(), QStringLiteral("autotile:columns"));
        }
        QVERIFY(registry->hasSessionAssignment(kScreen, 0, QString()));
        settle();
        signalsSent.clear();
        QVERIFY(add(Bridge::makeAssignmentRule(QStringLiteral("Tiles"), kScreen, 0, work, QStringLiteral("autotile"),
                                               QString(), QStringLiteral("bsp"), 1000000, QString())));
        settle();
        QVERIFY(!registry->hasSessionAssignment(kScreen, 0, QString()));
        QVERIFY(registry->assignmentIdForScreen(kScreen, 0, work)
                != registry->assignmentIdForScreen(kScreen, 0, QString()));
        QString last;
        for (const QList<QVariant>& signal : std::as_const(signalsSent)) {
            if (signal.at(0).toString() == kScreen && signal.at(2).toInt() == 0) {
                last = signal.at(1).toString();
            }
        }
        QCOMPARE(last, registry->assignmentIdForScreen(kScreen, 0, work));
        registry->setCurrentActivity(here);

        QVERIFY(world.runtime->settings()->setVirtualScreenConfig(kScreen, twoParts(kScreen)));
        QTRY_VERIFY(!world.runtime->screenManager()->effectiveScreenIds().contains(kScreen));
        settle();
        signalsSent.clear();
        QVERIFY(add(off(kScreen, 3)));
        QCOMPARE(announced(),
                 (Contexts{{kScreen + QStringLiteral("/vs:0"), 3}, {kScreen + QStringLiteral("/vs:1"), 3}}));
        QVERIFY(add(off(kScreen + QStringLiteral("/vs:0"), 2)));
        QCOMPARE(announced(), (Contexts{{kScreen + QStringLiteral("/vs:0"), 2}}));
    }
};

QTEST_MAIN(TestDesktopIdMoves)
#include "test_desktop_id_moves.moc"
