// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The targets of an engine without a display, as a client on a socket sees
// them.

#include <PhosphorPlacementIpc/Names.h>
#include <PhosphorPlacementIpc/PlacementIpcHost.h>
#include <PhosphorPlacementIpc/PlacementTypes.h>

#include <PhosphorEngine/PlacementEngineBase.h>
#include <PhosphorEngineRules/ActionTypes.h>
#include <PhosphorEngineRules/ContextRuleBridge.h>
#include <PhosphorEngineRules/MatchFields.h>
#include <PhosphorEngineRules/Registration.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/ControlService.h>
#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/IWorkspaceHost.h>
#include <PhosphorEngineRuntime/LayoutService.h>
#include <PhosphorEngineRuntime/RuleService.h>
#include <PhosphorEngineRuntime/ScrollingService.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/SnapService.h>
#include <PhosphorEngineRuntime/TilingService.h>
#include <PhosphorEngineRuntime/WindowTracker.h>
#include <PhosphorIpc/IpcAccess.h>
#include <PhosphorIpc/IpcClient.h>
#include <PhosphorIpc/IpcRouter.h>
#include <PhosphorLayer/ILayerShellTransport.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorProtocol/ServiceConstants.h>
#include <PhosphorProtocol/WindowTypeEnum.h>
#include <PhosphorRules/FieldRegistry.h>
#include <PhosphorRules/MatchExpression.h>
#include <PhosphorRules/MatchTypes.h>
#include <PhosphorRules/Rule.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorScreens/IPhysicalScreenSource.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorScreens/VirtualScreen.h>
#include <PhosphorWorkspaces/IActivityBackend.h>
#include <PhosphorWorkspaces/IVirtualDesktopBackend.h>
#include <PhosphorZones/AssignmentEntry.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/Zone.h>

#include <QCoreApplication>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QLoggingCategory>
#include <QRect>
#include <QRegularExpression>
#include <QSet>
#include <QSignalSpy>
#include <QStringList>
#include <QTemporaryDir>
#include <QTest>
#include <QUuid>

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>

using namespace PhosphorPlacementIpc;
using PhosphorEngineRuntime::EngineRuntime;
using PhosphorIpc::IpcAccess;
using PhosphorIpc::IpcCallInfo;
using PhosphorIpc::IpcClient;
using PhosphorIpc::IpcReply;
using PhosphorIpc::IpcRouter;
using PhosphorScreens::IPhysicalScreenSource;
using PhosphorScreens::PhysicalScreen;

namespace {

const QString kScreenA = QStringLiteral("Acme:DisplayA:1001");
const QString kScreenB = QStringLiteral("Acme:DisplayB:2002");

class FakePhysicalScreenSource final : public IPhysicalScreenSource
{
    Q_OBJECT
public:
    explicit FakePhysicalScreenSource(QVector<PhysicalScreen> initial, QObject* parent = nullptr)
        : IPhysicalScreenSource(parent)
        , m_screens(std::move(initial))
    {
    }

    QVector<PhysicalScreen> screens() const override
    {
        return m_screens;
    }

    PhysicalScreen primaryScreen() const override
    {
        return m_screens.isEmpty() ? PhysicalScreen{} : m_screens.first();
    }

    void addScreen(const PhysicalScreen& screen)
    {
        m_screens.append(screen);
        Q_EMIT screenAdded(screen);
    }

    void resizeScreen(const QString& name, const QRect& geometry)
    {
        for (PhysicalScreen& screen : m_screens) {
            if (screen.name == name) {
                screen.geometry = geometry;
                Q_EMIT screenGeometryChanged(screen);
                return;
            }
        }
    }

    void removeScreen(const QString& name)
    {
        for (int i = 0; i < m_screens.size(); ++i) {
            if (m_screens.at(i).name == name) {
                const PhysicalScreen screen = m_screens.takeAt(i);
                Q_EMIT screenRemoved(screen);
                return;
            }
        }
    }

private:
    QVector<PhysicalScreen> m_screens;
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

class FakeVirtualDesktopBackend final : public PhosphorWorkspaces::IVirtualDesktopBackend
{
public:
    explicit FakeVirtualDesktopBackend(int count, QObject* parent = nullptr)
        : PhosphorWorkspaces::IVirtualDesktopBackend(parent)
    {
        for (int i = 0; i < count; ++i) {
            m_snapshot.desktops.append(PhosphorWorkspaces::DesktopEntry{
                .position = i,
                .id = QStringLiteral("desktop-%1").arg(i + 1),
                .name = QStringLiteral("Desktop %1").arg(i + 1),
            });
        }
        if (!m_snapshot.desktops.isEmpty()) {
            m_snapshot.currentId = m_snapshot.desktops.first().id;
        }
        m_snapshot.rows = 1;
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
        if (done) {
            done(m_snapshot);
        }
    }

    void setCurrentDesktop(const QString& desktopId) override
    {
        m_snapshot.currentId = desktopId;
        Q_EMIT currentChanged(desktopId);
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

    /// Remove a desktop as a compositor does: the desktops after it move up
    /// one position, then desktopRemoved and countChanged go out.
    void removeDesktopNow(const QString& desktopId)
    {
        auto& desktops = m_snapshot.desktops;
        desktops.removeIf([&desktopId](const PhosphorWorkspaces::DesktopEntry& entry) {
            return entry.id == desktopId;
        });
        for (int i = 0; i < desktops.size(); ++i) {
            desktops[i].position = i;
        }
        if (m_snapshot.currentId == desktopId && !desktops.isEmpty()) {
            m_snapshot.currentId = desktops.first().id;
        }
        Q_EMIT desktopRemoved(desktopId);
        Q_EMIT countChanged(static_cast<int>(desktops.size()));
    }

private:
    Snapshot m_snapshot;
};

class FakeWorkspaceHost final : public PhosphorEngineRuntime::IWorkspaceHost
{
public:
    bool supportsDynamicWorkspaces() const override
    {
        return false;
    }
    bool runsOwnDynamicWorkspaces() const override
    {
        return isDynamic;
    }
    bool perOutputDesktopsConfigured() const override
    {
        return false;
    }
    bool perOutputDesktopsConsented() const override
    {
        return false;
    }
    bool enablePerOutputDesktops() override
    {
        return false;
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

    bool isDynamic = false;
};

class FakeActivityBackend final : public PhosphorWorkspaces::IActivityBackend
{
    Q_OBJECT
public:
    explicit FakeActivityBackend(QStringList activities, QObject* parent = nullptr)
        : PhosphorWorkspaces::IActivityBackend(parent)
        , m_activities(std::move(activities))
        , m_current(m_activities.isEmpty() ? QString() : m_activities.first())
    {
    }

    void connectToSource() override
    {
    }

    bool isRunning() const override
    {
        return true;
    }

    QString currentActivity() const override
    {
        return m_current;
    }

    QStringList activities() const override
    {
        return m_activities;
    }

    QString activityName(const QString& activityId) const override
    {
        return m_names.value(activityId, activityId);
    }

    /// The interface has no signal for a new name.
    void renameActivity(const QString& activityId, const QString& name)
    {
        m_names.insert(activityId, name);
    }

    QString activityIcon(const QString&) const override
    {
        return {};
    }

    void setCurrentActivityNow(const QString& activityId)
    {
        if (m_current == activityId) {
            return;
        }
        m_current = activityId;
        Q_EMIT currentActivityChanged(activityId);
    }

private:
    QStringList m_activities;
    QString m_current;
    QHash<QString, QString> m_names;
};

QJsonObject part(const QString& name, double x, double width)
{
    return {{QStringLiteral("name"), name}, {QStringLiteral("region"), rectToJson(QRectF(x, 0, width, 1))}};
}

QJsonArray halves()
{
    return {part(QStringLiteral("Left"), 0, 0.5), part(QStringLiteral("Right"), 0.5, 0.5)};
}

/// The reads of the engine while it lives, from the debug log.
class ReadCounter
{
public:
    ReadCounter()
    {
        s_parts.clear();
        QLoggingCategory::setFilterRules(QStringLiteral("org.phosphor.placementipc.reads.debug=true"));
        s_before = qInstallMessageHandler([](QtMsgType type, const QMessageLogContext& context, const QString& text) {
            if (QLatin1StringView(context.category) == QLatin1StringView("org.phosphor.placementipc.reads")) {
                s_parts.append(text.trimmed());
            } else if (s_before) {
                s_before(type, context, text);
            }
        });
    }
    ~ReadCounter()
    {
        qInstallMessageHandler(s_before);
        QLoggingCategory::setFilterRules(QString());
    }
    Q_DISABLE_COPY_MOVE(ReadCounter)

    QStringList& parts()
    {
        return s_parts;
    }

private:
    static inline QStringList s_parts;
    static inline QtMessageHandler s_before = nullptr;
};

class TestPlacementIpcHost : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        QVERIFY(m_dataDir.isValid());
        const QString algorithms = m_dataDir.path() + QStringLiteral("/phosphor-works/algorithms");
        QVERIFY(QDir().mkpath(algorithms));
        QVERIFY(QFile::copy(QStringLiteral(PHOSPHOR_ENGINE_DATA_DIR "/algorithms/bsp.luau"),
                            algorithms + QStringLiteral("/bsp.luau")));
        qputenv("XDG_DATA_DIRS", m_dataDir.path().toUtf8());
        PhosphorPaths::setAppDirectoryName(QStringLiteral("test-placement-ipc"));
        PhosphorEngineRules::registerAllActions(PhosphorRules::ActionRegistry::instance());
        PhosphorEngineRules::registerPlacementFields(PhosphorRules::FieldRegistry::instance());
    }

    void init()
    {
        m_dir = std::make_unique<QTemporaryDir>();
        QVERIFY(m_dir->isValid());
        for (const char* const name : {"CONFIG", "DATA", "STATE", "CACHE"}) {
            const QString path = QDir(m_dir->path()).filePath(QString::fromLatin1(name));
            QVERIFY(QDir().mkpath(path));
            const QByteArray variable = QByteArray("XDG_") + name + "_HOME";
            qputenv(variable.constData(), path.toUtf8());
        }

        EngineRuntime::Platform platform;
        platform.layerShell = std::make_unique<StubLayerShellTransport>();
        auto screens = std::make_unique<FakePhysicalScreenSource>(QVector<PhysicalScreen>{
            {.name = QStringLiteral("DP-1"),
             .identifier = kScreenA,
             .geometry = QRect(0, 0, 2560, 1440),
             .qscreen = nullptr},
            {.name = QStringLiteral("DP-2"),
             .identifier = kScreenB,
             .geometry = QRect(2560, 0, 1920, 1080),
             .qscreen = nullptr},
        });
        m_screens = screens.get();
        platform.physicalScreens = std::move(screens);
        auto desktops = std::make_unique<FakeVirtualDesktopBackend>(3);
        m_desktops = desktops.get();
        platform.desktops = std::move(desktops);
        auto activities =
            std::make_unique<FakeActivityBackend>(QStringList{QStringLiteral("work"), QStringLiteral("home")});
        m_activities = activities.get();
        platform.activities = std::move(activities);
        platform.useGeometrySensors = false;
        m_runtime = std::make_unique<EngineRuntime>(std::move(platform));
        m_workspaceHost = {};
        m_runtime->setWorkspaceHost(&m_workspaceHost);
        QVERIFY(m_runtime->init());
        m_runtime->start();
        QCoreApplication::processEvents();

        m_host = std::make_unique<PlacementIpcHost>(
            m_runtime.get(), HostOptions{.hostName = QStringLiteral("test"), .hostVersion = QStringLiteral("1.2")});
        m_router = std::make_unique<IpcRouter>();
        m_router->setAccessCheck([this](const IpcCallInfo& call) {
            return m_host->hasTarget(call.target) ? m_host->checkAccess(call) : IpcAccess{};
        });
        QVERIFY(m_host->registerOn(*m_router));
        QVERIFY(m_router->start(m_dir->filePath(QStringLiteral("a.sock"))));
        m_host->setSessionLocked(false);
        m_client = std::make_unique<IpcClient>();
        QVERIFY(m_client->connectToServer(m_dir->filePath(QStringLiteral("a.sock"))));
        connect(m_client.get(), &IpcClient::eventReceived, this,
                [this](qint64, const QString& target, const QString& event, const QJsonArray& args) {
                    m_events.append({target + QLatin1Char('.') + event, args.at(0).toObject()});
                });
    }

    void cleanup()
    {
        m_client.reset();
        m_host.reset();
        m_router.reset();
        if (m_runtime) {
            m_runtime->stop();
        }
        m_runtime.reset();
        m_events.clear();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        m_dir.reset();
    }

