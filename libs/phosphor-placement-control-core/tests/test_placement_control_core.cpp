// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorPlacementControlCore/ISettingsSession.h>
#include <PhosphorPlacementControlCore/PlacementControlSession.h>
#include <PhosphorPlacementControlCore/PlacementHostResolver.h>
#include <PhosphorPlacementControlCore/PlacementIpcClient.h>
#include <PhosphorPlacementControlCore/PlacementServiceWatcher.h>

#include <PhosphorConfig/HostDirectory.h>
#include <PhosphorConfig/IBackend.h>
#include <PhosphorControl/ApplicationController.h>
#include <PhosphorEngineRuntime/ConfigBackends.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/PlacementCoreSettings.h>
#include <PhosphorEngineRuntime/PlacementSettingsHost.h>
#include <PhosphorIpc/IpcRouter.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorPlacementIpc/Names.h>
#include <PhosphorPlacementIpc/PlacementTypes.h>
#include <PhosphorRules/RuleStore.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

using PhosphorConfig::HostDescriptor;
namespace HostCapability = PhosphorPlacementControlCore::HostCapability;
using PhosphorPlacementControlCore::ISettingsSession;
using PhosphorPlacementControlCore::PlacementControlSession;
using PhosphorPlacementControlCore::PlacementIpcClient;
using PhosphorPlacementControlCore::PlacementServiceWatcher;
using PhosphorPlacementControlCore::ResolvedPlacementHost;
using PhosphorPlacementControlCore::resolvePlacementHost;

namespace {

HostDescriptor makeHost(const QString& id, const QString& name, const QStringList& desktops,
                        const QStringList& capabilities)
{
    HostDescriptor d;
    d.id = id;
    d.name = name;
    d.socketRole = QStringLiteral("phosphor-placement");
    d.backend = QStringLiteral("json");
    d.configPath = QStringLiteral("$XDG_CONFIG_HOME/phosphor-works/%1/config.json").arg(id);
    d.desktops = desktops;
    d.capabilities = capabilities;
    return d;
}

class MemoryOnlyGroup : public PhosphorConfig::IGroup
{
public:
    QString readString(const QString&, const QString& defaultValue = {}) const override
    {
        return defaultValue;
    }
    int readInt(const QString&, int defaultValue = 0) const override
    {
        return defaultValue;
    }
    bool readBool(const QString&, bool defaultValue = false) const override
    {
        return defaultValue;
    }
    double readDouble(const QString&, double defaultValue = 0.0) const override
    {
        return defaultValue;
    }
    QColor readColor(const QString&, const QColor& defaultValue = {}) const override
    {
        return defaultValue;
    }
    void writeString(const QString&, const QString&) override
    {
    }
    void writeInt(const QString&, int) override
    {
    }
    void writeBool(const QString&, bool) override
    {
    }
    void writeDouble(const QString&, double) override
    {
    }
    void writeColor(const QString&, const QColor&) override
    {
    }
    bool hasKey(const QString&) const override
    {
        return false;
    }
    void deleteKey(const QString&) override
    {
    }
    QStringList keyList() const override
    {
        return {};
    }
};

class NonFileBackend : public PhosphorConfig::IBackend
{
public:
    std::unique_ptr<PhosphorConfig::IGroup> group(const QString&) override
    {
        return std::make_unique<MemoryOnlyGroup>();
    }
    void reparseConfiguration() override
    {
    }
    bool sync() override
    {
        return true;
    }
    void deleteGroup(const QString&) override
    {
    }
    QString readRootString(const QString&, const QString& defaultValue = {}) const override
    {
        return defaultValue;
    }
    void writeRootString(const QString&, const QString&) override
    {
    }
    void removeRootKey(const QString&) override
    {
    }
    QStringList groupList() const override
    {
        return {};
    }
};

class StubSettingsSession : public ISettingsSession
{
public:
    QObject owner;

