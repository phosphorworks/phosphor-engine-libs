// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRules/ActionTypes.h>
#include <PhosphorEngineRules/ContextRuleBridge.h>
#include <PhosphorEngineRules/MatchFields.h>
#include <PhosphorEngineRules/Registration.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/ConfigMigrationHost.h>
#include <PhosphorEngineRuntime/ControlService.h>
#include <PhosphorEngineRuntime/DragResolver.h>
#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/LayoutService.h>
#include <PhosphorEngineRuntime/OverlayService.h>
#include <PhosphorEngineRuntime/RuleService.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/SnapService.h>
#include <PhosphorEngineRuntime/WindowTracker.h>
#include <PhosphorFsLoader/WatchedFileSet.h>
#include <PhosphorLayer/ILayerShellTransport.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorPlacement/WindowTrackingService.h>
#include <PhosphorProtocol/ServiceConstants.h>
#include <PhosphorProtocol/WindowTypeEnum.h>
#include <PhosphorRules/FieldRegistry.h>
#include <PhosphorRules/MatchExpression.h>
#include <PhosphorRules/Rule.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorScreens/IPanelSource.h>
#include <PhosphorScreens/IPhysicalScreenSource.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorScreens/VirtualScreen.h>
#include <PhosphorSnapEngine/SnapEngine.h>
#include <PhosphorZones/AssignmentEntry.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/Zone.h>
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

#include <memory>

namespace {

using PhosphorEngineRuntime::ConfigDefaults;
using PhosphorEngineRuntime::EngineRuntime;
using PhosphorEngineRuntime::LayoutService;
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

/// A runtime with two monitors and three layouts. Every edit is for the first
/// monitor.
struct LayoutChangeFixture
{
    const QString screenId = QStringLiteral("Acme:SessionMon:3001");
    const QString otherScreenId = QStringLiteral("Acme:OtherMon:3002");
    const QString first = QUuid::createUuid().toString();
    const QString second = QUuid::createUuid().toString();
    const QString third = QUuid::createUuid().toString();
    /// The saved layout of the other monitor. Empty for none.
    QString otherLayout;
    /// Save a rule for a window of another app too.
    bool otherWindowRule = false;
    const QString window = QStringLiteral("org.example.app|1");
    const QString otherWindow = QStringLiteral("org.example.app|2");
    IsolatedXdgGuard xdg;
    /// The context of a connection that ends before the runtime stops.
    QObject receiver;
    std::unique_ptr<EngineRuntime> runtime;

    LayoutChangeFixture() = default;
    Q_DISABLE_COPY_MOVE(LayoutChangeFixture)
    ~LayoutChangeFixture()
    {
        if (runtime) {
            runtime->windowTracker()->disconnect(&receiver);
            runtime->stop();
        }
    }

    bool start()
    {
        if (!xdg.configHome.isValid() || !xdg.dataHome.isValid()) {
            return false;
        }
        const QString layoutDir = xdg.dataHome.path() + QLatin1Char('/') + ConfigDefaults::layoutsSubdir();
        for (const QString& id : {first, second, third}) {
            if (!writeSampleLayout(layoutDir, QUuid(id), QStringLiteral("Layout ") + id)) {
                return false;
            }
        }
        const PhysicalScreen screen{
            .name = QStringLiteral("DP-1"),
            .identifier = screenId,
            .geometry = QRect(0, 0, 2560, 1440),
            .qscreen = nullptr,
        };
        const PhysicalScreen other{
            .name = QStringLiteral("DP-2"),
            .identifier = otherScreenId,
            .geometry = QRect(2560, 0, 1920, 1080),
            .qscreen = nullptr,
        };
        runtime = std::make_unique<EngineRuntime>(makePlatform({screen, other}));
        runtime->setConfigWatchDebounceForTest(20);
        if (!runtime->init()) {
            return false;
        }
        runtime->start();
        runtime->settings()->setSnappingEnabled(true);
        runtime->settings()->setAutotileEnabled(true);
        runtime->settings()->setSessionOnlyLayoutSwitches(true);
        return runtime->settings()->save();
    }

    PhosphorZones::LayoutRegistry* layouts() const
    {
        return runtime->layoutManager();
    }

    /// The layout that the monitor shows.
    QString current() const
    {
        return layouts()->assignmentIdForScreen(screenId, 1, QString());
    }

