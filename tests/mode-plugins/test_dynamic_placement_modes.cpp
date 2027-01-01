// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngine/PlacementEngineBase.h>
#include <PhosphorEngine/PlacementModeDescriptor.h>
#include <PhosphorEngine/PlacementModePluginLoader.h>
#include <PhosphorEngine/PlacementModeRegistry.h>
#include <PhosphorEngineRules/ActionParams.h>
#include <PhosphorEngineRules/ActionTypes.h>
#include <PhosphorEngineRules/MatchFields.h>
#include <PhosphorEngineRules/Registration.h>
#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/RuleService.h>
#include <PhosphorEngineRuntime/ScreenModeRouter.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/ShortcutManager.h>
#include <PhosphorEngineRuntime/TilingService.h>
#include <PhosphorEngineRuntime/Utils.h>
#include <PhosphorEngineRuntime/WindowTracker.h>
#include <PhosphorIpc/IpcAccess.h>
#include <PhosphorIpc/IpcClient.h>
#include <PhosphorIpc/IpcRouter.h>
#include <PhosphorLayer/ILayerShellTransport.h>
#include <PhosphorLayoutApi/ModeId.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorPlacementIpc/Names.h>
#include <PhosphorPlacementIpc/PlacementIpcHost.h>
#include <PhosphorPlacementIpc/PlacementTypes.h>
#include <PhosphorProtocol/ServiceConstants.h>
#include <PhosphorProtocol/WindowTypeEnum.h>
#include <PhosphorRules/FieldRegistry.h>
#include <PhosphorRules/MatchExpression.h>
#include <PhosphorRules/Rule.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorScreens/IPhysicalScreenSource.h>
#include <PhosphorShortcuts/IBackend.h>
#include <PhosphorWorkspaces/IVirtualDesktopBackend.h>
#include <PhosphorZones/LayoutRegistry.h>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QRect>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QUuid>
#include <QtTest/QtTest>

#include <dlfcn.h>

#include <memory>
#include <optional>
#include <utility>

namespace {

using PhosphorEngine::LayoutSupport;
using PhosphorEngine::PlacementModeDescriptor;
using PhosphorEngine::PlacementModeDragModel;
using PhosphorEngine::PlacementModePluginLoader;
using PhosphorEngine::PlacementModeRegistry;
using PhosphorEngine::RejectedModePlugin;
using PhosphorEngineRuntime::EngineRuntime;
using PhosphorIpc::IpcAccess;
using PhosphorIpc::IpcCallInfo;
using PhosphorIpc::IpcClient;
using PhosphorIpc::IpcReply;
using PhosphorIpc::IpcRouter;
using PhosphorPlacementIpc::HostOptions;
using PhosphorPlacementIpc::PlacementIpcHost;
using PhosphorPlacementIpc::PlacementStatus;
using PhosphorScreens::IPhysicalScreenSource;
using PhosphorScreens::PhysicalScreen;
namespace IpcTarget = PhosphorPlacementIpc::Target;
namespace IpcEvent = PhosphorPlacementIpc::Event;
namespace IpcError = PhosphorPlacementIpc::Error;

const QString kScreen = QStringLiteral("Acme:DisplayA:1001");

class SingleScreenSource final : public IPhysicalScreenSource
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

class FixedDesktopBackend final : public PhosphorWorkspaces::IVirtualDesktopBackend
{
public:
    explicit FixedDesktopBackend(int count)
    {
        for (int i = 1; i <= count; ++i) {
            m_snapshot.desktops.append(PhosphorWorkspaces::DesktopEntry{
                .position = i - 1,
                .id = QStringLiteral("desktop-%1").arg(i),
                .name = QStringLiteral("Desktop %1").arg(i),
            });
        }
        m_snapshot.currentId = QStringLiteral("desktop-1");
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

class StubShortcutBackend final : public PhosphorShortcuts::IBackend
{
    Q_OBJECT
public:
    void registerShortcut(const QString& id, const QKeySequence&, const QKeySequence& currentSeq, const QString&,
                          bool = true) override
    {
        m_registered.insert(id, currentSeq);
    }

    void updateShortcut(const QString& id, const QKeySequence&, const QKeySequence& newTrigger) override
    {
        m_registered.insert(id, newTrigger);
    }

    void unregisterShortcut(const QString& id) override
    {
        m_registered.remove(id);
    }

    void flush() override
    {
        Q_EMIT ready();
    }

    void trigger(const QString& id)
    {
        Q_EMIT activated(id);
    }

    QHash<QString, QKeySequence> m_registered;
};

bool copyPlugin(const QString& sourceDir, const QString& fileName, const QString& destDir)
{
    const QString src = QDir(sourceDir).filePath(fileName);
    const QString dst = QDir(destDir).filePath(fileName);
    QFile::remove(dst);
    return QFile::copy(src, dst);
}

bool isLibraryLoadedInProcess(const QString& filePath)
{
    const QByteArray encoded = QFile::encodeName(filePath);
    void* handle = dlopen(encoded.constData(), RTLD_NOW | RTLD_NOLOAD);
    if (!handle) {
        return false;
    }
    dlclose(handle);
    return true;
}

struct SavedEnv
{
    QByteArray name;
    bool wasSet = false;
    QByteArray value;

    static SavedEnv save(const char* varName)
    {
        SavedEnv env;
        env.name = QByteArray(varName);
        env.wasSet = qEnvironmentVariableIsSet(varName);
        if (env.wasSet) {
            env.value = qgetenv(varName);
        }
        return env;
    }

    void restore() const
    {
        if (wasSet) {
            qputenv(name.constData(), value);
        } else {
            qunsetenv(name.constData());
        }
    }
};

struct DynamicWorld
{
    QTemporaryDir tempDir;
    QString pluginDir;
    QList<SavedEnv> savedEnv;
    QPointer<StubShortcutBackend> shortcutBackend;
    std::unique_ptr<EngineRuntime> runtime;
    std::unique_ptr<PlacementIpcHost> host;
    std::unique_ptr<IpcRouter> router;
    std::unique_ptr<IpcClient> client;
    QList<QPair<QString, QJsonObject>> events;

    bool start(const QStringList& corePlugins, const QStringList& fixturePlugins, const QStringList& hostCapabilities)
    {
        if (!tempDir.isValid()) {
            return false;
        }
        for (const char* const name : {"CONFIG", "DATA", "STATE", "CACHE"}) {
            const QString path = QDir(tempDir.path()).filePath(QString::fromLatin1(name));
            if (!QDir().mkpath(path)) {
                return false;
            }
            const QByteArray var = QByteArray("XDG_") + name + "_HOME";
            savedEnv.append(SavedEnv::save(var.constData()));
            qputenv(var.constData(), path.toUtf8());
        }

        pluginDir = QDir(tempDir.path()).filePath(QStringLiteral("plugins"));
        if (!QDir().mkpath(pluginDir)) {
            return false;
        }
        for (const QString& fileName : corePlugins) {
            if (!copyPlugin(QStringLiteral(PHOSPHOR_CORE_MODE_PLUGIN_DIR), fileName, pluginDir)) {
                return false;
            }
        }
        for (const QString& fileName : fixturePlugins) {
            if (!copyPlugin(QStringLiteral(PHOSPHOR_FIXTURE_MODE_PLUGIN_DIR), fileName, pluginDir)) {
                return false;
            }
        }

        EngineRuntime::Platform platform;
        platform.layerShell = std::make_unique<StubLayerShellTransport>();
        platform.physicalScreens = std::make_unique<SingleScreenSource>();
        platform.desktops = std::make_unique<FixedDesktopBackend>(3);
        platform.shortcutBackends = [this]() -> std::unique_ptr<PhosphorShortcuts::IBackend> {
            auto backend = std::make_unique<StubShortcutBackend>();
            shortcutBackend = backend.get();
            return backend;
        };
        platform.useGeometrySensors = false;
        platform.discoverModePlugins = true;
        platform.pluginSearchDirs = {pluginDir};
        platform.hostCapabilities = hostCapabilities;

        runtime = std::make_unique<EngineRuntime>(std::move(platform));
        if (!runtime->init()) {
            return false;
        }
        runtime->start();
        QCoreApplication::processEvents();

        HostOptions hostOpts;
        hostOpts.hostName = QStringLiteral("dynamic-test");
        hostOpts.hostVersion = QStringLiteral("0.1");

        host = std::make_unique<PlacementIpcHost>(runtime.get(), hostOpts);
        router = std::make_unique<IpcRouter>();
        router->setAccessCheck([this](const IpcCallInfo& call) {
            return host->hasTarget(call.target) ? host->checkAccess(call) : IpcAccess{};
        });
        if (!host->registerOn(*router)) {
            return false;
        }
        const QString sockPath = tempDir.filePath(QStringLiteral("placement.sock"));
        if (!router->start(sockPath)) {
            return false;
        }
        host->setSessionLocked(false);

        client = std::make_unique<IpcClient>();
        if (!client->connectToServer(sockPath)) {
            return false;
        }
        QObject::connect(client.get(), &IpcClient::eventReceived, client.get(),
                         [this](qint64, const QString& target, const QString& event, const QJsonArray& args) {
                             events.append({target + QLatin1Char('.') + event, args.at(0).toObject()});
                         });
        return true;
    }

    ~DynamicWorld()
    {
        client.reset();
        host.reset();
        router.reset();
        if (runtime) {
            runtime->stop();
        }
        runtime.reset();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        for (const SavedEnv& env : std::as_const(savedEnv)) {
            env.restore();
        }
    }

    IpcReply call(QLatin1StringView target, const QString& function, const QJsonArray& args = {})
    {
        std::optional<IpcReply> answer;
        client->call(QString(target), function, args, [&answer](const IpcReply& reply) {
            answer = reply;
        });
        if (!QTest::qWaitFor([&answer] {
                return answer.has_value();
            })) {
            qFatal("IPC call timed out: %s.%s", target.data(), qPrintable(function));
        }
        return *answer;
    }

    IpcReply subscribe(QLatin1StringView target, QLatin1StringView signalName)
    {
        std::optional<IpcReply> answer;
        client->subscribe(QString(target), QString(signalName), [&answer](const IpcReply& reply) {
            answer = reply;
        });
        if (!QTest::qWaitFor([&answer] {
                return answer.has_value();
            })) {
            qFatal("IPC subscribe timed out: %s.%s", target.data(), signalName.data());
        }
        return *answer;
    }

    QString openWindow(const QString& instanceId, const QString& title)
    {
        namespace Key = PhosphorProtocol::Service::WindowMetadataKey;
        QVariantMap extended;
        extended.insert(QString(Key::Width), 800);
        extended.insert(QString(Key::Height), 600);
        extended.insert(QString(Key::PositionX), 100);
        extended.insert(QString(Key::PositionY), 100);
        const QString app = QStringLiteral("org.example.editor");
        runtime->windowTracker()->setWindowMetadata(instanceId, app, app, title, QString(), 100, 1, QString(),
                                                    static_cast<int>(PhosphorProtocol::WindowType::Normal), extended);
        const QString windowId = QStringLiteral("%1|%2").arg(app, instanceId);
        runtime->windowTracker()->setFrameGeometry(windowId, 100, 100, 800, 600);
        runtime->tilingService()->windowOpened(windowId, kScreen, 0, 0);
        runtime->windowTracker()->windowActivated(windowId, kScreen);
        QCoreApplication::processEvents();
        return windowId;
    }
};

class TestDynamicPlacementModes : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        QVERIFY(m_dataDir.isValid());
        const QString algorithms = m_dataDir.path() + QStringLiteral("/phosphor-works/algorithms");
        QVERIFY(QDir().mkpath(algorithms));
        for (const QString& name : {QStringLiteral("/bsp.luau"), QStringLiteral("/columns.luau")}) {
            QVERIFY(QFile::copy(QStringLiteral(PHOSPHOR_ENGINE_DATA_DIR "/algorithms") + name, algorithms + name));
        }
        m_savedXdgDataDirs = SavedEnv::save("XDG_DATA_DIRS");
        const QByteArray newDataDirs = m_savedXdgDataDirs.wasSet && !m_savedXdgDataDirs.value.isEmpty()
            ? m_dataDir.path().toUtf8() + QByteArrayLiteral(":") + m_savedXdgDataDirs.value
            : m_dataDir.path().toUtf8();
        qputenv("XDG_DATA_DIRS", newDataDirs);
        PhosphorPaths::setAppDirectoryName(QStringLiteral("test-dynamic-placement-modes"));
        PhosphorEngineRules::registerAllActions(PhosphorRules::ActionRegistry::instance());
        PhosphorEngineRules::registerPlacementFields(PhosphorRules::FieldRegistry::instance());
    }