    // Without a subscriber, a signal of the engine reads nothing. A query reads its
    // part, and a subscriber gets the change that came before it.
    void readsOnlyForAClient()
    {
        useZones(kScreenA);
        readAll(Target::Placement);
        readAll(Target::Screens);
        readAll(Target::Desktops);
        readAll(Target::Strip);
        QCoreApplication::processEvents();
        ReadCounter reads;
        const auto taken = [&reads] {
            return std::exchange(reads.parts(), {});
        };

        const auto changeAll = [this] {
            pushWindow(QStringLiteral("Text"), QRect(100, 100, 800, 600));
            pushWindow(QStringLiteral("Other"), QRect(100, 100, 800, 600), 2);
            m_screens->removeScreen(QStringLiteral("DP-2"));
            m_desktops->setCurrentDesktop(QStringLiteral("desktop-3"));
            m_activities->setCurrentActivityNow(QStringLiteral("home"));
            useMode(kScreenA, PhosphorZones::AssignmentEntry::Scrolling);
            useZones(kScreenA);
            m_runtime->windowTracker()->windowActivated(kWindow, kScreenA);
            m_screens->resizeScreen(QStringLiteral("DP-1"), QRect(0, 0, 1440, 2560));
            addTemplate();
            m_runtime->ruleService()->setAllRules(QStringLiteral("{\"rules\":[]}"));
            m_runtime->settings()->setDefaultAutotileAlgorithm(QStringLiteral("columns"));
            useZones(kScreenA);
            m_host->setSessionLocked(true);
            QTest::qWait(20);
            m_host->setSessionLocked(false);
            QTest::qWait(20);
        };
        changeAll();
        QCOMPARE(taken(), QStringList());

        QCOMPARE(windows().size(), 1);
        QCOMPARE(taken(), QStringList{QStringLiteral("windows")});
        for (const QLatin1StringView target : {Target::Layouts, Target::Assignments, Target::Rules}) {
            QVERIFY(!call(target, QStringLiteral("list")).isError());
            QCOMPARE(taken(), QStringList{QString(target)});
        }

        // Only the part of the event, with the change of before.
        useMode(kScreenA, PhosphorZones::AssignmentEntry::Autotile);
        QTest::qWait(20);
        QCOMPARE(taken(), QStringList());
        m_client->subscribe(QString(Target::Placement), QString(Event::StatusChanged), {});
        QTRY_COMPARE(m_events.size(), 1);
        QVERIFY(m_events.at(0).second.value(QLatin1StringView("managedScreens")).toArray().contains(kScreenA));
        QCOMPARE(taken(), QStringList{QStringLiteral("status")});
        pushWindow(QStringLiteral("Third"), QRect(100, 100, 800, 600), 2);
        QTest::qWait(20);
        QCOMPARE(taken(), QStringList());

        // The last subscriber goes.
        m_client->close();
        QTRY_VERIFY(!m_router->hasSubscribers(QString(Target::Placement), QString(Event::StatusChanged)));
        useZones(kScreenA);
        QTest::qWait(20);
        QCOMPARE(taken(), QStringList());
    }

    // The schema tells everything about each function and event.
    void everythingHasADescription()
    {
        QCOMPARE(m_router->functionsWithoutClass(), QStringList());
        QCOMPARE(m_router->withoutDescription(), QStringList());
        QStringList targets = m_router->listTargets();
        targets.sort();
        QCOMPARE(targets,
                 QStringList({QString(Target::Assignments), QString(Target::Desktops), QString(Target::Layouts),
                              QString(Target::Placement), QString(Target::Rules), QString(Target::Screens),
                              QString(Target::Strip)}));
        useMode(kScreenA, PhosphorZones::AssignmentEntry::Scrolling);
        QTRY_COMPARE(currentStatus()->scrollingScreens, QStringList{kScreenA});
        // The query of an event is a function of its target.
        for (const QString& target : std::as_const(targets)) {
            for (const PhosphorIpc::IpcEventInfo& event : m_router->eventInfo(target)) {
                QVERIFY2(!call(target, event.query).isError(), qPrintable(event.name));
            }
        }
    }

    void status()
    {
        const std::optional<PlacementStatus> status = currentStatus();
        QVERIFY(status);
        QVERIFY(status->running);
        QVERIFY(!status->locked);
        QCOMPARE(status->apiMajor, ApiMajor);
        QCOMPARE(status->apiMinor, ApiMinor);
        QCOMPARE(status->hostName, QStringLiteral("test"));
        QCOMPARE(status->hostVersion, QStringLiteral("1.2"));
        QVERIFY(status->inProcess);
        QCOMPARE(status->capabilities, QStringList({QStringLiteral("activities"), QStringLiteral("virtualScreens")}));
        QCOMPARE(status->screens, QStringList({kScreenA, kScreenB}));
        QCOMPARE(status->tilingEnabled, m_runtime->tilingService()->enabled());
        QCOMPARE(status->scrollingEnabled, m_runtime->settings()->scrollingEnabled());
    }

    void statusChanges()
    {
        subscribe(Target::Placement, Event::StatusChanged);
        const bool enabled = !m_runtime->settings()->scrollingEnabled();
        m_runtime->settings()->setScrollingEnabled(enabled);
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).second.value(QLatin1StringView("scrollingEnabled")).toBool(), enabled);
        // The focus alone sends nothing, and status() has it.
        m_runtime->windowTracker()->windowActivated(kWindow, kScreenB);
        QCOMPARE(currentStatus()->focusedWindow, kWindow);
        listScreens();
        listScreens();
        QCOMPARE(m_events.size(), 1);
    }

    // An event tells what changed after the last answer, also when the change
    // goes back in one turn of the event loop.
    void changeThatGoesBack()
    {
        subscribe(Target::Placement, Event::StatusChanged);
        const bool enabled = m_runtime->settings()->scrollingEnabled();
        const QLatin1StringView key("scrollingEnabled");
        m_runtime->settings()->setScrollingEnabled(!enabled);
        const QVariant answer = m_router->invoke(QString(Target::Placement), QStringLiteral("status"), {});
        QCOMPARE(answer.toJsonObject().value(key).toBool(), !enabled);
        m_runtime->settings()->setScrollingEnabled(enabled);
        QTRY_COMPARE(m_events.size(), 2);
        QCOMPARE(m_events.at(0).second.value(key).toBool(), !enabled);
        QCOMPARE(m_events.at(1).second.value(key).toBool(), enabled);
    }

