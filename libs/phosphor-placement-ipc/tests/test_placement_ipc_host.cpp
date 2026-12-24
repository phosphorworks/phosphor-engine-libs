// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The targets of an engine without a display, as a client on a socket sees
// them.

#include <PhosphorPlacementIpc/Names.h>
#include <PhosphorPlacementIpc/PlacementIpcHost.h>
#include <PhosphorPlacementIpc/PlacementTypes.h>

#include <PhosphorEngineRules/MatchFields.h>
#include <PhosphorEngineRules/Registration.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/TilingService.h>
#include <PhosphorEngineRuntime/WindowTracker.h>
#include <PhosphorIpc/IpcAccess.h>
#include <PhosphorIpc/IpcClient.h>
#include <PhosphorIpc/IpcRouter.h>
#include <PhosphorLayer/ILayerShellTransport.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorRules/FieldRegistry.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorScreens/IPhysicalScreenSource.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorScreens/VirtualScreen.h>
#include <PhosphorWorkspaces/IActivityBackend.h>
#include <PhosphorWorkspaces/IVirtualDesktopBackend.h>
#include <PhosphorZones/AssignmentEntry.h>
#include <PhosphorZones/LayoutRegistry.h>

#include <QCoreApplication>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QRect>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QStringList>
#include <QTemporaryDir>
#include <QTest>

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

    // The schema tells everything about each function and event.
    void everythingHasADescription()
    {
        QCOMPARE(m_router->functionsWithoutClass(), QStringList());
        QCOMPARE(m_router->withoutDescription(), QStringList());
        QStringList targets = m_router->listTargets();
        targets.sort();
        QCOMPARE(targets,
                 QStringList({QString(Target::Desktops), QString(Target::Placement), QString(Target::Screens)}));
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

    // `managedScreens` has the screens of both engines.
    void statusOfAScrollingScreen()
    {
        m_runtime->settings()->setScrollingEnabled(true);
        PhosphorZones::AssignmentEntry entry;
        entry.mode = PhosphorZones::AssignmentEntry::Scrolling;
        m_runtime->layoutManager()->setAssignmentEntryDirect(kScreenB, 0, QString(), entry);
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
        QCOMPARE(m_router->listTargets().size(), 3);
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
    void subscribe(QLatin1StringView target, QLatin1StringView event)
    {
        // Nothing of the start comes as an event.
        QCoreApplication::processEvents();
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

    const QString kWindow = QStringLiteral("org.example.app|1");
    QTemporaryDir m_dataDir;
    std::unique_ptr<QTemporaryDir> m_dir;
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