    void cleanupTestCase()
    {
        m_savedXdgDataDirs.restore();
    }

    void validateMetadataEdgeCases()
    {
        const QJsonObject base{
            {QStringLiteral("Id"), QStringLiteral("sample-mode")},
            {QStringLiteral("ApiVersion"), PlacementModeDescriptor::CurrentApiVersion},
            {QStringLiteral("Name"), QStringLiteral("Sample Mode")},
            {QStringLiteral("Description"), QStringLiteral("A test mode")},
            {QStringLiteral("Icon"), QStringLiteral("view-grid")},
            {QStringLiteral("Order"), 45},
            {QStringLiteral("LayoutIdPrefix"), QStringLiteral("sample-mode:")},
            {QStringLiteral("LayoutSupport"), QStringLiteral("placement")},
            {QStringLiteral("DragModel"), QStringLiteral("dragInsert")},
            {QStringLiteral("RequiresHostCapabilities"), QJsonArray{QStringLiteral("tiling")}},
            {QStringLiteral("OptionalHostCapabilities"), QJsonArray{QStringLiteral("overview")}},
            {QStringLiteral("SettingsModuleId"), QStringLiteral("placement")},
            {QStringLiteral("DefaultEnabled"), true},
            {QStringLiteral("FallbackEligible"), false},
        };

        const auto ok = PlacementModePluginLoader::parseAndValidateMetaData(base, {QStringLiteral("tiling")});
        QVERIFY2(ok.has_value(), ok.has_value() ? "" : qPrintable(ok.error()));
        QCOMPARE(ok->id, QStringLiteral("sample-mode"));
        QCOMPARE(ok->order, 45);
        QCOMPARE(ok->layoutSupport, LayoutSupport::Placement);
        QCOMPARE(ok->dragModel, PlacementModeDragModel::DragInsert);
        QCOMPARE(ok->requiresHostCapabilities, QStringList{QStringLiteral("tiling")});

        // Missing required host capability fails before dlopen.
        const auto missingCap = PlacementModePluginLoader::parseAndValidateMetaData(base, {});
        QVERIFY(!missingCap.has_value());
        QVERIFY(missingCap.error().contains(QLatin1StringView("tiling")));

        // Invalid ID (uppercase / underscore) is rejected.
        QJsonObject badId = base;
        badId.insert(QStringLiteral("Id"), QStringLiteral("Bad_Mode"));
        QVERIFY(!PlacementModePluginLoader::parseAndValidateMetaData(badId, {QStringLiteral("tiling")}).has_value());

        // Wrong ApiVersion is rejected.
        QJsonObject badApi = base;
        badApi.insert(QStringLiteral("ApiVersion"), PlacementModeDescriptor::CurrentApiVersion + 1);
        QVERIFY(!PlacementModePluginLoader::parseAndValidateMetaData(badApi, {QStringLiteral("tiling")}).has_value());

        // Unsupported LayoutSupport / DragModel values are rejected.
        QJsonObject badLayout = base;
        badLayout.insert(QStringLiteral("LayoutSupport"), QStringLiteral("unknown"));
        QVERIFY(
            !PlacementModePluginLoader::parseAndValidateMetaData(badLayout, {QStringLiteral("tiling")}).has_value());

        QJsonObject badDrag = base;
        badDrag.insert(QStringLiteral("DragModel"), QStringLiteral("teleport"));
        QVERIFY(!PlacementModePluginLoader::parseAndValidateMetaData(badDrag, {QStringLiteral("tiling")}).has_value());
    }