    void focusOfAClosedWindow()
    {
        useZones(kScreenA);
        pushWindow(QStringLiteral("Text"), QRect(100, 100, 800, 600));
        m_runtime->windowTracker()->windowActivated(kWindow, kScreenA);
        subscribe(Target::Placement, Event::FocusChanged);
        m_runtime->windowTracker()->windowClosed(kWindow, kScreenA);
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).second.value(QLatin1StringView("windowId")), QJsonValue(QString()));
        QVERIFY(currentStatus()->focusedWindow.isEmpty());
    }

    // The answer had the other window, so the first event tells of this one.
    void focusThatGoesBack_data()
    {
        QTest::addColumn<bool>("asksForTheWindow");
        QTest::newRow("status") << false;
        QTest::newRow("window") << true;
    }

    void focusThatGoesBack()
    {
        QFETCH(bool, asksForTheWindow);
        const auto focused = [this, asksForTheWindow] {
            return asksForTheWindow ? call(Target::Placement, QStringLiteral("window"), {QStringLiteral("active")})
                                          .result.toObject()
                                          .value(QLatin1StringView("windowId"))
                                          .toString()
                                    : currentStatus()->focusedWindow;
        };
        useZones(kScreenA);
        pushWindow(QStringLiteral("Text"), QRect(100, 100, 800, 600));
        const QString other = QStringLiteral("org.example.app|2");
        m_runtime->windowTracker()->setWindowMetadata(QStringLiteral("2"), kApp, kApp, QStringLiteral("Other"),
                                                      QString(), 100, 1, QString(),
                                                      static_cast<int>(PhosphorProtocol::WindowType::Normal), {});
        m_runtime->windowTracker()->windowActivated(kWindow, kScreenA);
        // The status reads the focus, so this window is the known one.
        QCOMPARE(currentStatus()->focusedWindow, kWindow);
        m_runtime->windowTracker()->windowActivated(other, kScreenA);
        QCOMPARE(focused(), other);
        m_runtime->windowTracker()->windowActivated(kWindow, kScreenA);
        m_client->subscribe(QString(Target::Placement), QString(Event::FocusChanged), {});
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).second.value(QLatin1StringView("windowId")), QJsonValue(kWindow));
    }

    // `managedScreens` has the screens of both engines.
    void statusOfAScrollingScreen()
    {
        useMode(kScreenB, PhosphorZones::AssignmentEntry::Scrolling);
        QTRY_COMPARE(currentStatus()->scrollingScreens, QStringList{kScreenB});
        QVERIFY(currentStatus()->managedScreens.contains(kScreenB));
        QVERIFY(currentStatus()->tilingEnabled);
    }

    void lockedSession()
    {
        m_runtime->windowTracker()->windowActivated(kWindow, kScreenA);
        subscribe(Target::Placement, Event::StatusChanged);
        m_host->setSessionLocked(true);
        m_host->setSessionLocked(true);
        QTRY_COMPARE(m_events.size(), 1);
        QVERIFY(m_events.at(0).second.value(QLatin1StringView("locked")).toBool());
        QCOMPARE(currentStatus()->focusedWindow, kWindow);
        QVERIFY(currentStatus()->locked);
        QVERIFY(!call(Target::Screens, QStringLiteral("list")).isError());
        QVERIFY(!call(Target::Desktops, QStringLiteral("list")).isError());
        QCOMPARE(setVirtual(kScreenA, halves()).errorCode, QStringLiteral("SESSION_LOCKED"));
        QVERIFY(m_runtime->settings()->virtualScreenConfigs().isEmpty());

        m_host->setSessionLocked(false);
        QTRY_COMPARE(m_events.size(), 2);
        QVERIFY(!setVirtual(kScreenA, halves()).isError());
    }

    // Each kind of change of a window with no zone, and of one that gets a zone.
    void windowsOnADesktopWithZones()
    {
        const QStringList zones = useZones(kScreenA);
        QCOMPARE(zones.size(), 2);
        subscribe(Target::Placement, Event::WindowsChanged);
        pushWindow(QStringLiteral("Text"), QRect(100, 100, 800, 600));
        QTRY_COMPARE(m_events.size(), 1);
        const QJsonObject opened = m_events.at(0).second;
        QCOMPARE(opened.value(QLatin1StringView("revision")).toInt(), 1);
        QVERIFY(opened.value(QLatin1StringView("removed")).toArray().isEmpty());
        const WindowInfo free{.windowId = kWindow,
                              .appId = kApp,
                              .desktopFile = kApp,
                              .title = QStringLiteral("Text"),
                              .screen = kScreenA,
                              .desktop = 1,
                              .desktops = {},
                              .state = QString(WindowState::Free),
                              .zones = {},
                              .geometry = QRect(100, 100, 800, 600),
                              .floating = false,
                              .urgent = false};
        QCOMPARE(changedWindows(0), QList<WindowInfo>{free});
        QCOMPARE(windows(), QList<WindowInfo>{free});
        QCOMPARE(currentStatus()->revision, 1);

        // Another desktop, another title.
        pushWindow(QStringLiteral("Text"), QRect(100, 100, 800, 600), 2);
        QTRY_COMPARE(m_events.size(), 2);
        QCOMPARE(changedWindows(1).value(0).desktop, 2);
        pushWindow(QStringLiteral("Other"), QRect(100, 100, 800, 600), 1);
        QTRY_COMPARE(m_events.size(), 3);
        QCOMPARE(changedWindows(2).value(0).title, QStringLiteral("Other"));

        // The frame alone tells nothing, except for another screen.
        m_runtime->windowTracker()->setFrameGeometry(kWindow, 200, 100, 800, 600);
        QCOMPARE(windows().value(0).geometry, QRect(200, 100, 800, 600));
        useZones(kScreenB);
        m_runtime->windowTracker()->setFrameGeometry(kWindow, 2700, 100, 800, 600);
        QTRY_COMPARE(m_events.size(), 4);
        QCOMPARE(changedWindows(3).value(0).screen, kScreenB);
        m_runtime->windowTracker()->setFrameGeometry(kWindow, 100, 100, 800, 600);
        QTRY_COMPARE(m_events.size(), 5);

        m_runtime->snapService()->windowSnapped(kWindow, zones.at(1), kScreenA);
        QTRY_COMPARE(m_events.size(), 6);
        QCOMPARE(changedWindows(5).value(0).state, QString(WindowState::Snapped));
        QCOMPARE(changedWindows(5).value(0).zones, QStringList{zones.at(1)});
        const auto zoneList =
            listFromJson<ZoneInfo>(call(Target::Placement, QStringLiteral("zones"), {kScreenA}).result.toArray());
        QCOMPARE(zoneList.size(), 2);
        QCOMPARE(zoneList.at(0).id, zones.at(0));
        QCOMPARE(zoneList.at(0).number, 1);
        QVERIFY(zoneList.at(0).windows.isEmpty());
        QCOMPARE(zoneList.at(1).windows, QStringList{kWindow});
        QVERIFY(zoneList.at(1).geometry.left() >= 1280 && zoneList.at(1).geometry.right() < 2560);

        m_runtime->windowTracker()->setWindowFloatingForScreen(kWindow, kScreenA, true);
        QTRY_COMPARE(windows().value(0).state, QString(WindowState::Floating));
        QVERIFY(windows().value(0).floating);

        const int before = m_events.size();
        m_runtime->windowTracker()->windowClosed(kWindow, kScreenA);
        QTRY_COMPARE(m_events.size(), before + 1);
        QCOMPARE(m_events.constLast().second.value(QLatin1StringView("removed")).toArray(), QJsonArray{kWindow});
        QVERIFY(changedWindows(before).isEmpty());
        QCOMPARE(currentStatus()->revision, before + 1);
        QVERIFY(windows().isEmpty());
    }

    // A window on every desktop, and one on two of them.
    void windowsOfMoreThanOneDesktop()
    {
        useZones(kScreenA);
        const QRect frame(100, 100, 800, 600);
        pushWindow(QStringLiteral("All"), frame, 0);
        QCOMPARE(windows().value(0).desktop, 0);
        QCOMPARE(windows({{QStringLiteral("desktop"), 3}}).size(), 1);
        pushWindow(QStringLiteral("Two"), frame, 2,
                   {{QString(PhosphorProtocol::Service::WindowMetadataKey::VirtualDesktops), QVariantList{2, 3}}});
        QCOMPARE(windows().value(0).desktops, QList<int>({2, 3}));
        QCOMPARE(windows({{QStringLiteral("desktop"), 3}}).size(), 1);
        QVERIFY(windows({{QStringLiteral("desktop"), 1}}).isEmpty());
        // The screens show the desktop 1.
        QVERIFY(windows({{QStringLiteral("desktop"), 0}}).isEmpty());
        QVERIFY(windows({{QStringLiteral("desktop"), 0}, {QStringLiteral("screen"), kScreenA}}).isEmpty());
        QCOMPARE(windows({{QStringLiteral("screen"), QString()}}).size(), 1);
        QVERIFY(windows({{QStringLiteral("screen"), kScreenB}}).isEmpty());
        m_desktops->setCurrentDesktop(QStringLiteral("desktop-3"));
        QTRY_COMPARE(windows({{QStringLiteral("desktop"), 0}}).size(), 1);
    }

    // The engine places the window, so the desktops do not change its state.
    void metadataOfAPlacedWindow_data()
    {
        QTest::addColumn<bool>("floating");
        QTest::newRow("in a zone") << false;
        QTest::newRow("floating") << true;
    }

    void metadataOfAPlacedWindow()
    {
        QFETCH(bool, floating);
        const QStringList zones = useZones(kScreenA);
        const QRect frame(100, 100, 800, 600);
        pushWindow(QStringLiteral("Text"), frame);
        m_runtime->snapService()->windowSnapped(kWindow, zones.at(1), kScreenA);
        if (floating) {
            m_runtime->windowTracker()->setWindowFloatingForScreen(kWindow, kScreenA, true);
        }
        QCOMPARE(windows().value(0).state, QString(floating ? WindowState::Floating : WindowState::Snapped));
        subscribe(Target::Placement, Event::WindowsChanged);
        const QString desktops(PhosphorProtocol::Service::WindowMetadataKey::VirtualDesktops);
        pushWindow(QStringLiteral("Text"), frame, 1, {{desktops, QVariantList{1, 2}}});
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(changedWindows(0).value(0).desktops, QList<int>({1, 2}));
        pushWindow(QStringLiteral("Text"), frame, 0);
        QTRY_COMPARE(m_events.size(), 2);
        QCOMPARE(changedWindows(1).value(0).desktop, 0);
        pushWindow(QStringLiteral("Text"), frame, 0, {}, QStringLiteral("org.example.other"));
        QTRY_COMPARE(m_events.size(), 3);
        QCOMPARE(changedWindows(2).value(0).desktopFile, QStringLiteral("org.example.other"));
        // The same again, and only the frame.
        pushWindow(QStringLiteral("Text"), QRect(200, 100, 800, 600), 0, {}, QStringLiteral("org.example.other"));
        QTest::qWait(20);
        QCOMPARE(m_events.size(), 3);
    }

    // A rule makes a desktop tile that no screen shows.
    void ruleForAnotherDesktop()
    {
        useZones(kScreenA);
        pushWindow(QStringLiteral("Text"), QRect(100, 100, 800, 600), 2);
        QCOMPARE(windows().size(), 1);
        subscribe(Target::Placement, Event::WindowsChanged);
        const PhosphorRules::Rule rule = PhosphorEngineRules::ContextRuleBridge::makeAssignmentRule(
            QStringLiteral("Tile"), kScreenA, 2, QString(), QStringLiteral("autotile"), QString(),
            QStringLiteral("bsp"), 1000, QString());
        saveRuleOutside(rule);
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).second.value(QLatin1StringView("removed")).toArray(), QJsonArray{kWindow});
        QVERIFY(windows().isEmpty());
    }

    // The monitor turns, and a desktop that no screen shows tiles then.
    void shapeForAnotherDesktop()
    {
        useZones(kScreenA);
        saveRuleForAPortrait(kScreenA);
        pushWindow(QStringLiteral("Text"), QRect(100, 100, 800, 600), 2);
        QCOMPARE(windows().size(), 1);
        subscribe(Target::Placement, Event::WindowsChanged);
        m_screens->resizeScreen(QStringLiteral("DP-1"), QRect(0, 0, 1440, 2560));
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).second.value(QLatin1StringView("removed")).toArray(), QJsonArray{kWindow});
        QVERIFY(windows().isEmpty());
    }

    void wrongFilter_data()
    {
        QTest::addColumn<QJsonObject>("filter");
        QTest::addColumn<QString>("path");
        const QString screen = QStringLiteral("screen");
        const QString desktop = QStringLiteral("desktop");
        QTest::newRow("no screen") << QJsonObject{{screen, QStringLiteral("none")}} << screen;
        QTest::newRow("number as screen") << QJsonObject{{screen, 1}} << screen;
        QTest::newRow("text as desktop") << QJsonObject{{desktop, QStringLiteral("1")}} << desktop;
        QTest::newRow("negative desktop") << QJsonObject{{desktop, -1}} << desktop;
        QTest::newRow("no member") << QJsonObject{{QStringLiteral("app"), 1}} << QStringLiteral("app");
    }

    void wrongFilter()
    {
        QFETCH(QJsonObject, filter);
        QFETCH(QString, path);
        const IpcReply reply = call(Target::Placement, QStringLiteral("windows"), {filter});
        QCOMPARE(reply.errorCode, QStringLiteral("INVALID_ARG"));
        QCOMPARE(reply.errorDetail,
                 QJsonObject({{QStringLiteral("argument"), QStringLiteral("filter")}, {QStringLiteral("path"), path}}));
    }

    void oneWindow()
    {
        useZones(kScreenA);
        const auto get = [this](const QString& id) {
            return call(Target::Placement, QStringLiteral("window"), {id});
        };
        QCOMPARE(get(QStringLiteral("active")).errorCode, QStringLiteral("NO_WINDOW"));
        QCOMPARE(get(QString()).errorCode, QStringLiteral("NO_WINDOW"));
        pushWindow(QStringLiteral("Text"), QRect(100, 100, 800, 600));
        QCOMPARE(get(kWindow).result.toObject(), windows().value(0).toJson());
        QCOMPARE(get(QStringLiteral("active")).errorCode, QStringLiteral("NO_WINDOW"));

        subscribe(Target::Placement, Event::FocusChanged);
        m_runtime->windowTracker()->windowActivated(kWindow, kScreenA);
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).second,
                 QJsonObject({{QStringLiteral("screen"), kScreenA}, {QStringLiteral("windowId"), kWindow}}));
        QCOMPARE(get(QStringLiteral("active")).result.toObject(), windows().value(0).toJson());
        m_runtime->windowTracker()->windowActivated(kWindow, kScreenA);
        windows();
        QCOMPARE(m_events.size(), 1);
        for (const QString& function : {QStringLiteral("zones"), QStringLiteral("tiles")}) {
            QCOMPARE(call(Target::Placement, function, {QStringLiteral("none")}).errorCode,
                     QStringLiteral("NO_SCREEN"));
        }
    }

    // No event and no answer has a title while the session is locked.
    void titlesOfALockedSession()
    {
        useZones(kScreenA);
        const QRect frame(100, 100, 800, 600);
        pushWindow(QStringLiteral("Secret one"), frame);
        subscribe(Target::Placement, Event::WindowsChanged);
        m_host->setSessionLocked(true);
        QCOMPARE(windows().value(0).title, QString());
        QCOMPARE(windows().value(0).appId, kApp);
        const IpcReply one = call(Target::Placement, QStringLiteral("window"), {kWindow});
        QVERIFY(one.result.toObject().value(QLatin1StringView("title")).toString().isEmpty());
        // A new title tells nothing, and another change comes without it.
        pushWindow(QStringLiteral("Secret two"), frame);
        windows();
        windows();
        QVERIFY(m_events.isEmpty());
        pushWindow(QStringLiteral("Secret two"), frame, 2);
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(changedWindows(0).value(0).desktop, 2);
        QCOMPARE(changedWindows(0).value(0).title, QString());

        m_host->setSessionLocked(false);
        QTRY_COMPARE(m_events.size(), 2);
        QCOMPARE(changedWindows(1).value(0).title, QStringLiteral("Secret two"));
        QCOMPARE(windows().value(0).title, QStringLiteral("Secret two"));
    }

    void tilesOfAScreen()
    {
        useMode(kScreenA, PhosphorZones::AssignmentEntry::Autotile);
        QTRY_VERIFY(currentStatus()->managedScreens.contains(kScreenA));
        subscribe(Target::Placement, Event::TilesChanged);
        pushWindow(QStringLiteral("Text"), QRect(100, 100, 800, 600));
        m_runtime->tilingService()->windowOpened(kWindow, kScreenA, 0, 0);
        const auto tiles = [this] {
            return listFromJson<TileInfo>(
                call(Target::Placement, QStringLiteral("tiles"), {kScreenA}).result.toArray());
        };
        QTRY_COMPARE(tiles().size(), 1);
        QCOMPARE(tiles().at(0).windowId, kWindow);
        QVERIFY(tiles().at(0).geometry.width() > 1280);
        QVERIFY(!tiles().at(0).floating);
        QTRY_VERIFY(!m_events.isEmpty());
        QCOMPARE(m_events.at(0).second, QJsonObject({{QStringLiteral("screen"), kScreenA}}));
        QCOMPARE(windows().value(0).state, QString(WindowState::Tiled));
        QVERIFY(call(Target::Placement, QStringLiteral("zones"), {kScreenA}).result.toArray().isEmpty());

        // The screen stops to tile.
        QCoreApplication::processEvents();
        m_events.clear();
        useZones(kScreenA);
        QTRY_VERIFY(!m_events.isEmpty());
        QVERIFY(tiles().isEmpty());
        QTRY_COMPARE(windows().value(0).state, QString(WindowState::Free));
    }

    void shortcuts()
    {
        const ShortcutInfo close{.id = QStringLiteral("close"),
                                 .group = QStringLiteral("Windows"),
                                 .label = QStringLiteral("Close"),
                                 .description = QStringLiteral("Closes it"),
                                 .templateDescription = QStringLiteral("Closes the column"),
                                 .mode = QString(Mode::Tiling),
                                 .sequences = {QStringLiteral("Meta+Q"), QStringLiteral("Alt+F4")}};
        m_runtime->controlService()->setShortcutCatalogProvider([close] {
            return QVariantList{QVariantMap{{QStringLiteral("id"), close.id},
                                            {QStringLiteral("category"), close.group},
                                            {QStringLiteral("label"), close.label},
                                            {QStringLiteral("description"), close.description},
                                            {QStringLiteral("templatesDescription"), close.templateDescription},
                                            {QStringLiteral("mode"), QStringLiteral("autotile")},
                                            {QStringLiteral("triggers"), close.sequences}}};
        });
        subscribe(Target::Placement, Event::ShortcutsChanged);
        Q_EMIT m_runtime->controlService()->shortcutsChanged();
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(listFromJson<ShortcutInfo>(call(Target::Placement, QStringLiteral("shortcuts")).result.toArray()),
                 QList<ShortcutInfo>{close});
    }

    void strip()
    {
        const auto get = [this](const QString& screen) {
            return call(Target::Strip, QStringLiteral("get"), {screen});
        };
        useZones(kScreenA);
        QCOMPARE(get(QStringLiteral("none")).errorCode, QStringLiteral("NO_SCREEN"));
        QCOMPARE(get(kScreenA).errorCode, QStringLiteral("WRONG_MODE"));
        subscribe(Target::Strip, Event::Changed);
        useMode(kScreenA, PhosphorZones::AssignmentEntry::Scrolling);
        QTRY_VERIFY(!m_events.isEmpty());
        QCOMPARE(m_events.at(0).second, QJsonObject({{QStringLiteral("screen"), kScreenA}}));

        pushWindow(QStringLiteral("Text"), QRect(100, 100, 800, 600));
        m_events.clear();
        m_runtime->tilingService()->windowOpened(kWindow, kScreenA, 0, 0);
        QTRY_VERIFY(!m_events.isEmpty());
        const QJsonObject strip = get(kScreenA).result.toObject();
        const QJsonArray columns =
            strip.value(QLatin1StringView("model")).toObject().value(QLatin1StringView("columns")).toArray();
        QCOMPARE(columns.size(), 1);
        QCOMPARE(strip.value(QLatin1StringView("visible")).toArray().size(), 1);
        QVERIFY(strip.value(QLatin1StringView("blueprint")).toObject().contains(QLatin1StringView("total")));
        QVERIFY(strip.value(QLatin1StringView("presets")).toObject().contains(QLatin1StringView("columnWidths")));
        QVERIFY(strip.value(QLatin1StringView("groups")).isArray());

        QCoreApplication::processEvents();
        m_events.clear();
        m_runtime->settings()->setScrollingPresetColumnWidths(QStringLiteral("0.2,0.4,0.8"));
        QTRY_VERIFY(!m_events.isEmpty());
        const auto widths = [&get] {
            return get(kScreenA)
                .result.toObject()
                .value(QLatin1StringView("presets"))
                .toObject()
                .value(QLatin1StringView("columnWidths"))
                .toArray();
        };
        QCOMPARE(widths(), QJsonArray({0.2, 0.4, 0.8}));

        // Another desktop has a strip of its own.
        QCoreApplication::processEvents();
        m_events.clear();
        m_runtime->windowTracker()->screenDesktopChanged(kScreenA, 2);
        QTRY_VERIFY(!m_events.isEmpty());
        QCOMPARE(m_events.at(0).second, QJsonObject({{QStringLiteral("screen"), kScreenA}}));
        QVERIFY(get(kScreenA)
                    .result.toObject()
                    .value(QLatin1StringView("model"))
                    .toObject()
                    .value(QLatin1StringView("columns"))
                    .toArray()
                    .isEmpty());
        m_runtime->windowTracker()->screenDesktopChanged(kScreenA, 1);

        // The template of the screen has its own.
        PhosphorZones::AssignmentEntry entry;
        entry.mode = PhosphorZones::AssignmentEntry::Scrolling;
        entry.scrollingTemplateLayout = addTemplate(0, {0.3, 0.6});
        QVERIFY(!entry.scrollingTemplateLayout.isEmpty());
        QCoreApplication::processEvents();
        m_events.clear();
        m_runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 0, QString(), entry);
        QTRY_VERIFY(!m_events.isEmpty());
        QCOMPARE(widths(), QJsonArray({0.3, 0.6}));

        // A rule of another process has another one.
        const QString ruleTemplate = addTemplate(0, {0.25, 0.5});
        QCoreApplication::processEvents();
        m_events.clear();
        const PhosphorRules::Rule columnsRule = PhosphorEngineRules::ContextRuleBridge::makeAssignmentRule(
            QStringLiteral("Columns"), kScreenA, 1, QString(), QStringLiteral("scrolling"), QString(), QString(), 1000,
            ruleTemplate);
        saveRuleOutside(columnsRule);
        QTRY_VERIFY(!m_events.isEmpty());
        QCOMPARE(widths(), QJsonArray({0.25, 0.5}));
        QVERIFY(m_runtime->ruleService()->removeRule(columnsRule.id.toString()));
        QTRY_COMPARE(widths(), QJsonArray({0.3, 0.6}));

        m_host->setSessionLocked(true);
        QVERIFY(!get(kScreenA).isError());
        m_host->setSessionLocked(false);
        QCoreApplication::processEvents();
        m_events.clear();
        useZones(kScreenA);
        QTRY_VERIFY(!m_events.isEmpty());
        QCOMPARE(get(kScreenA).errorCode, QStringLiteral("WRONG_MODE"));
    }

    // Another template with the same presets and one more column.
    void stripOfAnotherTemplate()
    {
        const auto assign = [this](int columns) {
            PhosphorZones::AssignmentEntry entry;
            entry.mode = PhosphorZones::AssignmentEntry::Scrolling;
            entry.scrollingTemplateLayout = addTemplate(columns, {0.3, 0.6});
            m_runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 0, QString(), entry);
        };
        const auto total = [this] {
            return call(Target::Strip, QStringLiteral("get"), {kScreenA})
                .result.toObject()
                .value(QLatin1StringView("blueprint"))
                .toObject()
                .value(QLatin1StringView("total"))
                .toInt();
        };
        useMode(kScreenA, PhosphorZones::AssignmentEntry::Scrolling);
        assign(2);
        QTRY_COMPARE(total(), 2);
        QTest::qWait(50);
        subscribe(Target::Strip, Event::Changed);
        assign(3);
        QTRY_VERIFY(!m_events.isEmpty());
        QCOMPARE(m_events.at(0).second, QJsonObject({{QStringLiteral("screen"), kScreenA}}));
        QCOMPARE(total(), 3);
    }

    // The monitor turns, and a rule gives it another template then.
    void stripForAnotherShape()
    {
        useMode(kScreenA, PhosphorZones::AssignmentEntry::Scrolling);
        PhosphorRules::Rule rule = PhosphorEngineRules::ContextRuleBridge::makeAssignmentRule(
            QStringLiteral("Portrait"), kScreenA, 1, QString(), QStringLiteral("scrolling"), QString(), QString(), 1000,
            addTemplate(1, {0.25, 0.5}));
        rule.match = PhosphorRules::MatchExpression::makeAll(
            {rule.match,
             PhosphorRules::MatchExpression::makeLeaf(PhosphorRules::Field::ScreenOrientation,
                                                      PhosphorRules::Operator::Equals, QStringLiteral("portrait"))});
        saveRuleOutside(rule);
        const auto widths = [this] {
            return call(Target::Strip, QStringLiteral("get"), {kScreenA})
                .result.toObject()
                .value(QLatin1StringView("presets"))
                .toObject()
                .value(QLatin1StringView("columnWidths"))
                .toArray();
        };
        QTest::qWait(50);
        QVERIFY(widths() != QJsonArray({0.25, 0.5}));
        subscribe(Target::Strip, Event::Changed);
        m_screens->resizeScreen(QStringLiteral("DP-1"), QRect(0, 0, 1440, 2560));
        QTRY_VERIFY(!m_events.isEmpty());
        QCOMPARE(widths(), QJsonArray({0.25, 0.5}));
    }

    // A strip that scrolls changes at each step. The other strips are not read then.
    void stepReadsOneStrip()
    {
        useMode(kScreenA, PhosphorZones::AssignmentEntry::Scrolling);
        useMode(kScreenB, PhosphorZones::AssignmentEntry::Scrolling);
        QTRY_COMPARE(currentStatus()->scrollingScreens.size(), 2);
        QTest::qWait(50);
        subscribe(Target::Strip, Event::Changed);
        QTest::qWait(50);
        m_events.clear();
        ReadCounter reads;
        Q_EMIT m_runtime->scrollingService()->stripChanged(kScreenA);
        QTRY_COMPARE(m_events.size(), 1);
        QTest::qWait(20);
        QCOMPARE(reads.parts(), QStringList{QStringLiteral("strip")});
        // The answer is the strip that the query read.
        QVERIFY(!call(Target::Strip, QStringLiteral("get"), {kScreenB}).isError());
        QCOMPARE(reads.parts(), QStringList(2, QStringLiteral("strip")));
    }

    // The query of one strip does not take the event of another one.
    void queryKeepsTheOtherChange()
    {
        useMode(kScreenA, PhosphorZones::AssignmentEntry::Scrolling);
        useMode(kScreenB, PhosphorZones::AssignmentEntry::Scrolling);
        QTRY_COMPARE(currentStatus()->scrollingScreens.size(), 2);
        QTest::qWait(50);
        subscribe(Target::Strip, Event::Changed);
        QTest::qWait(50);
        m_events.clear();
        ReadCounter reads;
        // The strip changes directly before the function runs.
        bool isChanged = false;
        m_router->setAccessCheck([this, &isChanged](const IpcCallInfo& info) {
            if (!std::exchange(isChanged, true)) {
                Q_EMIT m_runtime->scrollingService()->stripChanged(kScreenA);
            }
            return m_host->checkAccess(info);
        });
        QVERIFY(!call(Target::Strip, QStringLiteral("get"), {kScreenB}).isError());
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).second, QJsonObject({{QStringLiteral("screen"), kScreenA}}));
        QCOMPARE(reads.parts(), QStringList(2, QStringLiteral("strip")));
        m_router->setAccessCheck({});
    }

    // A new subscriber gets the change that came before it, without a query.
    void stripThatChangedBeforeTheSubscription()
    {
        useMode(kScreenA, PhosphorZones::AssignmentEntry::Scrolling);
        QTest::qWait(50);
        readAll(Target::Strip);
        Q_EMIT m_runtime->scrollingService()->stripChanged(kScreenA);
        QTest::qWait(20);
        m_client->subscribe(QString(Target::Strip), QString(Event::Changed), {});
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).second, QJsonObject({{QStringLiteral("screen"), kScreenA}}));
    }

    // The engine gives no signal of the strip for this.
    void stripOfARemovedMonitor()
    {
        useMode(kScreenB, PhosphorZones::AssignmentEntry::Scrolling);
        QTest::qWait(50);
        subscribe(Target::Strip, Event::Changed);
        QTest::qWait(50);
        m_events.clear();
        m_screens->removeScreen(QStringLiteral("DP-2"));
        QTRY_VERIFY(!m_events.isEmpty());
        QCOMPARE(m_events.at(0).second, QJsonObject({{QStringLiteral("screen"), kScreenB}}));
    }

    // The next desktop gets the number of the removed one, so the strip has the
    // same screen and desktop as before, with other columns.
    void stripOfARemovedDesktop()
    {
        useMode(kScreenA, PhosphorZones::AssignmentEntry::Scrolling);
        m_runtime->windowTracker()->screenDesktopChanged(kScreenA, 3);
        QTest::qWait(50);
        pushWindow(QStringLiteral("Text"), QRect(100, 100, 800, 600), 3);
        m_runtime->tilingService()->windowOpened(kWindow, kScreenA, 0, 0);
        QTRY_COMPARE(columnCount(kScreenA), 1);
        m_runtime->windowTracker()->screenDesktopChanged(kScreenA, 2);
        QTRY_COMPARE(columnCount(kScreenA), 0);
        QTest::qWait(50);
        subscribe(Target::Strip, Event::Changed);
        QTest::qWait(50);
        m_events.clear();
        m_desktops->removeDesktopNow(QStringLiteral("desktop-2"));
        QTRY_VERIFY(!m_events.isEmpty());
        QCOMPARE(m_events.at(0).second, QJsonObject({{QStringLiteral("screen"), kScreenA}}));
        QCOMPARE(columnCount(kScreenA), 1);
    }

    // All windows are on every desktop, so the screen keeps its strip in a switch.
    // The template of the other desktop has other presets.
    void stripThatStaysInASwitch()
    {
        useMode(kScreenA, PhosphorZones::AssignmentEntry::Scrolling);
        const QList<QJsonArray> presets{QJsonArray{0.3, 0.6}, QJsonArray{0.25, 0.5}};
        for (int desktop = 1; desktop <= 2; ++desktop) {
            PhosphorZones::AssignmentEntry entry;
            entry.mode = PhosphorZones::AssignmentEntry::Scrolling;
            entry.scrollingTemplateLayout = addTemplate(0, presets.at(desktop - 1));
            m_runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, desktop, QString(), entry);
        }
        pushWindow(QStringLiteral("All"), QRect(100, 100, 800, 600), 0);
        m_runtime->windowTracker()->setWindowSticky(kWindow, true);
        m_runtime->tilingService()->windowOpened(kWindow, kScreenA, 0, 0);
        QTRY_COMPARE(columnCount(kScreenA), 1);
        const auto widths = [this] {
            return call(Target::Strip, QStringLiteral("get"), {kScreenA})
                .result.toObject()
                .value(QLatin1StringView("presets"))
                .toObject()
                .value(QLatin1StringView("columnWidths"))
                .toArray();
        };
        QTRY_COMPARE(widths(), presets.at(0));
        QTest::qWait(50);
        subscribe(Target::Strip, Event::Changed);
        QTest::qWait(50);
        m_events.clear();
        QSignalSpy contextChanged(m_runtime->scrollingService(),
                                  &PhosphorEngineRuntime::ScrollingService::stripContextChanged);
        m_runtime->windowTracker()->screenDesktopChanged(kScreenA, 2);
        QTRY_VERIFY(!m_events.isEmpty());
        QCOMPARE(contextChanged.size(), 0);
        QCOMPARE(m_events.at(0).second, QJsonObject({{QStringLiteral("screen"), kScreenA}}));
        QCOMPARE(widths(), presets.at(1));
        QCOMPARE(columnCount(kScreenA), 1);
    }

    // A rule can depend on the color scheme.
    void colorSchemeIsReadAgain()
    {
        useMode(kScreenA, PhosphorZones::AssignmentEntry::Scrolling);
        subscribe(Target::Placement, Event::WindowsChanged);
        subscribe(Target::Strip, Event::Changed);
        subscribe(Target::Assignments, Event::Changed);
        QTest::qWait(50);
        ReadCounter reads;
        Q_EMIT m_runtime->settings()->systemColorSchemeChanged();
        QTRY_VERIFY(reads.parts().contains(QStringLiteral("windows")));
        QTRY_VERIFY(reads.parts().contains(QStringLiteral("strip")));
        QTRY_VERIFY(reads.parts().contains(QStringLiteral("assignments")));
    }

    void layouts()
    {
        const auto list = [this](const QString& kind = {}) {
            return call(Target::Layouts, QStringLiteral("list"), {kind}).result.toArray();
        };
        const auto get = [this](const QString& id) {
            return call(Target::Layouts, QStringLiteral("get"), {id});
        };
        QCOMPARE(call(Target::Layouts, QStringLiteral("list"), {QStringLiteral("other")}).errorCode,
                 QStringLiteral("INVALID_ARG"));
        QCOMPARE(get(QStringLiteral("other")).errorCode, QStringLiteral("NO_LAYOUT"));
        QCOMPARE(get(QUuid::createUuid().toString()).errorCode, QStringLiteral("NO_LAYOUT"));
        const QString bsp = QStringLiteral("autotile:bsp");
        const QJsonArray algorithms = list(QStringLiteral("algorithm"));
        QVERIFY(std::any_of(algorithms.begin(), algorithms.end(), [&bsp](const QJsonValue& entry) {
            return entry.toObject().value(QLatin1StringView("id")).toString() == bsp;
        }));
        QCOMPARE(get(bsp).result.toObject().value(QLatin1StringView("kind")).toString(), QStringLiteral("algorithm"));
        QCOMPARE(get(bsp).result, get(bsp).result);

        subscribe(Target::Layouts, Event::Changed);
        useZones(kScreenA);
        const QString id = m_runtime->layoutManager()->layoutForScreen(kScreenA, 1, QString())->id().toString();
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).second,
                 QJsonObject({{QStringLiteral("revision"), 1},
                              {QStringLiteral("changed"), QJsonArray{id}},
                              {QStringLiteral("removed"), QJsonArray()}}));
        const QJsonArray zones = list(QStringLiteral("zones"));
        QCOMPARE(zones.size(), 1);
        const QJsonObject summary = zones.at(0).toObject();
        QCOMPARE(summary.value(QLatin1StringView("id")).toString(), id);
        QCOMPARE(summary.value(QLatin1StringView("name")).toString(), QStringLiteral("Halves"));
        QCOMPARE(summary.value(QLatin1StringView("zones")).toArray().size(), 2);
        QCOMPARE(summary.value(QLatin1StringView("hidden")), QJsonValue(false));
        QCOMPARE(list().size(), algorithms.size() + 1 + list(QStringLiteral("template")).size());
        const QJsonObject full = get(QUuid::fromString(id).toString(QUuid::WithoutBraces)).result.toObject();
        QCOMPARE(full.value(QLatin1StringView("kind")).toString(), QStringLiteral("zones"));
        QCOMPARE(full.value(QLatin1StringView("zones")).toArray().size(), 2);

        m_runtime->layoutService()->setLayoutHidden(id, true);
        QTRY_COMPARE(m_events.size(), 2);
        QCOMPARE(list(QStringLiteral("zones")).at(0).toObject().value(QLatin1StringView("hidden")), QJsonValue(true));

        const QString templateId = addTemplate();
        QVERIFY(!templateId.isEmpty());
        QTRY_COMPARE(m_events.size(), 3);
        QCOMPARE(m_events.at(2).second.value(QLatin1StringView("changed")).toArray(), QJsonArray{templateId});
        const QJsonObject stored = get(templateId).result.toObject();
        QCOMPARE(stored.value(QLatin1StringView("kind")).toString(), QStringLiteral("template"));
        QCOMPARE(stored.value(QLatin1StringView("columns")).toArray().size(), 1);

        m_runtime->layoutService()->deleteLayout(id);
        QTRY_COMPARE(m_events.size(), 4);
        QCOMPARE(m_events.at(3).second.value(QLatin1StringView("removed")).toArray(), QJsonArray{id});
        m_host->setSessionLocked(true);
        QVERIFY(!call(Target::Layouts, QStringLiteral("list")).isError());
        QVERIFY(!get(templateId).isError());
    }

    void assignments()
    {
        const auto list = [this] {
            return listFromJson<AssignmentInfo>(call(Target::Assignments, QStringLiteral("list")).result.toArray());
        };
        const auto resolve = [this](const QJsonArray& args) {
            return AssignmentInfo::fromJson(
                call(Target::Assignments, QStringLiteral("resolve"), args).result.toObject());
        };
        QVERIFY(list().isEmpty());
        QCOMPARE(resolve({kScreenA})->source, QStringLiteral("default"));
        QCOMPARE(resolve({kScreenA})->activity, QStringLiteral("work"));
        QCOMPARE(call(Target::Assignments, QStringLiteral("resolve"), {QStringLiteral("none")}).errorCode,
                 QStringLiteral("NO_SCREEN"));
        QCOMPARE(call(Target::Assignments, QStringLiteral("resolve"), {kScreenA, -1}).errorCode,
                 QStringLiteral("INVALID_ARG"));

        useZones(kScreenA);
        const QString id = m_runtime->layoutManager()->layoutForScreen(kScreenA, 1, QString())->id().toString();
        QCoreApplication::processEvents();
        subscribe(Target::Assignments, Event::Changed);
        PhosphorZones::AssignmentEntry entry;
        entry.mode = PhosphorZones::AssignmentEntry::Autotile;
        entry.tilingAlgorithm = QStringLiteral("bsp");
        m_runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 2, QString(), entry);
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).second.value(QLatin1StringView("screens")).toArray(), QJsonArray{kScreenA});
        const AssignmentInfo whole{.screen = kScreenA,
                                   .desktop = 0,
                                   .activity = {},
                                   .mode = QString(Mode::Snapping),
                                   .layout = id,
                                   .templateId = {},
                                   .source = QString(AssignmentSource::Saved)};
        const AssignmentInfo second{.screen = kScreenA,
                                    .desktop = 2,
                                    .activity = {},
                                    .mode = QString(Mode::Tiling),
                                    .layout = QStringLiteral("autotile:bsp"),
                                    .templateId = {},
                                    .source = QString(AssignmentSource::Saved)};
        QCOMPARE(list(), QList<AssignmentInfo>({whole, second}));
        QCOMPARE(resolve({kScreenA})->layout, id);
        QCOMPARE(resolve({kScreenA})->desktop, 1);
        QCOMPARE(resolve({kScreenA, 2})->layout, second.layout);
        QCOMPARE(resolve({kScreenA, 2, QStringLiteral("home")})->activity, QStringLiteral("home"));

        // A switch for the session only.
        m_runtime->layoutManager()->setSessionOnlyLayoutSwitchProvider([] {
            return true;
        });
        {
            const PhosphorZones::LayoutRegistry::LayoutSwitchScope scope(m_runtime->layoutManager());
            m_runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 1, QString(), entry);
        }
        QTRY_COMPARE(m_events.size(), 2);
        QCOMPARE(list().size(), 3);
        QCOMPARE(list().at(1).source, QStringLiteral("session"));
        QCOMPARE(resolve({kScreenA})->source, QStringLiteral("session"));
        QCOMPARE(resolve({kScreenA})->mode, QStringLiteral("tiling"));

        // Another desktop has another entry in effect.
        m_desktops->setCurrentDesktop(QStringLiteral("desktop-3"));
        QTRY_VERIFY(m_events.size() > 2);
        QCOMPARE(resolve({kScreenA})->layout, id);

        // The defaults, on a desktop that no screen shows.
        PhosphorZones::AssignmentEntry onlyMode;
        onlyMode.mode = PhosphorZones::AssignmentEntry::Autotile;
        m_runtime->layoutManager()->setAssignmentEntryDirect(kScreenB, 2, QString(), onlyMode);
        QTRY_COMPARE(resolve({kScreenB, 2})->mode, QString(Mode::Tiling));
        QCOMPARE(resolve({kScreenB, 2})->layout,
                 QStringLiteral("autotile:") + m_runtime->settings()->defaultAutotileAlgorithm());
        QCoreApplication::processEvents();
        m_events.clear();
        m_runtime->settings()->setDefaultAutotileAlgorithm(QStringLiteral("columns"));
        QTRY_VERIFY(!m_events.isEmpty());
        QCOMPARE(resolve({kScreenB, 2})->layout, QStringLiteral("autotile:columns"));
        m_runtime->settings()->setSuppressDefaultLayoutAssignment(true);
        QTRY_COMPARE(resolve({kScreenB, 2})->layout, QStringLiteral("none"));
        m_runtime->settings()->setSuppressDefaultLayoutAssignment(false);

        const QString templateId = addTemplate();
        onlyMode.mode = PhosphorZones::AssignmentEntry::Scrolling;
        m_runtime->layoutManager()->setAssignmentEntryDirect(kScreenB, 2, QString(), onlyMode);
        QTRY_COMPARE(resolve({kScreenB, 2})->mode, QString(Mode::Scrolling));
        QVERIFY(resolve({kScreenB, 2})->templateId != templateId);
        QCoreApplication::processEvents();
        m_events.clear();
        m_runtime->settings()->setDefaultScrollingTemplate(templateId);
        QTRY_VERIFY(!m_events.isEmpty());
        QCOMPARE(m_events.constLast().second.value(QLatin1StringView("screens")).toArray(), QJsonArray{kScreenB});
        QCOMPARE(resolve({kScreenB, 2})->templateId, templateId);
        m_host->setSessionLocked(true);
        QVERIFY(!call(Target::Assignments, QStringLiteral("list")).isError());
        QVERIFY(!call(Target::Assignments, QStringLiteral("slots")).isError());
    }

    // The monitor turns, and a desktop that no screen shows tiles then.
    void assignmentForAnotherShape()
    {
        useZones(kScreenA);
        saveRuleForAPortrait(kScreenA);
        const auto mode = [this] {
            return call(Target::Assignments, QStringLiteral("resolve"), {kScreenA, 2})
                .result.toObject()
                .value(QLatin1StringView("mode"))
                .toString();
        };
        QCOMPARE(mode(), QString(Mode::Snapping));
        subscribe(Target::Assignments, Event::Changed);
        m_screens->resizeScreen(QStringLiteral("DP-1"), QRect(0, 0, 1440, 2560));
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).second.value(QLatin1StringView("screens")).toArray(), QJsonArray{kScreenA});
        QCOMPARE(mode(), QString(Mode::Tiling));
    }

    // A rule gives a desktop with a tile another algorithm. The desktop is out of
    // view when its window closes.
    void assignmentForTheTilesOfAHiddenDesktop()
    {
        tileOnAHiddenDesktop();
        subscribe(Target::Assignments, Event::Changed);
        QTest::qWait(50);
        m_events.clear();
        {
            // The number of tiles stays, so the assignments are not read.
            ReadCounter reads;
            Q_EMIT m_runtime->tilingService()->tilingChanged(kScreenA);
            QTest::qWait(20);
            QCOMPARE(reads.parts(), QStringList{QStringLiteral("tile counts")});
        }
        m_runtime->tilingService()->windowClosed(kWindow);
        m_runtime->windowTracker()->windowClosed(kWindow, kScreenA);
        QTRY_VERIFY(!m_events.isEmpty());
        QCOMPARE(m_events.at(0).second.value(QLatin1StringView("screens")).toArray(), QJsonArray{kScreenA});
        QCOMPARE(layoutOf(kScreenA, 2), QStringLiteral("autotile:bsp"));
    }

    // The window stays open, so only the engine tells of the tile that it lost.
    void assignmentForAHiddenTileThatLeaves()
    {
        tileOnAHiddenDesktop();
        subscribe(Target::Assignments, Event::Changed);
        QTest::qWait(50);
        m_events.clear();
        m_runtime->autotileEngine()->handoffRelease(kWindow);
        QTRY_VERIFY(!m_events.isEmpty());
        QCOMPARE(m_events.at(0).second.value(QLatin1StringView("screens")).toArray(), QJsonArray{kScreenA});
        QCOMPARE(layoutOf(kScreenA, 2), QStringLiteral("autotile:bsp"));
    }

    void assignmentForAHiddenTileOnAnotherMonitor()
    {
        useMode(kScreenB, PhosphorZones::AssignmentEntry::Autotile);
        tileOnAHiddenDesktop();
        subscribe(Target::Assignments, Event::Changed);
        QTest::qWait(50);
        m_events.clear();
        m_runtime->windowTracker()->reportWindowScreenCrossing(kWindow, kScreenA, kScreenB);
        QTRY_COMPARE(layoutOf(kScreenA, 2), QStringLiteral("autotile:bsp"));
        QTRY_VERIFY(!m_events.isEmpty());
        QVERIFY(m_events.at(0).second.value(QLatin1StringView("screens")).toArray().contains(kScreenA));
    }

    // A subscriber gets the change that came before it, also one of the tiles.
    void assignmentThatChangedBeforeTheSubscription()
    {
        tileOnAHiddenDesktop();
        readAll(Target::Assignments);
        QTest::qWait(50);
        {
            // Nobody waits, so not even the tiles are counted.
            ReadCounter reads;
            Q_EMIT m_runtime->tilingService()->tilingChanged(kScreenA);
            QTest::qWait(20);
            QCOMPARE(reads.parts(), QStringList());
        }
        m_runtime->tilingService()->windowClosed(kWindow);
        m_runtime->windowTracker()->windowClosed(kWindow, kScreenA);
        QTest::qWait(50);
        QCOMPARE(m_events.size(), 0);
        m_client->subscribe(QString(Target::Assignments), QString(Event::Changed), {});
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).second.value(QLatin1StringView("screens")).toArray(), QJsonArray{kScreenA});
    }

    // A client that waits for one event leaves the change of the other event.
    void assignmentsAndNumberKeysApart_data()
    {
        QTest::addColumn<QString>("first");
        QTest::addColumn<QString>("query");
        QTest::addColumn<QString>("second");
        QTest::newRow("keys first") << QString(Event::SlotsChanged) << QStringLiteral("slots")
                                    << QString(Event::Changed);
        QTest::newRow("assignments first")
            << QString(Event::Changed) << QStringLiteral("list") << QString(Event::SlotsChanged);
    }

    void assignmentsAndNumberKeysApart()
    {
        QFETCH(QString, first);
        QFETCH(QString, query);
        QFETCH(QString, second);
        useZones(kScreenA);
        const QString id = m_runtime->layoutManager()->layoutForScreen(kScreenA, 1, QString())->id().toString();
        QTest::qWait(50);
        readAll(Target::Assignments);
        QTest::qWait(50);
        m_client->subscribe(QString(Target::Assignments), first, {});
        QTRY_VERIFY(m_router->hasSubscribers(QString(Target::Assignments), first));
        useMode(kScreenA, PhosphorZones::AssignmentEntry::Autotile);
        m_runtime->layoutService()->setQuickLayoutSlot(0, 3, id);
        const auto names = [this] {
            QSet<QString> result;
            for (const auto& event : std::as_const(m_events)) {
                result.insert(event.first);
            }
            return result;
        };
        QTRY_VERIFY(!m_events.isEmpty());
        QTest::qWait(50);
        QCOMPARE(names(), QSet<QString>{QStringLiteral("assignments.") + first});
        QVERIFY(!call(Target::Assignments, query).isError());
        m_events.clear();
        m_client->subscribe(QString(Target::Assignments), second, {});
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(names(), QSet<QString>{QStringLiteral("assignments.") + second});
    }

    void numberKeys()
    {
        useZones(kScreenA);
        const QString id = m_runtime->layoutManager()->layoutForScreen(kScreenA, 1, QString())->id().toString();
        subscribe(Target::Assignments, Event::SlotsChanged);
        m_runtime->layoutService()->setQuickLayoutSlot(0, 3, id);
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).second, QJsonObject({{QStringLiteral("revision"), 1}}));
        const QJsonObject keys = call(Target::Assignments, QStringLiteral("slots")).result.toObject();
        QCOMPARE(keys.keys(),
                 QStringList({QStringLiteral("scrolling"), QStringLiteral("snapping"), QStringLiteral("tiling")}));
        QCOMPARE(keys.value(QLatin1StringView("snapping")).toObject(), QJsonObject({{QStringLiteral("3"), id}}));
        const QString templateId = addTemplate();
        m_runtime->layoutService()->setQuickLayoutSlot(1, 4, QStringLiteral("autotile:bsp"));
        m_runtime->layoutService()->setQuickLayoutSlot(2, 5, templateId);
        QCOMPARE(
            call(Target::Assignments, QStringLiteral("slots")).result.toObject(),
            QJsonObject({{QStringLiteral("snapping"), QJsonObject{{QStringLiteral("3"), id}}},
                         {QStringLiteral("tiling"), QJsonObject{{QStringLiteral("4"), QStringLiteral("autotile:bsp")}}},
                         {QStringLiteral("scrolling"), QJsonObject{{QStringLiteral("5"), templateId}}}}));
    }

    void rules()
    {
        const auto status = [this] {
            return call(Target::Rules, QStringLiteral("status")).result.toObject();
        };
        QVERIFY(m_runtime->ruleService()->setAllRules(QStringLiteral("{\"rules\":[]}")));
        QCOMPARE(status().value(QLatin1StringView("count")).toInt(), 0);
        QCOMPARE(status().value(QLatin1StringView("persisted")), QJsonValue(true));
        QCOMPARE(status().value(QLatin1StringView("windowRulesHeldOnRenumber")), QJsonValue(false));
        subscribe(Target::Rules, Event::Changed);
        const int before = status().value(QLatin1StringView("revision")).toInt();
        PhosphorRules::Rule rule;
        rule.id = QUuid::createUuid();
        rule.name = QStringLiteral("Float it");
        rule.enabled = true;
        rule.priority = 10;
        rule.match = PhosphorRules::MatchExpression::makeLeaf(PhosphorRules::Field::AppId,
                                                              PhosphorRules::Operator::Equals, kApp);
        PhosphorRules::RuleAction action;
        action.type = QString(PhosphorEngineRules::ActionType::Exclude);
        rule.actions = {action};
        QVERIFY(m_runtime->ruleService()->addRule(
            QString::fromUtf8(QJsonDocument(rule.toJson()).toJson(QJsonDocument::Compact))));
        QTRY_COMPARE(m_events.size(), 1);
        const QString id = rule.id.toString();
        QCOMPARE(m_events.at(0).second,
                 QJsonObject({{QStringLiteral("revision"), before + 1},
                              {QStringLiteral("changed"), QJsonArray{id}},
                              {QStringLiteral("removed"), QJsonArray()},
                              {QStringLiteral("persisted"), true}}));
        const auto get = [this](const QString& ruleId) {
            return call(Target::Rules, QStringLiteral("get"), {ruleId});
        };
        QCOMPARE(get(id).result.toObject(), rule.toJson());
        QCOMPARE(get(rule.id.toString(QUuid::WithoutBraces)).result.toObject(), rule.toJson());
        QCOMPARE(get(QStringLiteral("other")).errorCode, QStringLiteral("NO_RULE"));
        QCOMPARE(call(Target::Rules, QStringLiteral("list")).result.toArray(), QJsonArray{rule.toJson()});

        m_host->setSessionLocked(true);
        QCOMPARE(get(id).errorCode, QStringLiteral("SESSION_LOCKED"));
        QCOMPARE(call(Target::Rules, QStringLiteral("list")).errorCode, QStringLiteral("SESSION_LOCKED"));
        QCOMPARE(status().value(QLatin1StringView("count")).toInt(), 1);
        QVERIFY(m_runtime->ruleService()->removeRule(id));
        QTRY_COMPARE(m_events.size(), 2);
        QCOMPARE(m_events.at(1).second.value(QLatin1StringView("removed")).toArray(), QJsonArray{id});
    }

    // No rule changes, only the status.
    void renumberThatHoldsTheRules()
    {
        QVERIFY(m_runtime->ruleService()->setAllRules(QStringLiteral("{\"rules\":[]}")));
        subscribe(Target::Rules, Event::Changed);
        m_workspaceHost.isDynamic = true;
        m_desktops->removeDesktopNow(QStringLiteral("desktop-2"));
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).second.value(QLatin1StringView("changed")).toArray(), QJsonArray());
        const QJsonObject status = call(Target::Rules, QStringLiteral("status")).result.toObject();
        QCOMPARE(status.value(QLatin1StringView("windowRulesHeldOnRenumber")), QJsonValue(true));
    }

    void accessByClass()
    {
        const auto kind = [this](std::optional<PhosphorIpc::IpcLockClass> lockClass) {
            IpcCallInfo call;
            call.lockClass = lockClass;
            return m_host->checkAccess(call).kind;
        };
        using PhosphorIpc::IpcLockClass;
        QCOMPARE(kind(IpcLockClass::Refused), IpcAccess::Kind::Allow);
        QCOMPARE(kind(std::nullopt), IpcAccess::Kind::Allow);
        // A new host does not know the state.
        const PlacementIpcHost fresh(m_runtime.get(), {});
        QVERIFY(fresh.isSessionLocked());
        m_host->setSessionLocked(true);
        QCOMPARE(kind(IpcLockClass::Allowed), IpcAccess::Kind::Allow);
        QCOMPARE(kind(IpcLockClass::Reduced), IpcAccess::Kind::Reduce);
        QCOMPARE(kind(IpcLockClass::Refused), IpcAccess::Kind::Deny);
        QCOMPARE(kind(std::nullopt), IpcAccess::Kind::Deny);
        QVERIFY(m_host->hasTarget(QStringLiteral("screens")));
        QVERIFY(!m_host->hasTarget(QStringLiteral("other")));
    }

    void screens()
    {
        QList<ScreenInfo> list = listScreens();
        QCOMPARE(list.size(), 2);
        QCOMPARE(list.at(0).screen, kScreenA);
        QCOMPARE(list.at(0).output, QStringLiteral("DP-1"));
        QCOMPARE(list.at(0).name, QStringLiteral("DP-1"));
        QCOMPARE(list.at(0).geometry, QRect(0, 0, 2560, 1440));
        QCOMPARE(list.at(1).geometry, QRect(2560, 0, 1920, 1080));
        QVERIFY(list.at(0).primary && !list.at(1).primary);
        QVERIFY(list.at(0).parts.isEmpty());

        const auto get = [this](const QString& screen) {
            return ScreenInfo::fromJson(call(Target::Screens, QStringLiteral("get"), {screen}).result.toObject());
        };
        QCOMPARE(get(kScreenB), list.at(1));
        // Without a window, the primary one.
        QCOMPARE(get(QString()), list.at(0));
        m_runtime->windowTracker()->windowActivated(kWindow, kScreenB);
        QCOMPARE(get(QString()), list.at(1));
        const IpcReply none = call(Target::Screens, QStringLiteral("get"), {QStringLiteral("none")});
        QCOMPARE(none.errorCode, QStringLiteral("NO_SCREEN"));

        subscribe(Target::Screens, Event::Changed);
        m_screens->removeScreen(QStringLiteral("DP-2"));
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).second,
                 QJsonObject({{QStringLiteral("revision"), 1},
                              {QStringLiteral("changed"), QJsonArray()},
                              {QStringLiteral("removed"), QJsonArray{kScreenB}}}));
        QCOMPARE(listScreens().size(), 1);
        QCOMPARE(currentStatus()->screens, QStringList{kScreenA});
        // The focus was on the monitor that went away.
        QCOMPARE(get(QString())->screen, kScreenA);
    }

    void splitAMonitor()
    {
        subscribe(Target::Screens, Event::Changed);
        const IpcReply reply = setVirtual(kScreenA, halves());
        QVERIFY2(!reply.isError(), qPrintable(reply.errorMessage));
        // The event came before the answer.
        QCOMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).second.value(QLatin1StringView("changed")).toArray(), QJsonArray{kScreenA});
        const std::optional<ScreenInfo> monitor = ScreenInfo::fromJson(reply.result.toObject());
        QVERIFY(monitor);
        QCOMPARE(monitor->screen, kScreenA);
        QCOMPARE(monitor->parts.size(), 2);
        const ScreenPart left = monitor->parts.at(0);
        const ScreenPart right = monitor->parts.at(1);
        QCOMPARE(left.name, QStringLiteral("Left"));
        QCOMPARE(left.geometry, QRect(0, 0, 1280, 1440));
        QCOMPARE(right.geometry, QRect(1280, 0, 1280, 1440));
        QCOMPARE(right.region, QRectF(0.5, 0, 0.5, 1));
        QVERIFY(left.primary && !right.primary);
        QCOMPARE(currentStatus()->screens, QStringList({left.screen, right.screen, kScreenB}));
        QCOMPARE(listScreens().at(0), *monitor);

        const auto one =
            ScreenInfo::fromJson(call(Target::Screens, QStringLiteral("get"), {right.screen}).result.toObject());
        QVERIFY(one);
        QCOMPARE(one->screen, right.screen);
        QCOMPARE(one->geometry, right.geometry);
        QCOMPARE(one->monitor, kScreenA);
        QCOMPARE(one->index, 1);
        QCOMPARE(one->region, right.region);
        QVERIFY(one->parts.isEmpty());

        // It is in the file.
        QFile file(PhosphorEngineRuntime::ConfigDefaults::configFilePath());
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(file.readAll().contains("Right"));

        // The parts of an answer are good as an argument, and a reload gives the
        // same ones.
        QVERIFY(!setVirtual(kScreenA, reply.result.toObject().value(QLatin1StringView("parts")).toArray()).isError());
        m_runtime->settings()->load();
        QCOMPARE(listScreens().at(0), *monitor);
        QCOMPARE(m_events.size(), 1);

        QVERIFY(ScreenInfo::fromJson(setVirtual(kScreenA, {}).result.toObject())->parts.isEmpty());
        QVERIFY(m_runtime->settings()->virtualScreenConfigs().isEmpty());
        QCOMPARE(m_events.size(), 2);
        QCOMPARE(m_events.at(1).second.value(QLatin1StringView("revision")).toInt(), 2);
    }

    // A monitor that comes, and one that is split again.
    void screenEvents()
    {
        subscribe(Target::Screens, Event::Changed);
        const QString screen = QStringLiteral("Acme:DisplayC:3003");
        m_screens->addScreen({.name = QStringLiteral("DP-3"),
                              .identifier = screen,
                              .geometry = QRect(4480, 0, 1920, 1080),
                              .qscreen = nullptr});
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).second.value(QLatin1StringView("changed")).toArray(), QJsonArray{screen});
        QCOMPARE(listScreens().size(), 3);

        QVERIFY(!setVirtual(kScreenA, halves()).isError());
        QCOMPARE(m_events.size(), 2);
        subscribe(Target::Placement, Event::StatusChanged);
        // Only the regions change.
        const QJsonArray thirds{part(QStringLiteral("Left"), 0, 0.25), part(QStringLiteral("Right"), 0.25, 0.75)};
        QVERIFY(!setVirtual(kScreenA, thirds).isError());
        QCOMPARE(m_events.size(), 3);
        QCOMPARE(listScreens().at(0).parts.at(0).geometry, QRect(0, 0, 640, 1440));
        // The list of the status gets shorter.
        QVERIFY(!setVirtual(kScreenA, {}).isError());
        QTRY_COMPARE(m_events.size(), 5);
        QCOMPARE(m_events.at(4).first, QStringLiteral("placement.statusChanged"));
        QCOMPARE(m_events.at(4).second.value(QLatin1StringView("screens")).toArray(),
                 QJsonArray({kScreenA, kScreenB, screen}));
    }

    void partsWithoutAName()
    {
        const QJsonObject left{{QStringLiteral("region"), rectToJson(QRectF(0, 0, 0.5, 1))}};
        const QJsonObject right{{QStringLiteral("region"), rectToJson(QRectF(0.5, 0, 0.5, 1))}};
        const auto monitor = ScreenInfo::fromJson(setVirtual(kScreenA, {left, right}).result.toObject());
        QVERIFY(monitor);
        QCOMPARE(monitor->parts.size(), 2);
        QCOMPARE(monitor->parts.at(1).name, PhosphorEngineRuntime::ConfigDefaults::defaultVirtualScreenName(1));
    }

    // Without a window with the focus, it is the screen with the cursor, and
    // then the primary one.
    void screenWithoutAWindow()
    {
        QCOMPARE(m_runtime->focusedScreenId(), kScreenA);
        const auto monitor = ScreenInfo::fromJson(setVirtual(kScreenA, halves()).result.toObject());
        QVERIFY(monitor);
        QCOMPARE(m_runtime->focusedScreenId(), monitor->parts.at(0).screen);
        m_runtime->windowTracker()->cursorScreenChanged(kScreenB);
        QCOMPARE(m_runtime->focusedScreenId(), kScreenB);
    }

    // An empty screen is the one with the focus, and always one that exists.
    void screenWithTheFocus()
    {
        const auto focused = [this] {
            return ScreenInfo::fromJson(call(Target::Screens, QStringLiteral("get"), {QString()}).result.toObject())
                .value_or(ScreenInfo())
                .screen;
        };
        m_runtime->windowTracker()->windowActivated(kWindow, kScreenB);
        const auto monitor = ScreenInfo::fromJson(setVirtual(QString(), halves()).result.toObject());
        QVERIFY(monitor);
        QCOMPARE(monitor->screen, kScreenB);
        const QString right = monitor->parts.at(1).screen;
        m_runtime->windowTracker()->windowActivated(kWindow, right);
        QCOMPARE(focused(), right);
        QVERIFY(!setVirtual(QString(), {}).isError());
        QCOMPARE(focused(), kScreenB);
    }

    void wrongParts_data()
    {
        QTest::addColumn<QString>("screen");
        QTest::addColumn<QJsonArray>("parts");
        QTest::addColumn<QString>("code");
        QTest::addColumn<QJsonObject>("detail");
        const QString wrong = QStringLiteral("INVALID_ARG");
        const QJsonObject good = halves().at(0).toObject();
        const auto with = [&good](const QString& key, const QJsonValue& value) {
            QJsonObject object = good;
            object.insert(key, value);
            return QJsonArray{good, object};
        };
        const auto detail = [](const QString& path) {
            QJsonObject object{{QStringLiteral("argument"), QStringLiteral("parts")}, {QStringLiteral("index"), 1}};
            if (!path.isEmpty()) {
                object.insert(QStringLiteral("path"), path);
            }
            return object;
        };
        const QString index = QStringLiteral("index");
        const QString region = QStringLiteral("region");
        QTest::newRow("no monitor") << QStringLiteral("none") << halves() << QStringLiteral("NO_SCREEN")
                                    << QJsonObject();
        QTest::newRow("a part") << kScreenA + QStringLiteral("/vs:0") << halves() << wrong
                                << QJsonObject{{QStringLiteral("argument"), QStringLiteral("screen")}};
        QTest::newRow("no object") << kScreenA << QJsonArray{good, 5} << wrong << detail(QString());
        QTest::newRow("text as index") << kScreenA << with(index, QStringLiteral("1")) << wrong << detail(index);
        QTest::newRow("broken index") << kScreenA << with(index, 1.5) << wrong << detail(index);
        QTest::newRow("another position") << kScreenA << with(index, 0) << wrong << detail(index);
        QTest::newRow("number as name") << kScreenA << with(QStringLiteral("name"), 5) << wrong
                                        << detail(QStringLiteral("name"));
        QTest::newRow("negative index") << kScreenA << with(index, -1) << wrong << detail(index);
        QTest::newRow("no region") << kScreenA << with(region, {}) << wrong << detail(region);
        QTest::newRow("region too large")
            << kScreenA << with(region, rectToJson(QRectF(0.5, 0, 0.6, 1))) << wrong << detail(region);
        const QJsonObject all{{QStringLiteral("argument"), QStringLiteral("parts")}};
        QTest::newRow("one part") << kScreenA << QJsonArray{good} << wrong << all;
        QTest::newRow("overlap") << kScreenA << QJsonArray{good, good} << wrong << all;
    }

    void wrongParts()
    {
        QFETCH(QString, screen);
        QFETCH(QJsonArray, parts);
        QFETCH(QString, code);
        QFETCH(QJsonObject, detail);
        subscribe(Target::Screens, Event::Changed);
        const IpcReply reply = setVirtual(screen, parts);
        QCOMPARE(reply.errorCode, code);
        QVERIFY(!reply.errorMessage.isEmpty());
        QCOMPARE(reply.errorDetail, detail);
        QVERIFY(m_runtime->settings()->virtualScreenConfigs().isEmpty());
        listScreens();
        listScreens();
        QVERIFY(m_events.isEmpty());
    }

    // The old parts stay when the file cannot be written.
    void settingsThatCannotBeWritten()
    {
        QVERIFY(!setVirtual(kScreenA, halves()).isError());
        const QList<ScreenInfo> before = listScreens();
        const QString path = PhosphorEngineRuntime::ConfigDefaults::configFilePath();
        const QString saved = path + QStringLiteral(".saved");
        QVERIFY(QFile::rename(path, saved));
        // A file cannot replace a directory that has an entry.
        QVERIFY(QDir().mkpath(path + QStringLiteral("/entry")));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("save: failed to write")));
        const QSignalSpy changes(m_runtime->screenManager(), &PhosphorScreens::ScreenManager::virtualScreensChanged);
        subscribe(Target::Screens, Event::Changed);
        const IpcReply reply = setVirtual(kScreenA, {});
        QCOMPARE(reply.errorCode, QStringLiteral("WRITE_FAILED"));
        // The engine did not see the change, so it moved no window.
        QCOMPARE(changes.size(), 0);
        QCOMPARE(listScreens(), before);
        QCOMPARE(m_runtime->settings()->virtualScreenConfigs().size(), 1);
        QVERIFY(m_events.isEmpty());
        QVERIFY(QDir(path).removeRecursively());
        QVERIFY(QFile::rename(saved, path));
        // The next save does not write the refused change either.
        m_runtime->settings()->setScrollingEnabled(!m_runtime->settings()->scrollingEnabled());
        QVERIFY(m_runtime->settings()->save());
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(file.readAll().contains("Right"));
    }

    void desktops()
    {
        const auto list = [this] {
            return listFromJson<DesktopInfo>(call(Target::Desktops, QStringLiteral("list")).result.toArray());
        };
        const QList<DesktopInfo> before = list();
        QCOMPARE(before.size(), 3);
        QCOMPARE(before.at(0),
                 (DesktopInfo{.number = 1,
                              .id = QStringLiteral("desktop-1"),
                              .name = QStringLiteral("Desktop 1"),
                              .current = {kScreenA, kScreenB}}));
        QVERIFY(before.at(1).current.isEmpty());

        subscribe(Target::Desktops, Event::Changed);
        m_desktops->setCurrentDesktop(QStringLiteral("desktop-3"));
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).second, QJsonObject({{QStringLiteral("revision"), 1}}));
        QCOMPARE(list().at(2).current, QStringList({kScreenA, kScreenB}));
        m_desktops->removeDesktopNow(QStringLiteral("desktop-2"));
        QTRY_COMPARE(m_events.size(), 2);
        const QList<DesktopInfo> after = list();
        QCOMPARE(after.size(), 2);
        QCOMPARE(after.at(1).id, QStringLiteral("desktop-3"));
        QCOMPARE(after.at(1).number, 2);
        m_screens->removeScreen(QStringLiteral("DP-2"));
        QTRY_COMPARE(m_events.size(), 3);
        QCOMPARE(list().at(0).current.size() + list().at(1).current.size(), 1);
    }

    void activities()
    {
        const auto list = [this] {
            return ActivityList::fromJson(call(Target::Desktops, QStringLiteral("activities")).result.toObject());
        };
        const std::optional<ActivityList> before = list();
        QVERIFY(before);
        QVERIFY(before->available);
        QCOMPARE(before->current, QStringLiteral("work"));
        QCOMPARE(before->activities.size(), 2);
        QCOMPARE(before->activities.at(1).name, QStringLiteral("home"));

        subscribe(Target::Desktops, Event::ActivitiesChanged);
        m_activities->setCurrentActivityNow(QStringLiteral("home"));
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).second, QJsonObject({{QStringLiteral("current"), QStringLiteral("home")}}));
        QCOMPARE(list()->current, QStringLiteral("home"));

        // The next query finds a new name, and the event agrees with it.
        m_activities->renameActivity(QStringLiteral("home"), QStringLiteral("At home"));
        QCOMPARE(list()->activities.at(1).name, QStringLiteral("At home"));
        QTRY_COMPARE(m_events.size(), 2);
        list();
        QCOMPARE(m_events.size(), 2);
    }

    // A client that waits for one event leaves the change of the other event.
    void desktopsAndActivitiesApart()
    {
        readAll(Target::Desktops);
        m_client->subscribe(QString(Target::Desktops), QString(Event::ActivitiesChanged), {});
        QTRY_VERIFY(m_router->hasSubscribers(QString(Target::Desktops), QString(Event::ActivitiesChanged)));
        m_desktops->setCurrentDesktop(QStringLiteral("desktop-3"));
        QTest::qWait(20);
        QCOMPARE(m_events.size(), 0);
        QVERIFY(!call(Target::Desktops, QStringLiteral("activities")).isError());
        m_client->subscribe(QString(Target::Desktops), QString(Event::Changed), {});
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).first, QStringLiteral("desktops.changed"));
    }

    void activitiesThatChangeForAClientOfTheDesktops()
    {
        readAll(Target::Desktops);
        m_client->subscribe(QString(Target::Desktops), QString(Event::Changed), {});
        QTRY_VERIFY(m_router->hasSubscribers(QString(Target::Desktops), QString(Event::Changed)));
        m_activities->setCurrentActivityNow(QStringLiteral("home"));
        QTest::qWait(20);
        QCOMPARE(m_events.size(), 0);
        QVERIFY(!call(Target::Desktops, QStringLiteral("list")).isError());
        m_client->subscribe(QString(Target::Desktops), QString(Event::ActivitiesChanged), {});
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).first, QStringLiteral("desktops.activitiesChanged"));
    }

    void hostOfAnExternalBridge()
    {
        PlacementIpcHost host(m_runtime.get(), HostOptions{.mode = HostOptions::Mode::ExternalBridge});
        IpcRouter router;
        QVERIFY(host.registerOn(router));
        const QVariant answer = router.invoke(QString(Target::Placement), QStringLiteral("status"), {});
        const auto status = PlacementStatus::fromJson(answer.toJsonObject());
        QVERIFY(status);
        QVERIFY(!status->inProcess);
    }

    // The host goes while the engine runs on and a change waits for its event.
    void hostGoesFirst()
    {
        m_runtime->settings()->setScrollingEnabled(!m_runtime->settings()->scrollingEnabled());
        m_host.reset();
        QVERIFY(m_router->listTargets().isEmpty());
        QCoreApplication::processEvents();
        m_runtime->settings()->setScrollingEnabled(!m_runtime->settings()->scrollingEnabled());
        QCoreApplication::processEvents();
    }

    // An event goes to the clients of each router.
    void twoRouters()
    {
        IpcRouter second;
        QVERIFY(m_host->registerOn(second));
        QVERIFY(m_host->registerOn(second));
        const QString path = m_dir->filePath(QStringLiteral("b.sock"));
        QVERIFY(second.start(path));
        IpcClient client;
        QVERIFY(client.connectToServer(path));
        int events = 0;
        connect(&client, &IpcClient::eventReceived, &client, [&events] {
            ++events;
        });
        bool subscribed = false;
        client.subscribe(QString(Target::Placement), QString(Event::StatusChanged), [&subscribed](const IpcReply&) {
            subscribed = true;
        });
        QTRY_VERIFY(subscribed);
        subscribe(Target::Placement, Event::StatusChanged);
        m_host->setSessionLocked(true);
        QTRY_COMPARE(events, 1);
        QTRY_COMPARE(m_events.size(), 1);
        m_host->unregister();
        QVERIFY(second.listTargets().isEmpty());
        QVERIFY(m_router->listTargets().isEmpty());
        QVERIFY(m_host->registerOn(*m_router));
        QCOMPARE(m_router->listTargets().size(), 7);
    }

    // All of the targets or none.
    void nameOfAnotherTarget()
    {
        IpcRouter router;
        QObject other;
        QVERIFY(router.registerTarget(QString(Target::Desktops), &other));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("desktops")));
        QVERIFY(!m_host->registerOn(router));
        QCOMPARE(router.listTargets(), QStringList{QString(Target::Desktops)});
        QCOMPARE(router.target(QString(Target::Desktops)), &other);
    }

    void engineStops()
    {
        // A change waits for its event.
        m_runtime->settings()->setScrollingEnabled(!m_runtime->settings()->scrollingEnabled());
        m_runtime->stop();
        QVERIFY(m_router->listTargets().isEmpty());
        QVERIFY(!m_host->registerOn(*m_router));
        // The access check of the router still asks the host.
        QVERIFY(m_host->hasTarget(QString(Target::Screens)));
        m_host->setSessionLocked(false);
        QVERIFY(m_host->isSessionLocked());
        m_runtime.reset();
        QCoreApplication::processEvents();
    }