    /// The user puts a window on the first zone of its monitor's layout.
    bool snapWindow() const
    {
        return snapWindow(window, screenId, 100);
    }

    bool snapWindow(const QString& id, const QString& screen, int x) const
    {
        PhosphorEngineRuntime::WindowTracker* const tracker = runtime->windowTracker();
        namespace Key = PhosphorProtocol::Service::WindowMetadataKey;
        const QString app = id.section(QLatin1Char('|'), 0, 0);
        tracker->setWindowMetadata(id.section(QLatin1Char('|'), 1), app, app, QStringLiteral("Text"), QString(), 100, 1,
                                   QString(), static_cast<int>(PhosphorProtocol::WindowType::Normal),
                                   {{QString(Key::Width), 800}, {QString(Key::Height), 600}});
        tracker->setFrameGeometry(id, x, 100, 800, 600);
        const QString zone = shownZone(screen);
        runtime->snapService()->windowSnapped(id, zone, screen);
        return !zone.isEmpty() && zoneOf(id) == zone;
    }

    /// The first zone of the layout that the monitor shows.
    QString shownZone(const QString& screen) const
    {
        const PhosphorZones::Layout* const layout = layouts()->layoutForScreen(screen, 1, QString());
        return !layout || layout->zones().isEmpty() ? QString() : layout->zones().constFirst()->id().toString();
    }

    QString zoneOf(const QString& id) const
    {
        return runtime->windowTracker()->service()->zoneForWindow(id);
    }

    void switchForTheSession(const QString& id) const
    {
        switchForTheSession(screenId, id);
    }

    void switchForTheSession(const QString& screen, const QString& id) const
    {
        const PhosphorZones::LayoutRegistry::LayoutSwitchScope layoutSwitch(layouts());
        layouts()->assignLayoutById(screen, 0, QString(), id);
    }

    /// Another process writes rules.json with this layout for the monitor, or
    /// with no layout for an empty @p id. The runtime reads it at once.
    void saveOutside(const QString& id, bool withGapRule = false) const
    {
        PhosphorRules::RuleStore writer(ConfigDefaults::rulesFilePath());
        writer.load();
        const bool tiling = id == QLatin1String("autotile:bsp");
        const bool scrolling = id == QLatin1String("scrolling:");
        const PhosphorRules::Rule assignment = PhosphorEngineRules::ContextRuleBridge::makeAssignmentRule(
            QStringLiteral("Saved"), screenId, 0, QString(),
            tiling          ? QStringLiteral("autotile")
                : scrolling ? QStringLiteral("scrolling")
                            : QStringLiteral("snapping"),
            tiling || scrolling ? QString() : id, tiling ? QStringLiteral("bsp") : QString(), 100, QString());
        QList<PhosphorRules::Rule> rules;
        if (!id.isEmpty()) {
            rules.append(assignment);
        }
        if (!otherLayout.isEmpty()) {
            rules.append(PhosphorEngineRules::ContextRuleBridge::makeAssignmentRule(
                QStringLiteral("Other"), otherScreenId, 0, QString(), QStringLiteral("snapping"), otherLayout,
                QString(), 90, QString()));
        }
        if (otherWindowRule) {
            PhosphorRules::Rule other;
            other.id = QUuid::createUuid();
            other.name = QStringLiteral("Another app");
            other.priority = 5;
            other.match = PhosphorRules::MatchExpression::makeLeaf(
                PhosphorRules::Field::AppId, PhosphorRules::Operator::Equals, QStringLiteral("org.example.other"));
            PhosphorRules::RuleAction action;
            action.type = QString(PhosphorEngineRules::ActionType::Float);
            other.actions.append(action);
            rules.append(other);
        }
        if (withGapRule) {
            PhosphorRules::Rule gap;
            gap.id = QUuid::createUuid();
            gap.name = QStringLiteral("Gap");
            gap.priority = 1;
            gap.match = assignment.match;
            PhosphorRules::RuleAction action;
            action.type = QString(PhosphorEngineRules::ActionType::SetInnerGap);
            action.params.insert(QStringLiteral("value"), 20);
            gap.actions.append(action);
            rules.append(gap);
        }
        QVERIFY(writer.setAllRules(rules));
        runtime->ruleService()->reloadRules();
    }
};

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

