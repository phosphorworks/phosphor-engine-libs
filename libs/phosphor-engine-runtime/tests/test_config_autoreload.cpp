// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRules/ContextRuleBridge.h>
#include <PhosphorEngineRules/MatchFields.h>
#include <PhosphorEngineRules/Registration.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/ConfigMigrationHost.h>
#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorFsLoader/WatchedFileSet.h>
#include <PhosphorLayer/ILayerShellTransport.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorRules/FieldRegistry.h>
#include <PhosphorRules/Rule.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorScreens/IPanelSource.h>
#include <PhosphorScreens/IPhysicalScreenSource.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorScreens/VirtualScreen.h>
#include <PhosphorZones/AssignmentEntry.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/ZoneJsonKeys.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest/QtTest>

namespace {

using PhosphorEngineRuntime::ConfigDefaults;
using PhosphorEngineRuntime::EngineRuntime;
using PhosphorEngineRuntime::Settings;
using PhosphorScreens::IPanelSource;
using PhosphorScreens::IPhysicalScreenSource;
using PhosphorScreens::PhysicalScreen;
using PhosphorScreens::VirtualScreenConfig;
using PhosphorScreens::VirtualScreenDef;
using PhosphorZones::AssignmentEntry;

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

private:
    QVector<PhysicalScreen> m_screens;
};

class FakePanelSource final : public IPanelSource
{
    Q_OBJECT
public:
    explicit FakePanelSource(QObject* parent = nullptr)
        : IPanelSource(parent)
    {
    }

    void start() override
    {
        m_started = true;
        Q_EMIT panelOffsetsChanged(nullptr);
    }

    void stop() override
    {
        m_started = false;
    }

    Offsets currentOffsets(QScreen* /*screen*/) const override
    {
        return {};
    }

    bool ready() const override
    {
        return m_started;
    }

    void requestRequery(int /*delayMs*/ = 0) override
    {
        Q_EMIT requeryCompleted();
    }

private:
    bool m_started = false;
};

class StubLayerShellTransport final : public PhosphorLayer::ILayerShellTransport
{
public:
    bool isSupported() const override
    {
        return false;
    }

    std::unique_ptr<PhosphorLayer::ITransportHandle> attach(QQuickWindow* /*win*/,
                                                            const PhosphorLayer::TransportAttachArgs& /*args*/) override
    {
        return nullptr;
    }

    CompositorLostCookie addCompositorLostCallback(CompositorLostCallback /*cb*/) override
    {
        return 1;
    }

    void removeCompositorLostCallback(CompositorLostCookie /*cookie*/) override
    {
    }
};

struct IsolatedXdgGuard
{
    QTemporaryDir configHome;
    QTemporaryDir dataHome;
    QByteArray prevConfig;
    QByteArray prevData;

    IsolatedXdgGuard()
        : prevConfig(qgetenv("XDG_CONFIG_HOME"))
        , prevData(qgetenv("XDG_DATA_HOME"))
    {
        qputenv("XDG_CONFIG_HOME", configHome.path().toUtf8());
        qputenv("XDG_DATA_HOME", dataHome.path().toUtf8());
    }

    ~IsolatedXdgGuard()
    {
        if (prevConfig.isNull()) {
            qunsetenv("XDG_CONFIG_HOME");
        } else {
            qputenv("XDG_CONFIG_HOME", prevConfig);
        }
        if (prevData.isNull()) {
            qunsetenv("XDG_DATA_HOME");
        } else {
            qputenv("XDG_DATA_HOME", prevData);
        }
    }
};

bool writeAtomicBytes(const QString& path, const QByteArray& bytes)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        return false;
    }
    if (file.write(bytes) != bytes.size()) {
        file.cancelWriting();
        return false;
    }
    return file.commit();
}

EngineRuntime::Platform makePlatform(const QVector<PhysicalScreen>& screens)
{
    EngineRuntime::Platform platform;
    platform.layerShell = std::make_unique<StubLayerShellTransport>();
    platform.panels = std::make_unique<FakePanelSource>();
    platform.physicalScreens = std::make_unique<FakePhysicalScreenSource>(screens);
    platform.useGeometrySensors = false;
    return platform;
}