    void defaultSearchPathsPriority()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString seamOverride = dir.filePath(QStringLiteral("env-seam"));
        const QString suiteDev = dir.filePath(QStringLiteral("suite-dev"));
        const QString dataHome = dir.filePath(QStringLiteral("xdg-data"));
        const QString appPrivate = dir.filePath(QStringLiteral("app-private/plugins/placement-engine"));

        const SavedEnv prevSeam = SavedEnv::save(PlacementModePluginLoader::PluginDirVariable);
        const SavedEnv prevSuite = SavedEnv::save(PhosphorRegistry::PluginCatalog::DevelopmentPathVariable);
        const SavedEnv prevData = SavedEnv::save("XDG_DATA_HOME");
        const auto restoreGuard = qScopeGuard([&] {
            prevSeam.restore();
            prevSuite.restore();
            prevData.restore();
        });

        qputenv(PlacementModePluginLoader::PluginDirVariable,
                (seamOverride + QStringLiteral(":relative/ignored:") + seamOverride).toUtf8());
        qputenv(PhosphorRegistry::PluginCatalog::DevelopmentPathVariable, suiteDev.toUtf8());
        qputenv("XDG_DATA_HOME", dataHome.toUtf8());

        const auto paths = PlacementModePluginLoader::defaultSearchPaths(appPrivate);

        QVERIFY(paths.size() >= 4);
        QCOMPARE(paths.at(0).directory, QDir::cleanPath(seamOverride));
        QCOMPARE(paths.at(1).directory, QDir::cleanPath(suiteDev + QStringLiteral("/placement-engine")));
        QCOMPARE(paths.at(2).directory,
                 QDir::cleanPath(dataHome + QStringLiteral("/phosphor-works/plugins/placement-engine")));
        QCOMPARE(paths.at(3).directory, QDir::cleanPath(appPrivate));
    }

    void duplicatePluginPrecedence()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString highDir = dir.filePath(QStringLiteral("high"));
        const QString lowDir = dir.filePath(QStringLiteral("low"));
        QVERIFY(QDir().mkpath(highDir));
        QVERIFY(QDir().mkpath(lowDir));
        QVERIFY(copyPlugin(QStringLiteral(PHOSPHOR_FIXTURE_MODE_PLUGIN_DIR), QStringLiteral("fixture_monocle_mode.so"),
                           highDir));
        QVERIFY(copyPlugin(QStringLiteral(PHOSPHOR_FIXTURE_MODE_PLUGIN_DIR), QStringLiteral("fixture_monocle_mode.so"),
                           lowDir));

        {
            PlacementModePluginLoader::Options opts;
            opts.searchDirectories = {highDir, lowDir};
            PlacementModePluginLoader loader(opts);
            PlacementModeRegistry registry;
            QCOMPARE(loader.scanAndLoad(registry), 1);
            QCOMPARE(loader.loadedPluginIds(), QStringList{QStringLiteral("monocle")});
            const auto offered = loader.catalog().plugins();
            QCOMPARE(offered.size(), 1);
            QCOMPARE(QFileInfo(offered.first().filePath).absolutePath(), QDir(highDir).absolutePath());
        }