    /// Another process saves a layout for a monitor. The new layout is applied
    /// once, which moves the windows. A layout that this process saves is not
    /// applied here, because its writer does that.
    void outsideAssignment_isAppliedOnce_data()
    {
        // The layout before: of a session switch or saved.
        QTest::addColumn<bool>("session");
        QTest::addColumn<QString>("before");
        QTest::addColumn<QString>("after");
        // What the same save has too.
        QTest::addColumn<QString>("with");
        const QString zones = QStringLiteral("zones");
        const QString tiling = QStringLiteral("tiling");
        QTest::newRow("switch") << true << zones << zones << QString();
        QTest::newRow("switch, gap rule") << true << zones << zones << QStringLiteral("gap");
        QTest::newRow("switch, setting") << true << zones << zones << QStringLiteral("setting");
        QTest::newRow("switch, setting first") << true << zones << zones << QStringLiteral("setting first");
        QTest::newRow("switch, to tiling") << true << zones << tiling << QString();
        QTest::newRow("switch, from tiling") << true << tiling << zones << QString();
        QTest::newRow("switch, tiling off") << true << tiling << zones << QStringLiteral("tiling off");
        QTest::newRow("switch, applied by its writer") << true << zones << zones << QStringLiteral("apply");
        QTest::newRow("saved") << false << zones << zones << QString();
        QTest::newRow("saved, gap rule") << false << zones << zones << QStringLiteral("gap");
        QTest::newRow("saved, setting") << false << zones << zones << QStringLiteral("setting");
        QTest::newRow("saved, tiling off") << false << tiling << zones << QStringLiteral("tiling off");
    }

    void outsideAssignment_isAppliedOnce()
    {
        QFETCH(bool, session);
        QFETCH(QString, before);
        QFETCH(QString, after);
        QFETCH(QString, with);
        LayoutChangeFixture f;
        QVERIFY(f.start());
        const QString tiling = QStringLiteral("autotile:bsp");
        const QString idBefore = before == QLatin1String("tiling") ? tiling : f.first;
        const QString idAfter = after == QLatin1String("tiling") ? tiling : f.second;
        if (session) {
            f.switchForTheSession(idBefore);
        } else {
            f.layouts()->assignLayoutById(f.screenId, 0, QString(), idBefore);
        }
        QCOMPARE(f.layouts()->sessionAssignmentCount(), session ? 1 : 0);
        QCOMPARE(f.current(), idBefore);
        QTest::qWait(100);

        QSignalSpy applied(f.runtime->layoutService(), &LayoutService::assignmentChangesApplied);
        if (with.startsWith(QLatin1String("setting")) || with == QLatin1String("tiling off")) {
            Settings writer;
            if (with == QLatin1String("tiling off")) {
                writer.setAutotileEnabled(false);
            } else {
                writer.setAdjacentThreshold(writer.adjacentThreshold() == 24 ? 32 : 24);
            }
            QVERIFY(writer.save());
        }
        if (with == QLatin1String("setting first")) {
            f.runtime->settings()->reloadPreservingLocalEdits();
        }
        f.saveOutside(idAfter, with == QLatin1String("gap"));
        QCOMPARE(f.layouts()->sessionAssignmentCount(), 0);
        QCOMPARE(f.current(), idAfter);
        if (with == QLatin1String("apply")) {
            f.runtime->layoutService()->applyAssignmentChangesFor({f.screenId});
        }
        QTRY_COMPARE_WITH_TIMEOUT(applied.count(), 1, 2000);
        QCOMPARE(applied.at(0).at(0).toStringList(), QStringList{f.screenId});
        QTest::qWait(100);
        QCOMPARE(applied.count(), 1);
        QCOMPARE(f.current(), idAfter);

        // This process saves an assignment of one desktop, which ends a switch
        // of the monitor.
        f.switchForTheSession(f.first);
        QCOMPARE(f.layouts()->sessionAssignmentCount(), 1);
        QTest::qWait(50);
        applied.clear();
        f.layouts()->assignLayoutById(f.screenId, 1, QString(), f.second);
        QCOMPARE(f.layouts()->sessionAssignmentCount(), 0);
        QTest::qWait(50);
        QCOMPARE(applied.count(), 0);
    }