VirtualScreenConfig makeTwoWaySplit(const QString& physicalId)
{
    VirtualScreenConfig cfg;
    cfg.physicalScreenId = physicalId;
    cfg.screens.append(VirtualScreenDef{
        .id = physicalId + QStringLiteral("/vs:0"),
        .physicalScreenId = physicalId,
        .displayName = QStringLiteral("Left"),
        .region = QRectF(0.0, 0.0, 0.5, 1.0),
        .index = 0,
    });
    cfg.screens.append(VirtualScreenDef{
        .id = physicalId + QStringLiteral("/vs:1"),
        .physicalScreenId = physicalId,
        .displayName = QStringLiteral("Right"),
        .region = QRectF(0.5, 0.0, 0.5, 1.0),
        .index = 1,
    });
    return cfg;
}

bool writeSampleLayout(const QString& dirPath, const QUuid& id, const QString& name)
{
    QJsonObject relGeo;
    relGeo.insert(PhosphorZones::ZoneJsonKeys::X, 0.0);
    relGeo.insert(PhosphorZones::ZoneJsonKeys::Y, 0.0);
    relGeo.insert(PhosphorZones::ZoneJsonKeys::Width, 1.0);
    relGeo.insert(PhosphorZones::ZoneJsonKeys::Height, 1.0);

    QJsonObject zone;
    zone.insert(PhosphorZones::ZoneJsonKeys::Id, QUuid::createUuid().toString());
    zone.insert(PhosphorZones::ZoneJsonKeys::ZoneNumber, 1);
    zone.insert(PhosphorZones::ZoneJsonKeys::RelativeGeometry, relGeo);

    QJsonObject layout;
    layout.insert(PhosphorZones::ZoneJsonKeys::Id, id.toString());
    layout.insert(PhosphorZones::ZoneJsonKeys::Name, name);
    layout.insert(PhosphorZones::ZoneJsonKeys::Zones, QJsonArray{zone});

    const QString path = dirPath + QLatin1Char('/') + id.toString(QUuid::WithoutBraces) + QLatin1String(".json");
    return writeAtomicBytes(path, QJsonDocument(layout).toJson(QJsonDocument::Indented));
}

} // namespace

