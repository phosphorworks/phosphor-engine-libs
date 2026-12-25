// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_placement_ipc_consumers.cpp
 * @brief In-process IpcRouter integration tests for PlacementIpcClient and all
 *        migrated read-only/live-state placement settings consumers over an
 *        isolated QTemporaryDir Unix socket.
 */

#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QSize>
#include <QTemporaryDir>
#include <QTest>
#include <QUuid>

#include "helpers/IsolatedConfigGuard.h"
#include "pages/animationspagecontroller.h"
#include "pages/monitorscope.h"
#include "pages/namedworkspaces.h"
#include "pages/runningwindows.h"
#include "pages/screenassignments.h"
#include "pages/settingscatalog.h"
#include "pages/virtualscreenstaging.h"
#include "placementsettingsnamespace.h"
#include "placementservicewatcher.h"
#include "rules/rulecontroller.h"
#include "rules/rulelookups.h"
#include "rules/rulemodel.h"
#include "services/layoutstore.h"
#include "services/stagingservice.h"
#include "utils/placementipcclient.h"
#include "utils/screenhelper.h"
#include "utils/screenprovider.h"

#include <PhosphorAnimation/AnimationShaderRegistry.h>
#include <PhosphorEngine/DesktopRemap.h>
#include <PhosphorEngineRules/ActionTypes.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/LayoutBundleBuilder.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorIpc/IpcCallContext.h>
#include <PhosphorIpc/IpcPendingReply.h>
#include <PhosphorIpc/IpcRouter.h>
#include <PhosphorLayoutApi/LayoutSourceBundle.h>
#include <PhosphorPlacementIpc/Names.h>
#include <PhosphorPlacementIpc/PlacementTypes.h>
#include <PhosphorRules/MatchExpression.h>
#include <PhosphorRules/Rule.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorScreens/VirtualScreen.h>
#include <PhosphorShaders/ShaderRegistry.h>
#include <PhosphorSurface/SurfaceShaderRegistry.h>
#include <PhosphorTiles/AlgorithmRegistry.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/ScrollingTemplateStore.h>

#include <list>
#include <memory>
#include <utility>

using namespace PhosphorPlacementSettings;
using PhosphorPlacementSettings::TestHelpers::IsolatedConfigGuard;

namespace {

class FakePlacementTarget : public QObject, protected PhosphorIpc::IpcCallContext
{
    Q_OBJECT
public:
    PhosphorPlacementIpc::PlacementStatus statusData;
    bool failStatus = false;
    bool malformedStatus = false;
    bool deferNextStatus = false;
    std::list<PhosphorIpc::IpcPendingReply> deferredStatus;
    int statusCalls = 0;

    FakePlacementTarget()
    {
        statusData.running = true;
        statusData.locked = false;
        statusData.apiMajor = PhosphorPlacementIpc::ApiMajor;
        statusData.apiMinor = PhosphorPlacementIpc::ApiMinor;
        statusData.hostName = QStringLiteral("test-host");
        statusData.hostVersion = QStringLiteral("1.0");
    }

    Q_INVOKABLE QJsonValue status()
    {
        ++statusCalls;
        if (failStatus) {
            sendErrorReply(QStringLiteral("TEST_ERROR"), QStringLiteral("status failed"));
            return {};
        }
        if (malformedStatus) {
            return QStringLiteral("not-an-object");
        }
        if (deferNextStatus) {
            deferNextStatus = false;
            deferredStatus.push_back(deferReply());
            return {};
        }
        return statusData.toJson();
    }

    void emitStatusChanged()
    {
        Q_EMIT statusChanged(statusData.toJson());
    }

    void emitTilesChanged(const QString& screen)
    {
        Q_EMIT tilesChanged(QJsonObject{{QStringLiteral("screen"), screen}});
    }

Q_SIGNALS:
    void statusChanged(const QJsonObject& status);
    void tilesChanged(const QJsonObject& change);
};

class FakeSettingsTarget : public QObject, protected PhosphorIpc::IpcCallContext
{
    Q_OBJECT
public:
    QJsonArray runningWindowsData;
    bool failRunningWindows = false;
    bool deferNextRunningWindows = false;
    std::list<PhosphorIpc::IpcPendingReply> deferredRunningWindows;

    Q_INVOKABLE QJsonValue runningWindows()
    {
        if (failRunningWindows) {
            sendErrorReply(QString(PhosphorPlacementIpc::Error::NoCompositor), QStringLiteral("no compositor"));
            return {};
        }
        if (deferNextRunningWindows) {
            deferNextRunningWindows = false;
            deferredRunningWindows.push_back(deferReply());
            return {};
        }
        return runningWindowsData;
    }
};

class FakeScreensTarget : public QObject, protected PhosphorIpc::IpcCallContext
{
    Q_OBJECT
public:
    QJsonArray screensData;
    bool failList = false;
    bool malformedList = false;
    bool deferNextList = false;
    std::list<PhosphorIpc::IpcPendingReply> deferredLists;

    Q_INVOKABLE QJsonValue list()
    {
        if (failList) {
            sendErrorReply(QStringLiteral("TEST_ERROR"), QStringLiteral("screens failed"));
            return {};
        }
        if (malformedList) {
            return QJsonObject{{QStringLiteral("bad"), true}};
        }
        if (deferNextList) {
            deferNextList = false;
            deferredLists.push_back(deferReply());
            return {};
        }
        return screensData;
    }

    void emitChanged(const QStringList& changedIds = {})
    {
        Q_EMIT changed(QJsonObject{{QStringLiteral("revision"), ++m_rev},
                                   {QStringLiteral("changed"), QJsonArray::fromStringList(changedIds)},
                                   {QStringLiteral("removed"), QJsonArray{}}});
    }

Q_SIGNALS:
    void changed(const QJsonObject& change);

private:
    qint64 m_rev = 0;
};

class FakeDesktopsTarget : public QObject, protected PhosphorIpc::IpcCallContext
{
    Q_OBJECT
public:
    QJsonArray desktopsData;
    QJsonObject activitiesData;
    bool failList = false;
    bool failActivities = false;

    Q_INVOKABLE QJsonValue list()
    {
        if (failList) {
            sendErrorReply(QStringLiteral("TEST_ERROR"), QStringLiteral("desktops failed"));
            return {};
        }
        return desktopsData;
    }

    Q_INVOKABLE QJsonValue activities()
    {
        if (failActivities) {
            sendErrorReply(QStringLiteral("TEST_ERROR"), QStringLiteral("activities failed"));
            return {};
        }
        return activitiesData;
    }

    void emitChanged()
    {
        Q_EMIT changed(QJsonObject{{QStringLiteral("revision"), ++m_rev}});
    }

    void emitActivitiesChanged(const QString& current)
    {
        Q_EMIT activitiesChanged(QJsonObject{{QStringLiteral("current"), current}});
    }

Q_SIGNALS:
    void changed(const QJsonObject& change);
    void activitiesChanged(const QJsonObject& change);

private:
    qint64 m_rev = 0;
};

class FakeAssignmentsTarget : public QObject, protected PhosphorIpc::IpcCallContext
{
    Q_OBJECT
public:
    QList<PhosphorPlacementIpc::ScreenStateInfo> statesData;
    bool failStates = false;
    int statesCalls = 0;

    Q_INVOKABLE QJsonValue states()
    {
        ++statesCalls;
        if (failStates) {
            sendErrorReply(QStringLiteral("TEST_ERROR"), QStringLiteral("states failed"));
            return {};
        }
        return PhosphorPlacementIpc::listToJson(statesData);
    }