    /// An outside save after which the monitor shows the same layout.
    void outsideSave_ofTheSameLayoutAppliesNothing_data()
    {
        QTest::addColumn<bool>("session");
        QTest::addColumn<QString>("save");
        for (const bool session : {false, true}) {
            const char* const before = session ? "switch" : "saved";
            QTest::addRow("%s, same layout", before) << session << QStringLiteral("same");
            QTest::addRow("%s, there and back", before) << session << QStringLiteral("back");
            QTest::addRow("%s, now the default", before) << session << QStringLiteral("default");
        }
    }

    void outsideSave_ofTheSameLayoutAppliesNothing()
    {
        QFETCH(bool, session);
        QFETCH(QString, save);
        LayoutChangeFixture f;
        QVERIFY(f.start());
        f.saveOutside(f.first);
        if (session) {
            f.saveOutside(f.second);
            f.switchForTheSession(f.first);
        }
        QTest::qWait(100);
        QCOMPARE(f.current(), f.first);
        QCOMPARE(f.layouts()->sessionAssignmentCount(), session ? 1 : 0);

        QSignalSpy applied(f.runtime->layoutService(), &LayoutService::assignmentChangesApplied);
        if (save == QLatin1String("default")) {
            Settings writer;
            writer.setDefaultLayoutId(f.first);
            QVERIFY(writer.save());
            // The rules come first, and until the settings come the monitor
            // shows another layout.
            f.saveOutside(QString());
            QVERIFY(f.current() != f.first);
        } else if (save == QLatin1String("back")) {
            f.saveOutside(session ? f.third : f.second);
            QVERIFY(f.current() != f.first);
            f.saveOutside(f.first);
        } else {
            f.saveOutside(f.first, true);
        }
        QTest::qWait(150);
        QCOMPARE(f.layouts()->sessionAssignmentCount(), 0);
        QCOMPARE(f.current(), f.first);
        // The other monitor shows the new default.
        QCOMPARE(applied.count(), save == QLatin1String("default") ? 1 : 0);
        if (!applied.isEmpty()) {
            QCOMPARE(applied.at(0).at(0).toStringList(), QStringList{f.otherScreenId});
        }
    }

    /// The saved layout is the default too, so clearing its rule alone changes
    /// nothing. The new default that comes with it does.
    void outsideClear_withANewDefaultIsApplied()
    {
        LayoutChangeFixture f;
        QVERIFY(f.start());
        f.runtime->settings()->setDefaultLayoutId(f.first);
        QVERIFY(f.runtime->settings()->save());
        f.saveOutside(f.first);
        QTest::qWait(100);

        QSignalSpy applied(f.runtime->layoutService(), &LayoutService::assignmentChangesApplied);
        Settings writer;
        writer.setDefaultLayoutId(f.second);
        QVERIFY(writer.save());
        f.saveOutside(QString());
        QCOMPARE(f.current(), f.first);
        QTRY_COMPARE_WITH_TIMEOUT(applied.count(), 1, 2000);
        QCOMPARE(f.current(), f.second);
        QStringList screens = applied.at(0).at(0).toStringList();
        screens.sort();
        QCOMPARE(screens, QStringList({f.otherScreenId, f.screenId}));
        QTest::qWait(100);
        QCOMPARE(applied.count(), 1);
    }

    /// A master switch in config.json, alone or saved with a rule that is no
    /// assignment. The switch moves the monitor between zones and tiling, and
    /// the settings lay it out, once.
    void outsideModeSwitch_isLaidOutOnce_data()
    {
        // The saved layout of the monitor: zones, tiling, scrolling, or none
        // for the default.
        QTest::addColumn<QString>("saved");
        QTest::addColumn<QString>("change");
        QTest::addColumn<bool>("withRule");
        for (const bool withRule : {false, true}) {
            const char* const rule = withRule ? ", with a rule" : "";
            QTest::addRow("tiling off%s", rule) << QStringLiteral("tiling") << QStringLiteral("tiling off") << withRule;
            QTest::addRow("tiling off, new default%s", rule)
                << QStringLiteral("tiling") << QStringLiteral("tiling off, new default") << withRule;
            QTest::addRow("scrolling off%s", rule)
                << QStringLiteral("scrolling") << QStringLiteral("scrolling off") << withRule;
            QTest::addRow("snapping on%s", rule) << QString() << QStringLiteral("snapping on") << withRule;
            QTest::addRow("snapping on, new default%s", rule)
                << QString() << QStringLiteral("snapping on, new default") << withRule;
            QTest::addRow("snapping off%s", rule)
                << QStringLiteral("zones") << QStringLiteral("snapping off") << withRule;
            QTest::addRow("snapping off, default%s", rule) << QString() << QStringLiteral("snapping off") << withRule;
        }
    }

