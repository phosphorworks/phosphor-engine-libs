// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "../src/runtime/engine/outsiderules.h"
#include "parted_test_main.h"

#include <PhosphorEngineRules/ActionTypes.h>
#include <PhosphorEngineRules/ContextRuleBridge.h>
#include <PhosphorEngineRules/MatchFields.h>
#include <PhosphorEngineRules/Registration.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/ConfigMigrationHost.h>
#include <PhosphorEngineRuntime/Constants.h>
#include <PhosphorEngineRuntime/ControlService.h>
#include <PhosphorEngineRuntime/DragResolver.h>
#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/LayoutService.h>
#include <PhosphorEngineRuntime/OverlayService.h>
#include <PhosphorEngineRuntime/RuleService.h>
#include <PhosphorEngineRuntime/ScreenRuleRename.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/SnapService.h>
#include <PhosphorEngineRuntime/WindowTracker.h>
#include <PhosphorFsLoader/FileLock.h>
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
#include <PhosphorTileEngine/AutotileEngine.h>
#include <PhosphorTiles/ITileAlgorithmRegistry.h>
#include <PhosphorZones/AssignmentEntry.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/ScrollingTemplate.h>
#include <PhosphorZones/ScrollingTemplateStore.h>
#include <PhosphorZones/Zone.h>
#include <PhosphorZones/ZoneJsonKeys.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSet>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include <algorithm>
#include <array>
#include <chrono>
#include <functional>
#include <memory>
#include <optional>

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

    /// The last monitor leaves, and the first one gets the identifier @p identifier with it, as after a second monitor
    /// of the same model.
    void removeLastAndRenameFirst(const QString& identifier)
    {
        const PhysicalScreen gone = m_screens.takeLast();
        m_screens.first().identifier = identifier;
        Q_EMIT screenRemoved(gone);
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
    platform.discoverModePlugins = true;
    platform.hostCapabilities = {QStringLiteral("zones"), QStringLiteral("tiling"), QStringLiteral("scrolling"),
                                 QStringLiteral("drag-insert")};
#ifdef PHOSPHOR_CORE_MODE_PLUGIN_DIR
    platform.pluginSearchDirs = {QStringLiteral(PHOSPHOR_CORE_MODE_PLUGIN_DIR)};
#else
    platform.modePlugins = EngineRuntime::defaultBuiltInModePlugins();
#endif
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

/// Another program saves a setting.
bool writeThreshold(int value)
{
    Settings writer;
    writer.setAdjacentThreshold(value);
    return writer.save();
}

/// Another program saves a tiling algorithm.
bool writeScript(const QString& id)
{
    const QString path = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QLatin1Char('/')
        + PhosphorEngineRuntime::scriptedAlgorithmSubdir() + QLatin1Char('/') + id + QStringLiteral(".luau");
    const QByteArray source = "return pluau.algorithm { metadata = { name = \"Held\", id = \"" + id.toUtf8()
        + "\", defaultMaxWindows = 4, minimumWindows = 1 }, tile = function(ctx) return { ctx.area } end }\n";
    return writeAtomicBytes(path, source);
}

/// Another program changes a file of a layout.
bool editLayoutFile(const QString& path, const std::function<void(QJsonObject&)>& edit)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    QJsonObject json = QJsonDocument::fromJson(file.readAll()).object();
    file.close();
    edit(json);
    return writeAtomicBytes(path, QJsonDocument(json).toJson());
}