    bool isPageDirty(const QString&) const override
    {
        return false;
    }
    bool pageSupportsReset(const QString&) const override
    {
        return false;
    }
    bool pageSupportsDiscard(const QString&) const override
    {
        return false;
    }
    void resetPage(const QString&) override
    {
    }
    void discardPage(const QString&) override
    {
    }
    void refuseReset(const QString&) override
    {
    }
    void defaults() override
    {
    }
    QString configFilePath() const override
    {
        return {};
    }
    bool configUnreadable() const override
    {
        return false;
    }
    bool configWaitsForConversion() const override
    {
        return false;
    }
    const QObject* lifetimeObject() const override
    {
        return &owner;
    }
};

class FakePlacementStatusTarget : public QObject
{
    Q_OBJECT
public:
    Q_INVOKABLE QJsonValue status() const
    {
        PhosphorPlacementIpc::PlacementStatus s;
        s.running = true;
        s.locked = false;
        s.apiMajor = PhosphorPlacementIpc::ApiMajor;
        s.apiMinor = PhosphorPlacementIpc::ApiMinor;
        s.hostName = QStringLiteral("test-host");
        s.hostVersion = QStringLiteral("1.0");
        return s.toJson();
    }

Q_SIGNALS:
    void statusChanged(const QJsonObject& status);
};

} // namespace