    void outsideModeSwitch_isLaidOutOnce()
    {
        QFETCH(QString, saved);
        QFETCH(QString, change);
        QFETCH(bool, withRule);
        LayoutChangeFixture f;
        QVERIFY(f.start());
        Settings* const settings = f.runtime->settings();
        settings->setDefaultLayoutId(f.first);
        settings->setScrollingEnabled(true);
        QVERIFY(settings->save());
        f.saveOutside(QString());
        QTest::qWait(100);
        QCOMPARE(f.current(), f.first);
        QVERIFY(f.snapWindow());
        QVERIFY(f.snapWindow(f.otherWindow, f.otherScreenId, 2700));
        const QString firstZone = f.zoneOf(f.window);

        if (change.startsWith(QLatin1String("snapping on"))) {
            settings->setSnappingEnabled(false);
            QVERIFY(settings->save());
        }
        const QString layout = saved == QLatin1String("zones") ? f.first
            : saved == QLatin1String("tiling")                 ? QStringLiteral("autotile:bsp")
            : saved == QLatin1String("scrolling")              ? QStringLiteral("scrolling:")
                                                               : QString();
        f.saveOutside(layout);
        QTest::qWait(150);
        const bool toTiling = change == QLatin1String("snapping off");
        QCOMPARE(f.runtime->windowTracker()->snapEngine()->isActiveOnScreen(f.screenId), toTiling);

        QSignalSpy applied(f.runtime->layoutService(), &LayoutService::assignmentChangesApplied);
        QHash<QString, int> moves;
        connect(f.runtime->windowTracker(), &PhosphorEngineRuntime::WindowTracker::applyGeometriesBatch, &f.receiver,
                [&moves](const PhosphorProtocol::WindowGeometryList& windows) {
                    for (const auto& entry : windows) {
                        ++moves[entry.windowId];
                    }
                });
        Settings writer;
        if (change.startsWith(QLatin1String("tiling off"))) {
            writer.setAutotileEnabled(false);
        } else if (change == QLatin1String("scrolling off")) {
            writer.setScrollingEnabled(false);
        } else {
            writer.setSnappingEnabled(!toTiling);
        }
        const bool newDefault = change.endsWith(QLatin1String("new default"));
        if (newDefault) {
            writer.setDefaultLayoutId(f.second);
        }
        QVERIFY(writer.save());
        if (withRule) {
            f.otherWindowRule = true;
            f.saveOutside(layout);
        }
        QTRY_COMPARE_WITH_TIMEOUT(f.runtime->windowTracker()->snapEngine()->isActiveOnScreen(f.screenId), !toTiling,
                                  2000);
        QTest::qWait(150);
        QVERIFY(!applied.contains(QVariantList{QStringList{f.screenId}}));
        // Only the new default of the other monitor can be applied.
        for (const QVariantList& screens : std::as_const(applied)) {
            QCOMPARE(screens.at(0).toStringList(), QStringList{f.otherScreenId});
        }
        if (toTiling) {
            return;
        }
        // The assignment of a monitor that scrolled stays, and it shows the default.
        if (change != QLatin1String("scrolling off")) {
            QCOMPARE(f.current(), newDefault ? f.second : f.first);
        }
        QCOMPARE(moves.value(f.window), 1);
        QCOMPARE(f.zoneOf(f.window), f.shownZone(f.screenId));
        // The other monitor tiled too when the default was tiling. Otherwise it
        // showed the old default, and the reconcile of the rule applies the new.
        const bool otherMoves = saved.isEmpty() || (newDefault && withRule);
        QCOMPARE(moves.value(f.otherWindow), otherMoves ? 1 : 0);
        QCOMPARE(f.zoneOf(f.otherWindow), otherMoves ? f.shownZone(f.otherScreenId) : firstZone);
    }