/// Another program saves a scrolling template. Its id, or a null id.
QUuid writeTemplate(const QString& name)
{
    PhosphorZones::ScrollingTemplateStore writer(ConfigDefaults::scrollingTemplatesSubdir());
    PhosphorZones::ScrollingTemplate templ;
    templ.name = name;
    templ.columns = {{0.6, 0}, {0.4, 1}};
    return writer.saveTemplate(templ);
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
    FakePhysicalScreenSource* monitors = nullptr;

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
        EngineRuntime::Platform platform = makePlatform({screen, other});
        monitors = static_cast<FakePhysicalScreenSource*>(platform.physicalScreens.get());
        runtime = std::make_unique<EngineRuntime>(std::move(platform));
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

    static QString layoutDir()
    {
        return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QLatin1Char('/')
            + ConfigDefaults::layoutsSubdir();
    }

    /// Another program saves that the first monitor shows @p layoutId.
    bool writeRule(const QString& layoutId) const
    {
        PhosphorRules::RuleStore writer(ConfigDefaults::rulesFilePath());
        writer.load();
        return writer.setAllRules({PhosphorEngineRules::ContextRuleBridge::makeAssignmentRule(
            QStringLiteral("Saved"), screenId, 0, QString(), QStringLiteral("snapping"), layoutId, QString(), 100,
            QString())});
    }

    /// Another program hides @p layoutId in the selector and puts it on the quick slot 3.
    bool writeSidecars(const QString& layoutId) const
    {
        PhosphorRules::RuleStore rules(ConfigDefaults::rulesFilePath());
        PhosphorZones::LayoutRegistry writer(&rules, ConfigDefaults::layoutsSubdir());
        writer.setLiveReload(false);
        writer.loadLayouts();
        writer.loadAssignments();
        return writer.setLayoutHidden(QUuid(layoutId), true)
            && writer.applyQuickLayoutSlotEdits({{AssignmentEntry::Snapping, 3, layoutId}});
    }

    PhosphorZones::LayoutRegistry* layouts() const
    {
        return runtime->layoutManager();
    }

    static QString layoutPath(const QString& id)
    {
        return layoutDir() + QLatin1Char('/') + QUuid(id).toString(QUuid::WithoutBraces) + QStringLiteral(".json");
    }

    [[nodiscard]] bool hasAlgorithm(const QString& id) const
    {
        const auto* const autotile = qobject_cast<const PhosphorTileEngine::AutotileEngine*>(runtime->autotileEngine());
        return autotile && autotile->algorithmRegistry() && autotile->algorithmRegistry()->hasAlgorithm(id);
    }

    /// The zone of the window is the first one of the layout @p id.
    [[nodiscard]] bool windowIsIn(const QString& id) const
    {
        const PhosphorZones::Layout* const layout = layouts()->layoutById(QUuid(id));
        return layout && !layout->zones().isEmpty()
            && runtime->windowTracker()->service()->zoneForWindow(window)
            == layout->zones().constFirst()->id().toString();
    }

    /// Wait longer than the watchers of the runtime do after a change of a file.
    static bool waitForWatchers()
    {
        const QString path = layoutDir() + QStringLiteral("/probe.txt");
        PhosphorFsLoader::WatchedFileSet probe;
        probe.setDebounceInterval(300);
        probe.setPaths({path});
        QSignalSpy probed(&probe, &PhosphorFsLoader::WatchedFileSet::filesChanged);
        return writeAtomicBytes(path, QUuid::createUuid().toByteArray()) && probed.wait();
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

/// What another program can change while the host holds the reload, in the order in which the release reads it.
enum class Held {
    Script,
    Template,
    Layout,
    LayoutSettings,
    QuickSlots,
    Settings,
    Rules
};
constexpr std::array AllHeld{Held::Script,     Held::Template, Held::Layout, Held::LayoutSettings,
                             Held::QuickSlots, Held::Settings, Held::Rules};

const char* nameOf(Held kind)
{
    switch (kind) {
    case Held::Script:
        return "script";
    case Held::Template:
        return "template";
    case Held::Layout:
        return "layout";
    case Held::LayoutSettings:
        return "layout settings";
    case Held::QuickSlots:
        return "quick slots";
    case Held::Settings:
        return "settings";
    case Held::Rules:
        return "rules";
    }
    return "";
}

/// A window is in the layout `second`, and the reload is held. Then another program changes files. A change names what
/// another change of the same set adds, where it can.
struct HeldChangesFixture : LayoutChangeFixture
{
    const QString script = QStringLiteral("held-script");
    const QString added = QUuid::createUuid().toString();
    QUuid templateId;
    int threshold = 0;
    QSet<Held> made;

    bool startHeld()
    {
        if (!start()) {
            return false;
        }
        runtime->settings()->setSessionOnlyLayoutSwitches(false);
        if (!runtime->settings()->save() || !writeRule(second) || !QTest::qWaitFor([this] {
                return current() == second;
            })) {
            return false;
        }
        QCoreApplication::processEvents();
        threshold = runtime->settings()->adjacentThreshold();
        if (!snapWindow()) {
            return false;
        }
        runtime->setFileReloadEnabled(false);
        return true;
    }

    /// The layout that the changed files name.
    [[nodiscard]] QString target() const
    {
        return made.contains(Held::Layout) ? added : third;
    }

    /// @p screen is the identifier of the first monitor in the files.
    bool change(const QSet<Held>& kinds, const QString& screen)
    {
        made = kinds;
        const auto writer = [](const std::function<bool(PhosphorZones::LayoutRegistry&)>& edit) {
            PhosphorRules::RuleStore rules(ConfigDefaults::rulesFilePath());
            PhosphorZones::LayoutRegistry registry(&rules, ConfigDefaults::layoutsSubdir());
            registry.setLiveReload(false);
            registry.loadLayouts();
            registry.loadAssignments();
            return edit(registry);
        };
        bool ok = true;
        if (kinds.contains(Held::Script)) {
            ok = ok && writeScript(script);
        }
        if (kinds.contains(Held::Template)) {
            templateId = writeTemplate(QStringLiteral("Held"));
            ok = ok && !templateId.isNull();
        }
        if (kinds.contains(Held::Layout)) {
            ok = ok && writeSampleLayout(layoutDir(), QUuid(added), QStringLiteral("Held"))
                && editLayoutFile(layoutPath(second), [&screen](QJsonObject& json) {
                       json.insert(PhosphorZones::ZoneJsonKeys::Name, QStringLiteral("Edited"));
                       json.insert(PhosphorZones::ZoneJsonKeys::AllowedScreens, QJsonArray{screen});
                   });
        }
        if (kinds.contains(Held::LayoutSettings)) {
            ok = ok && writer([this](PhosphorZones::LayoutRegistry& registry) {
                     return registry.setLayoutHidden(QUuid(second), true);
                 });
        }
        if (kinds.contains(Held::QuickSlots)) {
            ok = ok && writer([this](PhosphorZones::LayoutRegistry& registry) {
                     return registry.applyQuickLayoutSlotEdits({{AssignmentEntry::Snapping, 3, target()}})
                         && (templateId.isNull()
                             || registry.applyQuickLayoutSlotEdits(
                                 {{AssignmentEntry::Scrolling, 4, templateId.toString()}}));
                 });
        }
        if (kinds.contains(Held::Settings)) {
            Settings writes;
            writes.setAdjacentThreshold(threshold + 5);
            writes.setDefaultLayoutId(target());
            ok = ok && writes.save();
        }
        if (kinds.contains(Held::Rules)) {
            namespace Bridge = PhosphorEngineRules::ContextRuleBridge;
            QList<PhosphorRules::Rule> rules{Bridge::makeAssignmentRule(QStringLiteral("Saved"), screen, 0, QString(),
                                                                        QStringLiteral("snapping"), target(), QString(),
                                                                        100, QString())};
            if (kinds.contains(Held::Script)) {
                rules.append(Bridge::makeAssignmentRule(QStringLiteral("Tiled"), otherScreenId, 0, QString(),
                                                        QStringLiteral("autotile"), QString(), script, 90, QString()));
            } else if (kinds.contains(Held::Template)) {
                rules.append(Bridge::makeAssignmentRule(QStringLiteral("Scrolled"), otherScreenId, 0, QString(),
                                                        QStringLiteral("scrolling"), QString(), QString(), 90,
                                                        templateId.toString()));
            }
            PhosphorRules::RuleStore store(ConfigDefaults::rulesFilePath());
            ok = ok && store.setAllRules(rules);
        }
        return ok;
    }

    /// The first change in the runtime that should not be there yet. Empty when there is none.
    [[nodiscard]] QString early(const QString& screen, bool withSettings = true) const
    {
        const auto* const registry = layouts();
        if (hasAlgorithm(script)) {
            return QStringLiteral("script");
        }
        if (!templateId.isNull() && registry->scrollingTemplateStore()->contains(templateId)) {
            return QStringLiteral("template");
        }
        if (registry->layoutById(QUuid(added))
            || registry->layoutById(QUuid(second))->name() == QStringLiteral("Edited")) {
            return QStringLiteral("layout");
        }
        if (registry->layoutById(QUuid(second))->hiddenFromSelector()) {
            return QStringLiteral("layout settings");
        }
        if (!registry->quickLayoutSlots(AssignmentEntry::Snapping).isEmpty()) {
            return QStringLiteral("quick slots");
        }
        if (withSettings && runtime->settings()->adjacentThreshold() != threshold) {
            return QStringLiteral("settings");
        }
        if (registry->assignmentIdForScreen(screen, 1, QString()) != second || !windowIsIn(second)) {
            return QStringLiteral("rules");
        }
        return {};
    }

    /// The first change that is missing in the runtime. Empty when all are there.
    [[nodiscard]] QString missing(const QString& screen) const
    {
        const auto* const registry = layouts();
        if (made.contains(Held::Script) && !hasAlgorithm(script)) {
            return QStringLiteral("script");
        }
        if (made.contains(Held::Template) && !registry->scrollingTemplateStore()->contains(templateId)) {
            return QStringLiteral("template");
        }
        const PhosphorZones::Layout* const edited = registry->layoutById(QUuid(second));
        if (made.contains(Held::Layout)
            && (!registry->layoutById(QUuid(added)) || edited->name() != QStringLiteral("Edited")
                || edited->allowedScreens() != QStringList{screen})) {
            return QStringLiteral("layout");
        }
        if (edited->hiddenFromSelector() != made.contains(Held::LayoutSettings)) {
            return QStringLiteral("layout settings");
        }
        if (made.contains(Held::QuickSlots)
            && (registry->quickLayoutSlots(AssignmentEntry::Snapping).value(3) != target()
                || (made.contains(Held::Template)
                    && registry->quickLayoutSlots(AssignmentEntry::Scrolling).value(4) != templateId.toString()))) {
            return QStringLiteral("quick slots");
        }
        if (made.contains(Held::Settings)
            && (runtime->settings()->adjacentThreshold() != threshold + 5
                || QUuid(runtime->settings()->defaultLayoutId()) != QUuid(target()))) {
            return QStringLiteral("settings");
        }
        const QString shown = made.contains(Held::Rules) ? target() : second;
        if (registry->assignmentIdForScreen(screen, 1, QString()) != shown) {
            return QStringLiteral("rules");
        }
        if (!windowIsIn(shown)) {
            return QStringLiteral("zone of the window");
        }
        return {};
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

    /// Another program holds the lock of a file for longer than the limit. Changes that nobody waits for stay in
    /// memory, and the engine saves them later, at the latest when it stops.
    void aFileInUseGetsTheChangeLater_data()
    {
        QTest::addColumn<bool>("stops");
        QTest::newRow("by itself") << false;
        QTest::newRow("at the stop") << true;
    }
    void aFileInUseGetsTheChangeLater()
    {
        using namespace std::chrono_literals;
        using PhosphorFsLoader::FileLock;
        QFETCH(const bool, stops);
        IsolatedXdgGuard xdg;
        EngineRuntime runtime(makePlatform({}));
        runtime.setConfigWatchDebounceForTest(20);
        QVERIFY(runtime.init());
        runtime.start();
        auto stopGuard = qScopeGuard([&runtime]() {
            runtime.stop();
        });
        Settings* const settings = runtime.settings();
        FileLock::setDefaultTimeout(0ms);
        const auto restore = qScopeGuard([] {
            FileLock::setDefaultTimeout(std::chrono::milliseconds(FileLock::DefaultTimeoutMs));
        });
        runtime.setSaveRetryInterval(stops ? 1h : 20ms);
        const int threshold = settings->adjacentThreshold() == 24 ? 32 : 24;
        const auto rule = PhosphorEngineRules::ContextRuleBridge::makeAssignmentRule(
            QStringLiteral("later"), QStringLiteral("later"), 0, QString(), QStringLiteral("snapping"),
            QUuid::createUuid().toString(), QString(), 80, QString());
        const auto hasRule = [&rule] {
            return PhosphorRules::RuleStore(ConfigDefaults::rulesFilePath()).ruleSet().ruleById(rule.id).has_value();
        };

        std::optional<FileLock> config(FileLock::acquire(settings->configFilePath()));
        std::optional<FileLock> rules(FileLock::acquire(ConfigDefaults::rulesFilePath()));
        QVERIFY(config->isLocked() && rules->isLocked());
        settings->setAdjacentThreshold(threshold);
        QVERIFY(!settings->save());
        QVERIFY(!runtime.ruleService()->addRule(
            QString::fromUtf8(QJsonDocument(rule.toJson()).toJson(QJsonDocument::Compact))));
        settings->load();
        QCOMPARE(settings->adjacentThreshold(), threshold);
        QVERIFY(Settings().adjacentThreshold() != threshold);
        QVERIFY(!hasRule());

        config.reset();
        rules.reset();
        if (stops) {
            stopGuard.dismiss();
            runtime.stop();
            QCOMPARE(Settings().adjacentThreshold(), threshold);
            QVERIFY(hasRule());
        } else {
            QTRY_COMPARE(Settings().adjacentThreshold(), threshold);
            QTRY_VERIFY(hasRule());
        }
        QCOMPARE(settings->adjacentThreshold(), threshold);
    }

    /// The old settings are not converted yet, so the rules of the user stay in memory. A write of another file in the
    /// folder does not take them away. The end of the conversion does.
    void rulesOfMemoryStayUntilTheConversion()
    {
        IsolatedXdgGuard xdg;
        static bool s_isDue = false;
        s_isDue = true;
        const auto host = PhosphorEngineRuntime::configMigrationHost();
        const auto restore = qScopeGuard([host] {
            PhosphorEngineRuntime::setConfigMigrationHost(host);
        });
        auto changed = host;
        changed.conversionIsDue = [](const QJsonObject&) {
            return s_isDue;
        };
        PhosphorEngineRuntime::setConfigMigrationHost(changed);
        const auto rule = [](const QString& name) {
            return PhosphorEngineRules::ContextRuleBridge::makeAssignmentRule(
                name, name, 0, QString(), QStringLiteral("snapping"), QUuid::createUuid().toString(), QString(), 80,
                QString());
        };
        QVERIFY(
            PhosphorRules::RuleStore(ConfigDefaults::rulesFilePath()).setAllRules({rule(QStringLiteral("stored"))}));

        EngineRuntime runtime(makePlatform({}));
        runtime.setConfigWatchDebounceForTest(20);
        QVERIFY(runtime.init());
        runtime.start();
        const auto stopGuard = qScopeGuard([&runtime]() {
            runtime.stop();
        });
        QVERIFY(runtime.settings()->configWaitsForConversion());
        const auto count = [&runtime] {
            return runtime.ruleService()->rulesForEdit().size();
        };
        const qsizetype before = count();
        QVERIFY(!runtime.ruleService()->addRule(
            QString::fromUtf8(QJsonDocument(rule(QStringLiteral("local")).toJson()).toJson(QJsonDocument::Compact))));
        QCOMPARE(count(), before + 1);
        const QString other = QFileInfo(ConfigDefaults::rulesFilePath()).absolutePath() + QStringLiteral("/other.json");
        QVERIFY(writeAtomicBytes(other, "{}"));
        QTest::qWait(300);
        QCOMPARE(count(), before + 1);

        // Another program ends the conversion. config.json does not change with it.
        s_isDue = false;
        QVERIFY(writeAtomicBytes(other, "{ }"));
        QTRY_VERIFY(!runtime.settings()->configWaitsForConversion());
        QTRY_COMPARE(count(), before);
    }

    /// Each faulty save of config.json or rules.json gives one message with the file and the reason.
    void aFaultySaveIsTold()
    {
        LayoutChangeFixture f;
        QVERIFY(f.start());
        Settings* const settings = f.runtime->settings();
        const QString path = settings->configFilePath();
        QSignalSpy told(f.runtime.get(), &EngineRuntime::settingsFileMistake);
        const auto text = [&told] {
            return told.isEmpty() ? QString() : told.constLast().constFirst().toString();
        };
        const auto wrong = [](int threshold, int number) {
            const QJsonObject gaps{{ConfigDefaults::adjacentThresholdKey(), threshold}};
            return QJsonDocument(QJsonObject{{QStringLiteral("Snapping"), QJsonObject{{QStringLiteral("Gaps"), gaps}}},
                                             {QStringLiteral("_note"), number}})
                .toJson();
        };
        QJsonObject both = QJsonDocument::fromJson(wrong(100000, 6)).object();
        both.insert(ConfigDefaults::shadersGroup(), QJsonObject{{ConfigDefaults::frameRateKey(), 100000}});
        const QByteArray twoWrong = QJsonDocument(both).toJson();
        const int threshold = settings->adjacentThreshold();
        const QString reason =
            QStringLiteral("config.json: Snapping.Gaps.AdjacentThreshold must be a whole number from ");

        QVERIFY(writeAtomicBytes(path, wrong(100000, 1)));
        QTRY_COMPARE(told.count(), 1);
        QVERIFY2(text().startsWith(reason) && text().endsWith(QStringLiteral(". Keeping the current value.")),
                 qPrintable(text()));
        QCOMPARE(settings->adjacentThreshold(), threshold);
        // The same mistake again.
        QVERIFY(writeAtomicBytes(path, wrong(100000, 2)));
        QTRY_COMPARE(told.count(), 2);
        // The runtime leaves the mistake in its own save, and tells nothing.
        const auto readNote = [settings] {
            return settings->lastReadFile().content.value(QStringLiteral("_note")).toInt();
        };
        QTRY_COMPARE(readNote(), 2);
        settings->setShaderFrameRate(settings->shaderFrameRate() == 45 ? 60 : 45);
        QVERIFY(settings->save());
        QTest::qWait(300);
        QCOMPARE(told.count(), 2);
        // The user saves the same content again.
        QFile saved(path);
        QVERIFY(saved.open(QIODevice::ReadOnly));
        QVERIFY(writeAtomicBytes(path, saved.readAll()));
        QTRY_COMPARE(told.count(), 3);
        // The next save has nothing to write. It does not hide the save of the user after it.
        QVERIFY(settings->save());
        QVERIFY(saved.seek(0));
        QVERIFY(writeAtomicBytes(path, saved.readAll()));
        QTRY_COMPARE(told.count(), 4);
        // The runtime corrects one of two mistakes that the user knows.
        const int rate = settings->shaderFrameRate();
        QVERIFY(writeAtomicBytes(path, twoWrong));
        QTRY_COMPARE(told.count(), 5);
        QTRY_COMPARE(settings->fileMistakes(settings->lastReadFile().content).size(), 2);
        settings->setShaderFrameRate(rate == 45 ? 60 : 45);
        QVERIFY(settings->save());
        QTest::qWait(300);
        QCOMPARE(told.count(), 5);
        // The runtime saves a mistake that nobody was told of.
        f.runtime->setFileMessagesHeld(true);
        QVERIFY(writeAtomicBytes(path, "{}"));
        QTRY_COMPARE(settings->adjacentThreshold(), ConfigDefaults::adjacentThreshold());
        f.runtime->setFileMessagesHeld(false);
        QTest::qWait(300);
        f.runtime->setFileMessagesHeld(true);
        QVERIFY(writeAtomicBytes(path, wrong(100000, 4)));
        QTRY_COMPARE(settings->fileMistakes(settings->lastReadFile().content).size(), 1);
        settings->setShaderFrameRate(settings->shaderFrameRate() == 45 ? 60 : 45);
        QVERIFY(settings->save());
        f.runtime->setFileMessagesHeld(false);
        QTRY_COMPARE(told.count(), 6);
        // One message for a save that the runtime reads on a call.
        f.runtime->setFileReloadEnabled(false);
        QVERIFY(writeAtomicBytes(path, wrong(100000, 5)));
        QTest::qWait(300);
        QCOMPARE(told.count(), 6);
        f.runtime->reloadChangedFiles();
        QTRY_COMPARE(told.count(), 7);
        f.runtime->setFileReloadEnabled(true);
        QTest::qWait(300);
        QCOMPARE(told.count(), 7);

        // While the messages are held, the settings still follow the file.
        f.runtime->setFileMessagesHeld(true);
        QVERIFY(writeAtomicBytes(path, wrong(100000, 3)));
        QTest::qWait(300);
        QVERIFY(writeThreshold(threshold + 5));
        QTRY_COMPARE(settings->adjacentThreshold(), threshold + 5);
        f.runtime->setFileMessagesHeld(false);
        QTest::qWait(300);
        QCOMPARE(told.count(), 7);
        f.runtime->setFileMessagesHeld(true);
        QVERIFY(writeAtomicBytes(path, "{\"Gaps\": {\n"));
        QTest::qWait(1500);
        QCOMPARE(told.count(), 7);
        f.runtime->setFileMessagesHeld(false);
        QTRY_COMPARE(told.count(), 8);
        QVERIFY2(text().startsWith(QStringLiteral("config.json, line ")), qPrintable(text()));
        QCOMPARE(settings->adjacentThreshold(), threshold + 5);

        // An editor that empties the file before it writes it.
        QVERIFY(writeAtomicBytes(path, {}));
        QTest::qWait(200);
        QVERIFY(writeAtomicBytes(path, "{}"));
        QTest::qWait(1500);
        QCOMPARE(told.count(), 8);

        QVERIFY(writeAtomicBytes(ConfigDefaults::rulesFilePath(), "{"));
        QTRY_COMPARE(told.count(), 9);
        QVERIFY2(text().startsWith(QStringLiteral("rules.json")), qPrintable(text()));
        QVERIFY(writeAtomicBytes(ConfigDefaults::rulesFilePath(), R"({"_version": 1, "rules": []})"));
        QTRY_COMPARE(told.count(), 10);
        QVERIFY2(text().startsWith(QStringLiteral("rules.json: _version must be ")), qPrintable(text()));
        QVERIFY(writeAtomicBytes(
            ConfigDefaults::rulesFilePath(),
            QJsonDocument(QJsonObject{{QStringLiteral("_version"), PhosphorRules::RuleSet::SchemaVersion},
                                      {QStringLiteral("rules"), QJsonObject()}})
                .toJson()));
        QTRY_COMPARE(told.count(), 11);
        QCOMPARE(text(), QStringLiteral("rules.json: rules must be a list. Keeping the current settings."));
        // The runtime wrote nothing, so an empty object is not its own save.
        for (int count = 12; count <= 13; ++count) {
            QVERIFY(writeAtomicBytes(ConfigDefaults::rulesFilePath(), "{}"));
            QTRY_COMPARE(told.count(), count);
            QVERIFY2(text().startsWith(QStringLiteral("rules.json: _version must be ")), qPrintable(text()));
        }
    }

    /// A wrong rule keeps its version from before, and one without that is left out. All other rules count.
    void aWrongRuleIsTold()
    {
        LayoutChangeFixture f;
        QVERIFY(f.start());
        QVERIFY(f.writeRule(f.second));
        QTRY_COMPARE(f.current(), f.second);
        const QString path = ConfigDefaults::rulesFilePath();
        QSignalSpy told(f.runtime.get(), &EngineRuntime::settingsFileMistake);
        const auto texts = [&told] {
            QStringList all;
            for (const QList<QVariant>& call : std::as_const(told)) {
                all.append(call.constFirst().toString());
            }
            told.clear();
            return all;
        };
        const auto content = [&path] {
            QFile file(path);
            return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
        };
        QJsonObject root = content();
        QJsonArray rules = root.value(QStringLiteral("rules")).toArray();
        QVERIFY(!rules.isEmpty());
        QJsonObject known = rules.first().toObject();
        known.insert(QStringLiteral("actions"), QJsonArray());
        QJsonObject added = known;
        added.insert(QStringLiteral("id"), QUuid::createUuid().toString());
        // Its message has the number of the entry in place of a name.
        added.remove(QStringLiteral("name"));
        rules.replace(0, known);
        rules.append(added);
        root.insert(QStringLiteral("rules"), rules);

        QVERIFY(writeAtomicBytes(path, QJsonDocument(root).toJson()));
        QTRY_COMPARE(told.count(), 2);
        const QStringList both = texts();
        QVERIFY2(both.at(0).startsWith(QStringLiteral("rules.json: "))
                     && both.at(0).endsWith(QStringLiteral(". Keeping the current value.")),
                 qPrintable(both.at(0)));
        QVERIFY2(both.at(1).startsWith(QStringLiteral("rules.json: "))
                     && both.at(1).endsWith(QStringLiteral(". Leaving it out.")),
                 qPrintable(both.at(1)));
        const QString name = known.value(QStringLiteral("name")).toString();
        QVERIFY(!name.isEmpty());
        QVERIFY2(both.at(0).contains(QStringLiteral("\"%1\"").arg(name)), qPrintable(both.at(0)));
        QVERIFY2(both.at(1).contains(QStringLiteral("in rule %1, ").arg(rules.size())), qPrintable(both.at(1)));
        // The watcher of the rules reads the file too.
        QTest::qWait(300);
        QCOMPARE(f.current(), f.second);

        // The runtime leaves both in the file when it saves another rule, and tells nothing.
        QList<PhosphorRules::Rule> edited = f.runtime->ruleService()->rulesForEdit();
        edited.append(PhosphorEngineRules::ContextRuleBridge::makeAssignmentRule(
            QStringLiteral("Another"), QStringLiteral("another-screen"), 0, QString(), QStringLiteral("snapping"),
            f.second, QString(), 80, QString()));
        QVERIFY(f.runtime->ruleService()->commitRules(edited));
        QTest::qWait(300);
        QCOMPARE(texts(), QStringList());
        // With a new rule before it, the wrong entry has another number.
        const auto numberOfAdded = [&content, &added] {
            const QJsonArray entries = content().value(QStringLiteral("rules")).toArray();
            return std::ranges::find(entries, QJsonValue(added)) - entries.begin();
        };
        const auto before = numberOfAdded();
        edited.removeLast();
        edited.prepend(PhosphorEngineRules::ContextRuleBridge::makeAssignmentRule(
            QStringLiteral("Third"), QStringLiteral("third-screen"), 0, QString(), QStringLiteral("snapping"), f.second,
            QString(), 90, QString()));
        QVERIFY(f.runtime->ruleService()->commitRules(edited));
        QTest::qWait(300);
        QCOMPARE(texts(), QStringList());
        QVERIFY(numberOfAdded() != before);
        const QJsonArray saved = content().value(QStringLiteral("rules")).toArray();
        QVERIFY(saved.contains(known));
        QVERIFY(saved.contains(added));
        // The user saves the same content again.
        const auto saveAgain = [&path, &content] {
            return writeAtomicBytes(path, QJsonDocument(content()).toJson());
        };
        QVERIFY(saveAgain());
        QTRY_COMPARE(told.count(), 2);
        QString withNewNumber = both.at(1);
        withNewNumber.replace(QStringLiteral("in rule %1, ").arg(before + 1),
                              QStringLiteral("in rule %1, ").arg(numberOfAdded() + 1));
        QCOMPARE(texts(), (QStringList{both.first(), withNewNumber}));

        // A hold also stops the messages that are ready. After it, both come.
        EngineRuntime* const runtime = f.runtime.get();
        const auto hold = connect(runtime, &EngineRuntime::settingsFileMistake, runtime, [runtime] {
            runtime->setFileMessagesHeld(true);
        });
        QVERIFY(saveAgain());
        QTRY_COMPARE(told.count(), 1);
        QTest::qWait(300);
        QCOMPARE(texts(), QStringList{both.first()});
        disconnect(hold);
        runtime->setFileMessagesHeld(false);
        QCOMPARE(told.count(), 0);
        runtime->setFileMessagesHeld(true);
        QTest::qWait(300);
        QCOMPARE(told.count(), 0);
        // A save of the runtime in the hold does not hide them.
        edited.removeFirst();
        QVERIFY(runtime->ruleService()->commitRules(edited));
        QTest::qWait(300);
        runtime->setFileMessagesHeld(false);
        QTRY_COMPARE(told.count(), 2);
        QCOMPARE(texts().first(), both.first());

        // The same when the reload stops during the hold.
        told.clear();
        const auto pause = connect(runtime, &EngineRuntime::settingsFileMistake, runtime, [runtime] {
            runtime->setFileMessagesHeld(true);
            runtime->setFileReloadEnabled(false);
        });
        QVERIFY(saveAgain());
        QTRY_COMPARE(told.count(), 1);
        disconnect(pause);
        told.clear();
        runtime->setFileMessagesHeld(false);
        QTRY_COMPARE(told.count(), 2);
        runtime->setFileReloadEnabled(true);
        QTest::qWait(300);
        QCOMPARE(told.count(), 2);
        told.clear();

        // No message comes after stop().
        connect(runtime, &EngineRuntime::settingsFileMistake, runtime, [runtime] {
            runtime->stop();
        });
        QVERIFY(saveAgain());
        QTRY_COMPARE(told.count(), 1);
        QTest::qWait(300);
        QCOMPARE(told.count(), 1);
    }

    /// At the start there are no settings from before.
    void aMistakeAtTheStartIsTold()
    {
        IsolatedXdgGuard xdg;
        QVERIFY(writeAtomicBytes(ConfigDefaults::configFilePath(), "{"));
        EngineRuntime runtime(makePlatform({}));
        QSignalSpy told(&runtime, &EngineRuntime::settingsFileMistake);
        QVERIFY(runtime.init());
        QCOMPARE(told.count(), 0);
        runtime.start();
        const auto stopGuard = qScopeGuard([&runtime]() {
            runtime.stop();
        });
        QTRY_COMPARE(told.count(), 1);
        QVERIFY(told.constFirst().constFirst().toString().endsWith(QStringLiteral(". Using the defaults.")));
    }

    /// A wrong rule at the start has no version from before.
    void aWrongRuleAtTheStartIsTold()
    {
        IsolatedXdgGuard xdg;
        const PhosphorRules::Rule good = PhosphorEngineRules::ContextRuleBridge::makeAssignmentRule(
            QStringLiteral("Good"), QStringLiteral("a-screen"), 0, QString(), QStringLiteral("snapping"),
            QUuid::createUuid().toString(), QString(), 80, QString());
        QJsonObject wrong = good.toJson();
        wrong.insert(QStringLiteral("id"), QUuid::createUuid().toString());
        wrong.insert(QStringLiteral("name"), QStringLiteral("Wrong"));
        wrong.insert(QStringLiteral("actions"), QJsonArray());
        const QJsonObject root{{QStringLiteral("_version"), PhosphorRules::RuleSet::SchemaVersion},
                               {QStringLiteral("rules"), QJsonArray{wrong, good.toJson()}}};
        QVERIFY(writeAtomicBytes(ConfigDefaults::rulesFilePath(), QJsonDocument(root).toJson()));
        EngineRuntime runtime(makePlatform({}));
        QSignalSpy told(&runtime, &EngineRuntime::settingsFileMistake);
        QVERIFY(runtime.init());
        runtime.start();
        const auto stopGuard = qScopeGuard([&runtime]() {
            runtime.stop();
        });
        QTRY_COMPARE(told.count(), 1);
        const QString text = told.constFirst().constFirst().toString();
        QVERIFY2(text.startsWith(QStringLiteral("rules.json: in the rule \"Wrong\", "))
                     && text.endsWith(QStringLiteral(". Leaving it out.")),
                 qPrintable(text));
        QTest::qWait(300);
        QCOMPARE(told.count(), 1);
        const QList<PhosphorRules::Rule> rules = runtime.ruleService()->rulesForEdit();
        QVERIFY(std::ranges::any_of(rules, [&good](const PhosphorRules::Rule& rule) {
            return rule.id == good.id;
        }));
    }

    /// The runtime takes a correct save during a hold. A mistake after that leaves the values of that save in use.
    void aMessageAfterAHoldNamesTheValuesInUse()
    {
        IsolatedXdgGuard xdg;
        const auto config = [](int threshold) {
            const QJsonObject gaps{{ConfigDefaults::adjacentThresholdKey(), threshold}};
            return QJsonDocument(QJsonObject{{QStringLiteral("Snapping"), QJsonObject{{QStringLiteral("Gaps"), gaps}}}})
                .toJson();
        };
        const auto rules = [](int version) {
            return QJsonDocument(
                       QJsonObject{{QStringLiteral("_version"), version}, {QStringLiteral("rules"), QJsonArray()}})
                .toJson();
        };
        const QString configPath = ConfigDefaults::configFilePath();
        const QString rulesPath = ConfigDefaults::rulesFilePath();
        QVERIFY(writeAtomicBytes(configPath, config(100000)));
        QVERIFY(writeAtomicBytes(rulesPath, rules(1)));
        const QString layoutsPath = ConfigDefaults::layoutSettingsFilePath();
        QVERIFY(writeAtomicBytes(layoutsPath, "{"));
        EngineRuntime runtime(makePlatform({}));
        QSignalSpy told(&runtime, &EngineRuntime::settingsFileMistake);
        QVERIFY(runtime.init());
        runtime.start();
        const auto stopGuard = qScopeGuard([&runtime]() {
            runtime.stop();
        });
        runtime.setFileMessagesHeld(true);
        QVERIFY(writeAtomicBytes(layoutsPath, R"({"_version": 1})"));
        const int threshold = runtime.settings()->adjacentThreshold() + 5;
        QVERIFY(writeAtomicBytes(configPath, config(threshold)));
        QVERIFY(writeAtomicBytes(rulesPath, rules(PhosphorRules::RuleSet::SchemaVersion)));
        QTRY_COMPARE(runtime.settings()->adjacentThreshold(), threshold);
        QTest::qWait(300);
        QVERIFY(writeAtomicBytes(configPath, config(100000)));
        QVERIFY(writeAtomicBytes(rulesPath, rules(1)));
        QVERIFY(writeAtomicBytes(layoutsPath, "{"));
        QTest::qWait(300);
        QCOMPARE(told.count(), 0);
        runtime.setFileMessagesHeld(false);
        QTRY_COMPARE(told.count(), 3);
        for (const QList<QVariant>& arguments : std::as_const(told)) {
            const QString text = arguments.constFirst().toString();
            QVERIFY2(text.contains(QStringLiteral(". Keeping the current ")), qPrintable(text));
        }
        QCOMPARE(runtime.settings()->adjacentThreshold(), threshold);
    }

    /// An empty file holds no values, so the runtime has the defaults, also when a hold lasts from the start.
    void anEmptyFileAtTheStartMeansTheDefaults()
    {
        IsolatedXdgGuard xdg;
        QVERIFY(writeAtomicBytes(ConfigDefaults::configFilePath(), QByteArray()));
        QVERIFY(writeAtomicBytes(ConfigDefaults::rulesFilePath(), " \n"));
        EngineRuntime runtime(makePlatform({}));
        QSignalSpy told(&runtime, &EngineRuntime::settingsFileMistake);
        runtime.setFileMessagesHeld(true);
        QVERIFY(runtime.init());
        runtime.start();
        const auto stopGuard = qScopeGuard([&runtime]() {
            runtime.stop();
        });
        runtime.setFileMessagesHeld(false);
        QTRY_COMPARE(told.count(), 2);
        QStringList texts;
        for (const QList<QVariant>& arguments : std::as_const(told)) {
            texts.append(arguments.constFirst().toString());
        }
        texts.sort();
        QCOMPARE(texts,
                 QStringList({QStringLiteral("config.json: the file is empty. Using the defaults."),
                              QStringLiteral("rules.json: the file is empty. Using the defaults.")}));

        // Another program can still have what the files held, so no change here writes over them.
        Settings& settings = *runtime.settings();
        settings.setInnerGap(settings.innerGap() + 1);
        QVERIFY(!settings.save());
        QVERIFY(!runtime.ruleService()->commitRules({PhosphorEngineRules::ContextRuleBridge::makeAssignmentRule(
            QStringLiteral("New"), QString(), 0, QString(), QStringLiteral("autotile"), QString(),
            QStringLiteral("bsp"), 100, QString())}));
        const auto read = [](const QString& path) {
            QFile file(path);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray("not readable");
        };
        QCOMPARE(read(ConfigDefaults::configFilePath()), QByteArray());
        QCOMPARE(read(ConfigDefaults::rulesFilePath()), QByteArray(" \n"));
    }

    /// The layout registry reads it, and a faulty one gives a message like the other files.
    void aFaultyLayoutSettingsFileIsTold()
    {
        IsolatedXdgGuard xdg;
        const QString path = ConfigDefaults::layoutSettingsFilePath();
        QVERIFY(writeAtomicBytes(path, QByteArray()));
        EngineRuntime runtime(makePlatform({}));
        QSignalSpy told(&runtime, &EngineRuntime::settingsFileMistake);
        QVERIFY(runtime.init());
        runtime.start();
        const auto stopGuard = qScopeGuard([&runtime]() {
            runtime.stop();
        });
        const auto lastText = [&told] {
            return told.last().constFirst().toString();
        };
        QTRY_COMPARE(told.count(), 1);
        QCOMPARE(lastText(), QStringLiteral("layout-settings.json: the file is empty. Using the defaults."));
        // The runtime did not write its first content over it.
        QCOMPARE(QFileInfo(path).size(), 0);
        QVERIFY(writeAtomicBytes(path, R"({"_version": 1})"));
        QTest::qWait(300);
        QCOMPARE(told.count(), 1);
        QVERIFY(writeAtomicBytes(path, "{\n\"_version\" 1}"));
        QTRY_COMPARE(told.count(), 2);
        QVERIFY2(lastText().startsWith(QStringLiteral("layout-settings.json, line 2: "))
                     && lastText().endsWith(QStringLiteral(" Keeping the current settings.")),
                 qPrintable(lastText()));
    }

    /// A wrong value keeps the one from before, in the runtime and in the next save, and it stays in the file.
    void aWrongValueInALayoutFileKeepsTheOneFromBefore()
    {
        IsolatedXdgGuard xdg;
        const QString settingsPath = ConfigDefaults::layoutSettingsFilePath();
        const QString quickPath = QFileInfo(settingsPath).absolutePath() + QStringLiteral("/quicklayouts.json");
        QVERIFY(writeAtomicBytes(settingsPath, R"({"_version": 1, "autotile:deck": {"hiddenFromSelector": true}})"));
        QVERIFY(writeAtomicBytes(quickPath, R"({"autotile": {"1": "autotile:deck", "2": "autotile:bsp"}})"));
        EngineRuntime runtime(makePlatform({}));
        QSignalSpy told(&runtime, &EngineRuntime::settingsFileMistake);
        QVERIFY(runtime.init());
        runtime.start();
        const auto stopGuard = qScopeGuard([&runtime]() {
            runtime.stop();
        });
        PhosphorZones::LayoutRegistry* const layouts = runtime.layoutManager();
        const auto quickSlots = [layouts] {
            return layouts->quickLayoutSlots(PhosphorZones::AssignmentEntry::Autotile);
        };
        const auto isHidden = [layouts] {
            return layouts->loadAutotileOverrides(QStringLiteral("deck"))
                .value(PhosphorZones::ZoneJsonKeys::HiddenFromSelector)
                .toBool();
        };
        const QHash<int, QString> before = quickSlots();
        QCOMPARE(before.value(1), QStringLiteral("autotile:deck"));
        QVERIFY(isHidden());

        QVERIFY(writeAtomicBytes(quickPath, R"({"autotile": {"1": 5, "2": "autotile:bsp"}})"));
        QTRY_COMPARE(told.count(), 1);
        QCOMPARE(told.last().constFirst().toString(),
                 QStringLiteral("quicklayouts.json: autotile.1 must be text. Keeping the current value."));
        QVERIFY(writeAtomicBytes(settingsPath, R"({"_version": 1, "autotile:deck": {"hiddenFromSelector": "yes"}})"));
        QTRY_COMPARE(told.count(), 2);
        QCOMPARE(told.last().constFirst().toString(),
                 QStringLiteral("layout-settings.json: autotile:deck.hiddenFromSelector must be true or false. "
                                "Keeping the current value."));
        // Longer than the wait of the registry before it reads
        QTest::qWait(500);
        QCOMPARE(quickSlots(), before);
        QVERIFY(isHidden());

        // A save of another slot leaves the mistake in the file, and gives no second message.
        QVERIFY(layouts->applyQuickLayoutSlotEdits({{.mode = PhosphorZones::AssignmentEntry::Autotile,
                                                     .slot = 3,
                                                     .layoutId = QStringLiteral("autotile:grid")}}));
        QTest::qWait(500);
        QCOMPARE(told.count(), 2);
        QCOMPARE(quickSlots().value(1), QStringLiteral("autotile:deck"));
        QCOMPARE(quickSlots().value(3), QStringLiteral("autotile:grid"));
        QFile file(quickPath);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QJsonObject saved =
            QJsonDocument::fromJson(file.readAll()).object().value(QStringLiteral("autotile")).toObject();
        QCOMPARE(saved.value(QStringLiteral("1")), QJsonValue(5));
        QCOMPARE(saved.value(QStringLiteral("3")), QJsonValue(QStringLiteral("autotile:grid")));

        // The same for the settings of another layout
        QVERIFY(layouts->saveAutotileOverrides(QStringLiteral("bsp"),
                                               {{PhosphorZones::ZoneJsonKeys::HiddenFromSelector, true}}));
        QTest::qWait(500);
        QCOMPARE(told.count(), 2);
        QVERIFY(isHidden());

        // A change of the slot itself corrects it. No tiling is no layout, and neither is one value for all slots.
        QVERIFY(layouts->applyQuickLayoutSlotEdits({{.mode = PhosphorZones::AssignmentEntry::Autotile,
                                                     .slot = 1,
                                                     .layoutId = QStringLiteral("autotile:bsp")}}));
        const QHash<int, QString> changed = quickSlots();
        QCOMPARE(changed.value(1), QStringLiteral("autotile:bsp"));
        QTest::qWait(500);
        QCOMPARE(told.count(), 2);
        QVERIFY(writeAtomicBytes(quickPath,
                                 R"({"autotile": {"1": "autotile:none", "2": "autotile:bsp", "3": "autotile:grid"}})"));
        QTRY_COMPARE(told.count(), 3);
        QCOMPARE(
            told.last().constFirst().toString(),
            QStringLiteral("quicklayouts.json: autotile.1 has a value that is not valid. Keeping the current value."));
        QVERIFY(writeAtomicBytes(quickPath, R"({"autotile": 5})"));
        QTRY_COMPARE(told.count(), 4);
        QTest::qWait(500);
        QCOMPARE(quickSlots(), changed);
    }

    /// At the start there is no value from before.
    void aWrongValueInALayoutFileHasTheDefaultAtTheStart()
    {
        IsolatedXdgGuard xdg;
        const QString settingsPath = ConfigDefaults::layoutSettingsFilePath();
        QVERIFY(writeAtomicBytes(QFileInfo(settingsPath).absolutePath() + QStringLiteral("/quicklayouts.json"),
                                 "{\n\"autotile\" 1}"));
        QVERIFY(writeAtomicBytes(settingsPath, R"({"_version": 1, "autotile:deck": {"zonePadding": "wide"}})"));
        EngineRuntime runtime(makePlatform({}));
        QSignalSpy told(&runtime, &EngineRuntime::settingsFileMistake);
        QVERIFY(runtime.init());
        runtime.start();
        const auto stopGuard = qScopeGuard([&runtime]() {
            runtime.stop();
        });
        QTRY_COMPARE(told.count(), 2);
        QStringList messages{told.first().constFirst().toString(), told.last().constFirst().toString()};
        messages.sort();
        QCOMPARE(messages.first(),
                 QStringLiteral(
                     "layout-settings.json: autotile:deck.zonePadding must be a whole number. Using the default."));
        QVERIFY2(messages.last().startsWith(QStringLiteral("quicklayouts.json, line 2: "))
                     && messages.last().endsWith(QStringLiteral(" Using the defaults.")),
                 qPrintable(messages.last()));
    }

    /// The runtime read both files before the hold could let anybody see it.
    void aHoldFromTheStartNamesTheValuesInUse()
    {
        IsolatedXdgGuard xdg;
        const QByteArray goodRules =
            QJsonDocument(QJsonObject{{QStringLiteral("_version"), PhosphorRules::RuleSet::SchemaVersion},
                                      {QStringLiteral("rules"), QJsonArray()}})
                .toJson();
        QVERIFY(writeAtomicBytes(ConfigDefaults::configFilePath(), R"({"Snapping": {"Gaps": {}}})"));
        QVERIFY(writeAtomicBytes(ConfigDefaults::rulesFilePath(), goodRules));
        EngineRuntime runtime(makePlatform({}));
        QSignalSpy told(&runtime, &EngineRuntime::settingsFileMistake);
        runtime.setFileMessagesHeld(true);
        QVERIFY(runtime.init());
        runtime.start();
        const auto stopGuard = qScopeGuard([&runtime]() {
            runtime.stop();
        });
        QVERIFY(writeAtomicBytes(ConfigDefaults::configFilePath(), "{"));
        QVERIFY(writeAtomicBytes(ConfigDefaults::rulesFilePath(), R"({"_version": 1, "rules": []})"));
        QTest::qWait(300);
        QCOMPARE(told.count(), 0);
        runtime.setFileMessagesHeld(false);
        QTRY_COMPARE(told.count(), 2);
        for (const QList<QVariant>& arguments : std::as_const(told)) {
            const QString text = arguments.constFirst().toString();
            QVERIFY2(text.endsWith(QStringLiteral(". Keeping the current settings.")), qPrintable(text));
        }
    }

    /// A value that was wrong in each read has its default, and each other one has the value of the user.
    void aHoldFromTheStartTellsWhereEachValueComesFrom_data()
    {
        QTest::addColumn<QByteArray>("later");
        QTest::addColumn<QStringList>("endings");
        QTest::addColumn<QByteArray>("first");
        const QByteArray first = R"({"Gaps": {"Inner": -1, "Outer": 12}})";
        const QString isDefault = QStringLiteral(". Using the default.");
        const QString isCurrent = QStringLiteral(". Keeping the current value.");
        QTest::newRow("no JSON") << QByteArray("{") << QStringList{QStringLiteral(". Keeping the current settings.")}
                                 << first;
        QTest::newRow("the same value") << QByteArray(R"({"Gaps": {"Inner": -1, "Outer": 12}})")
                                        << QStringList{isDefault} << first;
        QTest::newRow("another value") << QByteArray(R"({"Gaps": {"Inner": 11, "Outer": -1}})")
                                       << QStringList{isCurrent} << first;
        QTest::newRow("both") << QByteArray(R"({"Gaps": {"Inner": -1, "Outer": -1}})")
                              << QStringList{isDefault, isCurrent} << first;
        // The same value, with another reason.
        QTest::newRow("no object at first")
            << QByteArray(R"({"Gaps": {"Inner": -1}})") << QStringList{isDefault} << QByteArray(R"({"Gaps": 5})");
        // The gap outside was good before.
        QTest::newRow("no object later") << QByteArray(R"({"Gaps": 5})") << QStringList{isCurrent} << first;
    }

    void aHoldFromTheStartTellsWhereEachValueComesFrom()
    {
        QFETCH(QByteArray, later);
        QFETCH(QStringList, endings);
        QFETCH(QByteArray, first);
        IsolatedXdgGuard xdg;
        const QString path = ConfigDefaults::configFilePath();
        const auto text = [](QByteArray json) {
            return json.replace("Inner", ConfigDefaults::innerGapKey().toUtf8())
                .replace("Outer", ConfigDefaults::outerGapKey().toUtf8())
                .replace("Gaps", ConfigDefaults::gapsGroup().toUtf8());
        };
        QVERIFY(writeAtomicBytes(path, text(first)));
        EngineRuntime runtime(makePlatform({}));
        QSignalSpy told(&runtime, &EngineRuntime::settingsFileMistake);
        runtime.setFileMessagesHeld(true);
        QVERIFY(runtime.init());
        runtime.start();
        const auto stopGuard = qScopeGuard([&runtime]() {
            runtime.stop();
        });
        const int outerGap = runtime.settings()->outerGap();
        QCOMPARE(outerGap == 12, first.contains("12"));
        QVERIFY(writeAtomicBytes(path, text(later)));
        QTest::qWait(300);
        QCOMPARE(told.count(), 0);
        QCOMPARE(runtime.settings()->outerGap(), outerGap);
        runtime.setFileMessagesHeld(false);
        QTRY_COMPARE(told.count(), endings.size());
        for (qsizetype i = 0; i < endings.size(); ++i) {
            const QString message = told.at(i).constFirst().toString();
            QVERIFY2(message.endsWith(endings.at(i)), qPrintable(message));
        }
    }

    /// The object of a wrong split can also have the good split of a screen whose name starts with it and a period.
    void aHoldFromTheStartTellsEachSplitOfAnObject()
    {
        IsolatedXdgGuard xdg;
        const QString path = ConfigDefaults::configFilePath();
        const QString outer = ConfigDefaults::virtualScreenGroupPrefix() + QStringLiteral("Acme");
        const QString inner = QStringLiteral(":DisplayB:1002");
        const QString screen = QStringLiteral("Acme.") + inner;
        QVERIFY(Settings().saveVirtualScreenConfig(screen, makeTwoWaySplit(screen)));
        const auto read = [&path] {
            QFile file(path);
            return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
        };
        QJsonObject root = read();
        QJsonObject splits = root.value(outer).toObject();
        QVERIFY(splits.value(inner).isObject());
        const auto write = [&] {
            root.insert(outer, splits);
            return writeAtomicBytes(path, QJsonDocument(root).toJson());
        };
        // A split without its parts
        splits.insert(ConfigDefaults::virtualScreenCountKey(), 2);
        QVERIFY(write());
        EngineRuntime runtime(makePlatform({}));
        QSignalSpy told(&runtime, &EngineRuntime::settingsFileMistake);
        runtime.setFileMessagesHeld(true);
        QVERIFY(runtime.init());
        runtime.start();
        const auto stopGuard = qScopeGuard([&runtime]() {
            runtime.stop();
        });
        QCOMPARE(runtime.settings()->virtualScreenConfig(screen).screens.size(), 2);
        splits.insert(inner, 5);
        QVERIFY(write());
        QTest::qWait(300);
        QCOMPARE(told.count(), 0);
        runtime.setFileMessagesHeld(false);
        QTRY_COMPARE(told.count(), 2);
        QCOMPARE(told.at(0).constFirst().toString(),
                 QStringLiteral("config.json: %1 is not a valid split of the screen. Using the default.").arg(outer));
        QCOMPARE(told.at(1).constFirst().toString(),
                 QStringLiteral("config.json: %1.%2 must be an object. Keeping the current value.").arg(outer, inner));
        QCOMPARE(runtime.settings()->virtualScreenConfig(screen).screens.size(), 2);
    }

    /// The stores take nothing from a file above their limit.
    void aFileThatIsTooLargeIsTold_data()
    {
        QTest::addColumn<QByteArray>("start");
        QTest::newRow("JSON") << QByteArray(R"({"_version": 1})");
        QTest::newRow("no JSON") << QByteArray(R"({"_version" 1})");
    }

    void aFileThatIsTooLargeIsTold()
    {
        QFETCH(const QByteArray, start);
        IsolatedXdgGuard xdg;
        const QByteArray rest = QByteArray(8 * 1024 * 1024, ' ');
        QVERIFY(writeAtomicBytes(ConfigDefaults::layoutSettingsFilePath(), start + rest));
        EngineRuntime runtime(makePlatform({}));
        QSignalSpy told(&runtime, &EngineRuntime::settingsFileMistake);
        QVERIFY(runtime.init());
        runtime.start();
        const auto stopGuard = qScopeGuard([&runtime]() {
            runtime.stop();
        });
        QTRY_COMPARE(told.count(), 1);
        QCOMPARE(told.first().constFirst().toString(),
                 QStringLiteral("layout-settings.json: the file is too large. Using the defaults."));
    }

    /// No message comes during a call of the host, so a host can end the runtime when it gets one.
    void aMessageCanEndTheRuntime_data()
    {
        QTest::addColumn<bool>("isHeldBefore");
        QTest::addColumn<bool>("isHeldAfter");
        QTest::newRow("no hold") << false << false;
        QTest::newRow("a hold before the start") << true << true;
        QTest::newRow("a hold right after the start") << false << true;
    }

    void aMessageCanEndTheRuntime()
    {
        QFETCH(const bool, isHeldBefore);
        QFETCH(const bool, isHeldAfter);
        IsolatedXdgGuard xdg;
        QVERIFY(writeAtomicBytes(ConfigDefaults::rulesFilePath(), R"({"_version": 1, "rules": []})"));
        EngineRuntime runtime(makePlatform({}));
        QStringList told;
        connect(&runtime, &EngineRuntime::settingsFileMistake, &runtime, [&runtime, &told](const QString& message) {
            told.append(message);
            runtime.stop();
        });
        QVERIFY(runtime.init());
        runtime.setFileMessagesHeld(isHeldBefore);
        runtime.start();
        QCOMPARE(told, QStringList());
        if (isHeldAfter) {
            runtime.setFileMessagesHeld(true);
            QTest::qWait(300);
            QCOMPARE(told, QStringList());
            runtime.setFileMessagesHeld(false);
            QCOMPARE(told, QStringList());
        }
        QTRY_COMPARE(told.size(), 1);
        QVERIFY2(told.first().startsWith(QStringLiteral("rules.json: _version must be "))
                     && told.first().endsWith(QStringLiteral(". Using the defaults.")),
                 qPrintable(told.first()));
    }

    /// While a host holds the reload, no file from outside changes the runtime. Then the runtime reads them all.
    void fileReload_waitsWhileTheHostHoldsIt()
    {
        LayoutChangeFixture f;
        QVERIFY(f.start());
        f.runtime->settings()->setSessionOnlyLayoutSwitches(false);
        QVERIFY(f.runtime->settings()->save());
        PhosphorZones::LayoutRegistry* const layouts = f.layouts();
        PhosphorZones::ScrollingTemplateStore* const templates = layouts->scrollingTemplateStore();
        const QString layoutDir = f.layoutDir();
        Settings* const settings = f.runtime->settings();
        const int threshold = settings->adjacentThreshold();
        QVERIFY(f.writeRule(f.second));
        QTRY_COMPARE(f.current(), f.second);

        QVERIFY(f.runtime->isFileReloadEnabled());
        f.runtime->setFileReloadEnabled(false);
        const QUuid added = QUuid::createUuid();
        const QString addedPath =
            layoutDir + QLatin1Char('/') + added.toString(QUuid::WithoutBraces) + QStringLiteral(".json");
        // It reports later than the watchers of the runtime, which have a shorter debounce.
        PhosphorFsLoader::WatchedFileSet probe;
        probe.setDebounceInterval(300);
        probe.setPaths({addedPath});
        QSignalSpy probed(&probe, &PhosphorFsLoader::WatchedFileSet::filesChanged);
        QVERIFY(writeThreshold(threshold + 5));
        QVERIFY(f.writeRule(f.third));
        const QUuid addedTemplate = writeTemplate(QStringLiteral("Added"));
        QVERIFY(!addedTemplate.isNull());
        QVERIFY(f.writeSidecars(f.second));
        QVERIFY(writeSampleLayout(layoutDir, added, QStringLiteral("Added")));
        QVERIFY(probed.wait());
        QCOMPARE(settings->adjacentThreshold(), threshold);
        QCOMPARE(f.current(), f.second);
        QVERIFY(!layouts->layoutById(added));
        QVERIFY(!templates->contains(addedTemplate));
        QVERIFY(!layouts->layoutById(QUuid(f.second))->hiddenFromSelector());
        QVERIFY(layouts->quickLayoutSlots(AssignmentEntry::Snapping).isEmpty());
        // A reconcile of the rules does not read the settings file either.
        f.switchForTheSession(f.otherScreenId, f.first);
        QCoreApplication::processEvents();
        QCOMPARE(settings->adjacentThreshold(), threshold);

        f.runtime->setFileReloadEnabled(true);
        QCOMPARE(settings->adjacentThreshold(), threshold + 5);
        QCOMPARE(f.current(), f.third);
        QVERIFY(layouts->layoutById(added));
        QVERIFY(templates->contains(addedTemplate));
        QVERIFY(layouts->layoutById(QUuid(f.second))->hiddenFromSelector());
        QCOMPARE(layouts->quickLayoutSlots(AssignmentEntry::Snapping).value(3), f.second);
        // The watchers run again, also for a change in place of a file that is new since.
        QVERIFY(writeThreshold(threshold + 9));
        QTRY_COMPARE(settings->adjacentThreshold(), threshold + 9);
        QVERIFY(f.writeRule(f.second));
        QTRY_COMPARE(f.current(), f.second);
        {
            QFile file(addedPath);
            QVERIFY(file.open(QIODevice::ReadWrite));
            QByteArray bytes = file.readAll();
            QVERIFY(bytes.contains("\"Added\""));
            bytes.replace("\"Added\"", "\"Moved\"");
            QVERIFY(file.seek(0));
            QCOMPARE(file.write(bytes), bytes.size());
        }
        QTRY_COMPARE(layouts->layoutById(added)->name(), QStringLiteral("Moved"));

        // A reload that the host asks for works also while the reload is off.
        f.runtime->setFileReloadEnabled(false);
        QVERIFY(writeThreshold(threshold + 2));
        QVERIFY(f.writeRule(f.first));
        const QUuid later = QUuid::createUuid();
        QVERIFY(writeSampleLayout(layoutDir, later, QStringLiteral("Later")));
        const QUuid laterTemplate = writeTemplate(QStringLiteral("Later"));
        f.runtime->reloadChangedFiles();
        QVERIFY(!f.runtime->isFileReloadEnabled());
        QCOMPARE(settings->adjacentThreshold(), threshold + 2);
        QCOMPARE(f.current(), f.first);
        QVERIFY(layouts->layoutById(later));
        QVERIFY(templates->contains(laterTemplate));

        // After stop() neither call reads a file.
        f.runtime->stop();
        QVERIFY(writeThreshold(threshold + 7));
        QVERIFY(f.writeRule(f.third));
        f.runtime->setFileReloadEnabled(true);
        f.runtime->reloadChangedFiles();
        QCOMPARE(settings->adjacentThreshold(), threshold + 2);
        QCOMPARE(f.current(), f.first);
        f.runtime.reset();
    }

    /// The settings file can hold the switch of the host, so a slot of a reload can turn the reload off.
    void fileReload_canGoOffInASlotOfAReload()
    {
        LayoutChangeFixture f;
        QVERIFY(f.start());
        f.runtime->settings()->setSessionOnlyLayoutSwitches(false);
        QVERIFY(f.runtime->settings()->save());
        Settings* const settings = f.runtime->settings();
        const int threshold = settings->adjacentThreshold();
        QVERIFY(f.writeRule(f.second));
        QTRY_COMPARE(f.current(), f.second);
        const auto turnOff = [runtime = f.runtime.get()] {
            runtime->setFileReloadEnabled(false);
        };

        // During the read that follows a switch to on: the rules come after the settings and wait.
        f.runtime->setFileReloadEnabled(false);
        QVERIFY(writeThreshold(threshold + 5));
        QVERIFY(f.writeRule(f.third));
        connect(settings, &Settings::adjacentThresholdChanged, this, turnOff, Qt::SingleShotConnection);
        f.runtime->setFileReloadEnabled(true);
        QCOMPARE(settings->adjacentThreshold(), threshold + 5);
        QVERIFY(!f.runtime->isFileReloadEnabled());
        QCOMPARE(f.current(), f.second);
        f.runtime->setFileReloadEnabled(true);
        QCOMPARE(f.current(), f.third);

        // During a reload that a watcher started.
        PhosphorZones::LayoutRegistry* const layouts = f.layouts();
        connect(layouts, &PhosphorZones::LayoutRegistry::layoutsChanged, this, turnOff, Qt::SingleShotConnection);
        const QUuid added = QUuid::createUuid();
        QVERIFY(writeSampleLayout(f.layoutDir(), added, QStringLiteral("Added")));
        QTRY_VERIFY(!f.runtime->isFileReloadEnabled());
        QVERIFY(layouts->layoutById(added));
        f.runtime->setFileReloadEnabled(true);
        const QUuid later = QUuid::createUuid();
        QVERIFY(writeSampleLayout(f.layoutDir(), later, QStringLiteral("Later")));
        QTRY_VERIFY(layouts->layoutById(later));
    }

    /// Before init() there are no layouts to read again. A hold from that time stays.
    void fileReload_canGoOffBeforeInit()
    {
        IsolatedXdgGuard xdg;
        QVERIFY(xdg.configHome.isValid() && xdg.dataHome.isValid());
        const QString layoutDir = xdg.dataHome.path() + QLatin1Char('/') + ConfigDefaults::layoutsSubdir();
        const QUuid first = QUuid::createUuid();
        QVERIFY(writeSampleLayout(layoutDir, first, QStringLiteral("First")));
        EngineRuntime runtime(makePlatform({}));
        const auto stopped = qScopeGuard([&runtime] {
            runtime.stop();
        });
        runtime.setFileReloadEnabled(false);
        runtime.setFileReloadEnabled(true);
        QVERIFY(!runtime.layoutManager()->layoutById(first));
        runtime.setFileReloadEnabled(false);
        QVERIFY(runtime.init());
        QVERIFY(runtime.layoutManager()->layoutById(first));
        runtime.start();

        const QUuid added = QUuid::createUuid();
        PhosphorFsLoader::WatchedFileSet probe;
        probe.setDebounceInterval(300);
        probe.setPaths({layoutDir + QLatin1Char('/') + added.toString(QUuid::WithoutBraces) + QStringLiteral(".json")});
        QSignalSpy probed(&probe, &PhosphorFsLoader::WatchedFileSet::filesChanged);
        QVERIFY(writeSampleLayout(layoutDir, added, QStringLiteral("Added")));
        QVERIFY(probed.wait());
        QVERIFY(!runtime.layoutManager()->layoutById(added));
        runtime.setFileReloadEnabled(true);
        QVERIFY(runtime.layoutManager()->layoutById(added));
    }

    /// A script of a tiling algorithm can move windows, so it waits too.
    void fileReload_holdsTheScriptsOfTheAlgorithms()
    {
        LayoutChangeFixture f;
        QVERIFY(f.start());
        const auto* const autotile =
            qobject_cast<const PhosphorTileEngine::AutotileEngine*>(f.runtime->autotileEngine());
        QVERIFY(autotile && autotile->algorithmRegistry());
        const QString dir = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QLatin1Char('/')
            + PhosphorEngineRuntime::scriptedAlgorithmSubdir();
        const auto path = [&dir](const QString& id) {
            return dir + QLatin1Char('/') + id + QStringLiteral(".luau");
        };
        const auto write = [&path](const QString& id) {
            const QByteArray source = "return pluau.algorithm { metadata = { name = \"Held\", id = \"" + id.toUtf8()
                + "\", defaultMaxWindows = 4, minimumWindows = 1 }, tile = function(ctx) return { ctx.area } end }\n";
            return writeAtomicBytes(path(id), source);
        };
        const auto known = [autotile](const QString& id) {
            return autotile->algorithmRegistry()->hasAlgorithm(id);
        };
        const QString first = QStringLiteral("held-first");
        const QString second = QStringLiteral("held-second");
        const QString third = QStringLiteral("held-third");
        QVERIFY(write(first));
        QTRY_VERIFY(known(first));

        f.runtime->setFileReloadEnabled(false);
        PhosphorFsLoader::WatchedFileSet probe;
        probe.setDebounceInterval(300);
        probe.setPaths({path(second)});
        QSignalSpy probed(&probe, &PhosphorFsLoader::WatchedFileSet::filesChanged);
        QVERIFY(QFile::remove(path(first)));
        QVERIFY(write(second));
        QVERIFY(probed.wait());
        QVERIFY(known(first));
        QVERIFY(!known(second));

        f.runtime->setFileReloadEnabled(true);
        QVERIFY(!known(first));
        QVERIFY(known(second));
        QVERIFY(write(third));
        QTRY_VERIFY(known(third));
    }

    /// A desktop gets a new number while the reload is off. The files get the move apart from the runtime, so the
    /// change of another program stays in the file and waits.
    void fileReload_newDesktopNumbersKeepTheChangesOfOthers()
    {
        LayoutChangeFixture f;
        QVERIFY(f.start());
        PhosphorZones::LayoutRegistry* const layouts = f.layouts();
        const QUuid id(f.first);
        const QUuid other(f.second);
        const QString name = layouts->layoutById(id)->name();
        layouts->layoutById(id)->setAllowedDesktops({2});
        f.runtime->setFileReloadEnabled(false);
        QVERIFY(editLayoutFile(LayoutChangeFixture::layoutPath(f.first), [](QJsonObject& json) {
            json.insert(PhosphorZones::ZoneJsonKeys::Name, QStringLiteral("Edited"));
        }));
        // Only the file names a desktop.
        QVERIFY(editLayoutFile(LayoutChangeFixture::layoutPath(f.second), [](QJsonObject& json) {
            json.insert(PhosphorZones::ZoneJsonKeys::AllowedDesktops, QJsonArray{2});
        }));
        const auto next = [](int desktop) {
            return desktop + 1;
        };
        QCOMPARE(layouts->renumberAllowedDesktops(next), 1);
        QCOMPARE(layouts->layoutById(id)->allowedDesktops(), QList<int>{3});
        QCOMPARE(layouts->layoutById(id)->name(), name);
        QVERIFY(!layouts->layoutById(id)->isDirty());
        QVERIFY(layouts->layoutById(other)->allowedDesktops().isEmpty());

        f.runtime->setFileReloadEnabled(true);
        QCOMPARE(layouts->layoutById(id)->name(), QStringLiteral("Edited"));
        QCOMPARE(layouts->layoutById(id)->allowedDesktops(), QList<int>{3});
        QCOMPARE(layouts->layoutById(other)->allowedDesktops(), QList<int>{3});
    }

    /// The release announces the changes in one fixed order: what a file names comes before the file.
    void fileReload_releaseAnnouncesInOrder()
    {
        HeldChangesFixture f;
        QVERIFY(f.startHeld());
        QVERIFY(f.change(QSet<Held>(AllHeld.begin(), AllHeld.end()), f.screenId));
        QVERIFY(LayoutChangeFixture::waitForWatchers());
        QCOMPARE(f.early(f.screenId), QString());

        QStringList events;
        const auto note = [&events](const char* name) {
            return [&events, name] {
                if (events.isEmpty() || events.constLast() != QLatin1String(name)) {
                    events.append(QLatin1String(name));
                }
            };
        };
        QObject listener;
        PhosphorZones::LayoutRegistry* const layouts = f.layouts();
        const auto* const autotile =
            qobject_cast<const PhosphorTileEngine::AutotileEngine*>(f.runtime->autotileEngine());
        connect(autotile->algorithmRegistry(), &PhosphorTiles::ITileAlgorithmRegistry::algorithmRegistered, &listener,
                note("script"));
        connect(layouts->scrollingTemplateStore(), &PhosphorZones::ScrollingTemplateStore::templatesChanged, &listener,
                note("templates"));
        connect(layouts, &PhosphorZones::LayoutRegistry::activeLayoutChanged, &listener, note("active layout"));
        connect(layouts, &PhosphorZones::LayoutRegistry::layoutSettingsChanged, &listener, note("layout settings"));
        connect(layouts, &PhosphorZones::LayoutRegistry::layoutsChanged, &listener, note("layouts"));
        connect(layouts, &PhosphorZones::LayoutRegistry::quickLayoutSlotsChanged, &listener, note("quick slots"));
        connect(f.runtime->settings(), &Settings::settingsChanged, &listener, note("settings"));
        connect(f.runtime->ruleService(), &PhosphorEngineRuntime::RuleService::rulesChanged, &listener, note("rules"));

        f.runtime->setFileReloadEnabled(true);
        const QStringList order{QStringLiteral("script"),        QStringLiteral("templates"),
                                QStringLiteral("active layout"), QStringLiteral("layout settings"),
                                QStringLiteral("layouts"),       QStringLiteral("quick slots"),
                                QStringLiteral("settings"),      QStringLiteral("rules")};
        QCOMPARE(events, order);
        QTRY_COMPARE(f.missing(f.screenId), QString());
    }

    /// Each two kinds of change that wait together. No event of the release takes the window out of its zones, and at
    /// the end the runtime has both changes.
    void fileReload_releaseAppliesEachPair_data()
    {
        QTest::addColumn<int>("first");
        QTest::addColumn<int>("second");
        for (std::size_t i = 0; i < AllHeld.size(); ++i) {
            for (std::size_t j = i + 1; j < AllHeld.size(); ++j) {
                QTest::addRow("%s and %s", nameOf(AllHeld[i]), nameOf(AllHeld[j]))
                    << static_cast<int>(AllHeld[i]) << static_cast<int>(AllHeld[j]);
            }
        }
    }
    void fileReload_releaseAppliesEachPair()
    {
        QFETCH(int, first);
        QFETCH(int, second);
        HeldChangesFixture f;
        QVERIFY(f.startHeld());
        QVERIFY(f.change({static_cast<Held>(first), static_cast<Held>(second)}, f.screenId));
        QVERIFY(LayoutChangeFixture::waitForWatchers());
        QCOMPARE(f.early(f.screenId), QString());

        QObject listener;
        QString homeless;
        const auto look = [runtime = f.runtime.get(), window = f.window, &homeless](const char* event) {
            return [runtime, window, &homeless, event] {
                if (homeless.isEmpty() && runtime->windowTracker()->service()->zoneForWindow(window).isEmpty()) {
                    homeless = QLatin1String(event);
                }
            };
        };
        connect(f.layouts(), &PhosphorZones::LayoutRegistry::activeLayoutChanged, &listener, look("active layout"));
        connect(f.layouts(), &PhosphorZones::LayoutRegistry::layoutsChanged, &listener, look("layouts"));
        connect(f.runtime->settings(), &Settings::settingsChanged, &listener, look("settings"));
        connect(f.runtime->ruleService(), &PhosphorEngineRuntime::RuleService::rulesChanged, &listener, look("rules"));
        f.runtime->setFileReloadEnabled(true);
        QTRY_COMPARE(f.missing(f.screenId), QString());
        QCOMPARE(homeless, QString());
    }

    /// The first monitor gets a new identifier while each kind of change waits. The rename reads and announces no
    /// change of others, except the settings, and the window keeps its zone. After the release, the changes name the
    /// new identifier.
    void fileReload_renameMeetsAHeldChange_data()
    {
        QTest::addColumn<int>("kind");
        for (const Held kind : AllHeld) {
            QTest::addRow("%s", nameOf(kind)) << static_cast<int>(kind);
        }
        QTest::newRow("all") << -1;
    }
    void fileReload_renameMeetsAHeldChange()
    {
        QFETCH(int, kind);
        HeldChangesFixture f;
        QVERIFY(f.startHeld());
        const QSet<Held> kinds =
            kind < 0 ? QSet<Held>(AllHeld.begin(), AllHeld.end()) : QSet<Held>{static_cast<Held>(kind)};
        QVERIFY(f.change(kinds, f.screenId));
        QVERIFY(LayoutChangeFixture::waitForWatchers());
        const QString renamed = f.screenId + QStringLiteral("/DP-1");

        QObject listener;
        QStringList wrong;
        const std::function<QString()> early =
            std::bind(&HeldChangesFixture::early, &f, renamed, /*withSettings=*/false);
        const auto look = [&early, &wrong](const char* event) {
            return [&early, &wrong, event] {
                if (const QString kind = early(); !kind.isEmpty()) {
                    wrong.append(QLatin1String(event) + QStringLiteral(" sees ") + kind);
                }
            };
        };
        connect(f.layouts(), &PhosphorZones::LayoutRegistry::activeLayoutChanged, &listener, look("active layout"));
        connect(f.layouts(), &PhosphorZones::LayoutRegistry::layoutsChanged, &listener, look("layouts"));
        connect(f.runtime->ruleService(), &PhosphorEngineRuntime::RuleService::rulesChanged, &listener, look("rules"));
        f.monitors->removeLastAndRenameFirst(renamed);
        QVERIFY(LayoutChangeFixture::waitForWatchers());
        QCOMPARE(wrong, QStringList());
        QCOMPARE(f.early(renamed, /*withSettings=*/false), QString());

        QObject::disconnect(f.layouts(), nullptr, &listener, nullptr);
        QObject::disconnect(f.runtime->ruleService(), nullptr, &listener, nullptr);
        f.runtime->setFileReloadEnabled(true);
        QTRY_COMPARE(f.missing(renamed), QString());
        QFile rules(ConfigDefaults::rulesFilePath());
        QVERIFY(rules.open(QIODevice::ReadOnly));
        QVERIFY(!rules.readAll().contains(QByteArray(f.screenId.toUtf8() + '"')));
    }

    /// A reload that the host asked for waits for a rename that runs, and a switch to off does not drop it.
    void fileReload_keepsARequestThatWaitsForARename()
    {
        LayoutChangeFixture f;
        QVERIFY(f.start());
        Settings* const settings = f.runtime->settings();
        const int threshold = settings->adjacentThreshold();
        settings->beginScreenRename();
        QVERIFY(writeThreshold(threshold + 5));
        QVERIFY(f.writeRule(f.second));
        f.runtime->reloadChangedFiles();
        QCOMPARE(settings->adjacentThreshold(), threshold);
        QVERIFY(f.current() != f.second);
        f.runtime->setFileReloadEnabled(false);
        settings->endScreenRename();
        QCOMPARE(settings->adjacentThreshold(), threshold + 5);
        QCOMPARE(f.current(), f.second);
    }

    /// The watcher reports the settings during a rename, and then the host holds the reload. The end of the rename does
    /// not read them.
    void fileReload_holdDropsAReadThatWaitsForARename()
    {
        LayoutChangeFixture f;
        QVERIFY(f.start());
        Settings* const settings = f.runtime->settings();
        const int threshold = settings->adjacentThreshold();
        settings->beginScreenRename();
        QVERIFY(writeThreshold(threshold + 5));
        QVERIFY(LayoutChangeFixture::waitForWatchers());
        f.runtime->setFileReloadEnabled(false);
        settings->endScreenRename();
        QCOMPARE(settings->adjacentThreshold(), threshold);
        f.runtime->setFileReloadEnabled(true);
        QCOMPARE(settings->adjacentThreshold(), threshold + 5);
    }

    /// A slot of the layouts holds the reload again. The quick slots, which come next, then wait.
    void fileReload_holdInTheLayoutsStopsTheQuickSlots()
    {
        HeldChangesFixture f;
        QVERIFY(f.startHeld());
        QVERIFY(f.change({Held::Layout, Held::QuickSlots}, f.screenId));
        QObject listener;
        connect(f.layouts(), &PhosphorZones::LayoutRegistry::layoutsChanged, &listener, [runtime = f.runtime.get()] {
            runtime->setFileReloadEnabled(false);
        });
        f.runtime->setFileReloadEnabled(true);
        QVERIFY(!f.runtime->isFileReloadEnabled());
        QVERIFY(f.layouts()->layoutById(QUuid(f.added)));
        QVERIFY(f.layouts()->quickLayoutSlots(AssignmentEntry::Snapping).isEmpty());
        QObject::disconnect(f.layouts(), nullptr, &listener, nullptr);
        f.runtime->setFileReloadEnabled(true);
        QTRY_COMPARE(f.missing(f.screenId), QString());
    }

    /// The file of the rules is broken while the reload is off, so the runtime cannot write its rules. Then another
    /// program repairs the file, and a screen gets a new identifier. It moves in the file.
    void fileReload_renameAfterARefusedWriteOfTheRules()
    {
        HeldChangesFixture f;
        QVERIFY(f.startHeld());
        const QString path = ConfigDefaults::rulesFilePath();
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray valid = file.readAll();
        file.close();
        QVERIFY(writeAtomicBytes(path, "{broken"));
        f.layouts()->assignLayoutById(f.otherScreenId, 0, QString(), f.first);
        QVERIFY(writeAtomicBytes(path, valid));
        QVERIFY(f.change({Held::Rules}, f.screenId));
        const QString renamed = f.screenId + QStringLiteral("/DP-1");
        f.monitors->removeLastAndRenameFirst(renamed);
        f.runtime->setFileReloadEnabled(true);
        QTRY_COMPARE(f.missing(renamed), QString());
    }

    /// The file of the rules is broken when the runtime reads it. Then another program repairs it with the same rules
    /// while the reload is off, and a screen gets a new identifier. It moves in the file.
    void fileReload_renameAfterARepairWithTheSameRules()
    {
        HeldChangesFixture f;
        QVERIFY(f.startHeld());
        const QString path = ConfigDefaults::rulesFilePath();
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray valid = file.readAll();
        file.close();
        QVERIFY(writeAtomicBytes(path, "{broken"));
        f.runtime->ruleService()->reloadRules();
        QVERIFY(writeAtomicBytes(path, valid));
        const QString renamed = f.screenId + QStringLiteral("/DP-1");
        f.monitors->removeLastAndRenameFirst(renamed);
        QVERIFY(!PhosphorRules::RuleStore(path).ruleSet().isEmpty());
        f.runtime->setFileReloadEnabled(true);
        f.runtime->ruleService()->reloadRules();
        QCOMPARE(f.missing(renamed), QString());
    }

    /// A save of the runtime fails for a short time, and then the rules move. The changes of the runtime stay, and the
    /// rule that another program added moves too. Each rule moves once.
    void outsideRules_keepTheChangesOfASaveThatFailed()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("rules.json"));
        const auto rule = [](const QString& name) {
            return PhosphorEngineRules::ContextRuleBridge::makeAssignmentRule(
                name, name, 0, QString(), QStringLiteral("snapping"), QUuid::createUuid().toString(), QString(), 100,
                QString());
        };
        const auto move = [](const QList<PhosphorRules::Rule>& from) {
            QList<PhosphorRules::Rule> moved = from;
            for (PhosphorRules::Rule& each : moved) {
                each.name += QStringLiteral(" moved");
                each.match = PhosphorRules::MatchExpression::makeLeaf(PhosphorRules::Field::AppId,
                                                                      PhosphorRules::Operator::Equals, each.name);
            }
            return std::optional<QList<PhosphorRules::Rule>>(moved);
        };
        const PhosphorRules::Rule kept = rule(QStringLiteral("kept"));
        const PhosphorRules::Rule deleted = rule(QStringLiteral("deleted"));
        const PhosphorRules::Rule added = rule(QStringLiteral("added"));
        const PhosphorRules::Rule outside = rule(QStringLiteral("outside"));
        PhosphorRules::Rule edited = rule(QStringLiteral("before"));
        PhosphorRules::RuleStore store(path);
        QVERIFY(store.setAllRules({kept, deleted, edited}));
        QVERIFY(PhosphorRules::RuleStore(path).setAllRules({kept, deleted, edited, outside}));
        edited.name = QStringLiteral("edited");
        // Nobody can lock the file for a save then, also not root.
        const QString lockFile = path + QStringLiteral(".lock");
        QVERIFY(QDir().mkdir(lockFile));
        QVERIFY(!store.setAllRules({kept, edited, added}));
        QVERIFY(!store.loadFailed());
        const PhosphorEngineRuntime::OutsideRules rules(&store);
        QVERIFY(QDir().rmdir(lockFile));
        QVERIFY(store.setAllRules(*move(store.ruleSet().rules())));
        rules.move(move);
        QStringList saved;
        const PhosphorRules::RuleStore file(path);
        for (const PhosphorRules::Rule& each : file.ruleSet().rules()) {
            saved.append(each.name);
            QCOMPARE(each.match.predicate().value.toString(), each.name);
        }
        saved.sort();
        QCOMPARE(saved,
                 (QStringList{QStringLiteral("added moved"), QStringLiteral("edited moved"),
                              QStringLiteral("kept moved"), QStringLiteral("outside moved")}));
    }

    void outsideRules_theRuntimeWinsAfterASaveThatFailed_data()
    {
        QTest::addColumn<QString>("change");
        for (const char* const change :
             {"edit of a rule", "switch of a rule", "edit of a setting", "removal of a setting", "new rule"}) {
            QTest::addRow("%s", change) << QString::fromLatin1(change);
        }
    }

    /// Another program changes the rules, a save of the runtime fails for a short time, and then a desktop goes. The
    /// file gets the moved rules of the runtime as a whole. A new rule of the other program moves and stays.
    void outsideRules_theRuntimeWinsAfterASaveThatFailed()
    {
        QFETCH(QString, change);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("rules.json"));
        const auto mail = [](int desktop, int target) {
            using PhosphorRules::MatchExpression;
            PhosphorRules::RuleAction action;
            action.type = QString(PhosphorEngineRules::ActionType::RouteToDesktop);
            action.params.insert(PhosphorEngineRules::ActionParam::TargetDesktop, target);
            PhosphorRules::Rule rule;
            rule.id = QUuid::createUuid();
            rule.name = QStringLiteral("mail");
            rule.match = MatchExpression::makeAll(
                {MatchExpression::makeLeaf(PhosphorRules::Field::AppId, PhosphorRules::Operator::Equals,
                                           QStringLiteral("org.example.mail")),
                 MatchExpression::makeLeaf(PhosphorRules::Field::VirtualDesktop, PhosphorRules::Operator::Equals,
                                           desktop)});
            rule.actions = {action};
            return rule;
        };
        const auto setting = [](int desktop, const QString& layout) {
            return PhosphorEngineRules::ContextRuleBridge::makeAssignmentRule(
                PhosphorEngineRules::ContextRuleBridge::contextRuleName(QStringLiteral("screen"), desktop, QString()),
                QStringLiteral("screen"), desktop, QString(), QStringLiteral("snapping"), layout, QString(), 100,
                QString());
        };
        // There are four desktops or more, and the third one goes.
        const auto withoutThirdDesktop = [](const QList<PhosphorRules::Rule>& from) {
            PhosphorEngineRules::ContextRuleBridge::ContextRemap remap;
            remap.desktop = [](int desktop) {
                return desktop == 3 ? 0 : desktop > 3 ? desktop - 1 : desktop;
            };
            return PhosphorEngineRules::ContextRuleBridge::remapContextRules(from, remap);
        };
        const QString layout = QUuid::createUuid().toString();
        const PhosphorRules::Rule routed = mail(4, 1);
        PhosphorRules::Rule switchedOff = mail(3, 1);
        switchedOff.enabled = false;
        // The moved setting of desktop 5 gets the id that the setting of desktop 4 had.
        const QList<PhosphorRules::Rule> before{routed, switchedOff, setting(4, layout), setting(5, layout)};
        PhosphorRules::RuleStore store(path);
        QVERIFY(store.setAllRules(before));

        QList<PhosphorRules::Rule> outside = before;
        QList<PhosphorRules::Rule> added;
        if (change == QLatin1String("edit of a rule")) {
            outside[0].actions = mail(4, 3).actions;
        } else if (change == QLatin1String("switch of a rule")) {
            outside[1].enabled = true;
        } else if (change == QLatin1String("edit of a setting")) {
            outside[2] = setting(4, QUuid::createUuid().toString());
        } else if (change == QLatin1String("removal of a setting")) {
            outside.removeAt(2);
        } else {
            added = {mail(4, 2)};
            outside.append(added);
        }
        QVERIFY(PhosphorRules::RuleStore(path).setAllRules(outside));

        QList<PhosphorRules::Rule> own = before;
        own[0].priority = 7;
        // Nobody can lock the file for a save then, also not root.
        const QString lockFile = path + QStringLiteral(".lock");
        QVERIFY(QDir().mkdir(lockFile));
        QVERIFY(!store.setAllRules(own));
        const PhosphorEngineRuntime::OutsideRules rules(&store);
        QVERIFY(QDir().rmdir(lockFile));
        const auto moved = withoutThirdDesktop(store.ruleSet().rules());
        QVERIFY(moved);
        QVERIFY(store.setAllRules(*moved));
        rules.move(withoutThirdDesktop);
        QCOMPARE(PhosphorRules::RuleStore(path).ruleSet().rules(), *moved + withoutThirdDesktop(added).value_or(added));
    }

    /// The runtime deletes its only rule of a screen, and the save fails for a short time. Then the screen gets a new
    /// id, and the runtime has no rule to move. The deleted rule does not come back with the new id.
    void outsideRules_aDeletedRuleStaysDeleted()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("rules.json"));
        const QString oldId = QStringLiteral("Vendor:Model:1");
        const QString newId = oldId + QStringLiteral("/DP-1");
        const auto rule = [](const QString& screen) {
            return PhosphorEngineRules::ContextRuleBridge::makeAssignmentRule(
                screen, screen, 0, QString(), QStringLiteral("snapping"), QUuid::createUuid().toString(), QString(),
                100, QString());
        };
        const PhosphorRules::Rule kept = rule(QStringLiteral("Vendor:Other:2"));
        PhosphorRules::RuleStore store(path);
        QVERIFY(store.setAllRules({rule(oldId), kept}));
        // Nobody can lock the file for a save then, also not root.
        const QString lockFile = path + QStringLiteral(".lock");
        QVERIFY(QDir().mkdir(lockFile));
        QVERIFY(!store.setAllRules({kept}));
        const PhosphorEngineRuntime::OutsideRules rules(&store);
        QVERIFY(QDir().rmdir(lockFile));
        const auto rename = [&](const QList<PhosphorRules::Rule>& from) {
            return PhosphorEngineRuntime::renameScreenRules(from, oldId, newId);
        };
        QVERIFY(!rename(store.ruleSet().rules()));
        rules.move(rename);
        QCOMPARE(PhosphorRules::RuleStore(path).ruleSet().rules(), QList<PhosphorRules::Rule>{kept});
    }

    void outsideRules_keepTheFileThatComesBack_data()
    {
        QTest::addColumn<bool>("isDeleted");
        QTest::newRow("deleted") << true;
        QTest::newRow("empty") << false;
    }

    /// The file of the rules is broken, then deleted or empty, and comes back while the rules move. It keeps its rules.
    void outsideRules_keepTheFileThatComesBack()
    {
        QFETCH(bool, isDeleted);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("rules.json"));
        PhosphorRules::RuleStore store(path);
        QVERIFY(store.setAllRules({PhosphorEngineRules::ContextRuleBridge::makeAssignmentRule(
            QStringLiteral("kept"), QStringLiteral("kept"), 0, QString(), QStringLiteral("snapping"),
            QUuid::createUuid().toString(), QString(), 100, QString())}));
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray valid = file.readAll();
        file.close();
        QVERIFY(writeAtomicBytes(path, "{broken"));
        store.load();
        QVERIFY(store.loadFailed());
        QVERIFY(isDeleted ? QFile::remove(path) : QFile::resize(path, 0));
        const PhosphorEngineRuntime::OutsideRules rules(&store);
        QVERIFY(writeAtomicBytes(path, valid));
        rules.move([](QList<PhosphorRules::Rule> from) {
            for (PhosphorRules::Rule& each : from) {
                each.name += QStringLiteral(" moved");
            }
            return std::optional<QList<PhosphorRules::Rule>>(from);
        });
        QCOMPARE(PhosphorRules::RuleStore(path).ruleSet().rules(), store.ruleSet().rules());
    }

    /// Another program deletes two layouts at once, each with a window on its own monitor.
    void fileReload_twoDeletedLayoutsLeaveTheirWindowsInAZone()
    {
        LayoutChangeFixture f;
        f.otherLayout = f.third;
        QVERIFY(f.start());
        f.saveOutside(f.second);
        QTRY_COMPARE(f.current(), f.second);
        QCoreApplication::processEvents();
        QVERIFY(f.snapWindow());
        namespace Key = PhosphorProtocol::Service::WindowMetadataKey;
        const QString app = QStringLiteral("org.example.app");
        const QString otherWindow = QStringLiteral("org.example.app|2");
        PhosphorEngineRuntime::WindowTracker* const tracker = f.runtime->windowTracker();
        tracker->setWindowMetadata(QStringLiteral("2"), app, app, QStringLiteral("Text"), QString(), 101, 1, QString(),
                                   static_cast<int>(PhosphorProtocol::WindowType::Normal),
                                   {{QString(Key::Width), 800}, {QString(Key::Height), 600}});
        tracker->setFrameGeometry(otherWindow, 2700, 100, 800, 600);
        const PhosphorZones::Layout* const other = f.layouts()->layoutById(QUuid(f.third));
        QVERIFY(other);
        f.runtime->snapService()->windowSnapped(otherWindow, other->zones().constFirst()->id().toString(),
                                                f.otherScreenId);

        f.runtime->setFileReloadEnabled(false);
        QVERIFY(QFile::remove(LayoutChangeFixture::layoutPath(f.second)));
        QVERIFY(QFile::remove(LayoutChangeFixture::layoutPath(f.third)));
        f.runtime->setFileReloadEnabled(true);
        QVERIFY(f.layouts()->layoutById(QUuid(f.first)));
        QTRY_VERIFY(f.windowIsIn(f.first));
        QTRY_COMPARE(tracker->service()->zoneForWindow(otherWindow),
                     f.layouts()->layoutById(QUuid(f.first))->zones().constFirst()->id().toString());
    }

    /// The host allows the reload while the identifier of a screen changes. A part of the state has the new one then,
    /// so all kinds wait for the end. A new hold in that time wins.
    void fileReload_releaseWaitsForARename_data()
    {
        QTest::addColumn<bool>("heldAgain");
        QTest::newRow("released") << false;
        QTest::newRow("held again") << true;
    }
    void fileReload_releaseWaitsForARename()
    {
        QFETCH(bool, heldAgain);
        HeldChangesFixture f;
        QVERIFY(f.startHeld());
        QVERIFY(f.change(QSet<Held>(AllHeld.begin(), AllHeld.end()), f.screenId));
        Settings* const settings = f.runtime->settings();
        settings->beginScreenRename();
        f.runtime->setFileReloadEnabled(true);
        // The start of a rename reads the settings, because the rename writes them.
        QCOMPARE(f.early(f.screenId, /*withSettings=*/false), QString());
        if (heldAgain) {
            f.runtime->setFileReloadEnabled(false);
        }
        settings->endScreenRename();
        QCOMPARE(f.runtime->isFileReloadEnabled(), !heldAgain);
        if (heldAgain) {
            QVERIFY(LayoutChangeFixture::waitForWatchers());
            QCOMPARE(f.early(f.screenId, /*withSettings=*/false), QString());
        } else {
            QTRY_COMPARE(f.missing(f.screenId), QString());
        }
    }

    /// Another program removed the file of the rules while the reload is off. That removes no rule from the runtime,
    /// and a rename writes the rules of the runtime.
    void fileReload_renameWithoutAFileOfTheRules()
    {
        HeldChangesFixture f;
        QVERIFY(f.startHeld());
        QVERIFY(QFile::remove(ConfigDefaults::rulesFilePath()));
        const QString renamed = f.screenId + QStringLiteral("/DP-1");
        f.monitors->removeLastAndRenameFirst(renamed);
        QCOMPARE(f.early(renamed), QString());
        f.runtime->setFileReloadEnabled(true);
        QVERIFY(LayoutChangeFixture::waitForWatchers());
        QCOMPARE(f.early(renamed), QString());
    }

    /// Another program saves rules, and a screen gets a new identifier before the watcher reports the file.
    void fileReload_renameBeforeTheWatcherReports()
    {
        HeldChangesFixture f;
        QVERIFY(f.startHeld());
        f.runtime->setFileReloadEnabled(true);
        QVERIFY(f.change({Held::Rules}, f.screenId));
        const QString renamed = f.screenId + QStringLiteral("/DP-1");
        f.monitors->removeLastAndRenameFirst(renamed);
        QTRY_COMPARE(f.missing(renamed), QString());
    }

    /// Another program deletes the layout that a window is in. The window goes to the layout that the monitor shows
    /// then, as when the user deletes a layout in the runtime.
    void fileReload_deletedLayoutLeavesTheWindowInAZone_data()
    {
        QTest::addColumn<bool>("held");
        QTest::newRow("at once") << false;
        QTest::newRow("after a hold") << true;
    }
    void fileReload_deletedLayoutLeavesTheWindowInAZone()
    {
        QFETCH(bool, held);
        HeldChangesFixture f;
        QVERIFY(f.startHeld());
        f.runtime->setFileReloadEnabled(!held);
        QVERIFY(QFile::remove(LayoutChangeFixture::layoutPath(f.second)));
        QVERIFY(LayoutChangeFixture::waitForWatchers());
        QCOMPARE(f.layouts()->layoutById(QUuid(f.second)) != nullptr, held);
        f.runtime->setFileReloadEnabled(true);
        QVERIFY(!f.layouts()->layoutById(QUuid(f.second)));
        const PhosphorZones::Layout* const shown = f.layouts()->layoutForScreen(f.screenId, 1, QString());
        QVERIFY(shown);
        QTRY_VERIFY(f.windowIsIn(shown->id().toString()));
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
            QVERIFY(f.runtime->controlService()->toggleAutotileForScreen(f.screenId));
        }
        QCOMPARE(f.current(), picked);
        QTest::qWait(150);
        QCOMPARE(f.current(), picked);
        QCOMPARE(applied.count(), 0);
    }
};

PARTED_TEST_MAIN(TestConfigAutoReload)
#include "test_config_autoreload.moc"