    void emitChanged(const QStringList& screens)
    {
        Q_EMIT changed(QJsonObject{{QStringLiteral("revision"), ++m_rev},
                                   {QStringLiteral("screens"), QJsonArray::fromStringList(screens)}});
    }

Q_SIGNALS:
    void changed(const QJsonObject& change);

private:
    qint64 m_rev = 0;
};

class FakeStripTarget : public QObject, protected PhosphorIpc::IpcCallContext
{
    Q_OBJECT
public:
    QHash<QString, QJsonObject> stripByScreen;
    int getCalls = 0;

    Q_INVOKABLE QJsonValue get(const QString& screen)
    {
        ++getCalls;
        auto it = stripByScreen.constFind(screen);
        if (it == stripByScreen.cend()) {
            sendErrorReply(QString(PhosphorPlacementIpc::Error::WrongMode), QStringLiteral("not scrolling"));
            return {};
        }
        return *it;
    }

    void emitChanged(const QString& screen)
    {
        Q_EMIT changed(QJsonObject{{QStringLiteral("screen"), screen}});
    }

Q_SIGNALS:
    void changed(const QJsonObject& change);
};

class FakeRulesTarget : public QObject, protected PhosphorIpc::IpcCallContext
{
    Q_OBJECT
public:
    bool heldOnRenumber = false;
    bool failStatus = false;
    bool deferNextStatus = false;
    std::list<PhosphorIpc::IpcPendingReply> deferredStatus;
    int statusCalls = 0;

    Q_INVOKABLE QJsonValue status()
    {
        ++statusCalls;
        if (failStatus) {
            sendErrorReply(QStringLiteral("TEST_ERROR"), QStringLiteral("rules status failed"));
            return {};
        }
        if (deferNextStatus) {
            deferNextStatus = false;
            deferredStatus.push_back(deferReply());
            return {};
        }
        return QJsonObject{{QStringLiteral("revision"), m_rev},
                           {QStringLiteral("count"), 2},
                           {QStringLiteral("persisted"), true},
                           {QStringLiteral("windowRulesHeldOnRenumber"), heldOnRenumber}};
    }

    void emitChanged()
    {
        Q_EMIT changed(QJsonObject{{QStringLiteral("revision"), ++m_rev},
                                   {QStringLiteral("changed"), QJsonArray{}},
                                   {QStringLiteral("removed"), QJsonArray{}},
                                   {QStringLiteral("persisted"), true}});
    }

Q_SIGNALS:
    void changed(const QJsonObject& change);

private:
    qint64 m_rev = 0;
};

struct TestIpcServer
{
    QTemporaryDir dir;
    QString socketPath;
    FakePlacementTarget placement;
    FakeSettingsTarget settings;
    FakeScreensTarget screens;
    FakeDesktopsTarget desktops;
    FakeAssignmentsTarget assignments;
    FakeStripTarget strip;
    FakeRulesTarget rules;
    // Declared after all fake targets so IpcRouter stops before targets and
    // any deferred replies are destroyed.
    std::unique_ptr<PhosphorIpc::IpcRouter> router;

    TestIpcServer()
    {
        if (dir.isValid()) {
            socketPath = dir.filePath(QStringLiteral("p.sock"));
        }
        forward(PhosphorPlacementIpc::Target::Placement, &placement, &FakePlacementTarget::statusChanged,
                PhosphorPlacementIpc::Event::StatusChanged);
        forward(PhosphorPlacementIpc::Target::Placement, &placement, &FakePlacementTarget::tilesChanged,
                PhosphorPlacementIpc::Event::TilesChanged);
        forward(PhosphorPlacementIpc::Target::Screens, &screens, &FakeScreensTarget::changed,
                PhosphorPlacementIpc::Event::Changed);
        forward(PhosphorPlacementIpc::Target::Desktops, &desktops, &FakeDesktopsTarget::changed,
                PhosphorPlacementIpc::Event::Changed);
        forward(PhosphorPlacementIpc::Target::Desktops, &desktops, &FakeDesktopsTarget::activitiesChanged,
                PhosphorPlacementIpc::Event::ActivitiesChanged);
        forward(PhosphorPlacementIpc::Target::Assignments, &assignments, &FakeAssignmentsTarget::changed,
                PhosphorPlacementIpc::Event::Changed);
        forward(PhosphorPlacementIpc::Target::Strip, &strip, &FakeStripTarget::changed,
                PhosphorPlacementIpc::Event::Changed);
        forward(PhosphorPlacementIpc::Target::Rules, &rules, &FakeRulesTarget::changed,
                PhosphorPlacementIpc::Event::Changed);
    }

    ~TestIpcServer()
    {
        stop();
    }

    template<typename Target>
    void forward(QLatin1StringView targetName, Target* target, void (Target::*signal)(const QJsonObject&),
                 QLatin1StringView eventName)
    {
        QObject::connect(target, signal, target, [this, targetName, eventName](const QJsonObject& payload) {
            if (router) {
                router->broadcastEvent(QString(targetName), QString(eventName), {payload});
            }
        });
    }

    [[nodiscard]] bool start()
    {
        if (!dir.isValid() || socketPath.isEmpty()) {
            return false;
        }
        router = std::make_unique<PhosphorIpc::IpcRouter>();
        const bool registered = router->registerTarget(QString(PhosphorPlacementIpc::Target::Placement), &placement)
            && router->registerTarget(QString(PhosphorPlacementIpc::Target::Settings), &settings)
            && router->registerTarget(QString(PhosphorPlacementIpc::Target::Screens), &screens)
            && router->registerTarget(QString(PhosphorPlacementIpc::Target::Desktops), &desktops)
            && router->registerTarget(QString(PhosphorPlacementIpc::Target::Assignments), &assignments)
            && router->registerTarget(QString(PhosphorPlacementIpc::Target::Strip), &strip)
            && router->registerTarget(QString(PhosphorPlacementIpc::Target::Rules), &rules);
        if (!registered || !router->start(socketPath)) {
            router.reset();
            return false;
        }
        return true;
    }

    void stop()
    {
        if (router) {
            router->stop();
            router.reset();
        }
    }
};

struct CatalogStore
{
    PhosphorTiles::AlgorithmRegistry algorithms{nullptr};
    PhosphorZones::ScrollingTemplateStore templates{ConfigDefaults::scrollingTemplatesSubdir()};
    PhosphorRules::RuleStore rules{ConfigDefaults::rulesFilePath()};
    PhosphorZones::LayoutRegistry layouts{&rules, ConfigDefaults::layoutsSubdir()};
    PhosphorLayout::LayoutSourceBundle sources;
    LayoutStore store{layouts, sources, templates};

    CatalogStore()
    {
        PhosphorEngineRuntime::buildStandardLayoutSourceBundle(sources, &layouts, &algorithms, &templates);
    }
};

/// Issues an ordered FIFO round-trip on @p client so every prior IPC reply on
/// the same socket has already been delivered when this returns true.
[[nodiscard]] bool waitForFifoFence(PlacementIpcClient& client, const QObject* context)
{
    bool done = false;
    client.call(PhosphorPlacementIpc::Target::Placement, QLatin1StringView("status"), {}, context,
                [&done](const PhosphorIpc::IpcReply&) {
                    done = true;
                });
    return QTest::qWaitFor([&done] {
        return done;
    });
}

} // namespace