    /// Two edits at once, tiling and then the zones of before. The tiling took
    /// the window, so it goes back to its zone.
    void outsideTilingInBetween_putsTheWindowsBack_data()
    {
        // The second edit also ends a session switch of the other monitor. Then
        // the monitor leaves tiling before the reconcile.
        QTest::addColumn<bool>("other");
        // A setting saved with the edits lays the monitor out already.
        QTest::addColumn<bool>("setting");
        QTest::newRow("one monitor") << false << false;
        QTest::newRow("one monitor, setting") << false << true;
        QTest::newRow("two monitors") << true << false;
    }

    void outsideTilingInBetween_putsTheWindowsBack()
    {
        QFETCH(bool, other);
        QFETCH(bool, setting);
        LayoutChangeFixture f;
        QVERIFY(f.start());
        f.saveOutside(f.second);
        f.switchForTheSession(f.first);
        if (other) {
            f.switchForTheSession(f.otherScreenId, f.second);
        }
        QTest::qWait(100);
        QVERIFY(f.snapWindow());
        PhosphorEngineRuntime::WindowTracker* const tracker = f.runtime->windowTracker();

        QSignalSpy applied(f.runtime->layoutService(), &LayoutService::assignmentChangesApplied);
        QStringList moved;
        connect(tracker, &PhosphorEngineRuntime::WindowTracker::applyGeometriesBatch, this,
                [&moved](const PhosphorProtocol::WindowGeometryList& windows) {
                    for (const auto& entry : windows) {
                        moved.append(entry.windowId);
                    }
                });
        if (setting) {
            Settings writer;
            writer.setAdjacentThreshold(writer.adjacentThreshold() == 24 ? 32 : 24);
            QVERIFY(writer.save());
        }
        f.saveOutside(QStringLiteral("autotile:bsp"));
        if (other) {
            f.otherLayout = f.third;
        }
        f.saveOutside(f.first);
        QCOMPARE(f.layouts()->sessionAssignmentCount(), 0);
        QCOMPARE(f.current(), f.first);
        QTRY_VERIFY_WITH_TIMEOUT(moved.contains(f.window), 2000);
        QTest::qWait(100);
        QCOMPARE(moved.count(f.window), 1);
        QCOMPARE(applied.count(), other ? 1 : 0);
        if (other) {
            QCOMPARE(applied.at(0).at(0).toStringList(), QStringList{f.otherScreenId});
        }
        tracker->disconnect(this);
    }

    /// The user picks a layout before the reconcile of an edit runs. The pick
    /// moved the windows already.
    void pickAfterAnOutsideEdit_isNotAppliedAgain_data()
    {
        QTest::addColumn<QString>("with");
        QTest::newRow("layout picker") << QStringLiteral("picker");
        QTest::newRow("zone selector") << QStringLiteral("selector");
        QTest::newRow("mode toggle") << QStringLiteral("toggle");
    }

    void pickAfterAnOutsideEdit_isNotAppliedAgain()
    {
        QFETCH(QString, with);
        LayoutChangeFixture f;
        QVERIFY(f.start());
        // The toggle then writes the assignment with no signal of its own.
        f.runtime->settings()->setDefaultAutotileAlgorithm(QString(PhosphorZones::NoTilingAlgorithm));
        QVERIFY(f.runtime->settings()->save());
        f.saveOutside(f.first);
        QTest::qWait(100);
        QSignalSpy applied(f.runtime->layoutService(), &LayoutService::assignmentChangesApplied);
        f.saveOutside(f.second);
        QString picked = f.third;
        if (with == QLatin1String("picker")) {
            Q_EMIT f.runtime->overlayService()->layoutPickerSelected(f.third, f.screenId);
        } else if (with == QLatin1String("selector")) {
            f.runtime->dragResolver()->pickLayout(f.screenId, 1, QString(), f.layouts()->layoutById(QUuid(f.third)));
        } else {
            picked = QStringLiteral("autotile:none");
            f.runtime->controlService()->toggleAutotileForScreen(f.screenId);
        }
        QCOMPARE(f.current(), picked);
        QTest::qWait(150);
        QCOMPARE(f.current(), picked);
        QCOMPARE(applied.count(), 0);
    }
};

QTEST_MAIN(TestConfigAutoReload)
#include "test_config_autoreload.moc"