class TestConfigAutoReload final : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        PhosphorPaths::setAppDirectoryName(QStringLiteral("test-config-autoreload"));
        PhosphorEngineRules::registerAllActions(PhosphorRules::ActionRegistry::instance());
        PhosphorEngineRules::registerPlacementFields(PhosphorRules::FieldRegistry::instance());
    }

    void configWatcher_atomicSaveCorruptTruncateSelfWriteAndLocalEdits()
    {
        IsolatedXdgGuard xdg;
        QVERIFY(xdg.configHome.isValid());
        QVERIFY(xdg.dataHome.isValid());

        const PhysicalScreen screen{
            .name = QStringLiteral("DP-1"),
            .identifier = QStringLiteral("Acme:MonitorA:1001"),
            .geometry = QRect(0, 0, 2560, 1440),
            .qscreen = nullptr,
        };
        EngineRuntime runtime(makePlatform({screen}));
        runtime.setConfigWatchDebounceForTest(20);
        QVERIFY(runtime.init());
        runtime.start();
        const auto stopGuard = qScopeGuard([&runtime]() {
            runtime.stop();
        });

        Settings* rtSettings = runtime.settings();
        QVERIFY(rtSettings != nullptr);
        const QString configPath = rtSettings->configFilePath();
        const int baseThreshold = rtSettings->adjacentThreshold();
        const int editedThreshold = (baseThreshold == 24) ? 32 : 24;
        const int baseFrameRate = rtSettings->shaderFrameRate();
        const int externalFrameRate = (baseFrameRate == 45) ? 60 : 45;
        const int localFrameRate = (externalFrameRate == 30) ? 50 : 30;

        // 1. Self-write must emit zero echo signals after the watcher debounce.
        rtSettings->setAdjacentThreshold(editedThreshold);
        QVERIFY(rtSettings->save());
        QSignalSpy selfSpy(rtSettings, &Settings::settingsChanged);
        QTest::qWait(80);
        QCOMPARE(selfSpy.count(), 0);

        // 2. External atomic QSaveFile write (via an independent Settings writer)
        // reloads live in EngineRuntime.
        {
            Settings externalWriter;
            externalWriter.setShaderFrameRate(externalFrameRate);
            QVERIFY(externalWriter.save());
        }
        QTRY_COMPARE_WITH_TIMEOUT(rtSettings->shaderFrameRate(), externalFrameRate, 2000);
        QCOMPARE(rtSettings->adjacentThreshold(), editedThreshold);

        // 3. Corrupt JSON retains prior state and marks configUnreadable().
        QVERIFY(writeAtomicBytes(configPath, QByteArrayLiteral("{not valid json")));
        QTRY_VERIFY_WITH_TIMEOUT(rtSettings->configUnreadable(), 2000);
        QCOMPARE(rtSettings->shaderFrameRate(), externalFrameRate);
        QCOMPARE(rtSettings->adjacentThreshold(), editedThreshold);

        // 4. 0-byte truncation also retains prior state and stays unreadable.
        QVERIFY(writeAtomicBytes(configPath, QByteArray{}));
        QTest::qWait(80);
        QVERIFY(rtSettings->configUnreadable());
        QCOMPARE(rtSettings->shaderFrameRate(), externalFrameRate);

        // 5. Repair via atomic write recovers readability and reloads cleanly.
        {
            // Write a valid JSON document directly to clear the unreadable state.
            QJsonObject repaired;
            repaired.insert(ConfigDefaults::versionKey(), PhosphorEngineRuntime::configSchemaVersion());
            QJsonObject shaders;
            shaders.insert(ConfigDefaults::frameRateKey(), externalFrameRate);
            repaired.insert(ConfigDefaults::shadersGroup(), shaders);
            QVERIFY(writeAtomicBytes(configPath, QJsonDocument(repaired).toJson(QJsonDocument::Indented)));
        }
        QTRY_VERIFY_WITH_TIMEOUT(!rtSettings->configUnreadable(), 2000);

        // 6. Unflushed local edit in EngineRuntime survives an external reload
        // of an unrelated key (reloadPreservingLocalEdits).
        const int externalThreshold = (editedThreshold == 18) ? 28 : 18;
        rtSettings->setShaderFrameRate(localFrameRate); // unsaved local edit
        {
            Settings externalWriter;
            externalWriter.setAdjacentThreshold(externalThreshold);
            QVERIFY(externalWriter.save());
        }
        QTRY_COMPARE_WITH_TIMEOUT(rtSettings->adjacentThreshold(), externalThreshold, 2000);
        QCOMPARE(rtSettings->shaderFrameRate(), localFrameRate);
    }

    void configWatcher_symlinkedConfigReloadsLive()
    {
        IsolatedXdgGuard xdg;
        QVERIFY(xdg.configHome.isValid());
        QVERIFY(xdg.dataHome.isValid());

        const QString configPath = ConfigDefaults::configFilePath();
        const QString targetDir = xdg.configHome.filePath(QStringLiteral("real-config"));
        QVERIFY(QDir().mkpath(targetDir));
        const QString targetPath = targetDir + QStringLiteral("/target-config.json");

        // Seed target file and point config.json symlink at it before starting EngineRuntime.
        QJsonObject initial;
        initial.insert(ConfigDefaults::versionKey(), PhosphorEngineRuntime::configSchemaVersion());
        initial.insert(ConfigDefaults::shadersGroup(), QJsonObject{{ConfigDefaults::frameRateKey(), 40}});
        QVERIFY(writeAtomicBytes(targetPath, QJsonDocument(initial).toJson(QJsonDocument::Indented)));
        QVERIFY(QDir().mkpath(QFileInfo(configPath).absolutePath()));
        QVERIFY(QFile::link(targetPath, configPath));

        const PhysicalScreen screen{
            .name = QStringLiteral("DP-1"),
            .identifier = QStringLiteral("Acme:MonitorS:1002"),
            .geometry = QRect(0, 0, 1920, 1080),
            .qscreen = nullptr,
        };
        EngineRuntime runtime(makePlatform({screen}));
        runtime.setConfigWatchDebounceForTest(20);
        QVERIFY(runtime.init());
        runtime.start();
        const auto stopGuard = qScopeGuard([&runtime]() {
            runtime.stop();
        });

        QCOMPARE(runtime.settings()->shaderFrameRate(), 40);

        // Atomically rewrite the symlink target. WatchedFileSet follows the
        // link and reloads EngineRuntime::settings() live.
        QJsonObject updated;
        updated.insert(ConfigDefaults::versionKey(), PhosphorEngineRuntime::configSchemaVersion());
        updated.insert(ConfigDefaults::shadersGroup(), QJsonObject{{ConfigDefaults::frameRateKey(), 55}});
        QVERIFY(writeAtomicBytes(targetPath, QJsonDocument(updated).toJson(QJsonDocument::Indented)));

        QTRY_COMPARE_WITH_TIMEOUT(runtime.settings()->shaderFrameRate(), 55, 2000);
    }

    void configWatcher_defersDuringScreenRenameAndFlushesOnEnd()
    {
        IsolatedXdgGuard xdg;
        QVERIFY(xdg.configHome.isValid());
        QVERIFY(xdg.dataHome.isValid());

        const PhysicalScreen screen{
            .name = QStringLiteral("DP-1"),
            .identifier = QStringLiteral("Acme:MonitorR:1003"),
            .geometry = QRect(0, 0, 2560, 1440),
            .qscreen = nullptr,
        };
        EngineRuntime runtime(makePlatform({screen}));
        runtime.setConfigWatchDebounceForTest(20);
        QVERIFY(runtime.init());
        runtime.start();
        const auto stopGuard = qScopeGuard([&runtime]() {
            runtime.stop();
        });

        Settings* rtSettings = runtime.settings();
        const int beforeRate = rtSettings->shaderFrameRate();
        const int afterRate = (beforeRate == 48) ? 54 : 48;

        // Probe watcher with a longer debounce than EngineRuntime's 20 ms
        // watcher confirms the filesystem notification was delivered while
        // isScreenRenaming() was active.
        PhosphorFsLoader::WatchedFileSet probeWatcher;
        probeWatcher.setDebounceInterval(40);
        probeWatcher.setPaths({rtSettings->configFilePath()});
        QSignalSpy probeSpy(&probeWatcher, &PhosphorFsLoader::WatchedFileSet::filesChanged);

        // Enter screen rename scope: external config write must be DEFERRED, not dropped.
        rtSettings->beginScreenRename();
        QVERIFY(rtSettings->isScreenRenaming());
        {
            Settings externalWriter;
            externalWriter.setShaderFrameRate(afterRate);
            QVERIFY(externalWriter.save());
        }
        // Wait until the probe watcher confirms the file change was delivered.
        // The value must stay unchanged while screen rename is active.
        QTRY_VERIFY_WITH_TIMEOUT(probeSpy.count() >= 1, 2000);
        QCOMPARE(rtSettings->shaderFrameRate(), beforeRate);

        // Ending screen rename flushes the deferred config reload.
        rtSettings->endScreenRename();
        QVERIFY(!rtSettings->isScreenRenaming());
        QTRY_COMPARE_WITH_TIMEOUT(rtSettings->shaderFrameRate(), afterRate, 2000);
    }

    void virtualScreenReconcile_bothOrderingsConverge_data()
    {
        QTest::addColumn<bool>("rulesFirst");
        QTest::newRow("config_before_rules") << false;
        QTest::newRow("rules_before_config") << true;
    }

    void virtualScreenReconcile_bothOrderingsConverge()
    {
        QFETCH(bool, rulesFirst);

        const QString physicalId = QStringLiteral("Acme:SplitMon:2001");
        const QString vs0 = physicalId + QStringLiteral("/vs:0");
        const QString vs1 = physicalId + QStringLiteral("/vs:1");
        const QUuid layoutId = QUuid::createUuid();

        IsolatedXdgGuard xdg;
        QVERIFY(xdg.configHome.isValid());
        QVERIFY(xdg.dataHome.isValid());

        const QString layoutDir = xdg.dataHome.path() + QLatin1Char('/') + ConfigDefaults::layoutsSubdir();
        QVERIFY(writeSampleLayout(layoutDir, layoutId, QStringLiteral("Split Layout")));

        const PhysicalScreen screen{
            .name = QStringLiteral("DP-1"),
            .identifier = physicalId,
            .geometry = QRect(0, 0, 3840, 2160),
            .qscreen = nullptr,
        };
        EngineRuntime runtime(makePlatform({screen}));
        runtime.setConfigWatchDebounceForTest(20);
        QVERIFY(runtime.init());
        runtime.start();
        const auto stopGuard = qScopeGuard([&runtime]() {
            runtime.stop();
        });

        auto* mgr = runtime.screenManager();
        auto* lm = runtime.layoutManager();
        QVERIFY(mgr != nullptr);
        QVERIFY(lm != nullptr);
        QVERIFY(lm->layoutById(layoutId) != nullptr);

        const auto writeVirtualScreensConfig = [&]() -> bool {
            Settings writer;
            return writer.setVirtualScreenConfig(physicalId, makeTwoWaySplit(physicalId)) && writer.save();
        };
        const auto writeVirtualScreenRules = [&]() -> bool {
            PhosphorRules::RuleStore writer(ConfigDefaults::rulesFilePath());
            writer.load();
            const PhosphorRules::Rule r0 = PhosphorEngineRules::ContextRuleBridge::makeAssignmentRule(
                QStringLiteral("VS0 Snap"), vs0, 0, QString(), QStringLiteral("snapping"), layoutId.toString(),
                QString(), 100, QString());
            const PhosphorRules::Rule r1 = PhosphorEngineRules::ContextRuleBridge::makeAssignmentRule(
                QStringLiteral("VS1 Tile"), vs1, 0, QString(), QStringLiteral("autotile"), QString(),
                QStringLiteral("bsp"), 99, QString());
            return writer.setAllRules({r0, r1});
        };

        if (rulesFirst) {
            // Order 2: rules.json reloads BEFORE config.json creates the virtual screens.
            QVERIFY(writeVirtualScreenRules());
            QTRY_VERIFY_WITH_TIMEOUT(lm->hasExplicitAssignment(vs0, 0, QString()), 2000);
            QVERIFY(lm->hasExplicitAssignment(vs1, 0, QString()));
            // Virtual screens do not exist yet, and the rules must NOT be pruned.
            QVERIFY(!mgr->effectiveScreenIds().contains(vs0));

            // Now config.json arrives and creates DP-1/vs:0 and DP-1/vs:1.
            QVERIFY(writeVirtualScreensConfig());
            QTRY_VERIFY_WITH_TIMEOUT(mgr->effectiveScreenIds().contains(vs0), 2000);
            QVERIFY(mgr->effectiveScreenIds().contains(vs1));
        } else {
            // Order 1: config.json creates the virtual screens BEFORE rules.json arrives.
            QVERIFY(writeVirtualScreensConfig());
            QTRY_VERIFY_WITH_TIMEOUT(mgr->effectiveScreenIds().contains(vs0), 2000);
            QVERIFY(mgr->effectiveScreenIds().contains(vs1));

            QVERIFY(writeVirtualScreenRules());
            QTRY_VERIFY_WITH_TIMEOUT(lm->hasExplicitAssignment(vs0, 0, QString()), 2000);
            QVERIFY(lm->hasExplicitAssignment(vs1, 0, QString()));
        }

        // Both orderings converge to the exact same resolved assignments and modes.
        QCOMPARE(lm->modeForScreen(vs0, 1, QString()), AssignmentEntry::Snapping);
        QCOMPARE(lm->snappingLayoutForScreen(vs0, 1, QString()), layoutId.toString());
        QCOMPARE(lm->modeForScreen(vs1, 1, QString()), AssignmentEntry::Autotile);
        QCOMPARE(lm->tilingAlgorithmForScreen(vs1, 1, QString()), QStringLiteral("bsp"));
    }
};

QTEST_MAIN(TestConfigAutoReload)
#include "test_config_autoreload.moc"