class TestPlacementIpcConsumers : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    /// PlacementIpcClient skips callbacks whose context object was destroyed
    /// while the reply was in flight, and fails cleanly when socketPath is empty.
    void ipcClient_destroyedContextAndEmptyPath()
    {
        TestIpcServer server;
        QVERIFY(server.start());
        PlacementIpcClient client(server.socketPath);
        client.start();
        QTRY_VERIFY(client.isConnected());

        server.placement.deferNextStatus = true;
        bool callbackRan = false;
        {
            QObject shortLived;
            client.call(PhosphorPlacementIpc::Target::Placement, QLatin1StringView("status"), {}, &shortLived,
                        [&callbackRan](const PhosphorIpc::IpcReply&) {
                            callbackRan = true;
                        });
            QTRY_COMPARE(server.placement.deferredStatus.size(), std::size_t{1});
        }
        // shortLived is destroyed before the server answers.
        server.placement.deferredStatus.front().finish(server.placement.statusData.toJson());
        server.placement.deferredStatus.pop_front();
        QVERIFY(waitForFifoFence(client, this));
        QVERIFY(!callbackRan);

        // Empty socket path fails asynchronously with NOT_CONNECTED.
        PlacementIpcClient disabled(QString{});
        disabled.start();
        QVERIFY(!disabled.isConnected());
        bool gotError = false;
        QString code;
        disabled.call(PhosphorPlacementIpc::Target::Placement, QLatin1StringView("status"), {}, this,
                      [&](const PhosphorIpc::IpcReply& reply) {
                          gotError = reply.isError();
                          code = reply.errorCode;
                      });
        QTRY_VERIFY(gotError);
        QCOMPARE(code, QString::fromLatin1(PhosphorIpc::ClientErrorCode::NotConnected));
    }

    /// PlacementServiceWatcher tracks initial status, statusChanged events,
    /// disconnect, reconnect, and error/malformed replies.
    void serviceWatcher_tracksAvailabilityAndReconnect()
    {
        TestIpcServer server;
        QVERIFY(server.start());
        PlacementIpcClient client(server.socketPath);
        PlacementServiceWatcher watcher(&client);
        QSignalSpy runningSpy(&watcher, &PlacementServiceWatcher::runningChanged);

        QVERIFY(!watcher.isRunning());
        client.start();
        QTRY_VERIFY(watcher.isRunning());
        QCOMPARE(runningSpy.count(), 1);

        // statusChanged(running=false) transitions to false without disconnect.
        server.placement.statusData.running = false;
        server.placement.emitStatusChanged();
        QTRY_VERIFY(!watcher.isRunning());
        QCOMPARE(runningSpy.count(), 2);

        // statusChanged(running=true) transitions back to true.
        server.placement.statusData.running = true;
        server.placement.emitStatusChanged();
        QTRY_VERIFY(watcher.isRunning());
        QCOMPARE(runningSpy.count(), 3);

        // Server stops -> disconnects -> running becomes false.
        server.stop();
        QTRY_VERIFY(!watcher.isRunning());
        QCOMPARE(runningSpy.count(), 4);

        // Server restarts with error status -> stays false.
        server.placement.failStatus = true;
        QVERIFY(server.start());
        QTRY_VERIFY(client.isConnected());
        QVERIFY(waitForFifoFence(client, this));
        QVERIFY(!watcher.isRunning());

        // Server recovers and restarts -> running becomes true again.
        server.stop();
        QTRY_VERIFY(!client.isConnected());
        server.placement.failStatus = false;
        QVERIFY(server.start());
        QTRY_VERIFY(watcher.isRunning());
    }

    /// ScreenHelper starts without false-positive unavailable state, fetches
    /// screens asynchronously, propagates pixelSize/pixelSizeKnown, demotes
    /// malformed virtual part IDs, reacts to screens.changed, drops stale
    /// replies, and falls back to Qt on disconnect or malformed replies.
    void screenHelper_asyncReadsEventsStaleAndFallback()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        TestIpcServer server;
        QVERIFY(server.start());

        PhosphorPlacementIpc::ScreenInfo phys;
        phys.screen = QStringLiteral("Dell:U27:1");
        phys.output = QStringLiteral("DP-1");
        phys.name = QStringLiteral("Dell U27");
        phys.geometry = QRect(0, 0, 2560, 1440);
        phys.primary = true;
        phys.pixelSize = QSize(3840, 2160);
        phys.pixelSizeKnown = true;

        PhosphorPlacementIpc::ScreenInfo split;
        split.screen = QStringLiteral("LG:Ultra:2");
        split.output = QStringLiteral("HDMI-A-1");
        split.name = QStringLiteral("LG Ultra");
        split.geometry = QRect(2560, 0, 3840, 2160);
        split.parts = {
            {.screen = QStringLiteral("LG:Ultra:2/vs:0"),
             .index = 0,
             .name = QStringLiteral("Left"),
             .region = QRectF(0.0, 0.0, 0.5, 1.0),
             .geometry = QRect(2560, 0, 1920, 2160),
             .availableGeometry = {},
             .primary = false,
             .pixelSize = QSize(1920, 2160),
             .pixelSizeKnown = true},
            {.screen = QStringLiteral("LG:Ultra:2/vs:1"),
             .index = 1,
             .name = QStringLiteral("Right"),
             .region = QRectF(0.5, 0.0, 0.5, 1.0),
             .geometry = QRect(4480, 0, 1920, 2160),
             .availableGeometry = {},
             .primary = false,
             .pixelSize = QSize(1920, 2160),
             .pixelSizeKnown = false},
        };
        server.screens.screensData = PhosphorPlacementIpc::listToJson(QList{phys, split});

        PlacementIpcClient client(server.socketPath);
        ScreenHelper helper(&settings, nullptr, &client);
        // Healthy startup seeds Qt fallback silently without flagging daemonUnavailable.
        QVERIFY(!helper.daemonUnavailable());
        helper.connectToDaemonSignals();

        client.start();
        QTRY_COMPARE(helper.screens().size(), 3);
        QVERIFY(!helper.daemonUnavailable());

        const QVariantMap first = helper.screens().at(0).toMap();
        QCOMPARE(first.value(QStringLiteral("name")).toString(), QStringLiteral("Dell:U27:1"));
        QCOMPARE(first.value(QStringLiteral("isPrimary")).toBool(), true);
        QCOMPARE(first.value(QStringLiteral("pixelWidth")).toInt(), 3840);
        QCOMPARE(first.value(QStringLiteral("pixelHeight")).toInt(), 2160);
        QCOMPARE(first.value(QStringLiteral("pixelSizeKnown")).toBool(), true);

        const QVariantMap leftPart = helper.screens().at(1).toMap();
        QCOMPARE(leftPart.value(QStringLiteral("name")).toString(), QStringLiteral("LG:Ultra:2/vs:0"));
        QCOMPARE(leftPart.value(QStringLiteral("isVirtualScreen")).toBool(), true);
        QCOMPARE(leftPart.value(QStringLiteral("virtualDisplayName")).toString(), QStringLiteral("Left"));
        QCOMPARE(leftPart.value(QStringLiteral("pixelWidth")).toInt(), 1920);
        QCOMPARE(leftPart.value(QStringLiteral("pixelHeight")).toInt(), 2160);
        QCOMPARE(leftPart.value(QStringLiteral("pixelSizeKnown")).toBool(), true);

        const QVariantMap rightPart = helper.screens().at(2).toMap();
        QCOMPARE(rightPart.value(QStringLiteral("pixelSizeKnown")).toBool(), false);

        // Malformed virtual part ID (missing /vs:N suffix) must demote to physical
        // rather than falling back to part.index.
        PhosphorPlacementIpc::ScreenInfo badSplit = split;
        badSplit.parts = {
            {.screen = QStringLiteral("LG:Ultra:2-not-virtual"),
             .index = 0,
             .name = QStringLiteral("Bad"),
             .region = QRectF(0.0, 0.0, 1.0, 1.0),
             .geometry = QRect(0, 0, 1920, 1080),
             .availableGeometry = {},
             .primary = false,
             .pixelSize = {},
             .pixelSizeKnown = false},
        };
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("demoting to physical")));
        const QList<PhosphorScreens::ScreenInfo> demoted =
            screensFromIpc(PhosphorPlacementIpc::listToJson(QList{badSplit}));
        QCOMPARE(demoted.size(), 1);
        QVERIFY(!demoted.at(0).isVirtualScreen);

        // Stale in-flight reply: defer first refresh, issue second refresh with
        // only 1 screen, then finish the deferred reply with 3 screens.
        server.screens.deferNextList = true;
        helper.refreshScreens();
        QTRY_COMPARE(server.screens.deferredLists.size(), std::size_t{1});

        server.screens.screensData = PhosphorPlacementIpc::listToJson(QList{phys});
        helper.refreshScreens();
        QTRY_COMPARE(helper.screens().size(), 1);

        // Completing the stale deferred reply must NOT overwrite the newer 1-screen list.
        server.screens.deferredLists.front().finish(PhosphorPlacementIpc::listToJson(QList{phys, split}));
        server.screens.deferredLists.pop_front();
        QVERIFY(waitForFifoFence(client, this));
        QCOMPARE(helper.screens().size(), 1);

        // Live screens.changed event updates the screen list.
        server.screens.screensData = PhosphorPlacementIpc::listToJson(QList{phys, split});
        server.screens.emitChanged({split.screen});
        QTRY_COMPARE(helper.screens().size(), 3);

        // Malformed reply falls back to Qt and marks daemonUnavailable.
        server.screens.malformedList = true;
        helper.refreshScreens();
        QTRY_VERIFY(helper.daemonUnavailable());

        // Recovery on next refresh.
        server.screens.malformedList = false;
        helper.refreshScreens();
        QTRY_VERIFY(!helper.daemonUnavailable());

        // Disconnect falls back to Qt. Reconnect recovers.
        server.stop();
        QTRY_VERIFY(helper.daemonUnavailable());
        QVERIFY(server.start());
        QTRY_VERIFY(!helper.daemonUnavailable());
        QCOMPARE(helper.screens().size(), 3);
    }

    /// VirtualScreenStaging reads savedConfig() from Settings directly, reacts
    /// to Settings updates immediately, and keeps saved splits across IPC
    /// disconnects.
    void virtualScreenStaging_settingsBackedAndSurvivesDisconnect()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        TestIpcServer server;
        QVERIFY(server.start());

        PlacementIpcClient client(server.socketPath);
        client.start();
        QTRY_VERIFY(client.isConnected());

        VirtualScreenStaging staging(&settings);
        QSignalSpy changedSpy(&staging, &VirtualScreenStaging::stagingChanged);

        QVERIFY(staging.savedConfig(QStringLiteral("DP-1")).isEmpty());

        // Stage and flush splits into Settings (as Apply does). savedConfig()
        // updates synchronously and emits stagingChanged().
        const QVariantList splits{
            QVariantMap{{QStringLiteral("displayName"), QStringLiteral("Left")},
                        {QStringLiteral("x"), 0.0},
                        {QStringLiteral("y"), 0.0},
                        {QStringLiteral("width"), 0.5},
                        {QStringLiteral("height"), 1.0}},
            QVariantMap{{QStringLiteral("displayName"), QStringLiteral("Right")},
                        {QStringLiteral("x"), 0.5},
                        {QStringLiteral("y"), 0.0},
                        {QStringLiteral("width"), 0.5},
                        {QStringLiteral("height"), 1.0}},
        };
        staging.stage(QStringLiteral("DP-1"), splits);
        QVERIFY(staging.flushToSettings(settings));
        QCOMPARE(changedSpy.count(), 1);
        QCOMPARE(staging.savedConfig(QStringLiteral("DP-1")).size(), 2);
        QCOMPARE(
            staging.savedConfig(QStringLiteral("DP-1")).at(1).toMap().value(QStringLiteral("displayName")).toString(),
            QStringLiteral("Right"));

        // Stopping IPC does not clear saved virtual screen splits.
        server.stop();
        QTRY_VERIFY(!client.isConnected());
        QCOMPARE(staging.savedConfig(QStringLiteral("DP-1")).size(), 2);
        QCOMPARE(
            staging.savedConfig(QStringLiteral("DP-1")).at(1).toMap().value(QStringLiteral("displayName")).toString(),
            QStringLiteral("Right"));
    }

    /// SettingsCatalog reads desktops and activities over IPC, assigns new
    /// state before emitting desktopsRenumbered, resets live state on
    /// disconnect while preserving IDs for offline renumber detection, and
    /// updates activities on events.
    void settingsCatalog_asyncDesktopsActivitiesAndRenumber()
    {
        IsolatedConfigGuard guard;
        CatalogStore s;
        TestIpcServer server;
        QVERIFY(server.start());

        const QList<PhosphorPlacementIpc::DesktopInfo> initialDesktops{
            {.number = 1,
             .id = QStringLiteral("id-a"),
             .name = QStringLiteral("Work"),
             .current = {QStringLiteral("DP-1")}},
            {.number = 2, .id = QStringLiteral("id-b"), .name = QStringLiteral("Chat"), .current = {}},
            {.number = 3, .id = QStringLiteral("id-c"), .name = QStringLiteral("Media"), .current = {}},
        };
        server.desktops.desktopsData = PhosphorPlacementIpc::listToJson(initialDesktops);

        PhosphorPlacementIpc::ActivityList activities;
        activities.available = true;
        activities.current = QStringLiteral("act-1");
        activities.activities = {
            {.id = QStringLiteral("act-1"), .name = QStringLiteral("Default"), .icon = QStringLiteral("star")},
            {.id = QStringLiteral("act-2"), .name = QStringLiteral("Focus"), .icon = QStringLiteral("focus")},
        };
        server.desktops.activitiesData = activities.toJson();

        PlacementIpcClient client(server.socketPath);
        SettingsCatalog catalog(s.store, nullptr, &client);
        catalog.subscribeToDaemon();
        QSignalSpy desktopsSpy(&catalog, &SettingsCatalog::virtualDesktopsChanged);
        QSignalSpy renumberSpy(&catalog, &SettingsCatalog::desktopsRenumbered);
        QSignalSpy activitiesSpy(&catalog, &SettingsCatalog::activitiesChanged);

        int countObservedDuringRenumber = -1;
        connect(&catalog, &SettingsCatalog::desktopsRenumbered, this, [&catalog, &countObservedDuringRenumber] {
            countObservedDuringRenumber = catalog.virtualDesktopCount();
        });

        client.start();
        QTRY_COMPARE(catalog.virtualDesktopCount(), 3);
        QVERIFY(catalog.virtualDesktopCountFromDaemon());
        QCOMPARE(catalog.virtualDesktopNames(),
                 (QStringList{QStringLiteral("Work"), QStringLiteral("Chat"), QStringLiteral("Media")}));
        QCOMPARE(catalog.virtualDesktopIds(),
                 (QStringList{QStringLiteral("id-a"), QStringLiteral("id-b"), QStringLiteral("id-c")}));
        QCOMPARE(renumberSpy.count(), 0);

        QTRY_VERIFY(catalog.activitiesAvailable());
        QCOMPARE(catalog.currentActivity(), QStringLiteral("act-1"));
        QCOMPARE(catalog.activities().size(), 2);

        // Remove desktop 2 -> desktop 3 becomes desktop 2 -> desktopsRenumbered
        // fires after m_desktops already updated to count 2.
        const QList<PhosphorPlacementIpc::DesktopInfo> afterRemove{
            {.number = 1,
             .id = QStringLiteral("id-a"),
             .name = QStringLiteral("Work"),
             .current = {QStringLiteral("DP-1")}},
            {.number = 2, .id = QStringLiteral("id-c"), .name = QStringLiteral("Media"), .current = {}},
        };
        server.desktops.desktopsData = PhosphorPlacementIpc::listToJson(afterRemove);
        server.desktops.emitChanged();
        QTRY_COMPARE(renumberSpy.count(), 1);
        QCOMPARE(countObservedDuringRenumber, 2);
        const auto remap = renumberSpy.takeFirst().first().value<PhosphorEngine::DesktopRemap>();
        QCOMPARE(remap.map(1), 1);
        QCOMPARE(remap.map(2), 0);
        QCOMPARE(remap.map(3), 2);
        QCOMPARE(catalog.virtualDesktopCount(), 2);

        // Switch activity via activitiesChanged event.
        activities.current = QStringLiteral("act-2");
        server.desktops.activitiesData = activities.toJson();
        server.desktops.emitActivitiesChanged(QStringLiteral("act-2"));
        QTRY_COMPARE(catalog.currentActivity(), QStringLiteral("act-2"));
        QVERIFY(activitiesSpy.count() >= 2);
        QVERIFY(desktopsSpy.count() >= 2);

        // Disconnect resets live desktop and activity state while preserving
        // virtualDesktopIds so renumbering across an offline gap is detected.
        server.stop();
        QTRY_VERIFY(!catalog.virtualDesktopCountFromDaemon());
        QCOMPARE(catalog.virtualDesktopCount(), 1);
        QVERIFY(!catalog.activitiesAvailable());
        QVERIFY(catalog.currentActivity().isEmpty());
        QCOMPARE(catalog.virtualDesktopIds(), (QStringList{QStringLiteral("id-a"), QStringLiteral("id-c")}));

        // Reconnect with swapped desktop order emits desktopsRenumbered.
        const QList<PhosphorPlacementIpc::DesktopInfo> swapped{
            {.number = 1,
             .id = QStringLiteral("id-c"),
             .name = QStringLiteral("Media"),
             .current = {QStringLiteral("DP-1")}},
            {.number = 2, .id = QStringLiteral("id-a"), .name = QStringLiteral("Work"), .current = {}},
        };
        server.desktops.desktopsData = PhosphorPlacementIpc::listToJson(swapped);
        QVERIFY(server.start());
        QTRY_COMPARE(renumberSpy.count(), 1);
        const auto reconnectRemap = renumberSpy.takeFirst().first().value<PhosphorEngine::DesktopRemap>();
        QCOMPARE(reconnectRemap.map(1), 2);
        QCOMPARE(reconnectRemap.map(2), 1);
    }

    /// ScreenAssignments fetches atomic assignments.states() with a real
    /// PlacementServiceWatcher, preserves last valid state on error, ignores
    /// strip.changed for uncached screens, and recovers m_stripCache after
    /// reconnect.
    void screenAssignments_asyncStatesAndStrips()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        StagingService staging;
        CatalogStore s;
        TestIpcServer server;
        QVERIFY(server.start());

        const QString snapId = QUuid::createUuid().toString();
        const QString tmplId = QUuid::createUuid().toString();
        server.assignments.statesData = {
            PhosphorPlacementIpc::ScreenStateInfo{
                .screen = QStringLiteral("DP-1"),
                .desktop = 1,
                .activity = QStringLiteral("act-1"),
                .mode = QString(PhosphorPlacementIpc::Mode::Snapping),
                .assignedMode = QString(PhosphorPlacementIpc::Mode::Snapping),
                .layoutsAvailable = true,
                .layoutId = snapId,
                .layoutName = QStringLiteral("Columns"),
                .snappingLayoutId = snapId,
                .layoutIdExplicit = true,
                .algorithmId = QStringLiteral("bsp"),
                .algorithmName = QStringLiteral("BSP"),
                .algorithmIdExplicit = false,
                .scrollingTemplateId = {},
                .scrollingTemplateName = {},
                .scrollingTemplateExplicit = false,
                .activeScrollingTemplateId = {},
                .activeAlgorithmId = {},
                .tiledWindowCount = std::nullopt,
            },
            PhosphorPlacementIpc::ScreenStateInfo{
                .screen = QStringLiteral("HDMI-A-1"),
                .desktop = 2,
                .activity = QStringLiteral("act-1"),
                .mode = QString(PhosphorPlacementIpc::Mode::Tiling),
                .assignedMode = QString(PhosphorPlacementIpc::Mode::Tiling),
                .layoutsAvailable = true,
                .layoutId = snapId,
                .layoutName = QStringLiteral("Columns"),
                .snappingLayoutId = snapId,
                .layoutIdExplicit = true,
                .algorithmId = QStringLiteral("bsp"),
                .algorithmName = QStringLiteral("BSP"),
                .algorithmIdExplicit = false,
                .scrollingTemplateId = tmplId,
                .scrollingTemplateName = QStringLiteral("Cols"),
                .scrollingTemplateExplicit = false,
                .activeScrollingTemplateId = {},
                .activeAlgorithmId = {},
                .tiledWindowCount = 2,
            },
            PhosphorPlacementIpc::ScreenStateInfo{
                .screen = QStringLiteral("DP-2"),
                .desktop = 1,
                .activity = QStringLiteral("act-1"),
                .mode = QString(PhosphorPlacementIpc::Mode::Scrolling),
                .assignedMode = QString(PhosphorPlacementIpc::Mode::Scrolling),
                .layoutsAvailable = true,
                .layoutId = {},
                .layoutName = {},
                .snappingLayoutId = {},
                .layoutIdExplicit = false,
                .algorithmId = QStringLiteral("bsp"),
                .algorithmName = QStringLiteral("BSP"),
                .algorithmIdExplicit = false,
                .scrollingTemplateId = tmplId,
                .scrollingTemplateName = QStringLiteral("Cols"),
                .scrollingTemplateExplicit = true,
                .activeScrollingTemplateId = tmplId,
                .activeAlgorithmId = {},
                .tiledWindowCount = 0,
            },
        };

        server.strip.stripByScreen.insert(
            QStringLiteral("DP-2"),
            QJsonObject{
                {QStringLiteral("visible"),
                 QJsonArray{QJsonObject{{QStringLiteral("x"), 0.0},
                                        {QStringLiteral("y"), 0.0},
                                        {QStringLiteral("width"), 0.5},
                                        {QStringLiteral("height"), 1.0},
                                        {QStringLiteral("zoneNumber"), 1}}}},
                {QStringLiteral("blueprint"), QJsonObject{{QStringLiteral("total"), 4}, {QStringLiteral("used"), 1}}}});

        PlacementIpcClient client(server.socketPath);
        PlacementServiceWatcher watcher(&client);
        SettingsCatalog catalog(s.store, nullptr, &client);
        ScreenAssignments assignments(
            settings, staging, catalog,
            [&watcher] {
                return watcher.isRunning();
            },
            nullptr, &client);
        connect(&watcher, &PlacementServiceWatcher::runningChanged, &assignments,
                &ScreenAssignments::daemonRunningChanged);
        assignments.subscribeToDaemon();

        QSignalSpy statesSpy(&assignments, &ScreenAssignments::screenStatesChanged);
        QSignalSpy layoutSpy(&assignments, &ScreenAssignments::screenLayoutChanged);
        QSignalSpy stripSpy(&assignments, &ScreenAssignments::scrollingStripChanged);

        client.start();
        QTRY_COMPARE(assignments.screenStates().size(), 3);
        QVERIFY(statesSpy.count() >= 1);

        const QVariantMap dp1 = assignments.screenStates().at(0).toMap();
        QCOMPARE(dp1.value(QStringLiteral("screenId")).toString(), QStringLiteral("DP-1"));
        QCOMPARE(dp1.value(QStringLiteral("virtualDesktop")).toInt(), 1);
        QCOMPARE(dp1.value(QStringLiteral("activity")).toString(), QStringLiteral("act-1"));
        QCOMPARE(dp1.value(QStringLiteral("mode")).toInt(), 0);
        QCOMPARE(dp1.value(QStringLiteral("layoutsAvailable")).toBool(), true);
        QCOMPARE(dp1.value(QStringLiteral("layoutId")).toString(), snapId);
        QCOMPARE(dp1.value(QStringLiteral("layoutName")).toString(), QStringLiteral("Columns"));
        QCOMPARE(dp1.value(QStringLiteral("snappingLayoutId")).toString(), snapId);
        QCOMPARE(dp1.value(QStringLiteral("layoutIdExplicit")).toBool(), true);
        QVERIFY(!dp1.contains(QStringLiteral("tiledWindowCount")));

        const QVariantMap hdmi = assignments.screenStates().at(1).toMap();
        QCOMPARE(hdmi.value(QStringLiteral("screenId")).toString(), QStringLiteral("HDMI-A-1"));
        QCOMPARE(hdmi.value(QStringLiteral("virtualDesktop")).toInt(), 2);
        QCOMPARE(hdmi.value(QStringLiteral("mode")).toInt(), 1);
        // Preserved sibling slots across modes survive intact.
        QCOMPARE(hdmi.value(QStringLiteral("snappingLayoutId")).toString(), snapId);
        QCOMPARE(hdmi.value(QStringLiteral("scrollingTemplateId")).toString(), tmplId);
        QCOMPARE(hdmi.value(QStringLiteral("algorithmId")).toString(), QStringLiteral("bsp"));
        QCOMPARE(hdmi.value(QStringLiteral("algorithmIdExplicit")).toBool(), false);
        QCOMPARE(hdmi.value(QStringLiteral("tiledWindowCount")).toInt(), 2);

        const QVariantMap dp2 = assignments.screenStates().at(2).toMap();
        QCOMPARE(dp2.value(QStringLiteral("mode")).toInt(), 2);
        QCOMPARE(dp2.value(QStringLiteral("snappingLayoutId")).toString(), QString());
        QCOMPARE(dp2.value(QStringLiteral("activeScrollingTemplateId")).toString(), tmplId);
        QCOMPARE(dp2.value(QStringLiteral("scrollingTemplateExplicit")).toBool(), true);

        // The pages change the mode of the assignment, also while the user turned the placement off there.
        server.assignments.statesData[1].mode = QString(PhosphorPlacementIpc::Mode::Off);
        server.assignments.statesData[1].assignedMode = QString(PhosphorPlacementIpc::Mode::Tiling);
        server.assignments.statesData[1].tiledWindowCount = std::nullopt;
        assignments.scheduleRefresh();
        QTRY_VERIFY(!assignments.screenStates().at(1).toMap().contains(QStringLiteral("tiledWindowCount")));
        QCOMPARE(assignments.screenStates().at(1).toMap().value(QStringLiteral("mode")).toInt(), 1);
        layoutSpy.clear();

        // assignments.changed emits screenLayoutChanged and refreshes state.
        server.assignments.statesData[1].algorithmId = QStringLiteral("master");
        server.assignments.emitChanged({QStringLiteral("HDMI-A-1")});
        QTRY_COMPARE(layoutSpy.count(), 1);
        QTRY_COMPARE(assignments.screenStates().at(1).toMap().value(QStringLiteral("algorithmId")).toString(),
                     QStringLiteral("master"));

        // Failing assignments.states() preserves the last valid screenStates snapshot.
        const int callsBeforeFail = server.assignments.statesCalls;
        server.assignments.failStates = true;
        assignments.scheduleRefresh();
        QTRY_VERIFY(server.assignments.statesCalls > callsBeforeFail);
        QVERIFY(waitForFifoFence(client, this));
        QCOMPARE(assignments.screenStates().size(), 3);
        QCOMPARE(assignments.screenStates().at(1).toMap().value(QStringLiteral("algorithmId")).toString(),
                 QStringLiteral("master"));
        server.assignments.failStates = false;

        // strip.changed for an uncached screen must NOT trigger strip.get.
        const int getCallsBeforeUncached = server.strip.getCalls;
        server.strip.emitChanged(QStringLiteral("DP-1"));
        QVERIFY(waitForFifoFence(client, this));
        QCOMPARE(server.strip.getCalls, getCallsBeforeUncached);

        // Async stripPreview + blueprintProgress: first call returns empty and
        // populates cache asynchronously, emitting scrollingStripChanged.
        QVERIFY(assignments.stripPreview(QStringLiteral("DP-2")).isEmpty());
        QTRY_COMPARE(stripSpy.count(), 1);
        QCOMPARE(stripSpy.at(0).at(0).toString(), QStringLiteral("DP-2"));
        QCOMPARE(assignments.stripPreview(QStringLiteral("DP-2")).size(), 1);
        const QVariantMap bp = assignments.blueprintProgress(QStringLiteral("DP-2"));
        QCOMPARE(bp.value(QStringLiteral("total")).toInt(), 4);
        QCOMPARE(bp.value(QStringLiteral("used")).toInt(), 1);

        // strip.changed updates the cached strip.
        server.strip.stripByScreen[QStringLiteral("DP-2")] = QJsonObject{
            {QStringLiteral("visible"),
             QJsonArray{QJsonObject{{QStringLiteral("x"), 0.0},
                                    {QStringLiteral("y"), 0.0},
                                    {QStringLiteral("width"), 0.5},
                                    {QStringLiteral("height"), 1.0},
                                    {QStringLiteral("zoneNumber"), 1}},
                        QJsonObject{{QStringLiteral("x"), 0.5},
                                    {QStringLiteral("y"), 0.0},
                                    {QStringLiteral("width"), 0.5},
                                    {QStringLiteral("height"), 1.0},
                                    {QStringLiteral("zoneNumber"), 2}}}},
            {QStringLiteral("blueprint"), QJsonObject{{QStringLiteral("total"), 4}, {QStringLiteral("used"), 2}}}};
        server.strip.emitChanged(QStringLiteral("DP-2"));
        QTRY_COMPARE(assignments.stripPreview(QStringLiteral("DP-2")).size(), 2);
        QCOMPARE(assignments.blueprintProgress(QStringLiteral("DP-2")).value(QStringLiteral("used")).toInt(), 2);

        // Disconnect clears cached strip. Reconnect through PlacementServiceWatcher
        // restores m_stripCache once daemonRunning becomes true.
        server.stop();
        QTRY_VERIFY(!watcher.isRunning());
        QVERIFY(assignments.stripPreview(QStringLiteral("DP-2")).isEmpty());
        QVERIFY(assignments.blueprintProgress(QStringLiteral("DP-2")).isEmpty());
        QVERIFY(server.start());
        QTRY_VERIFY(watcher.isRunning());
        QTRY_COMPARE(assignments.stripPreview(QStringLiteral("DP-2")).size(), 2);
    }

    /// RunningWindows fetches settings.runningWindows() asynchronously, maps
    /// `{appId, title, windowClass}` via RulePickerOptions, reports errors as
    /// timedOut(), and drops stale in-flight replies.
    void runningWindows_asyncFetchErrorsAndStale()
    {
        TestIpcServer server;
        QVERIFY(server.start());
        const QJsonObject w1{{QStringLiteral("appId"), QStringLiteral("org.kde.konsole")},
                             {QStringLiteral("title"), QStringLiteral("Terminal")},
                             {QStringLiteral("windowClass"), QStringLiteral("Konsole")}};
        server.settings.runningWindowsData = QJsonArray{w1};

        PlacementIpcClient client(server.socketPath);
        RunningWindows part(
            [&client] {
                return client.isConnected();
            },
            nullptr, &client);
        QSignalSpy availableSpy(&part, &RunningWindows::available);
        QSignalSpy timedOutSpy(&part, &RunningWindows::timedOut);

        client.start();
        QTRY_VERIFY(client.isConnected());

        part.request();
        QTRY_COMPARE(availableSpy.count(), 1);
        const QVariantList list = availableSpy.takeFirst().at(0).toList();
        QCOMPARE(list.size(), 1);
        const QVariantMap first = list.at(0).toMap();
        QCOMPARE(first.value(QStringLiteral("rawWindowClass")).toString(), QStringLiteral("Konsole"));
        QCOMPARE(first.value(QStringLiteral("windowClass")).toString(), QStringLiteral("org.kde.konsole"));
        QCOMPARE(first.value(QStringLiteral("desktopFile")).toString(), QStringLiteral("org.kde.konsole"));
        QCOMPARE(first.value(QStringLiteral("appName")).toString(), QStringLiteral("konsole"));
        QCOMPARE(first.value(QStringLiteral("caption")).toString(), QStringLiteral("Terminal"));
        QCOMPARE(part.cached(), list);

        // Stale in-flight reply: defer first request, send second request with
        // new window, then complete deferred first request.
        server.settings.deferNextRunningWindows = true;
        part.request();
        QTRY_COMPARE(server.settings.deferredRunningWindows.size(), std::size_t{1});

        const QJsonObject w2{{QStringLiteral("appId"), QStringLiteral("org.kde.dolphin")},
                             {QStringLiteral("title"), QStringLiteral("Files")},
                             {QStringLiteral("windowClass"), QStringLiteral("Dolphin")}};
        server.settings.runningWindowsData = QJsonArray{w2};
        part.request();
        QTRY_COMPARE(availableSpy.count(), 1);
        QCOMPARE(part.cached().at(0).toMap().value(QStringLiteral("appName")).toString(), QStringLiteral("dolphin"));

        server.settings.deferredRunningWindows.front().finish(QJsonArray{w1});
        server.settings.deferredRunningWindows.pop_front();
        QVERIFY(waitForFifoFence(client, this));
        QCOMPARE(availableSpy.count(), 1);
        QCOMPARE(part.cached().at(0).toMap().value(QStringLiteral("appName")).toString(), QStringLiteral("dolphin"));

        // Error reply (e.g. NO_COMPOSITOR) emits timedOut() and clears cache.
        server.settings.failRunningWindows = true;
        part.request();
        QTRY_COMPARE(timedOutSpy.count(), 1);
        QVERIFY(part.cached().isEmpty());
    }

    /// RuleLookups::install caches rules.status().windowRulesHeldOnRenumber
    /// asynchronously and refreshes it on rules.changed so RuleController's
    /// renumberDesktops honors it without blocking.
    void ruleLookups_cachesWindowRulesHeldAsync()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        CatalogStore s;
        TestIpcServer server;
        QVERIFY(server.start());
        server.rules.heldOnRenumber = true;

        PlacementIpcClient client(server.socketPath);
        SettingsCatalog catalog(s.store, nullptr, &client);
        MonitorScope scope([] {
            return QVariantList{};
        });
        NamedWorkspaces workspaces(
            settings,
            [] {
                return false;
            },
            16);
        PhosphorAnimationShaders::AnimationShaderRegistry animationShaders;
        AnimationsPageController animations(&animationShaders, &settings);
        PhosphorShaders::ShaderRegistry overlayShaders;
        PhosphorSurfaceShaders::SurfaceShaderRegistry surfaceShaders;
        RuleController controller(QStringLiteral("placement:rules"), &s.rules);

        RuleLookups::install(controller,
                             {
                                 .catalog = catalog,
                                 .scope = scope,
                                 .workspaces = workspaces,
                                 .settings = settings,
                                 .layouts = s.layouts,
                                 .animationShaders = animationShaders,
                                 .animations = animations,
                                 .overlayShaders = overlayShaders,
                                 .surfaceShaders = surfaceShaders,
                                 .ipc = &client,
                             });

        client.start();
        QTRY_VERIFY(client.isConnected());
        QTRY_VERIFY(server.rules.statusCalls >= 1);
        QVERIFY(waitForFifoFence(client, this));

        // Add a window-targeting rule on desktop 3.
        PhosphorRules::Rule windowRule;
        windowRule.id = QUuid::createUuid();
        windowRule.name = QStringLiteral("Float on desktop 3");
        windowRule.match = PhosphorRules::MatchExpression::makeLeaf(PhosphorRules::Field::VirtualDesktop,
                                                                    PhosphorRules::Operator::Equals, 3);
        PhosphorRules::RuleAction floatAction;
        floatAction.type = QString(PhosphorEngineRules::ActionType::Float);
        windowRule.actions = {floatAction};
        controller.model()->setRules({windowRule});

        // With heldOnRenumber == true, removing desktop 1 leaves the window
        // rule's desktop untouched at 3.
        const PhosphorEngine::DesktopRemap remap =
            PhosphorEngine::DesktopRemap::fromIds({QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c")},
                                                  {QStringLiteral("b"), QStringLiteral("c")});
        controller.renumberDesktops(remap);
        QCOMPARE(controller.model()->rules().at(0).match.predicate().value.toInt(), 3);

        // Flip heldOnRenumber to false via rules.changed -> now renumber moves
        // desktop 3 to desktop 2.
        const int callsBefore = server.rules.statusCalls;
        server.rules.heldOnRenumber = false;
        server.rules.emitChanged();
        QTRY_VERIFY(server.rules.statusCalls > callsBefore);
        QVERIFY(waitForFifoFence(client, this));
        controller.renumberDesktops(remap);
        QCOMPARE(controller.model()->rules().at(0).match.predicate().value.toInt(), 2);

        RuleLookups::clear(controller);
    }

    /// Flipping windowRulesHeldOnRenumber simultaneously with desktops.changed
    /// (without emitting rules.changed first) must still be observed by
    /// RuleController::renumberDesktops because WindowRulesHeldMirror queries
    /// fresh rules.status() asynchronously before renumbering.
    void ruleLookups_desktopRenumberQueriesFreshHeldState()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        CatalogStore s;
        TestIpcServer server;
        QVERIFY(server.start());
        server.rules.heldOnRenumber = false;
        server.desktops.desktopsData = PhosphorPlacementIpc::listToJson(QList<PhosphorPlacementIpc::DesktopInfo>{
            {.number = 1, .id = QStringLiteral("a"), .name = QStringLiteral("One"), .current = {}},
            {.number = 2, .id = QStringLiteral("b"), .name = QStringLiteral("Two"), .current = {}},
            {.number = 3, .id = QStringLiteral("c"), .name = QStringLiteral("Three"), .current = {}},
        });

        PlacementIpcClient client(server.socketPath);
        SettingsCatalog catalog(s.store, nullptr, &client);
        catalog.subscribeToDaemon();
        MonitorScope scope([] {
            return QVariantList{};
        });
        NamedWorkspaces workspaces(
            settings,
            [] {
                return false;
            },
            16);
        PhosphorAnimationShaders::AnimationShaderRegistry animationShaders;
        AnimationsPageController animations(&animationShaders, &settings);
        PhosphorShaders::ShaderRegistry overlayShaders;
        PhosphorSurfaceShaders::SurfaceShaderRegistry surfaceShaders;
        RuleController controller(QStringLiteral("placement:rules"), &s.rules);

        RuleLookups::install(controller,
                             {
                                 .catalog = catalog,
                                 .scope = scope,
                                 .workspaces = workspaces,
                                 .settings = settings,
                                 .layouts = s.layouts,
                                 .animationShaders = animationShaders,
                                 .animations = animations,
                                 .overlayShaders = overlayShaders,
                                 .surfaceShaders = surfaceShaders,
                                 .ipc = &client,
                             });

        client.start();
        QTRY_COMPARE(catalog.virtualDesktopCount(), 3);
        QTRY_VERIFY(server.rules.statusCalls >= 1);
        QVERIFY(waitForFifoFence(client, this));

        // Add a window-targeting rule on desktop 3.
        PhosphorRules::Rule windowRule;
        windowRule.id = QUuid::createUuid();
        windowRule.name = QStringLiteral("Float on desktop 3");
        windowRule.match = PhosphorRules::MatchExpression::makeLeaf(PhosphorRules::Field::VirtualDesktop,
                                                                    PhosphorRules::Operator::Equals, 3);
        PhosphorRules::RuleAction floatAction;
        floatAction.type = QString(PhosphorEngineRules::ActionType::Float);
        windowRule.actions = {floatAction};
        controller.model()->setRules({windowRule});

        // Flip heldOnRenumber to true WITHOUT sending rules.changed, and
        // simultaneously remove desktop 1 via desktops.changed.
        const int statusCallsBefore = server.rules.statusCalls;
        server.rules.heldOnRenumber = true;
        server.desktops.desktopsData = PhosphorPlacementIpc::listToJson(QList<PhosphorPlacementIpc::DesktopInfo>{
            {.number = 1, .id = QStringLiteral("b"), .name = QStringLiteral("Two"), .current = {}},
            {.number = 2, .id = QStringLiteral("c"), .name = QStringLiteral("Three"), .current = {}},
        });
        server.desktops.emitChanged();

        // Wait for the fresh rules.status() query triggered by desktopsRenumbered.
        QTRY_VERIFY(server.rules.statusCalls > statusCallsBefore);
        QVERIFY(waitForFifoFence(client, this));

        // Because the fresh rules.status() read returned held == true before
        // renumberDesktops ran, the window rule stayed at desktop 3.
        QCOMPARE(catalog.virtualDesktopCount(), 2);
        QCOMPARE(controller.model()->rules().at(0).match.predicate().value.toInt(), 3);

        RuleLookups::clear(controller);
    }

    /// Disconnecting while a desktop-renumber rules.status() call is in flight
    /// flushes the queued remap once with cached state, ignores the stale
    /// reply generation, and recovers cleanly on reconnect.
    void ruleLookups_disconnectDuringPendingRemapIgnoresStaleReply()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        CatalogStore s;
        TestIpcServer server;
        QVERIFY(server.start());
        server.rules.heldOnRenumber = false;
        server.desktops.desktopsData = PhosphorPlacementIpc::listToJson(QList<PhosphorPlacementIpc::DesktopInfo>{
            {.number = 1, .id = QStringLiteral("a"), .name = QStringLiteral("One"), .current = {}},
            {.number = 2, .id = QStringLiteral("b"), .name = QStringLiteral("Two"), .current = {}},
            {.number = 3, .id = QStringLiteral("c"), .name = QStringLiteral("Three"), .current = {}},
        });

        PlacementIpcClient client(server.socketPath);
        SettingsCatalog catalog(s.store, nullptr, &client);
        catalog.subscribeToDaemon();
        MonitorScope scope([] {
            return QVariantList{};
        });
        NamedWorkspaces workspaces(
            settings,
            [] {
                return false;
            },
            16);
        PhosphorAnimationShaders::AnimationShaderRegistry animationShaders;
        AnimationsPageController animations(&animationShaders, &settings);
        PhosphorShaders::ShaderRegistry overlayShaders;
        PhosphorSurfaceShaders::SurfaceShaderRegistry surfaceShaders;
        RuleController controller(QStringLiteral("placement:rules"), &s.rules);

        RuleLookups::install(controller,
                             {
                                 .catalog = catalog,
                                 .scope = scope,
                                 .workspaces = workspaces,
                                 .settings = settings,
                                 .layouts = s.layouts,
                                 .animationShaders = animationShaders,
                                 .animations = animations,
                                 .overlayShaders = overlayShaders,
                                 .surfaceShaders = surfaceShaders,
                                 .ipc = &client,
                             });

        client.start();
        QTRY_COMPARE(catalog.virtualDesktopCount(), 3);
        QTRY_VERIFY(server.rules.statusCalls >= 1);
        QVERIFY(waitForFifoFence(client, this));

        PhosphorRules::Rule windowRule;
        windowRule.id = QUuid::createUuid();
        windowRule.name = QStringLiteral("Float on desktop 3");
        windowRule.match = PhosphorRules::MatchExpression::makeLeaf(PhosphorRules::Field::VirtualDesktop,
                                                                    PhosphorRules::Operator::Equals, 3);
        PhosphorRules::RuleAction floatAction;
        floatAction.type = QString(PhosphorEngineRules::ActionType::Float);
        windowRule.actions = {floatAction};
        controller.model()->setRules({windowRule});

        // Defer the fresh rules.status() call triggered by desktops.changed,
        // then stop the server while that call is still in flight.
        server.rules.deferNextStatus = true;
        server.desktops.desktopsData = PhosphorPlacementIpc::listToJson(QList<PhosphorPlacementIpc::DesktopInfo>{
            {.number = 1, .id = QStringLiteral("b"), .name = QStringLiteral("Two"), .current = {}},
            {.number = 2, .id = QStringLiteral("c"), .name = QStringLiteral("Three"), .current = {}},
        });
        server.desktops.emitChanged();
        QTRY_COMPARE(server.rules.deferredStatus.size(), std::size_t{1});

        // Stopping the server invalidates the in-flight generation and flushes
        // the queued remap once with cached held == false (3 -> 2).
        server.stop();
        server.rules.deferredStatus.clear();
        QTRY_VERIFY(!client.isConnected());
        QTRY_COMPARE(controller.model()->rules().at(0).match.predicate().value.toInt(), 2);

        // Reconnect with heldOnRenumber = true and remove desktop 1 again.
        // The rule stays at desktop 2, proving m_remapInFlight recovered.
        server.rules.heldOnRenumber = true;
        server.desktops.desktopsData = PhosphorPlacementIpc::listToJson(QList<PhosphorPlacementIpc::DesktopInfo>{
            {.number = 1, .id = QStringLiteral("c"), .name = QStringLiteral("Three"), .current = {}},
        });
        QVERIFY(server.start());
        QTRY_VERIFY(client.isConnected());
        QTRY_COMPARE(catalog.virtualDesktopCount(), 1);
        QVERIFY(waitForFifoFence(client, this));
        QCOMPARE(controller.model()->rules().at(0).match.predicate().value.toInt(), 2);

        RuleLookups::clear(controller);
    }
};

QTEST_MAIN(TestPlacementIpcConsumers)
#include "test_placement_ipc_consumers.moc"