        {
            PlacementModePluginLoader::Options opts;
            opts.searchDirectories = {lowDir, highDir};
            PlacementModePluginLoader loader(opts);
            PlacementModeRegistry registry;
            QCOMPARE(loader.scanAndLoad(registry), 1);
            QCOMPARE(loader.loadedPluginIds(), QStringList{QStringLiteral("monocle")});
            const auto offered = loader.catalog().plugins();
            QCOMPARE(offered.size(), 1);
            QCOMPARE(QFileInfo(offered.first().filePath).absolutePath(), QDir(lowDir).absolutePath());
        }
    }

    void explicitEmptySearchDirsScanNothing()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QVERIFY(copyPlugin(QStringLiteral(PHOSPHOR_CORE_MODE_PLUGIN_DIR), QStringLiteral("snapping.so"), dir.path()));
        const QString seamSubdir = QDir(dir.path()).filePath(QString(PlacementModePluginLoader::SeamName));
        QVERIFY(QDir().mkpath(seamSubdir));
        QVERIFY(copyPlugin(QStringLiteral(PHOSPHOR_CORE_MODE_PLUGIN_DIR), QStringLiteral("snapping.so"), seamSubdir));

        const SavedEnv prevSeam = SavedEnv::save(PlacementModePluginLoader::PluginDirVariable);
        const SavedEnv prevDev = SavedEnv::save(PhosphorRegistry::PluginCatalog::DevelopmentPathVariable);
        const auto restoreGuard = qScopeGuard([&] {
            prevSeam.restore();
            prevDev.restore();
        });
        qputenv(PlacementModePluginLoader::PluginDirVariable, dir.path().toUtf8());
        qputenv(PhosphorRegistry::PluginCatalog::DevelopmentPathVariable, dir.path().toUtf8());

        PlacementModePluginLoader::Options opts;
        opts.searchDirectories = {QString()};
        opts.hostCapabilities = {QStringLiteral("zones")};
        PlacementModePluginLoader loader(opts);
        PlacementModeRegistry registry;
        QCOMPARE(loader.scanAndLoad(registry), 0);
        QVERIFY(loader.loadedPluginIds().isEmpty());
        QVERIFY(registry.modeIds().isEmpty());
        QVERIFY(loader.rejectedPlugins().isEmpty());
    }

    void runtimeDynamicPluginReentry()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QList<SavedEnv> envGuardList;
        const auto restoreAll = qScopeGuard([&] {
            for (const SavedEnv& env : std::as_const(envGuardList)) {
                env.restore();
            }
        });
        for (const char* const name : {"CONFIG", "DATA", "STATE", "CACHE"}) {
            const QString path = QDir(dir.path()).filePath(QString::fromLatin1(name));
            QVERIFY(QDir().mkpath(path));
            const QByteArray var = QByteArray("XDG_") + name + "_HOME";
            envGuardList.append(SavedEnv::save(var.constData()));
            qputenv(var.constData(), path.toUtf8());
        }

        const QString pluginDir = dir.filePath(QStringLiteral("plugins"));
        QVERIFY(QDir().mkpath(pluginDir));
        QVERIFY(copyPlugin(QStringLiteral(PHOSPHOR_CORE_MODE_PLUGIN_DIR), QStringLiteral("snapping.so"), pluginDir));
        QVERIFY(copyPlugin(QStringLiteral(PHOSPHOR_FIXTURE_MODE_PLUGIN_DIR), QStringLiteral("fixture_monocle_mode.so"),
                           pluginDir));

        EngineRuntime::Platform platform;
        platform.layerShell = std::make_unique<StubLayerShellTransport>();
        platform.physicalScreens = std::make_unique<SingleScreenSource>();
        platform.desktops = std::make_unique<FixedDesktopBackend>(2);
        platform.useGeometrySensors = false;
        platform.discoverModePlugins = true;
        platform.pluginSearchDirs = {pluginDir};
        platform.hostCapabilities = {QStringLiteral("zones"), QStringLiteral("overview")};

        EngineRuntime runtime(std::move(platform));
        for (int cycle = 0; cycle < 2; ++cycle) {
            QVERIFY(runtime.init());
            runtime.start();
            QCoreApplication::processEvents();
            QVERIFY(runtime.modeRegistry() != nullptr);
            QCOMPARE(runtime.modeRegistry()->modeIds(),
                     QStringList({QStringLiteral("snapping"), QStringLiteral("monocle")}));
            QVERIFY(runtime.engine(QStringLiteral("snapping")) != nullptr);
            QVERIFY(runtime.engine(QStringLiteral("monocle")) != nullptr);
            QCOMPARE(runtime.screenModeRouter()->modeIdFor(kScreen), QStringLiteral("snapping"));
            runtime.stop();
            QCoreApplication::processEvents();
        }
    }

    void discoverLoadAndRejectPreDlopen()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        QVERIFY(copyPlugin(QStringLiteral(PHOSPHOR_CORE_MODE_PLUGIN_DIR), QStringLiteral("snapping.so"), dir.path()));
        QVERIFY(copyPlugin(QStringLiteral(PHOSPHOR_CORE_MODE_PLUGIN_DIR), QStringLiteral("autotile.so"), dir.path()));
        QVERIFY(copyPlugin(QStringLiteral(PHOSPHOR_FIXTURE_MODE_PLUGIN_DIR), QStringLiteral("fixture_monocle_mode.so"),
                           dir.path()));
        QVERIFY(copyPlugin(QStringLiteral(PHOSPHOR_FIXTURE_MODE_PLUGIN_DIR), QStringLiteral("fixture_bad_abi_mode.so"),
                           dir.path()));
        QVERIFY(copyPlugin(QStringLiteral(PHOSPHOR_FIXTURE_MODE_PLUGIN_DIR),
                           QStringLiteral("fixture_capability_mode.so"), dir.path()));

        const QString badAbiPath = QDir(dir.path()).filePath(QStringLiteral("fixture_bad_abi_mode.so"));
        const QString capPath = QDir(dir.path()).filePath(QStringLiteral("fixture_capability_mode.so"));

        // Pass 1: without "experimental-cap", bad-abi and capability-demo are rejected BEFORE dlopen.
        {
            PlacementModePluginLoader::Options opts;
            opts.searchDirectories = {dir.path()};
            opts.hostCapabilities = {QStringLiteral("zones"), QStringLiteral("tiling"), QStringLiteral("scrolling"),
                                     QStringLiteral("drag-insert"), QStringLiteral("overview")};
            PlacementModePluginLoader loader(opts);
            PlacementModeRegistry registry;
            const int loaded = loader.scanAndLoad(registry);
            QCOMPARE(loaded, 3);
            QCOMPARE(loader.loadedPluginIds(),
                     QStringList({QStringLiteral("snapping"), QStringLiteral("autotile"), QStringLiteral("monocle")}));
            QCOMPARE(registry.modeIds(),
                     QStringList({QStringLiteral("snapping"), QStringLiteral("autotile"), QStringLiteral("monocle")}));

            // Neither rejected plugin was mapped into the process.
            QVERIFY(!isLibraryLoadedInProcess(badAbiPath));
            QVERIFY(!isLibraryLoadedInProcess(capPath));

            const QList<RejectedModePlugin> rejected = loader.rejectedPlugins();
            QCOMPARE(rejected.size(), 2);
            bool sawBadAbi = false;
            bool sawMissingCap = false;
            for (const RejectedModePlugin& entry : rejected) {
                if (QFileInfo(entry.filePath).fileName() == QLatin1StringView("fixture_bad_abi_mode.so")) {
                    sawBadAbi = true;
                    QVERIFY(!entry.reason.isEmpty());
                } else if (entry.id == QLatin1StringView("capability-demo")) {
                    sawMissingCap = true;
                    QVERIFY(entry.reason.contains(QLatin1StringView("experimental-cap")));
                }
            }
            QVERIFY(sawBadAbi);
            QVERIFY(sawMissingCap);
        }

        // Pass 2: advertising "experimental-cap" loads capability-demo while still rejecting bad-abi pre-dlopen.
        {
            PlacementModePluginLoader::Options opts;
            opts.searchDirectories = {dir.path()};
            opts.hostCapabilities = {QStringLiteral("zones"),     QStringLiteral("tiling"),
                                     QStringLiteral("scrolling"), QStringLiteral("drag-insert"),
                                     QStringLiteral("overview"),  QStringLiteral("experimental-cap")};
            PlacementModePluginLoader loader(opts);
            PlacementModeRegistry registry;
            const int loaded = loader.scanAndLoad(registry);
            QCOMPARE(loaded, 4);
            QCOMPARE(loader.loadedPluginIds(),
                     QStringList({QStringLiteral("snapping"), QStringLiteral("autotile"), QStringLiteral("monocle"),
                                  QStringLiteral("capability-demo")}));
            QVERIFY(!isLibraryLoadedInProcess(badAbiPath));
            QCOMPARE(loader.rejectedPlugins().size(), 1);
            QCOMPARE(QFileInfo(loader.rejectedPlugins().first().filePath).fileName(),
                     QStringLiteral("fixture_bad_abi_mode.so"));
        }
    }

    void endToEndDynamicPluginWithIpc()
    {
        DynamicWorld world;
        QVERIFY(world.start({QStringLiteral("snapping.so"), QStringLiteral("autotile.so")},
                            {QStringLiteral("fixture_monocle_mode.so"), QStringLiteral("fixture_bad_abi_mode.so"),
                             QStringLiteral("fixture_capability_mode.so")},
                            {QStringLiteral("zones"), QStringLiteral("tiling"), QStringLiteral("scrolling"),
                             QStringLiteral("drag-insert"), QStringLiteral("overview")}));

        // Rule action registered by the dynamically loaded custom mode .so plugin.
        QVERIFY(PhosphorRules::ActionRegistry::instance().isRegistered(QStringLiteral("monocle.pinTop")));

        // Shortcut registered by the dynamically loaded custom mode .so plugin.
        const auto hasShortcutId = [](const QVariantList& rows, const QString& id) {
            for (const QVariant& row : rows) {
                if (row.toMap().value(QStringLiteral("id")).toString() == id) {
                    return true;
                }
            }
            return false;
        };
        QVERIFY(hasShortcutId(world.runtime->shortcutManager()->shortcutCatalog(), QStringLiteral("monocle_cycle")));
        QVERIFY(hasShortcutId(world.runtime->shortcutManager()->cheatsheetModel(), QStringLiteral("monocle_cycle")));

        // modes.list exposes all 3 loaded modes, fallback, host capabilities, and rejected diagnostics.
        const IpcReply listReply = world.call(IpcTarget::Modes, QStringLiteral("list"));
        QVERIFY2(!listReply.isError(), qPrintable(listReply.errorMessage));
        const QJsonObject listObj = listReply.result.toObject();
        QCOMPARE(listObj.value(QStringLiteral("fallbackModeId")).toString(), QStringLiteral("snapping"));
        const QJsonArray modesArray = listObj.value(QStringLiteral("modes")).toArray();
        QCOMPARE(modesArray.size(), 3);
        QStringList modeIds;
        QJsonObject monocleDesc;
        for (const QJsonValue& val : modesArray) {
            const QJsonObject obj = val.toObject();
            modeIds.append(obj.value(QStringLiteral("id")).toString());
            if (obj.value(QStringLiteral("id")).toString() == QLatin1StringView("monocle")) {
                monocleDesc = obj;
            }
        }
        QCOMPARE(modeIds,
                 QStringList({QStringLiteral("snapping"), QStringLiteral("autotile"), QStringLiteral("monocle")}));
        QCOMPARE(monocleDesc.value(QStringLiteral("name")).toString(), QStringLiteral("Monocle"));
        QCOMPARE(monocleDesc.value(QStringLiteral("layoutSupport")).toString(), QStringLiteral("placement"));
        QCOMPARE(monocleDesc.value(QStringLiteral("dragModel")).toString(), QStringLiteral("engineBypass"));
        QCOMPARE(monocleDesc.value(QStringLiteral("shortcutScope")).toString(), QStringLiteral("monocle"));
        QCOMPARE(monocleDesc.value(QStringLiteral("overviewActions")).toArray().size(), 1);
        QCOMPARE(listObj.value(QStringLiteral("rejectedPlugins")).toArray().size(), 2);

        // placement.status includes dynamic modes summary and activeModeByScreen.
        const IpcReply statusBeforeReply = world.call(IpcTarget::Placement, QStringLiteral("status"));
        QVERIFY(!statusBeforeReply.isError());
        const auto statusBefore = PlacementStatus::fromJson(statusBeforeReply.result.toObject());
        QVERIFY(statusBefore.has_value());
        QCOMPARE(statusBefore->modes.size(), 3);
        QCOMPARE(statusBefore->activeModeByScreen.value(kScreen), QStringLiteral("snapping"));

        // Subscribe to modes.changed and modes.stateChanged.
        QVERIFY(!world.subscribe(IpcTarget::Modes, IpcEvent::Changed).isError());
        QVERIFY(!world.subscribe(IpcTarget::Modes, IpcEvent::StateChanged).isError());
        world.events.clear();

        // Switch kScreen to the dynamically loaded 3rd mode "monocle" via modes.setScreenMode.
        const IpcReply switchReply = world.call(IpcTarget::Modes, QStringLiteral("setScreenMode"),
                                                QJsonArray{kScreen, QStringLiteral("monocle"), 1, QString(), true});
        QVERIFY2(!switchReply.isError(), qPrintable(switchReply.errorMessage));
        const QJsonObject switchObj = switchReply.result.toObject();
        QCOMPARE(switchObj.value(QStringLiteral("modeId")).toString(), QStringLiteral("monocle"));
        QCOMPARE(switchObj.value(QStringLiteral("activeModeId")).toString(), QStringLiteral("monocle"));
        QCOMPARE(world.runtime->screenModeRouter()->modeIdFor(kScreen), QStringLiteral("monocle"));

        QTRY_VERIFY(std::any_of(world.events.cbegin(), world.events.cend(), [](const auto& ev) {
            return ev.first == QLatin1StringView("modes.changed");
        }));
        QTRY_VERIFY(std::any_of(world.events.cbegin(), world.events.cend(), [](const auto& ev) {
            return ev.first == QLatin1StringView("modes.stateChanged")
                && ev.second.value(QStringLiteral("modeId")).toString() == QLatin1StringView("monocle");
        }));

        const auto statusAfterSwitch =
            PlacementStatus::fromJson(world.call(IpcTarget::Placement, QStringLiteral("status")).result.toObject());
        QVERIFY(statusAfterSwitch.has_value());
        QCOMPARE(statusAfterSwitch->activeModeByScreen.value(kScreen), QStringLiteral("monocle"));

        // Open two windows and verify the dynamically loaded monocle engine tracks and places them.
        const QString w1 = world.openWindow(QStringLiteral("101"), QStringLiteral("First"));
        const QString w2 = world.openWindow(QStringLiteral("102"), QStringLiteral("Second"));
        PhosphorEngine::PlacementEngineBase* const monocleEngine = world.runtime->engine(QStringLiteral("monocle"));
        QVERIFY(monocleEngine != nullptr);
        QVERIFY(monocleEngine->isWindowTracked(w1));
        QVERIFY(monocleEngine->isWindowTracked(w2));

        // modes.state queries the active mode when modeId is omitted.
        const IpcReply stateReply = world.call(IpcTarget::Modes, QStringLiteral("state"), QJsonArray{kScreen});
        QVERIFY2(!stateReply.isError(), qPrintable(stateReply.errorMessage));
        const QJsonObject stateObj = stateReply.result.toObject();
        QCOMPARE(stateObj.value(QStringLiteral("modeId")).toString(), QStringLiteral("monocle"));
        QCOMPARE(stateObj.value(QStringLiteral("active")).toBool(), true);
        QCOMPARE(stateObj.value(QStringLiteral("enabled")).toBool(), true);
        QCOMPARE(stateObj.value(QStringLiteral("presets")).toArray().size(), 2);
        QCOMPARE(stateObj.value(QStringLiteral("overviewActions")).toArray().size(), 1);
        const QJsonObject engineState = stateObj.value(QStringLiteral("state")).toObject();
        QCOMPARE(engineState.value(QStringLiteral("focusedWindow")).toString(), w2);
        QCOMPARE(engineState.value(QStringLiteral("windowCount")).toInt(), 2);

        // modes.invoke routes to the screen's active mode and returns structured results.
        const IpcReply invokeReply =
            world.call(IpcTarget::Modes, QStringLiteral("invoke"),
                       QJsonArray{QStringLiteral("cycleTop"), QJsonObject{}, QString(), kScreen});
        QVERIFY2(!invokeReply.isError(), qPrintable(invokeReply.errorMessage));
        const QJsonObject invokeObj = invokeReply.result.toObject();
        QCOMPARE(invokeObj.value(QStringLiteral("modeId")).toString(), QStringLiteral("monocle"));
        QCOMPARE(invokeObj.value(QStringLiteral("handled")).toBool(), true);
        QCOMPARE(invokeObj.value(QStringLiteral("result")).toObject().value(QStringLiteral("focused")).toString(), w1);

        // Trigger the registered plugin shortcut and verify dispatch back to monocle engine.
        QVERIFY(!world.shortcutBackend.isNull());
        world.shortcutBackend->trigger(QStringLiteral("monocle_cycle"));
        QCOMPARE(monocleEngine->queryModeState(kScreen).value(QStringLiteral("focusedWindow")).toString(), w2);

        // modes.invoke with explicit modeId and params updates mode state.
        const IpcReply presetReply = world.call(
            IpcTarget::Modes, QStringLiteral("invoke"),
            QJsonArray{QStringLiteral("setPreset"), QJsonObject{{QStringLiteral("preset"), QStringLiteral("stack")}},
                       QStringLiteral("monocle"), kScreen});
        QVERIFY2(!presetReply.isError(), qPrintable(presetReply.errorMessage));
        QCOMPARE(monocleEngine->queryModeState(kScreen).value(QStringLiteral("preset")).toString(),
                 QStringLiteral("stack"));

        // Error handling on modes.* endpoints.
        QCOMPARE(world.call(IpcTarget::Modes, QStringLiteral("state"), QJsonArray{kScreen, QStringLiteral("Bad_Id")})
                     .errorCode,
                 QStringLiteral("INVALID_ARG"));
        QCOMPARE(world.call(IpcTarget::Modes, QStringLiteral("state"), QJsonArray{kScreen, QStringLiteral("missing")})
                     .errorCode,
                 QString(IpcError::ModeUnavailable));
        QCOMPARE(
            world
                .call(IpcTarget::Modes, QStringLiteral("invoke"),
                      QJsonArray{QStringLiteral("unknownAction"), QJsonObject{}, QStringLiteral("monocle"), kScreen})
                .errorCode,
            QStringLiteral("NOT_SUPPORTED"));
        QCOMPARE(world
                     .call(IpcTarget::Modes, QStringLiteral("invoke"),
                           QJsonArray{QStringLiteral("setPreset"),
                                      QJsonObject{{QStringLiteral("preset"), QStringLiteral("bogus")}},
                                      QStringLiteral("monocle"), kScreen})
                     .errorCode,
                 QStringLiteral("INVALID_ARG"));

        // Session lock reduces modes.list (omitting rejectedPlugins and paths) and refuses mutating actions.
        world.host->setSessionLocked(true);
        const IpcReply lockedListReply = world.call(IpcTarget::Modes, QStringLiteral("list"));
        QVERIFY2(!lockedListReply.isError(), qPrintable(lockedListReply.errorMessage));
        const QJsonObject lockedListObj = lockedListReply.result.toObject();
        QCOMPARE(lockedListObj.value(QStringLiteral("modes")).toArray().size(), 3);
        QVERIFY(!lockedListObj.contains(QStringLiteral("rejectedPlugins")));
        const QByteArray lockedJson = QJsonDocument(lockedListObj).toJson(QJsonDocument::Compact);
        QVERIFY(!lockedJson.contains("filePath"));
        QVERIFY(!lockedJson.contains(world.pluginDir.toUtf8()));
        QVERIFY(!world.call(IpcTarget::Modes, QStringLiteral("state"), QJsonArray{kScreen}).isError());
        QCOMPARE(world
                     .call(IpcTarget::Modes, QStringLiteral("invoke"),
                           QJsonArray{QStringLiteral("cycleTop"), QJsonObject{}, QStringLiteral("monocle"), kScreen})
                     .errorCode,
                 QStringLiteral("SESSION_LOCKED"));
        QCOMPARE(world
                     .call(IpcTarget::Modes, QStringLiteral("setScreenMode"),
                           QJsonArray{kScreen, QStringLiteral("snapping"), 1, QString(), true})
                     .errorCode,
                 QStringLiteral("SESSION_LOCKED"));
        world.host->setSessionLocked(false);
    }

    void setScreenModeAndStatusEvents()
    {
        DynamicWorld world;
        QVERIFY(world.start({QStringLiteral("snapping.so"), QStringLiteral("autotile.so")},
                            {QStringLiteral("fixture_monocle_mode.so")},
                            {QStringLiteral("zones"), QStringLiteral("tiling"), QStringLiteral("scrolling"),
                             QStringLiteral("drag-insert"), QStringLiteral("overview")}));

        QVERIFY(!world.subscribe(IpcTarget::Placement, IpcEvent::StatusChanged).isError());
        world.events.clear();

        // Out-of-range desktop and unknown activity fail with INVALID_ARG.
        QCOMPARE(world
                     .call(IpcTarget::Modes, QStringLiteral("setScreenMode"),
                           QJsonArray{kScreen, QStringLiteral("monocle"), -1, QString(), true})
                     .errorCode,
                 QStringLiteral("INVALID_ARG"));
        QCOMPARE(world
                     .call(IpcTarget::Modes, QStringLiteral("setScreenMode"),
                           QJsonArray{kScreen, QStringLiteral("monocle"), 4, QString(), true})
                     .errorCode,
                 QStringLiteral("INVALID_ARG"));
        QCOMPARE(world
                     .call(IpcTarget::Modes, QStringLiteral("setScreenMode"),
                           QJsonArray{kScreen, QStringLiteral("monocle"), 1, QStringLiteral("missing-act"), true})
                     .errorCode,
                 QStringLiteral("INVALID_ARG"));

        // Disabled mode fails with MODE_UNAVAILABLE.
        world.runtime->settings()->setAutotileEnabled(false);
        QCoreApplication::processEvents();
        QCOMPARE(world
                     .call(IpcTarget::Modes, QStringLiteral("setScreenMode"),
                           QJsonArray{kScreen, QStringLiteral("autotile"), 1, QString(), true})
                     .errorCode,
                 QString(IpcError::ModeUnavailable));
        world.runtime->settings()->setAutotileEnabled(true);
        QCoreApplication::processEvents();

        // desktop = 0 resolves current desktop and sessionOnly = false persists to rules.
        const IpcReply persisted = world.call(IpcTarget::Modes, QStringLiteral("setScreenMode"),
                                              QJsonArray{kScreen, QStringLiteral("monocle"), 0, QString(), false});
        QVERIFY2(!persisted.isError(), qPrintable(persisted.errorMessage));
        const QJsonObject persistedObj = persisted.result.toObject();
        QCOMPARE(persistedObj.value(QStringLiteral("desktop")).toInt(), 1);
        QCOMPARE(persistedObj.value(QStringLiteral("activity")).toString(), QString());
        QCOMPARE(persistedObj.value(QStringLiteral("modeId")).toString(), QStringLiteral("monocle"));
        QCOMPARE(persistedObj.value(QStringLiteral("activeModeId")).toString(), QStringLiteral("monocle"));
        QCOMPARE(persistedObj.value(QStringLiteral("sessionOnly")).toBool(), false);
        QCOMPARE(world.runtime->layoutManager()->assignmentSource(kScreen, 1, QString()),
                 PhosphorZones::LayoutRegistry::AssignmentSource::Saved);

        // placement.statusChanged fires when switching to custom mode.
        QTRY_VERIFY(std::any_of(world.events.cbegin(), world.events.cend(), [](const auto& ev) {
            if (ev.first != QLatin1StringView("placement.statusChanged")) {
                return false;
            }
            const auto status = PlacementStatus::fromJson(ev.second);
            return status && status->activeModeByScreen.value(kScreen) == QLatin1StringView("monocle");
        }));

        // Context-locked screen refuses setScreenMode with REFUSED / reason "locked".
        const QString lockKey =
            PhosphorEngineRuntime::Utils::contextLockKeyForModeId(QStringLiteral("monocle"), kScreen);
        world.runtime->settings()->setContextLocked(lockKey, 1, QString(), true);
        QCoreApplication::processEvents();
        const IpcReply lockedReply = world.call(IpcTarget::Modes, QStringLiteral("setScreenMode"),
                                                QJsonArray{kScreen, QStringLiteral("snapping"), 1, QString(), true});
        QCOMPARE(lockedReply.errorCode, QString(IpcError::Refused));
        QCOMPARE(lockedReply.errorDetail.value(IpcError::Reason).toString(), QStringLiteral("locked"));
        world.runtime->settings()->setContextLocked(lockKey, 1, QString(), false);
        QCoreApplication::processEvents();

        // Switch desktop 1 to snapping while desktop 2 is locked under monocle.
        QVERIFY(!world
                     .call(IpcTarget::Modes, QStringLiteral("setScreenMode"),
                           QJsonArray{kScreen, QStringLiteral("snapping"), 1, QString(), false})
                     .isError());
        QVERIFY(!world
                     .call(IpcTarget::Modes, QStringLiteral("setScreenMode"),
                           QJsonArray{kScreen, QStringLiteral("monocle"), 2, QString(), false})
                     .isError());
        world.runtime->settings()->setContextLocked(lockKey, 2, QString(), true);
        QCoreApplication::processEvents();
        const IpcReply lockedDesktop2 = world.call(IpcTarget::Modes, QStringLiteral("setScreenMode"),
                                                   QJsonArray{kScreen, QStringLiteral("snapping"), 2, QString(), true});
        QCOMPARE(lockedDesktop2.errorCode, QString(IpcError::Refused));
        QCOMPARE(lockedDesktop2.errorDetail.value(IpcError::Reason).toString(), QStringLiteral("locked"));
        world.runtime->settings()->setContextLocked(lockKey, 2, QString(), false);
        QCoreApplication::processEvents();

        // Verify placement.statusChanged fires when switching via a SetEngineMode rule.
        QTRY_VERIFY(std::any_of(world.events.cbegin(), world.events.cend(), [](const auto& ev) {
            if (ev.first != QLatin1StringView("placement.statusChanged")) {
                return false;
            }
            const auto status = PlacementStatus::fromJson(ev.second);
            return status && status->activeModeByScreen.value(kScreen) == QLatin1StringView("snapping");
        }));
        world.events.clear();

        PhosphorRules::Rule modeRule;
        modeRule.id = QUuid::createUuid();
        modeRule.name = QStringLiteral("Force Monocle");
        modeRule.enabled = true;
        modeRule.priority = 1000000;
        modeRule.match = PhosphorRules::MatchExpression::makeLeaf(PhosphorRules::Field::ScreenId,
                                                                  PhosphorRules::Operator::Equals, kScreen);
        PhosphorRules::RuleAction setModeAction;
        setModeAction.type = QString(PhosphorEngineRules::ActionType::SetEngineMode);
        setModeAction.params =
            QJsonObject{{QString(PhosphorEngineRules::ActionParam::Mode), QStringLiteral("monocle")}};
        modeRule.actions.append(setModeAction);
        QVERIFY(world.runtime->ruleService()->addRule(
            QString::fromUtf8(QJsonDocument(modeRule.toJson()).toJson(QJsonDocument::Compact))));
        QCoreApplication::processEvents();

        QTRY_VERIFY(std::any_of(world.events.cbegin(), world.events.cend(), [](const auto& ev) {
            if (ev.first != QLatin1StringView("placement.statusChanged")) {
                return false;
            }
            const auto status = PlacementStatus::fromJson(ev.second);
            return status && status->activeModeByScreen.value(kScreen) == QLatin1StringView("monocle");
        }));
    }

    void invokeValidationAndErrors()
    {
        DynamicWorld world;
        QVERIFY(world.start({QStringLiteral("snapping.so"), QStringLiteral("autotile.so")},
                            {QStringLiteral("fixture_monocle_mode.so")},
                            {QStringLiteral("zones"), QStringLiteral("tiling"), QStringLiteral("scrolling"),
                             QStringLiteral("drag-insert"), QStringLiteral("overview")}));

        // Empty actionId fails with INVALID_ARG.
        QCOMPARE(world
                     .call(IpcTarget::Modes, QStringLiteral("invoke"),
                           QJsonArray{QString(), QJsonObject{}, QStringLiteral("snapping"), kScreen})
                     .errorCode,
                 QStringLiteral("INVALID_ARG"));

        // params["screenId"] spoofing or non-string value fails with INVALID_ARG.
        const IpcReply spoofReply = world.call(
            IpcTarget::Modes, QStringLiteral("invoke"),
            QJsonArray{QStringLiteral("cycleTop"), QJsonObject{{QStringLiteral("screenId"), QStringLiteral("Other:1")}},
                       QStringLiteral("monocle"), kScreen});
        QCOMPARE(spoofReply.errorCode, QStringLiteral("INVALID_ARG"));
        QCOMPARE(spoofReply.errorDetail.value(QStringLiteral("argument")).toString(), QStringLiteral("params"));
        QCOMPARE(spoofReply.errorDetail.value(QStringLiteral("path")).toString(), QStringLiteral("screenId"));

        const IpcReply nonStringScreenReply =
            world.call(IpcTarget::Modes, QStringLiteral("invoke"),
                       QJsonArray{QStringLiteral("cycleTop"), QJsonObject{{QStringLiteral("screenId"), 42}},
                                  QStringLiteral("monocle"), kScreen});
        QCOMPARE(nonStringScreenReply.errorCode, QStringLiteral("INVALID_ARG"));

        // Context-disabled refusal on invoke.
        QVERIFY(world.runtime->settings()->setDisabledMonitors(PhosphorZones::AssignmentEntry::Snapping, {kScreen}));
        QCoreApplication::processEvents();
        const IpcReply disabledInvoke =
            world.call(IpcTarget::Modes, QStringLiteral("invoke"),
                       QJsonArray{QStringLiteral("reapplyLayout"), QJsonObject{}, QStringLiteral("snapping"), kScreen});
        QCOMPARE(disabledInvoke.errorCode, QString(IpcError::Refused));
        QCOMPARE(disabledInvoke.errorDetail.value(IpcError::Reason).toString(), QStringLiteral("context_disabled"));
        QVERIFY(world.runtime->settings()->setDisabledMonitors(PhosphorZones::AssignmentEntry::Snapping, {}));
        QCoreApplication::processEvents();

        // Invoking an inactive mode on the screen fails with WRONG_MODE.
        QCOMPARE(world
                     .call(IpcTarget::Modes, QStringLiteral("invoke"),
                           QJsonArray{QStringLiteral("cycleTop"), QJsonObject{}, QStringLiteral("monocle"), kScreen})
                     .errorCode,
                 QString(IpcError::WrongMode));

        // Switch screen to monocle.
        QVERIFY(!world
                     .call(IpcTarget::Modes, QStringLiteral("setScreenMode"),
                           QJsonArray{kScreen, QStringLiteral("monocle"), 1, QString(), true})
                     .isError());

        // Context-locked refusal on invoke.
        const QString lockKey =
            PhosphorEngineRuntime::Utils::contextLockKeyForModeId(QStringLiteral("monocle"), kScreen);
        world.runtime->settings()->setContextLocked(lockKey, 1, QString(), true);
        QCoreApplication::processEvents();
        const IpcReply lockedInvoke =
            world.call(IpcTarget::Modes, QStringLiteral("invoke"),
                       QJsonArray{QStringLiteral("cycleTop"), QJsonObject{}, QStringLiteral("monocle"), kScreen});
        QCOMPARE(lockedInvoke.errorCode, QString(IpcError::Refused));
        QCOMPARE(lockedInvoke.errorDetail.value(IpcError::Reason).toString(), QStringLiteral("locked"));
        world.runtime->settings()->setContextLocked(lockKey, 1, QString(), false);
        QCoreApplication::processEvents();

        // Structured error code forwarding, reason detail, and message preference.
        struct ErrorCase
        {
            QString code;
            QString reason;
            QString message;
        };
        const QList<ErrorCase> cases{
            {QString(IpcError::Refused), QStringLiteral("policy_denied"), QStringLiteral("custom refusal text")},
            {QStringLiteral("NO_WINDOW"), QStringLiteral("empty_stack"), QStringLiteral("no managed window")},
            {QString(IpcError::WrongMode), QStringLiteral("inactive_mode"), QStringLiteral("mode mismatch")},
            {QString(IpcError::ModeUnavailable), QStringLiteral("disabled"), QStringLiteral("mode off")},
            {QStringLiteral("INVALID_ARG"), QStringLiteral("bad_param"), QStringLiteral("invalid parameter text")},
        };
        for (const ErrorCase& tc : cases) {
            const IpcReply reply = world.call(IpcTarget::Modes, QStringLiteral("invoke"),
                                              QJsonArray{QStringLiteral("failStructured"),
                                                         QJsonObject{{QStringLiteral("error"), tc.code},
                                                                     {QStringLiteral("reason"), tc.reason},
                                                                     {QStringLiteral("message"), tc.message}},
                                                         QStringLiteral("monocle"), kScreen});
            QCOMPARE(reply.errorCode, tc.code);
            QCOMPARE(reply.errorMessage, tc.message);
            QCOMPARE(reply.errorDetail.value(IpcError::Reason).toString(), tc.reason);
        }
    }

    void removingCorePluginsAndEmptyFallback()
    {
        const QStringList caps{QStringLiteral("zones"), QStringLiteral("tiling"), QStringLiteral("scrolling"),
                               QStringLiteral("drag-insert")};

        // 1. Without a scrolling mode plugin installed, scrolling is omitted cleanly from EngineRuntime and IPC.
        {
            DynamicWorld world;
            QVERIFY(world.start({QStringLiteral("snapping.so"), QStringLiteral("autotile.so")}, {}, caps));
            QVERIFY(world.runtime->snapEngine() != nullptr);
            QVERIFY(world.runtime->autotileEngine() != nullptr);
            QVERIFY(world.runtime->scrollEngine() == nullptr);
            QVERIFY(world.runtime->scrollingService() == nullptr);

            const QJsonArray modes = world.call(IpcTarget::Modes, QStringLiteral("list"))
                                         .result.toObject()
                                         .value(QStringLiteral("modes"))
                                         .toArray();
            QCOMPARE(modes.size(), 2);
            QCOMPARE(modes.at(0).toObject().value(QStringLiteral("id")).toString(), QStringLiteral("snapping"));
            QCOMPARE(modes.at(1).toObject().value(QStringLiteral("id")).toString(), QStringLiteral("autotile"));
            QCOMPARE(
                world.call(IpcTarget::Modes, QStringLiteral("state"), QJsonArray{kScreen, QStringLiteral("scrolling")})
                    .errorCode,
                QString(IpcError::ModeUnavailable));

            const auto status =
                PlacementStatus::fromJson(world.call(IpcTarget::Placement, QStringLiteral("status")).result.toObject());
            QVERIFY(status.has_value());
            QCOMPARE(status->modes.size(), 2);
            QVERIFY(status->scrollingScreens.isEmpty());
        }

        // 2. Removing autotile.so omits autotile cleanly and leaves snapping + monocle working.
        {
            DynamicWorld world;
            QVERIFY(world.start({QStringLiteral("snapping.so")}, {QStringLiteral("fixture_monocle_mode.so")}, caps));
            QVERIFY(world.runtime->snapEngine() != nullptr);
            QVERIFY(world.runtime->autotileEngine() == nullptr);
            QVERIFY(world.runtime->autotileService() == nullptr);
            QVERIFY(world.runtime->engine(QStringLiteral("monocle")) != nullptr);

            const QJsonArray modes = world.call(IpcTarget::Modes, QStringLiteral("list"))
                                         .result.toObject()
                                         .value(QStringLiteral("modes"))
                                         .toArray();
            QCOMPARE(modes.size(), 2);
            QCOMPARE(modes.at(0).toObject().value(QStringLiteral("id")).toString(), QStringLiteral("snapping"));
            QCOMPARE(modes.at(1).toObject().value(QStringLiteral("id")).toString(), QStringLiteral("monocle"));
            QCOMPARE(
                world.call(IpcTarget::Modes, QStringLiteral("state"), QJsonArray{kScreen, QStringLiteral("autotile")})
                    .errorCode,
                QString(IpcError::ModeUnavailable));
        }

        // 3. Removing snapping.so omits snapping cleanly and leaves autotile + monocle working.
        {
            DynamicWorld world;
            QVERIFY(world.start({QStringLiteral("autotile.so")}, {QStringLiteral("fixture_monocle_mode.so")}, caps));
            QVERIFY(world.runtime->snapEngine() == nullptr);
            QVERIFY(world.runtime->snapService() == nullptr);
            QVERIFY(world.runtime->autotileEngine() != nullptr);
            QVERIFY(world.runtime->engine(QStringLiteral("monocle")) != nullptr);

            const QJsonObject listObj = world.call(IpcTarget::Modes, QStringLiteral("list")).result.toObject();
            QCOMPARE(listObj.value(QStringLiteral("fallbackModeId")).toString(), QString());
            QCOMPARE(listObj.value(QStringLiteral("modes")).toArray().size(), 2);

            const IpcReply switchReply =
                world.call(IpcTarget::Modes, QStringLiteral("setScreenMode"),
                           QJsonArray{kScreen, QStringLiteral("autotile"), 1, QString(), true});
            QVERIFY2(!switchReply.isError(), qPrintable(switchReply.errorMessage));
            QCOMPARE(switchReply.result.toObject().value(QStringLiteral("activeModeId")).toString(),
                     QStringLiteral("autotile"));
        }

        // 4. Removing all .so plugins falls back cleanly to modeless floating with zero crashes.
        {
            DynamicWorld world;
            QVERIFY(world.start({}, {}, caps));
            QVERIFY(world.runtime->modeRegistry()->modeIds().isEmpty());
            QVERIFY(world.runtime->snapEngine() == nullptr);
            QVERIFY(world.runtime->autotileEngine() == nullptr);
            QVERIFY(world.runtime->scrollEngine() == nullptr);
            QCOMPARE(world.runtime->screenModeRouter()->modeIdFor(kScreen), QString());

            const QJsonObject listObj = world.call(IpcTarget::Modes, QStringLiteral("list")).result.toObject();
            QVERIFY(listObj.value(QStringLiteral("modes")).toArray().isEmpty());
            QCOMPARE(listObj.value(QStringLiteral("fallbackModeId")).toString(), QString());

            const IpcReply stateReply = world.call(IpcTarget::Modes, QStringLiteral("state"), QJsonArray{kScreen});
            QVERIFY(!stateReply.isError());
            QCOMPARE(stateReply.result.toObject().value(QStringLiteral("modeId")).toString(), QString());
            QCOMPARE(stateReply.result.toObject().value(QStringLiteral("active")).toBool(), false);

            const auto status =
                PlacementStatus::fromJson(world.call(IpcTarget::Placement, QStringLiteral("status")).result.toObject());
            QVERIFY(status.has_value());
            QVERIFY(status->modes.isEmpty());
            QCOMPARE(status->activeModeByScreen.value(kScreen), QString());
        }
    }

private:
    QTemporaryDir m_dataDir;
    SavedEnv m_savedXdgDataDirs;
};

} // namespace

QTEST_MAIN(TestDynamicPlacementModes)
#include "test_dynamic_placement_modes.moc"