private:
    IpcReply call(const QString& target, const QString& function, const QJsonArray& args = {})
    {
        std::optional<IpcReply> answer;
        m_client->call(target, function, args, [&answer](const IpcReply& reply) {
            answer = reply;
        });
        if (!QTest::qWaitFor([&answer] {
                return answer.has_value();
            })) {
            // The callback must not write to it later.
            qFatal("no answer");
        }
        return *answer;
    }
    IpcReply call(QLatin1StringView target, const QString& function, const QJsonArray& args = {})
    {
        return call(QString(target), function, args);
    }
    IpcReply setVirtual(const QString& screen, const QJsonArray& parts)
    {
        return call(Target::Screens, QStringLiteral("setVirtual"), QJsonArray{screen, QJsonValue(parts)});
    }
    QList<ScreenInfo> listScreens()
    {
        return listFromJson<ScreenInfo>(call(Target::Screens, QStringLiteral("list")).result.toArray());
    }
    std::optional<PlacementStatus> currentStatus()
    {
        return PlacementStatus::fromJson(call(Target::Placement, QStringLiteral("status")).result.toObject());
    }
    QList<WindowInfo> windows(const QJsonObject& filter = {})
    {
        const QJsonArray args = filter.isEmpty() ? QJsonArray() : QJsonArray{filter};
        return listFromJson<WindowInfo>(call(Target::Placement, QStringLiteral("windows"), args).result.toArray());
    }
    qsizetype columnCount(const QString& screen)
    {
        return call(Target::Strip, QStringLiteral("get"), {screen})
            .result.toObject()
            .value(QLatin1StringView("model"))
            .toObject()
            .value(QLatin1StringView("columns"))
            .toArray()
            .size();
    }
    QList<WindowInfo> changedWindows(int event) const
    {
        return listFromJson<WindowInfo>(m_events.at(event).second.value(QLatin1StringView("changed")).toArray());
    }
    void pushWindow(const QString& title, const QRect& frame, int desktop = 1, QVariantMap extended = {},
                    const QString& desktopFile = {})
    {
        namespace Key = PhosphorProtocol::Service::WindowMetadataKey;
        extended.insert(QString(Key::Width), frame.width());
        extended.insert(QString(Key::Height), frame.height());
        extended.insert(QString(Key::PositionX), frame.x());
        extended.insert(QString(Key::PositionY), frame.y());
        m_runtime->windowTracker()->setWindowMetadata(
            QStringLiteral("1"), kApp, desktopFile.isEmpty() ? kApp : desktopFile, title, QString(), 100, desktop,
            QString(), static_cast<int>(PhosphorProtocol::WindowType::Normal), extended);
        m_runtime->windowTracker()->setFrameGeometry(kWindow, frame.x(), frame.y(), frame.width(), frame.height());
    }
    void useMode(const QString& screen, PhosphorZones::AssignmentEntry::Mode mode, const QString& layout = {})
    {
        m_runtime->settings()->setSnappingEnabled(true);
        m_runtime->settings()->setAutotileEnabled(true);
        m_runtime->settings()->setScrollingEnabled(true);
        PhosphorZones::AssignmentEntry entry;
        entry.mode = mode;
        entry.snappingLayout = layout;
        entry.tilingAlgorithm = QStringLiteral("bsp");
        m_runtime->layoutManager()->setAssignmentEntryDirect(screen, 0, QString(), entry);
        QCoreApplication::processEvents();
    }
    /// A template with @p columns columns. The result is the ID.
    QString addTemplate(int columns = 1, const QJsonArray& presetWidths = {0.5})
    {
        QJsonArray list;
        for (int i = 0; i < columns; ++i) {
            list.append(QJsonObject{{QStringLiteral("width"), 0.5}});
        }
        const QJsonObject columnTemplate{{QStringLiteral("name"), QStringLiteral("Columns")},
                                         {QStringLiteral("columns"), list},
                                         {QStringLiteral("presetColumnWidths"), presetWidths}};
        return m_runtime->layoutService()->saveScrollingTemplate(
            QString::fromUtf8(QJsonDocument(columnTemplate).toJson(QJsonDocument::Compact)));
    }
    /// Another process adds the rule to the file.
    void saveRuleOutside(const PhosphorRules::Rule& rule)
    {
        PhosphorRules::RuleStore other(PhosphorEngineRuntime::ConfigDefaults::rulesFilePath());
        other.load();
        QVERIFY(other.addRule(rule));
        m_runtime->ruleService()->reloadRules();
    }
    /// The desktop 2 of a monitor that stands upright tiles.
    void saveRuleForAPortrait(const QString& screen)
    {
        PhosphorRules::Rule rule = PhosphorEngineRules::ContextRuleBridge::makeAssignmentRule(
            QStringLiteral("Portrait"), screen, 2, QString(), QStringLiteral("autotile"), QString(),
            QStringLiteral("bsp"), 1000, QString());
        rule.match = PhosphorRules::MatchExpression::makeAll(
            {rule.match,
             PhosphorRules::MatchExpression::makeLeaf(PhosphorRules::Field::ScreenOrientation,
                                                      PhosphorRules::Operator::Equals, QStringLiteral("portrait"))});
        saveRuleOutside(rule);
        QCoreApplication::processEvents();
    }
    /// Two halves. The result has the IDs of the zones.
    QStringList useZones(const QString& screen)
    {
        PhosphorZones::LayoutRegistry* const registry = m_runtime->layoutManager();
        auto* const layout = new PhosphorZones::Layout(QStringLiteral("Halves"), registry);
        QStringList zones;
        for (int i = 0; i < 2; ++i) {
            auto* const zone = new PhosphorZones::Zone(layout);
            zone->setZoneNumber(i + 1);
            zone->setRelativeGeometry(QRectF(i * 0.5, 0, 0.5, 1));
            layout->addZone(zone);
            zones.append(zone->id().toString());
        }
        registry->addLayout(layout);
        useMode(screen, PhosphorZones::AssignmentEntry::Snapping, layout->id().toString());
        return zones;
    }
    void readAll(QLatin1StringView target)
    {
        if (target == Target::Placement) {
            for (const char* const name : {"status", "windows", "tiles"}) {
                call(target, QString::fromLatin1(name));
            }
        } else if (target == Target::Strip) {
            call(target, QStringLiteral("get"));
        } else {
            call(target, QStringLiteral("list"));
            if (target == Target::Desktops) {
                call(target, QStringLiteral("activities"));
            } else if (target == Target::Assignments) {
                call(target, QStringLiteral("slots"));
            }
        }
    }
    /// The layout in effect for the desktop.
    QString layoutOf(const QString& screen, int desktop)
    {
        return call(Target::Assignments, QStringLiteral("resolve"), {screen, desktop})
            .result.toObject()
            .value(QLatin1StringView("layout"))
            .toString();
    }
    /// Desktop 2 of the first screen has a tile, which gives it another layout by a
    /// rule. The screen shows desktop 1.
    void tileOnAHiddenDesktop()
    {
        useMode(kScreenA, PhosphorZones::AssignmentEntry::Autotile);
        PhosphorRules::Rule rule;
        rule.id = QUuid::createUuid();
        rule.name = QStringLiteral("One tile");
        rule.enabled = true;
        rule.priority = 1000000;
        rule.match = PhosphorRules::MatchExpression::makeLeaf(PhosphorEngineRules::MatchField::TiledWindowCount,
                                                              PhosphorRules::Operator::GreaterThan, 0);
        PhosphorRules::RuleAction action;
        action.type = QString(PhosphorEngineRules::ActionType::SetTilingAlgorithm);
        action.params = QJsonObject{{QString(PhosphorEngineRules::ActionParam::Algorithm), QStringLiteral("columns")}};
        rule.actions.append(action);
        QVERIFY(m_runtime->ruleService()->addRule(
            QString::fromUtf8(QJsonDocument(rule.toJson()).toJson(QJsonDocument::Compact))));
        m_runtime->windowTracker()->screenDesktopChanged(kScreenA, 2);
        QTest::qWait(50);
        pushWindow(QStringLiteral("Text"), QRect(100, 100, 800, 600), 2);
        m_runtime->tilingService()->windowOpened(kWindow, kScreenA, 0, 0);
        QTRY_COMPARE(layoutOf(kScreenA, 2), QStringLiteral("autotile:columns"));
        m_runtime->windowTracker()->screenDesktopChanged(kScreenA, 1);
        QTest::qWait(50);
        QCOMPARE(layoutOf(kScreenA, 2), QStringLiteral("autotile:columns"));
        QCOMPARE(layoutOf(kScreenA, 1), QStringLiteral("autotile:bsp"));
    }
    void subscribe(QLatin1StringView target, QLatin1StringView event)
    {
        // Nothing of the start comes as an event. The queries read what changed.
        QCoreApplication::processEvents();
        readAll(target);
        std::optional<IpcReply> answer;
        m_client->subscribe(QString(target), QString(event), [&answer](const IpcReply& reply) {
            answer = reply;
        });
        if (!QTest::qWaitFor([&answer] {
                return answer.has_value();
            })
            || answer->isError()) {
            qFatal("no subscription");
        }
    }

    const QString kApp = QStringLiteral("org.example.app");
    const QString kWindow = QStringLiteral("org.example.app|1");
    QTemporaryDir m_dataDir;
    std::unique_ptr<QTemporaryDir> m_dir;
    FakeWorkspaceHost m_workspaceHost;
    std::unique_ptr<EngineRuntime> m_runtime;
    // The runtime owns them.
    FakePhysicalScreenSource* m_screens = nullptr;
    FakeVirtualDesktopBackend* m_desktops = nullptr;
    FakeActivityBackend* m_activities = nullptr;
    std::unique_ptr<PlacementIpcHost> m_host;
    std::unique_ptr<IpcRouter> m_router;
    std::unique_ptr<IpcClient> m_client;
    QList<std::pair<QString, QJsonObject>> m_events;
};

} // namespace

QTEST_MAIN(TestPlacementIpcHost)
#include "test_placement_ipc_host.moc"