class TestPlacementControlCore : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        PhosphorPaths::setAppDirectoryName(QStringLiteral("test-control-core"));
    }

    void resolvedHost_exposesDescriptorCapabilitiesAndHelpers()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QByteArray savedConfig = qgetenv("XDG_CONFIG_HOME");
        const bool hadConfig = qEnvironmentVariableIsSet("XDG_CONFIG_HOME");
        qputenv("XDG_CONFIG_HOME", root.path().toUtf8());
        const auto restore = qScopeGuard([savedConfig, hadConfig] {
            if (hadConfig) {
                qputenv("XDG_CONFIG_HOME", savedConfig);
            } else {
                qunsetenv("XDG_CONFIG_HOME");
            }
        });

        const HostDescriptor alpha =
            makeHost(QStringLiteral("host-alpha"), QStringLiteral("Host Alpha"), {QStringLiteral("DesktopAlpha")},
                     {QString(HostCapability::DynamicWorkspaces), QString(HostCapability::KWinEffects)});
        const HostDescriptor beta =
            makeHost(QStringLiteral("host-beta"), QStringLiteral("Host Beta"), {QStringLiteral("DesktopBeta")},
                     {QString(HostCapability::CompositorOutputs), QString(HostCapability::ExternalWindowDecorations)});

        const ResolvedPlacementHost resolvedAlpha =
            resolvePlacementHost({alpha, beta}, std::nullopt, 0, {QStringLiteral("DesktopAlpha")}, false);
        QCOMPARE(resolvedAlpha.source, ResolvedPlacementHost::Source::HostDirectory);
        QVERIFY(resolvedAlpha.isValid());
        QCOMPARE(resolvedAlpha.hostId(), QStringLiteral("host-alpha"));
        QCOMPARE(resolvedAlpha.hostName(), QStringLiteral("Host Alpha"));
        QCOMPARE(resolvedAlpha.capabilities(), alpha.capabilities);
        QVERIFY(resolvedAlpha.hasCapability(HostCapability::DynamicWorkspaces));
        QVERIFY(resolvedAlpha.hasCapability(HostCapability::KWinEffects));
        QVERIFY(!resolvedAlpha.hasCapability(HostCapability::CompositorOutputs));
        QCOMPARE(resolvedAlpha.configPath, root.filePath(QStringLiteral("phosphor-works/host-alpha/config.json")));

        const ResolvedPlacementHost resolvedBeta =
            resolvePlacementHost({alpha, beta}, std::nullopt, 0, {QStringLiteral("DesktopBeta")}, false);
        QCOMPARE(resolvedBeta.source, ResolvedPlacementHost::Source::HostDirectory);
        QCOMPARE(resolvedBeta.hostId(), QStringLiteral("host-beta"));
        QVERIFY(resolvedBeta.hasCapability(HostCapability::CompositorOutputs));
        QVERIFY(resolvedBeta.hasCapability(HostCapability::ExternalWindowDecorations));
        QVERIFY(!resolvedBeta.hasCapability(HostCapability::DynamicWorkspaces));
        QCOMPARE(resolvedBeta.configPath, root.filePath(QStringLiteral("phosphor-works/host-beta/config.json")));
        QVERIFY(resolvedAlpha != resolvedBeta);
        QCOMPARE(resolvedAlpha, resolvedAlpha);

        // Legacy fallback has empty capabilities and hostId.
        const ResolvedPlacementHost resolvedLegacy =
            resolvePlacementHost({}, std::nullopt, 0, {QStringLiteral("DesktopAlpha")}, true, [&root] {
                return root.filePath(QStringLiteral("legacy/config.json"));
            });
        QCOMPARE(resolvedLegacy.source, ResolvedPlacementHost::Source::LegacyHost);
        QVERIFY(resolvedLegacy.isValid());
        QVERIFY(resolvedLegacy.hostId().isEmpty());
        QVERIFY(resolvedLegacy.capabilities().isEmpty());
        QVERIFY(!resolvedLegacy.hasCapability(HostCapability::KWinEffects));
    }

    void controlSession_sharesResourcesPerApplicationAndGatesCapabilities()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QByteArray savedConfig = qgetenv("XDG_CONFIG_HOME");
        const bool hadConfig = qEnvironmentVariableIsSet("XDG_CONFIG_HOME");
        qputenv("XDG_CONFIG_HOME", root.path().toUtf8());
        const auto restore = qScopeGuard([savedConfig, hadConfig] {
            if (hadConfig) {
                qputenv("XDG_CONFIG_HOME", savedConfig);
            } else {
                qunsetenv("XDG_CONFIG_HOME");
            }
        });

        const HostDescriptor alpha =
            makeHost(QStringLiteral("host-alpha"), QStringLiteral("Host Alpha"), {QStringLiteral("DesktopAlpha")},
                     {QString(HostCapability::DynamicWorkspaces), QString(HostCapability::KWinEffects)});
        const ResolvedPlacementHost resolved =
            resolvePlacementHost({alpha}, std::nullopt, 0, {QStringLiteral("DesktopAlpha")}, false);
        QVERIFY(resolved.isValid());
        QVERIFY(QDir().mkpath(QFileInfo(resolved.configPath).absolutePath()));

        std::unique_ptr<PhosphorConfig::IBackend> backend =
            PhosphorEngineRuntime::createConfigBackend(resolved.configPath, resolved.configVersion);
        QVERIFY(backend != nullptr);

        PhosphorControl::ApplicationController app;
        std::unique_ptr<PlacementControlSession> session =
            PlacementControlSession::create(&app, resolved, backend.get());
        QVERIFY(session != nullptr);
        QCOMPARE(PlacementControlSession::forApplication(&app), session.get());
        QCOMPARE(session->hostId(), QStringLiteral("host-alpha"));
        QCOMPARE(session->hostName(), QStringLiteral("Host Alpha"));
        QCOMPARE(session->configFilePath(), resolved.configPath);
        QCOMPARE(session->backend(), backend.get());
        QVERIFY(session->ruleStore() != nullptr);
        QVERIFY(session->ruleStoreWatcher() != nullptr);
        QVERIFY(session->ipcClient() != nullptr);
        QVERIFY(session->serviceWatcher() != nullptr);
        QVERIFY(session->coreSettings() != nullptr);
        QCOMPARE(session->ruleStore()->filePath(),
                 PhosphorEngineRuntime::ConfigDefaults::rulesFilePathBeside(resolved.configPath));

        // Capabilities derived from HostDescriptor.
        QVERIFY(session->hasCapability(HostCapability::DynamicWorkspaces));
        QVERIFY(session->hasCapability(QStringLiteral("kwin-effects")));
        QVERIFY(!session->hasCapability(HostCapability::CompositorOutputs));
        QVERIFY(session->supportsDynamicWorkspaces());
        QVERIFY(session->appliesWindowAppearance());

        // Writing through coreSettings() persists into host-alpha's config.json.
        session->coreSettings()->setModeEnabled(QStringLiteral("monocle"), false);
        QVERIFY(session->coreSettings()->save());
        QVERIFY(QFile::exists(resolved.configPath));

        QFile savedFile(resolved.configPath);
        QVERIFY(savedFile.open(QIODevice::ReadOnly));
        const QJsonObject doc = QJsonDocument::fromJson(savedFile.readAll()).object();
        QCOMPARE(doc.value(QStringLiteral("Placement"))
                     .toObject()
                     .value(QStringLiteral("EnabledModes"))
                     .toObject()
                     .value(QStringLiteral("monocle"))
                     .toBool(true),
                 false);

        // Active session tracking cleans up cleanly on teardown.
        PlacementControlSession::setActiveSession(session.get());
        QCOMPARE(PlacementControlSession::activeSession(), session.get());
        QVERIFY(PlacementControlSession::activeSupportsDynamicWorkspaces());
        session.reset();
        QCOMPARE(PlacementControlSession::forApplication(&app), nullptr);
        QCOMPARE(PlacementControlSession::activeSession(), nullptr);
    }

    void controlSession_createFailurePaths()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString configPath = root.filePath(QStringLiteral("fail/config.json"));
        QVERIFY(QDir().mkpath(QFileInfo(configPath).absolutePath()));

        std::unique_ptr<PhosphorConfig::IBackend> backend =
            PhosphorEngineRuntime::createConfigBackend(configPath, std::nullopt);
        QVERIFY(backend != nullptr);

        // Invalid host returns nullptr.
        ResolvedPlacementHost invalid;
        QCOMPARE(PlacementControlSession::create(nullptr, invalid, backend.get()), nullptr);

        // Null backend returns nullptr.
        ResolvedPlacementHost valid;
        valid.source = ResolvedPlacementHost::Source::LegacyHost;
        valid.configPath = configPath;
        QCOMPARE(PlacementControlSession::create(nullptr, valid, nullptr), nullptr);

        // Non-file-backed backend returns nullptr with a warning.
        NonFileBackend nonFile;
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("reads no file")));
        QCOMPARE(PlacementControlSession::create(nullptr, valid, &nonFile), nullptr);
    }

    void controlSession_registryMultiAppDuplicateAndDestroyedApp()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString configPath = root.filePath(QStringLiteral("multi/config.json"));
        QVERIFY(QDir().mkpath(QFileInfo(configPath).absolutePath()));

        std::unique_ptr<PhosphorConfig::IBackend> backend =
            PhosphorEngineRuntime::createConfigBackend(configPath, std::nullopt);
        QVERIFY(backend != nullptr);

        ResolvedPlacementHost host;
        host.source = ResolvedPlacementHost::Source::LegacyHost;
        host.configPath = configPath;

        // Multiple simultaneous ApplicationControllers resolve independently.
        PhosphorControl::ApplicationController appA;
        PhosphorControl::ApplicationController appB;
        auto sessionA = PlacementControlSession::create(&appA, host, backend.get());
        auto sessionB = PlacementControlSession::create(&appB, host, backend.get());
        QVERIFY(sessionA != nullptr);
        QVERIFY(sessionB != nullptr);
        QCOMPARE(PlacementControlSession::forApplication(&appA), sessionA.get());
        QCOMPARE(PlacementControlSession::forApplication(&appB), sessionB.get());

        // Refused second session on appA preserves first in forApplication(), and
        // destroying the second leaves the first intact.
        auto duplicateA = PlacementControlSession::create(&appA, host, backend.get());
        QVERIFY(duplicateA != nullptr);
        QCOMPARE(PlacementControlSession::forApplication(&appA), sessionA.get());
        duplicateA.reset();
        QCOMPARE(PlacementControlSession::forApplication(&appA), sessionA.get());

        sessionB.reset();
        QCOMPARE(PlacementControlSession::forApplication(&appB), nullptr);
        QCOMPARE(PlacementControlSession::forApplication(&appA), sessionA.get());
        sessionA.reset();
        QCOMPARE(PlacementControlSession::forApplication(&appA), nullptr);

        // Destroying ApplicationController before its session synchronously erases
        // the registry entry so a stale pointer can never match.
        auto transientApp = std::make_unique<PhosphorControl::ApplicationController>();
        const PhosphorControl::ApplicationController* rawApp = transientApp.get();
        auto orphanSession = PlacementControlSession::create(transientApp.get(), host, backend.get());
        QCOMPARE(PlacementControlSession::forApplication(rawApp), orphanSession.get());
        transientApp.reset();
        QCOMPARE(PlacementControlSession::forApplication(rawApp), nullptr);
        orphanSession.reset();
    }

    void controlSession_settingsSessionLifetimeAndDetachNullGuard()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString configPath = root.filePath(QStringLiteral("life/config.json"));
        QVERIFY(QDir().mkpath(QFileInfo(configPath).absolutePath()));

        std::unique_ptr<PhosphorConfig::IBackend> backend =
            PhosphorEngineRuntime::createConfigBackend(configPath, std::nullopt);
        ResolvedPlacementHost host;
        host.source = ResolvedPlacementHost::Source::LegacyHost;
        host.configPath = configPath;

        auto session = PlacementControlSession::create(nullptr, host, backend.get());
        QVERIFY(session != nullptr);

        // setSettingsSession clears automatically when lifetimeObject() is destroyed.
        auto stub = std::make_unique<StubSettingsSession>();
        session->setSettingsSession(stub.get());
        QCOMPARE(session->settingsSession(), stub.get());
        stub.reset();
        QCOMPARE(session->settingsSession(), nullptr);

        // detachFrom(nullptr) must be a no-op and must not disconnect existing receivers.
        QObject receiver;
        int signalCount = 0;
        connect(session.get(), &PlacementControlSession::serviceRunningChanged, &receiver, [&signalCount] {
            ++signalCount;
        });
        session->detachFrom(nullptr);
        Q_EMIT session->serviceRunningChanged();
        QCOMPARE(signalCount, 1);

        // detachFrom(&receiver) disconnects receiver cleanly.
        session->detachFrom(&receiver);
        Q_EMIT session->serviceRunningChanged();
        QCOMPARE(signalCount, 1);
    }

    void controlSession_externalWindowDecorationsCombinesWithPlacementSettingsHost()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QByteArray savedConfig = qgetenv("XDG_CONFIG_HOME");
        const bool hadConfig = qEnvironmentVariableIsSet("XDG_CONFIG_HOME");
        qputenv("XDG_CONFIG_HOME", root.path().toUtf8());
        const auto restoreEnv = qScopeGuard([savedConfig, hadConfig] {
            if (hadConfig) {
                qputenv("XDG_CONFIG_HOME", savedConfig);
            } else {
                qunsetenv("XDG_CONFIG_HOME");
            }
        });

        const PhosphorEngineRuntime::PlacementSettingsHost savedHost = PhosphorEngineRuntime::placementSettingsHost();
        const auto restoreHost = qScopeGuard([savedHost] {
            PhosphorEngineRuntime::setPlacementSettingsHost(savedHost);
        });

        const HostDescriptor alpha = makeHost(QStringLiteral("host-alpha"), QStringLiteral("Host Alpha"),
                                              {QStringLiteral("DesktopAlpha")}, {QString(HostCapability::KWinEffects)});
        const HostDescriptor beta =
            makeHost(QStringLiteral("host-beta"), QStringLiteral("Host Beta"), {QStringLiteral("DesktopBeta")},
                     {QString(HostCapability::CompositorOutputs), QString(HostCapability::ExternalWindowDecorations)});

        const ResolvedPlacementHost resolvedAlpha =
            resolvePlacementHost({alpha}, std::nullopt, 0, {QStringLiteral("DesktopAlpha")}, false);
        const ResolvedPlacementHost resolvedBeta =
            resolvePlacementHost({beta}, std::nullopt, 0, {QStringLiteral("DesktopBeta")}, false);
        QVERIFY(QDir().mkpath(QFileInfo(resolvedAlpha.configPath).absolutePath()));
        QVERIFY(QDir().mkpath(QFileInfo(resolvedBeta.configPath).absolutePath()));

        auto backendAlpha =
            PhosphorEngineRuntime::createConfigBackend(resolvedAlpha.configPath, resolvedAlpha.configVersion);
        auto backendBeta =
            PhosphorEngineRuntime::createConfigBackend(resolvedBeta.configPath, resolvedBeta.configVersion);

        auto sessionAlpha = PlacementControlSession::create(nullptr, resolvedAlpha, backendAlpha.get());
        auto sessionBeta = PlacementControlSession::create(nullptr, resolvedBeta, backendBeta.get());
        QVERIFY(sessionAlpha != nullptr);
        QVERIFY(sessionBeta != nullptr);

        // Even with an explicit PlacementSettingsHost that sets appliesWindowAppearance=true,
        // ExternalWindowDecorations on the descriptor disables window appearance.
        PhosphorEngineRuntime::PlacementSettingsHost explicitTrue;
        explicitTrue.appliesWindowAppearance = true;
        PhosphorEngineRuntime::setPlacementSettingsHost(explicitTrue);
        QVERIFY(sessionAlpha->appliesWindowAppearance());
        QVERIFY(!sessionBeta->appliesWindowAppearance());

        // With appliesWindowAppearance=false on PlacementSettingsHost, both are false.
        PhosphorEngineRuntime::PlacementSettingsHost explicitFalse;
        explicitFalse.appliesWindowAppearance = false;
        PhosphorEngineRuntime::setPlacementSettingsHost(explicitFalse);
        QVERIFY(!sessionAlpha->appliesWindowAppearance());
        QVERIFY(!sessionBeta->appliesWindowAppearance());
    }

    void serviceWatcher_resetsRunningOnStopIpcAndDestruction()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString socketPath = dir.filePath(QStringLiteral("placement.sock"));

        FakePlacementStatusTarget target;
        PhosphorIpc::IpcRouter router;
        QVERIFY(router.registerTarget(QString(PhosphorPlacementIpc::Target::Placement), &target));
        QVERIFY(router.start(socketPath));
        const auto stopRouter = qScopeGuard([&router] {
            router.stop();
        });

        const QString configPath = dir.filePath(QStringLiteral("ipc/config.json"));
        QVERIFY(QDir().mkpath(QFileInfo(configPath).absolutePath()));
        auto backend = PhosphorEngineRuntime::createConfigBackend(configPath, std::nullopt);

        ResolvedPlacementHost host;
        host.source = ResolvedPlacementHost::Source::LegacyHost;
        host.configPath = configPath;
        host.socketPath = socketPath;

        auto session = PlacementControlSession::create(nullptr, host, backend.get());
        QVERIFY(session != nullptr);
        QVERIFY(!session->isServiceRunning());

        QSignalSpy runningSpy(session.get(), &PlacementControlSession::serviceRunningChanged);
        session->ipcClient()->start();
        QTRY_VERIFY_WITH_TIMEOUT(session->isServiceRunning(), 3000);
        QCOMPARE(runningSpy.count(), 1);

        // stopIpc() must reset PlacementServiceWatcher to not-running.
        session->stopIpc();
        QVERIFY(!session->isServiceRunning());
        QCOMPARE(runningSpy.count(), 2);

        // Reconnect, then destroy session: destructor must NOT emit serviceRunningChanged().
        runningSpy.clear();
        session->ipcClient()->start();
        QTRY_VERIFY_WITH_TIMEOUT(session->isServiceRunning(), 3000);
        runningSpy.clear();
        session.reset();
        QCOMPARE(runningSpy.count(), 0);

        // Standalone PlacementServiceWatcher resets when its PlacementIpcClient is destroyed.
        auto standaloneIpc = std::make_unique<PlacementIpcClient>(socketPath);
        PlacementServiceWatcher watcher(standaloneIpc.get());
        QSignalSpy watcherSpy(&watcher, &PlacementServiceWatcher::runningChanged);
        standaloneIpc->start();
        QTRY_VERIFY_WITH_TIMEOUT(watcher.isRunning(), 3000);
        standaloneIpc.reset();
        QVERIFY(!watcher.isRunning());
        QCOMPARE(watcherSpy.count(), 2);
    }
};

QTEST_GUILESS_MAIN(TestPlacementControlCore)
#include "test_placement_control_core.moc"
