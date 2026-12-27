// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorCompositor/IPlacementTransport.h>
#include <PhosphorEngine/EngineTypes.h>
#include <PhosphorEngine/GeometryUtils.h>
#include <PhosphorEngine/PlacementEngineBase.h>
#include <PhosphorEngine/WindowPlacement.h>
#include <PhosphorEngine/WindowPlacementStore.h>
#include <PhosphorEngine/WindowRegistry.h>
#include <PhosphorEngineRules/ActionParams.h>
#include <PhosphorEngineRules/ActionTypes.h>
#include <PhosphorEngineRules/ContextRuleBridge.h>
#include <PhosphorEngineRules/MatchFields.h>
#include <PhosphorEngineRules/Registration.h>
#include <PhosphorEngineRuntime/EnginePlacementTransport.h>
#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/LayoutService.h>
#include <PhosphorEngineRuntime/RuleService.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/ShortcutManager.h>
#include <PhosphorEngineRuntime/SnapService.h>
#include <PhosphorEngineRuntime/TilingService.h>
#include <PhosphorEngineRuntime/WindowContextEdge.h>
#include <PhosphorEngineRuntime/WindowEligibility.h>
#include <PhosphorEngineRuntime/WindowTracker.h>
#include <PhosphorLayer/ILayerShellTransport.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorProtocol/ServiceConstants.h>
#include <PhosphorProtocol/WindowMarshalling.h>
#include <PhosphorProtocol/WindowTypeEnum.h>
#include <PhosphorProtocol/WindowTypes.h>
#include <PhosphorProtocol/ZoneMarshalling.h>
#include <PhosphorProtocol/ZoneTypes.h>
#include <PhosphorRules/FieldRegistry.h>
#include <PhosphorRules/MatchExpression.h>
#include <PhosphorRules/Rule.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorScreens/IPhysicalScreenSource.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorScreens/VirtualScreen.h>
#include <PhosphorPlacement/WindowTrackingService.h>
#include <PhosphorSnapEngine/SnapEngine.h>
#include <PhosphorWorkspaces/IActivityBackend.h>
#include <PhosphorWorkspaces/IVirtualDesktopBackend.h>
#include <PhosphorWorkspaces/VirtualDesktopManager.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/ScrollingTemplate.h>
#include <PhosphorZones/ScrollingTemplateStore.h>
#include <PhosphorZones/Zone.h>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRect>
#include <QSaveFile>
#include <QScopeGuard>
#include <QSignalBlocker>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTimer>
#include <QUuid>
#include <QtTest/QtTest>

#include <memory>
#include <optional>
#include <utility>

namespace EnginePolicyTest {

using PhosphorCompositor::TransportReply;
using PhosphorEngine::WindowMetadata;
using PhosphorEngineRuntime::EnginePlacementTransport;
using PhosphorEngineRuntime::EngineRuntime;
using PhosphorEngineRuntime::WindowEligibility::isStructurallyTileableWindow;
using PhosphorEngineRuntime::WindowEligibility::isStructurallyUnmanageableWindow;
using PhosphorEngineRuntime::WindowEligibility::meetsMinimumWindowSize;
using PhosphorProtocol::WindowType;
using PhosphorScreens::IPhysicalScreenSource;
using PhosphorScreens::PhysicalScreen;
namespace Interface = PhosphorProtocol::Service::Interface;
namespace MetaKey = PhosphorProtocol::Service::WindowMetadataKey;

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
        return activityId;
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
};

std::unique_ptr<EngineRuntime> createHeadlessRuntime(FakePhysicalScreenSource** outScreenSource = nullptr,
                                                     int desktopCount = 1,
                                                     FakeVirtualDesktopBackend** outDesktops = nullptr,
                                                     FakeActivityBackend** outActivities = nullptr,
                                                     const QStringList& activityIds = {})
{
    const PhysicalScreen screenA{
        .name = QStringLiteral("DP-1"),
        .identifier = kScreenA,
        .geometry = QRect(0, 0, 2560, 1440),
        .qscreen = nullptr,
    };
    const PhysicalScreen screenB{
        .name = QStringLiteral("DP-2"),
        .identifier = kScreenB,
        .geometry = QRect(2560, 0, 1920, 1080),
        .qscreen = nullptr,
    };

    EngineRuntime::Platform platform;
    platform.layerShell = std::make_unique<StubLayerShellTransport>();
    auto source = std::make_unique<FakePhysicalScreenSource>(QVector<PhysicalScreen>{screenA, screenB});
    if (outScreenSource) {
        *outScreenSource = source.get();
    }
    platform.physicalScreens = std::move(source);
    if (desktopCount > 1) {
        auto desktops = std::make_unique<FakeVirtualDesktopBackend>(desktopCount);
        if (outDesktops) {
            *outDesktops = desktops.get();
        }
        platform.desktops = std::move(desktops);
    }
    if (!activityIds.isEmpty()) {
        auto activities = std::make_unique<FakeActivityBackend>(activityIds);
        if (outActivities) {
            *outActivities = activities.get();
        }
        platform.activities = std::move(activities);
    }
    platform.useGeometrySensors = false;
    return std::make_unique<EngineRuntime>(std::move(platform));
}

PhosphorZones::Layout* installTwoZoneLayout(EngineRuntime& runtime, const QString& screenId)
{
    auto* registry = runtime.layoutManager();
    auto* layout = new PhosphorZones::Layout(QStringLiteral("Two Halves"), registry);
    auto* left = new PhosphorZones::Zone(layout);
    left->setZoneNumber(1);
    left->setRelativeGeometry(QRectF(0.0, 0.0, 0.5, 1.0));
    layout->addZone(left);

    auto* right = new PhosphorZones::Zone(layout);
    right->setZoneNumber(2);
    right->setRelativeGeometry(QRectF(0.5, 0.0, 0.5, 1.0));
    layout->addZone(right);

    registry->addLayout(layout);
    PhosphorZones::AssignmentEntry entry;
    entry.mode = PhosphorZones::AssignmentEntry::Snapping;
    entry.snappingLayout = layout->id().toString();
    registry->setAssignmentEntryDirect(screenId, 0, QString(), entry);
    QCoreApplication::processEvents();
    return layout;
}

void pushWindow(EngineRuntime& runtime, const QString& instanceId, const QString& appId, const QString& title,
                const QRect& frame, int desktop = 1, WindowType type = WindowType::Normal,
                QVariantMap extended = QVariantMap{})
{
    extended.insert(QString(MetaKey::Width), frame.width());
    extended.insert(QString(MetaKey::Height), frame.height());
    extended.insert(QString(MetaKey::PositionX), frame.x());
    extended.insert(QString(MetaKey::PositionY), frame.y());
    runtime.windowTracker()->setWindowMetadata(instanceId, appId, appId, title, QString(), 100, desktop, QString(),
                                               static_cast<int>(type), extended);
    const QString compositeId = QStringLiteral("%1|%2").arg(appId, instanceId);
    runtime.windowTracker()->setFrameGeometry(compositeId, frame.x(), frame.y(), frame.width(), frame.height());
}

PhosphorRules::Rule makeExcludeRule(const QString& appId, QLatin1StringView actionType,
                                    const QString& screenId = QString(), bool enabled = true)
{
    PhosphorRules::Rule rule;
    rule.id = QUuid::createUuid();
    rule.name = QStringLiteral("Exclude %1").arg(appId);
    rule.enabled = enabled;
    rule.priority = 10;

    const auto appLeaf =
        PhosphorRules::MatchExpression::makeLeaf(PhosphorRules::Field::AppId, PhosphorRules::Operator::Equals, appId);

    if (screenId.isEmpty()) {
        rule.match = appLeaf;
    } else {
        const auto screenLeaf = PhosphorRules::MatchExpression::makeLeaf(PhosphorRules::Field::ScreenId,
                                                                         PhosphorRules::Operator::Equals, screenId);
        rule.match = PhosphorRules::MatchExpression::makeAll({appLeaf, screenLeaf});
    }

    PhosphorRules::RuleAction action;
    action.type = QString(actionType);
    rule.actions.append(action);
    return rule;
}

PhosphorScreens::VirtualScreenConfig twoPartsOfScreenA()
{
    PhosphorScreens::VirtualScreenConfig split;
    split.physicalScreenId = kScreenA;
    for (int i = 0; i < 2; ++i) {
        split.screens.append(PhosphorScreens::VirtualScreenDef{
            .id = QStringLiteral("%1/vs:%2").arg(kScreenA).arg(i),
            .physicalScreenId = kScreenA,
            .displayName = QString::number(i),
            .region = QRectF(0.5 * i, 0.0, 0.5, 1.0),
            .index = i,
        });
    }
    return split;
}

bool resetRules(EngineRuntime& runtime)
{
    if (!runtime.settings()->virtualScreenConfigs().isEmpty()) {
        runtime.settings()->setVirtualScreenConfigs({});
        runtime.settings()->save();
        QCoreApplication::processEvents();
    }
    return runtime.ruleService()->setAllRules(QStringLiteral("{\"rules\":[]}"));
}

bool installRules(EngineRuntime& runtime, const QList<PhosphorRules::Rule>& rules)
{
    for (const PhosphorRules::Rule& r : rules) {
        if (!runtime.ruleService()->addRule(
                QString::fromUtf8(QJsonDocument(r.toJson()).toJson(QJsonDocument::Compact)))) {
            return false;
        }
    }
    return true;
}

} // namespace EnginePolicyTest

class PolicySignalReceiver : public QObject
{
    Q_OBJECT

public:
    QList<PhosphorProtocol::WindowGeometryList> updatedGeometries;
    QList<QPair<QString, QStringList>> untiledEvents;

public Q_SLOTS:
    void onUpdatedWindowGeometries(const PhosphorProtocol::WindowGeometryList& list)
    {
        updatedGeometries.append(list);
    }

    void onWindowsUntiled(const QString& screenId, const QStringList& windowIds)
    {
        untiledEvents.append({screenId, windowIds});
    }
};

using namespace EnginePolicyTest;

class TestEnginePolicy final : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_dataDir;
    std::unique_ptr<QTemporaryDir> m_slotXdgDir;

private Q_SLOTS:
    void initTestCase()
    {
        QVERIFY(m_dataDir.isValid());
        const QString algoDir = m_dataDir.path() + QStringLiteral("/phosphor-works/algorithms");
        QVERIFY(QDir().mkpath(algoDir));
        const QString srcBsp = QStringLiteral(PHOSPHOR_ENGINE_DATA_DIR "/algorithms/bsp.luau");
        const QString dstBsp = algoDir + QStringLiteral("/bsp.luau");
        QVERIFY2(QFile::copy(srcBsp, dstBsp), qPrintable(QStringLiteral("Failed to stage ") + srcBsp));
        qputenv("XDG_DATA_DIRS", m_dataDir.path().toUtf8());

        PhosphorPaths::setAppDirectoryName(QStringLiteral("test-engine-policy"));
        PhosphorEngineRules::registerAllActions(PhosphorRules::ActionRegistry::instance());
        PhosphorEngineRules::registerPlacementFields(PhosphorRules::FieldRegistry::instance());
    }

    void init()
    {
        m_slotXdgDir = std::make_unique<QTemporaryDir>();
        QVERIFY(m_slotXdgDir->isValid());
        const QString root = m_slotXdgDir->path();
        for (const QLatin1StringView sub : {QLatin1StringView("config"), QLatin1StringView("data"),
                                            QLatin1StringView("state"), QLatin1StringView("cache")}) {
            QVERIFY(QDir().mkpath(root + QLatin1Char('/') + sub));
        }
        qputenv("XDG_CONFIG_HOME", (root + QStringLiteral("/config")).toUtf8());
        qputenv("XDG_DATA_HOME", (root + QStringLiteral("/data")).toUtf8());
        qputenv("XDG_STATE_HOME", (root + QStringLiteral("/state")).toUtf8());
        qputenv("XDG_CACHE_HOME", (root + QStringLiteral("/cache")).toUtf8());
    }

    void cleanup()
    {
        m_slotXdgDir.reset();
    }

    void structuralEligibilityHelpers()
    {
        WindowMetadata normal;
        normal.windowType = WindowType::Normal;
        QVERIFY(!isStructurallyUnmanageableWindow(normal));
        QVERIFY(isStructurallyTileableWindow(normal));

        WindowMetadata unknown;
        unknown.windowType = WindowType::Unknown;
        QVERIFY(!isStructurallyUnmanageableWindow(unknown));
        QVERIFY(isStructurallyTileableWindow(unknown));

        for (WindowType badType :
             {WindowType::Dialog, WindowType::Utility, WindowType::Toolbar, WindowType::Splash, WindowType::Menu,
              WindowType::Tooltip, WindowType::Notification, WindowType::Dock, WindowType::Desktop,
              WindowType::OnScreenDisplay, WindowType::Popup, WindowType::AppletPopup}) {
            WindowMetadata m;
            m.windowType = badType;
            QVERIFY(isStructurallyUnmanageableWindow(m, false));
            QVERIFY(isStructurallyUnmanageableWindow(m, true));
            QVERIFY(!isStructurallyTileableWindow(m));
        }

        WindowMetadata fs = normal;
        fs.isFullscreen = true;
        QVERIFY(isStructurallyUnmanageableWindow(fs, false));
        QVERIFY(!isStructurallyUnmanageableWindow(fs, true));
        QVERIFY(!isStructurallyTileableWindow(fs, false));
        QVERIFY(isStructurallyTileableWindow(fs, true));

        WindowMetadata transient = normal;
        transient.isTransient = true;
        QVERIFY(isStructurallyUnmanageableWindow(transient, false));
        QVERIFY(!isStructurallyUnmanageableWindow(transient, true));

        WindowMetadata keepAbove = normal;
        keepAbove.keepAbove = true;
        QVERIFY(!isStructurallyUnmanageableWindow(keepAbove));
        QVERIFY(!isStructurallyTileableWindow(keepAbove, false, false));
        QVERIFY(isStructurallyTileableWindow(keepAbove, false, true));

        WindowMetadata modal = normal;
        modal.isModal = true;
        QVERIFY(isStructurallyUnmanageableWindow(modal, true));

        WindowMetadata skipSwitcher = normal;
        skipSwitcher.skipSwitcher = true;
        QVERIFY(isStructurallyUnmanageableWindow(skipSwitcher, true));

        QVERIFY(meetsMinimumWindowSize(QSize(), 300, 200));
        QVERIFY(meetsMinimumWindowSize(QRect().size(), 300, 200));
        QVERIFY(meetsMinimumWindowSize(QSize(0, 0), 300, 200));
        QVERIFY(meetsMinimumWindowSize(QSize(300, 200), 300, 200));
        QVERIFY(!meetsMinimumWindowSize(QSize(299, 200), 300, 200));
        QVERIFY(!meetsMinimumWindowSize(QSize(300, 199), 300, 200));
        QVERIFY(meetsMinimumWindowSize(QSize(100, 100), 0, 0));
    }

    void exclusionAndTilingEligibilityVerdicts()
    {
        auto runtime = createHeadlessRuntime();
        QVERIFY(runtime->init());
        runtime->start();
        const auto stopGuard = qScopeGuard([&runtime]() {
            runtime->stop();
        });

        runtime->settings()->setMinimumWindowWidth(300);
        runtime->settings()->setMinimumWindowHeight(200);
        QVERIFY(resetRules(*runtime));
        runtime->windowTracker()->seedScreenDesktop(kScreenA, 1);

        QVERIFY(installRules(
            *runtime,
            {
                makeExcludeRule(QStringLiteral("org.example.blanket"), PhosphorEngineRules::ActionType::Exclude),
                makeExcludeRule(QStringLiteral("org.example.placement"),
                                PhosphorEngineRules::ActionType::ExcludePlacement),
                makeExcludeRule(QStringLiteral("org.example.decoronly"),
                                PhosphorEngineRules::ActionType::ExcludeDecorations),
                makeExcludeRule(QStringLiteral("org.example.screenonly"),
                                PhosphorEngineRules::ActionType::ExcludePlacement, kScreenA),
                makeExcludeRule(QStringLiteral("org.example.disabled"), PhosphorEngineRules::ActionType::Exclude,
                                QString(), false),
            }));

        pushWindow(*runtime, QStringLiteral("w-ok"), QStringLiteral("org.example.ok"), QStringLiteral("Normal"),
                   QRect(100, 100, 800, 600));
        pushWindow(*runtime, QStringLiteral("w-blanket"), QStringLiteral("org.example.blanket"),
                   QStringLiteral("Blanket"), QRect(100, 100, 800, 600));
        pushWindow(*runtime, QStringLiteral("w-place"), QStringLiteral("org.example.placement"),
                   QStringLiteral("Placement"), QRect(100, 100, 800, 600));
        pushWindow(*runtime, QStringLiteral("w-decor"), QStringLiteral("org.example.decoronly"),
                   QStringLiteral("Decor"), QRect(100, 100, 800, 600));
        pushWindow(*runtime, QStringLiteral("w-screen"), QStringLiteral("org.example.screenonly"),
                   QStringLiteral("ScreenScoped"), QRect(100, 100, 800, 600));
        pushWindow(*runtime, QStringLiteral("w-disabled"), QStringLiteral("org.example.disabled"),
                   QStringLiteral("Disabled"), QRect(100, 100, 800, 600));
        pushWindow(*runtime, QStringLiteral("w-small"), QStringLiteral("org.example.small"), QStringLiteral("Tiny"),
                   QRect(100, 100, 200, 150));
        pushWindow(*runtime, QStringLiteral("w-dialog"), QStringLiteral("org.example.dialog"), QStringLiteral("Dialog"),
                   QRect(100, 100, 800, 600), 1, WindowType::Dialog);
        pushWindow(*runtime, QStringLiteral("w-min"), QStringLiteral("org.example.min"), QStringLiteral("Minimized"),
                   QRect(100, 100, 800, 600), 1, WindowType::Normal, {{QString(MetaKey::IsMinimized), true}});
        pushWindow(*runtime, QStringLiteral("w-keep"), QStringLiteral("org.example.keep"), QStringLiteral("KeepAbove"),
                   QRect(100, 100, 800, 600), 1, WindowType::Normal, {{QString(MetaKey::KeepAbove), true}});
        // Register an off-desktop window directly in WindowRegistry (headless VDM defaults to desktopCount == 1).
        WindowMetadata otherDeskMeta;
        otherDeskMeta.appId = QStringLiteral("org.example.desk");
        otherDeskMeta.title = QStringLiteral("OtherDesk");
        otherDeskMeta.windowType = WindowType::Normal;
        otherDeskMeta.virtualDesktop = 2;
        otherDeskMeta.width = 800;
        otherDeskMeta.height = 600;
        runtime->windowRegistry()->canonicalizeWindowId(QStringLiteral("org.example.desk|w-otherdesk"));
        runtime->windowRegistry()->upsert(QStringLiteral("w-otherdesk"), otherDeskMeta);
        runtime->windowTracker()->setFrameGeometry(QStringLiteral("org.example.desk|w-otherdesk"), 100, 100, 800, 600);

        auto* tracker = runtime->windowTracker();
        // A window without reported frameGeometry or metadata (QRect().size() == 0x0)
        // passes minimum-size checks instead of failing on QSize(0, 0).isValid().
        QVERIFY(tracker->isWindowEligibleForTiling(QStringLiteral("org.example.unreported|w-bare"), kScreenA));

        // When frameGeometry is unset (0x0), isWindowEligibleForTiling falls back
        // to WindowMetadata width/height for minimum-size enforcement.
        WindowMetadata smallMetaOnly;
        smallMetaOnly.appId = QStringLiteral("org.example.metaonly");
        smallMetaOnly.title = QStringLiteral("SmallMetaOnly");
        smallMetaOnly.windowType = WindowType::Normal;
        smallMetaOnly.virtualDesktop = 1;
        smallMetaOnly.width = 120;
        smallMetaOnly.height = 120;
        runtime->windowRegistry()->canonicalizeWindowId(QStringLiteral("org.example.metaonly|w-small-meta"));
        runtime->windowRegistry()->upsert(QStringLiteral("w-small-meta"), smallMetaOnly);
        QVERIFY(!tracker->isWindowEligibleForTiling(QStringLiteral("org.example.metaonly|w-small-meta"), kScreenA));

        QVERIFY(!tracker->isWindowExcluded(QStringLiteral("org.example.ok|w-ok"), kScreenA));
        QVERIFY(tracker->isWindowExcluded(QStringLiteral("org.example.blanket|w-blanket"), kScreenA));
        QVERIFY(tracker->isWindowExcluded(QStringLiteral("org.example.placement|w-place"), kScreenA));
        QVERIFY(!tracker->isWindowExcluded(QStringLiteral("org.example.decoronly|w-decor"), kScreenA));
        QVERIFY(tracker->isWindowExcluded(QStringLiteral("org.example.screenonly|w-screen"), kScreenA));
        QVERIFY(tracker->isWindowExcluded(QStringLiteral("org.example.screenonly|w-screen"), QStringLiteral("DP-1")));
        QVERIFY(!tracker->isWindowExcluded(QStringLiteral("org.example.screenonly|w-screen"), kScreenB));
        QVERIFY(!tracker->isWindowExcluded(QStringLiteral("org.example.disabled|w-disabled"), kScreenA));

        QVERIFY(tracker->isWindowEligibleForTiling(QStringLiteral("org.example.ok|w-ok"), kScreenA));
        QVERIFY(tracker->isWindowEligibleForTiling(QStringLiteral("org.example.ok|w-ok"), QStringLiteral("DP-1")));
        QVERIFY(tracker->isWindowEligibleForTiling(QStringLiteral("org.example.decoronly|w-decor"), kScreenA));
        QVERIFY(!tracker->isWindowEligibleForTiling(QStringLiteral("org.example.placement|w-place"), kScreenA));
        QVERIFY(!tracker->isWindowEligibleForTiling(QStringLiteral("org.example.small|w-small"), kScreenA));
        QVERIFY(!tracker->isWindowEligibleForTiling(QStringLiteral("org.example.dialog|w-dialog"), kScreenA));
        QVERIFY(!tracker->isWindowEligibleForTiling(QStringLiteral("org.example.min|w-min"), kScreenA));
        QVERIFY(!tracker->isWindowEligibleForTiling(QStringLiteral("org.example.keep|w-keep"), kScreenA));
        QVERIFY(!tracker->isWindowEligibleForTiling(QStringLiteral("org.example.desk|w-otherdesk"), kScreenA));

        // Negated window-field and desktop rules must not falsely exclude an
        // unregistered window (sparse fallback query).
        PhosphorRules::Rule negatedTitleRule;
        negatedTitleRule.id = QUuid::createUuid();
        negatedTitleRule.name = QStringLiteral("Exclude non-special title");
        negatedTitleRule.enabled = true;
        negatedTitleRule.priority = 20;
        negatedTitleRule.match = PhosphorRules::MatchExpression::makeNone({PhosphorRules::MatchExpression::makeLeaf(
            PhosphorRules::Field::Title, PhosphorRules::Operator::Contains, QStringLiteral("KeepMe"))});
        PhosphorRules::RuleAction excludeAct;
        excludeAct.type = QString(PhosphorEngineRules::ActionType::ExcludePlacement);
        negatedTitleRule.actions.append(excludeAct);

        PhosphorRules::Rule negatedDeskRule;
        negatedDeskRule.id = QUuid::createUuid();
        negatedDeskRule.name = QStringLiteral("Exclude non-desk2");
        negatedDeskRule.enabled = true;
        negatedDeskRule.priority = 21;
        negatedDeskRule.match = PhosphorRules::MatchExpression::makeNone({PhosphorRules::MatchExpression::makeLeaf(
            PhosphorRules::Field::VirtualDesktop, PhosphorRules::Operator::Equals, 2)});
        negatedDeskRule.actions.append(excludeAct);

        PhosphorRules::Rule positiveZeroDeskRule;
        positiveZeroDeskRule.id = QUuid::createUuid();
        positiveZeroDeskRule.name = QStringLiteral("Exclude sticky desktop 0");
        positiveZeroDeskRule.enabled = true;
        positiveZeroDeskRule.priority = 22;
        positiveZeroDeskRule.match = PhosphorRules::MatchExpression::makeLeaf(PhosphorRules::Field::VirtualDesktop,
                                                                              PhosphorRules::Operator::Equals, 0);
        positiveZeroDeskRule.actions.append(excludeAct);

        QVERIFY(installRules(*runtime, {negatedTitleRule, negatedDeskRule, positiveZeroDeskRule}));
        QVERIFY(!tracker->isWindowExcluded(QStringLiteral("org.example.unregistered|u1"), kScreenA));
        QVERIFY(tracker->isWindowExcluded(QStringLiteral("org.example.blanket|u2"), kScreenA));

        // Off-output metadata geometry must return empty instead of falling back
        // to an unrelated QScreen.
        WindowMetadata offScreenMeta;
        offScreenMeta.appId = QStringLiteral("org.example.offscreen");
        offScreenMeta.title = QStringLiteral("Offscreen");
        offScreenMeta.windowType = WindowType::Normal;
        offScreenMeta.positionX = 50000;
        offScreenMeta.positionY = 50000;
        offScreenMeta.width = 400;
        offScreenMeta.height = 300;
        runtime->windowRegistry()->canonicalizeWindowId(QStringLiteral("org.example.offscreen|off1"));
        runtime->windowRegistry()->upsert(QStringLiteral("off1"), offScreenMeta);
        QVERIFY(tracker->liveScreenOrMetadataScreenForWindow(QStringLiteral("org.example.offscreen|off1")).isEmpty());
    }

    void tilingServiceEnforcesEligibility()
    {
        auto runtime = createHeadlessRuntime();
        QVERIFY(runtime->init());
        runtime->start();
        const auto stopGuard = qScopeGuard([&runtime]() {
            runtime->stop();
        });

        runtime->settings()->setMinimumWindowWidth(300);
        runtime->settings()->setMinimumWindowHeight(200);
        QVERIFY(resetRules(*runtime));
        runtime->windowTracker()->seedScreenDesktop(kScreenA, 1);

        // Assign autotile mode to screen A.
        PhosphorZones::AssignmentEntry entry;
        entry.mode = PhosphorZones::AssignmentEntry::Autotile;
        entry.tilingAlgorithm = QStringLiteral("bsp");
        runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 0, QString(), entry);
        QCoreApplication::processEvents();
        QVERIFY(runtime->screenManager()->isPanelGeometryReady());

        QVERIFY(installRules(*runtime,
                             {
                                 makeExcludeRule(QStringLiteral("org.example.excluded"),
                                                 PhosphorEngineRules::ActionType::ExcludePlacement),
                             }));

        pushWindow(*runtime, QStringLiteral("ok1"), QStringLiteral("org.example.ok"), QStringLiteral("Ok"),
                   QRect(100, 100, 800, 600));
        pushWindow(*runtime, QStringLiteral("small1"), QStringLiteral("org.example.small"), QStringLiteral("Small"),
                   QRect(100, 100, 150, 150));
        pushWindow(*runtime, QStringLiteral("dlg1"), QStringLiteral("org.example.dlg"), QStringLiteral("Dialog"),
                   QRect(100, 100, 800, 600), 1, WindowType::Dialog);
        pushWindow(*runtime, QStringLiteral("ex1"), QStringLiteral("org.example.excluded"), QStringLiteral("Excluded"),
                   QRect(100, 100, 800, 600));

        QSignalSpy tileSpy(runtime->tilingService(), &PhosphorEngineRuntime::TilingService::windowsTileRequested);

        // Ineligible windows are dropped before reaching the tiling engine.
        runtime->tilingService()->windowOpened(QStringLiteral("org.example.small|small1"), kScreenA, 0, 0);
        runtime->tilingService()->windowOpened(QStringLiteral("org.example.dlg|dlg1"), kScreenA, 0, 0);
        runtime->tilingService()->windowOpened(QStringLiteral("org.example.excluded|ex1"), kScreenA, 0, 0);
        QCoreApplication::processEvents();
        QCOMPARE(tileSpy.count(), 0);

        // Eligible window tiles normally.
        runtime->tilingService()->windowOpened(QStringLiteral("org.example.ok|ok1"), kScreenA, 0, 0);
        QCoreApplication::processEvents();
        QVERIFY(tileSpy.count() >= 1);

        // Legacy caller with no metadata registered still passes through.
        tileSpy.clear();
        runtime->tilingService()->windowOpened(QStringLiteral("org.example.legacy|leg1"), kScreenA, 0, 0);
        QCoreApplication::processEvents();
        QVERIFY(tileSpy.count() >= 1);
    }

    void snapAllWindowsExecutesInEngine()
    {
        auto runtime = createHeadlessRuntime();
        QVERIFY(runtime->init());
        runtime->start();
        const auto stopGuard = qScopeGuard([&runtime]() {
            runtime->stop();
        });

        runtime->settings()->setSnappingEnabled(true);
        runtime->settings()->setMinimumWindowWidth(300);
        runtime->settings()->setMinimumWindowHeight(200);
        QVERIFY(resetRules(*runtime));
        runtime->windowTracker()->seedScreenDesktop(kScreenA, 1);
        runtime->windowTracker()->seedScreenDesktop(kScreenB, 1);
        installTwoZoneLayout(*runtime, kScreenA);

        QVERIFY(installRules(*runtime,
                             {
                                 makeExcludeRule(QStringLiteral("org.example.excluded"),
                                                 PhosphorEngineRules::ActionType::ExcludePlacement),
                             }));

        // Two eligible unsnapped windows on screen A, plus ineligible / other-screen / minimized windows.
        pushWindow(*runtime, QStringLiteral("a1"), QStringLiteral("org.example.alpha"), QStringLiteral("Alpha"),
                   QRect(100, 100, 800, 600));
        pushWindow(*runtime, QStringLiteral("a2"), QStringLiteral("org.example.beta"), QStringLiteral("Beta"),
                   QRect(200, 200, 800, 600));
        pushWindow(*runtime, QStringLiteral("a-min"), QStringLiteral("org.example.min"), QStringLiteral("Min"),
                   QRect(100, 100, 800, 600), 1, WindowType::Normal, {{QString(MetaKey::IsMinimized), true}});
        pushWindow(*runtime, QStringLiteral("a-small"), QStringLiteral("org.example.small"), QStringLiteral("Small"),
                   QRect(100, 100, 120, 120));
        // Sub-minimum metadata-only window on kScreenA (no setFrameGeometry call):
        // frameGeometry() returns QRect() (0x0), so snapAllWindows must fall back
        // to WindowMetadata width/height and reject it.
        WindowMetadata smallMetaSnap;
        smallMetaSnap.appId = QStringLiteral("org.example.smallmeta");
        smallMetaSnap.title = QStringLiteral("SmallMetaSnap");
        smallMetaSnap.windowType = WindowType::Normal;
        smallMetaSnap.virtualDesktop = 1;
        smallMetaSnap.positionX = 150;
        smallMetaSnap.positionY = 150;
        smallMetaSnap.width = 120;
        smallMetaSnap.height = 120;
        runtime->windowRegistry()->canonicalizeWindowId(QStringLiteral("org.example.smallmeta|a-small-meta"));
        runtime->windowRegistry()->upsert(QStringLiteral("a-small-meta"), smallMetaSnap);
        pushWindow(*runtime, QStringLiteral("a-excl"), QStringLiteral("org.example.excluded"),
                   QStringLiteral("Excluded"), QRect(100, 100, 800, 600));
        pushWindow(*runtime, QStringLiteral("a-dlg"), QStringLiteral("org.example.dlg"), QStringLiteral("Dialog"),
                   QRect(100, 100, 800, 600), 1, WindowType::Dialog);
        pushWindow(*runtime, QStringLiteral("b1"), QStringLiteral("org.example.gamma"), QStringLiteral("Gamma"),
                   QRect(2700, 100, 800, 600));

        QSignalSpy batchSpy(runtime->windowTracker(), &PhosphorEngineRuntime::WindowTracker::applyGeometriesBatch);
        QSignalSpy feedbackSpy(runtime->windowTracker(), &PhosphorEngineRuntime::WindowTracker::navigationFeedback);
        QSignalSpy legacyReqSpy(runtime->windowTracker(),
                                &PhosphorEngineRuntime::WindowTracker::snapAllWindowsRequested);

        runtime->snapService()->snapAllWindows(kScreenA);
        QCoreApplication::processEvents();

        QCOMPARE(legacyReqSpy.count(), 0);
        QCOMPARE(batchSpy.count(), 1);
        const auto geometries = batchSpy.at(0).at(0).value<PhosphorProtocol::WindowGeometryList>();
        const QString action = batchSpy.at(0).at(1).toString();
        QCOMPARE(action, QStringLiteral("snap_all"));
        QCOMPARE(geometries.size(), 2);

        QSet<QString> snappedIds;
        for (const auto& entry : geometries) {
            snappedIds.insert(entry.windowId);
            QCOMPARE(entry.screenId, kScreenA);
            QVERIFY(entry.width > 0 && entry.height > 0);
        }
        QVERIFY(snappedIds.contains(QStringLiteral("org.example.alpha|a1")));
        QVERIFY(snappedIds.contains(QStringLiteral("org.example.beta|a2")));

        // Calling snapAllWindows again with no unsnapped eligible windows left reports feedback.
        runtime->snapService()->snapAllWindows(kScreenA);
        QCOMPARE(feedbackSpy.count(), 1);
        QCOMPARE(feedbackSpy.at(0).at(0).toBool(), false);
        QCOMPARE(feedbackSpy.at(0).at(1).toString(), QStringLiteral("snap_all"));
        QCOMPARE(feedbackSpy.at(0).at(2).toString(), QStringLiteral("no_unsnapped_windows"));

        // Adding a third eligible window when all 2 zones are already occupied reports no_empty_zones.
        pushWindow(*runtime, QStringLiteral("a3"), QStringLiteral("org.example.delta"), QStringLiteral("Delta"),
                   QRect(300, 300, 800, 600));
        runtime->snapService()->snapAllWindows(kScreenA);
        QCOMPARE(feedbackSpy.count(), 2);
        QCOMPARE(feedbackSpy.at(1).at(0).toBool(), false);
        QCOMPARE(feedbackSpy.at(1).at(1).toString(), QStringLiteral("snap_all"));
        QCOMPARE(feedbackSpy.at(1).at(2).toString(), QStringLiteral("no_empty_zones"));

        // Verify the shortcut path (SnapEngine::snapAllWindowsRequested) routes
        // through SnapService::snapAllWindows on screen B, and skips a window
        // currently being dragged.
        installTwoZoneLayout(*runtime, kScreenB);
        pushWindow(*runtime, QStringLiteral("b-drag"), QStringLiteral("org.example.dragged"), QStringLiteral("Dragged"),
                   QRect(2800, 200, 800, 600));
        runtime->windowTracker()->setInteractiveDragWindow(QStringLiteral("org.example.dragged|b-drag"));
        runtime->windowTracker()->cursorScreenChanged(kScreenB);
        batchSpy.clear();
        Q_EMIT runtime->shortcutManager()->snapAllWindowsRequested();
        QCoreApplication::processEvents();
        QCOMPARE(legacyReqSpy.count(), 0);
        QCOMPARE(batchSpy.count(), 1);
        const auto screenBBatch = batchSpy.at(0).at(0).value<PhosphorProtocol::WindowGeometryList>();
        QCOMPARE(screenBBatch.size(), 1);
        QCOMPARE(screenBBatch.first().windowId, QStringLiteral("org.example.gamma|b1"));
        runtime->windowTracker()->setInteractiveDragWindow(QString());
    }

    /// Every Snap verb that takes a window id resolves a bare instance id to
    /// the canonical id, so the stores keep one entry per window. Each verb
    /// gets a bare id here.
    void snapBusVerbsResolveAnInstanceId()
    {
        auto runtime = createHeadlessRuntime();
        QVERIFY(runtime->init());
        runtime->start();
        const auto stopGuard = qScopeGuard([&runtime]() {
            runtime->stop();
        });
        runtime->settings()->setSnappingEnabled(true);
        QVERIFY(resetRules(*runtime));
        runtime->windowTracker()->seedScreenDesktop(kScreenA, 1);
        PhosphorZones::Layout* layout = installTwoZoneLayout(*runtime, kScreenA);
        QCOMPARE(layout->zoneCount(), 2);
        // snapToEmptyZone fills a zone only on a layout that auto-assigns.
        layout->setAutoAssign(true);
        const QString zone1 = layout->zones().at(0)->id().toString();
        const QString zone2 = layout->zones().at(1)->id().toString();
        pushWindow(*runtime, QStringLiteral("bare-a"), QStringLiteral("org.example.alpha"), QStringLiteral("Alpha"),
                   QRect(100, 100, 800, 600));
        pushWindow(*runtime, QStringLiteral("bare-b"), QStringLiteral("org.example.beta"), QStringLiteral("Beta"),
                   QRect(200, 200, 800, 600));
        const QString a = QStringLiteral("org.example.alpha|bare-a");
        const QString b = QStringLiteral("org.example.beta|bare-b");
        PhosphorEngineRuntime::SnapService* snap = runtime->snapService();
        PhosphorSnapEngine::SnapEngine* engine = runtime->windowTracker()->snapEngine();
        PhosphorPlacement::WindowTrackingService* const service = runtime->windowTracker()->service();
        // The placement store keys a record by the canonical id: a bare id
        // finds no record there, unlike the snap engine, which resolves it.
        const QString snapId = PhosphorEngine::WindowPlacement::snapEngineId();
        const auto snapDesktopZones = [service, &snapId](const QString& windowId) {
            const std::optional<PhosphorEngine::WindowPlacement> record =
                std::as_const(*service).placementStore().peekExact(windowId);
            return record ? record->slotFor(snapId).zonesByDesktop : QHash<int, QStringList>();
        };

        const QString betaClass = QStringLiteral("org.example.beta");
        QVERIFY(!engine->globalState()->userSnappedClasses().contains(betaClass));
        snap->recordSnapIntent(QStringLiteral("bare-b"), true);
        QVERIFY(engine->globalState()->userSnappedClasses().contains(betaClass));

        snap->windowSnapped(QStringLiteral("bare-a"), zone1, kScreenA);
        QCOMPARE(engine->zoneForWindow(a), zone1);
        snap->windowSnappedMultiZone(QStringLiteral("bare-b"), {zone2}, kScreenA);
        QCOMPARE(engine->zoneForWindow(b), zone2);
        snap->windowUnsnapped(QStringLiteral("bare-a"));
        QVERIFY(engine->zoneForWindow(a).isEmpty());
        const QRect freeFrame(150, 150, 700, 500);
        service->recordFreeGeometry(a, kScreenA, freeFrame, true);
        QCOMPARE(service->validatedUnmanagedGeometry(a, kScreenA), std::optional<QRect>(freeFrame));

        int x = 0;
        int y = 0;
        int w = 0;
        int h = 0;
        bool shouldSnap = false;
        snap->snapToEmptyZone(QStringLiteral("bare-a"), kScreenA, false, x, y, w, h, shouldSnap);
        QVERIFY(shouldSnap);
        QCOMPARE(engine->zoneForWindow(a), zone1);

        // The batch confirmation: an unsnap entry, then a snap entry. The
        // unsnap entry also drops the free frame of the window.
        QVERIFY(service->validatedUnmanagedGeometry(a, kScreenA).has_value());
        snap->windowsSnappedBatch({{QStringLiteral("bare-a"), QString(), kScreenA, true}});
        QVERIFY(engine->zoneForWindow(a).isEmpty());
        QVERIFY(!service->validatedUnmanagedGeometry(a, kScreenA).has_value());
        snap->windowsSnappedBatch({{QStringLiteral("bare-a"), zone1, kScreenA, false}});
        QCOMPARE(engine->zoneForWindow(a), zone1);

        // The convenience verbs: a swap, then a move by zone id, by number
        // and by zone id on the window's own screen.
        snap->swapWindowsById(QStringLiteral("bare-a"), QStringLiteral("bare-b"));
        QCOMPARE(engine->zoneForWindow(a), zone2);
        QCOMPARE(engine->zoneForWindow(b), zone1);
        snap->moveWindowToZoneOnScreen(QStringLiteral("bare-a"), zone1, kScreenA);
        QCOMPARE(engine->zoneForWindow(a), zone1);
        snap->moveWindowToZoneNumberOnScreen(QStringLiteral("bare-b"), 2, kScreenA);
        QCOMPARE(engine->zoneForWindow(b), zone2);
        snap->moveWindowToZone(QStringLiteral("bare-a"), zone2);
        QCOMPARE(engine->zoneForWindow(a), zone2);
        snap->moveWindowToZone(QStringLiteral("bare-a"), zone1);
        QCOMPARE(engine->zoneForWindow(a), zone1);

        // The float toggle floats the window back to the free frame that it
        // left its zone from. With a bare id, the free frame lookup missed,
        // and the window stayed at its zone rect. The batch unsnap above
        // dropped the free frame, so the window gets one again first.
        snap->windowUnsnapped(QStringLiteral("bare-a"));
        service->recordFreeGeometry(a, kScreenA, freeFrame, true);
        snap->windowSnapped(QStringLiteral("bare-a"), zone1, kScreenA);
        QCOMPARE(engine->zoneForWindow(a), zone1);
        {
            QSignalSpy applies(runtime->windowTracker(), &PhosphorEngineRuntime::WindowTracker::applyGeometryRequested);
            snap->toggleFloatForWindow(QStringLiteral("bare-a"), kScreenA);
            QVERIFY(engine->isFloating(a));
            QCOMPARE(applies.count(), 1);
            QCOMPARE(applies.first().at(0).toString(), a);
            QCOMPARE(QRect(applies.first().at(1).toInt(), applies.first().at(2).toInt(), applies.first().at(3).toInt(),
                           applies.first().at(4).toInt()),
                     freeFrame);
        }
        snap->toggleFloatForWindow(QStringLiteral("bare-a"), kScreenA);
        QVERIFY(!engine->isFloating(a));

        // The open-time verbs: the last zone of the class of the window, a
        // desktop re-apply and a placement rule. The last zone and the rule
        // run on an unsnapped window. The re-apply runs on the window in its
        // zone, because it answers the zone that the window holds. The last
        // zone is the zone of the snapped window that the user focused last
        // (b in zone 2), and it serves only a class that the user snapped.
        runtime->settings()->setMoveNewWindowsToLastZone(true);
        snap->recordSnapIntent(QStringLiteral("bare-a"), true);
        runtime->windowTracker()->windowActivated(b, kScreenA);
        snap->windowUnsnapped(QStringLiteral("bare-a"));
        QVERIFY(engine->zoneForWindow(a).isEmpty());
        snap->snapToLastZone(QStringLiteral("bare-a"), kScreenA, false, x, y, w, h, shouldSnap);
        QVERIFY(shouldSnap);
        QCOMPARE(engine->zoneForWindow(a), zone2);
        runtime->settings()->setMoveNewWindowsToLastZone(false);
        // A desktop re-apply answers the zone that the window holds, which
        // only the canonical id finds.
        shouldSnap = false;
        snap->resolveWindowRestore(QStringLiteral("bare-a"), kScreenA, false,
                                   static_cast<int>(PhosphorEngine::RestoreReason::DesktopReapply), x, y, w, h,
                                   shouldSnap);
        QVERIFY(shouldSnap);
        QCOMPARE(QRect(x, y, w, h), runtime->windowTracker()->service()->zoneGeometry(zone2, kScreenA));
        snap->windowUnsnapped(QStringLiteral("bare-a"));

        PhosphorRules::Rule placeRule =
            makeExcludeRule(QStringLiteral("org.example.alpha"), PhosphorEngineRules::ActionType::SnapToZone);
        placeRule.name = QStringLiteral("Place org.example.alpha");
        placeRule.actions.first().params.insert(QString(PhosphorEngineRules::ActionParam::Zones), QJsonArray{2});
        QVERIFY(installRules(*runtime, {placeRule}));
        shouldSnap = false;
        snap->snapToAppRule(QStringLiteral("bare-a"), kScreenA, false, x, y, w, h, shouldSnap);
        QVERIFY(shouldSnap);
        QCOMPARE(engine->zoneForWindow(a), zone2);
        QVERIFY(resetRules(*runtime));
        snap->windowSnapped(QStringLiteral("bare-a"), zone1, kScreenA);
        QCOMPARE(engine->zoneForWindow(a), zone1);

        // The float unsnap also forgets the zone of the window on its desktop.
        // That zone is on the record of a window that is on several desktops.
        std::optional<PhosphorEngine::WindowPlacement> recordB = service->placementStore().peekExact(b);
        QVERIFY(recordB.has_value());
        recordB->engines[snapId].zonesByDesktop.insert(1, {zone2});
        recordB->engines[snapId].zonesByDesktop.insert(2, {zone1});
        service->placementStore().record(*recordB);
        QVERIFY(snapDesktopZones(b).contains(1));
        snap->windowUnsnappedForFloat(QStringLiteral("bare-b"));
        QVERIFY(engine->zoneForWindow(b).isEmpty());
        QVERIFY(!snapDesktopZones(b).contains(1));
        QVERIFY(snapDesktopZones(b).contains(2));
        runtime->snapService()->setWindowFloat(QStringLiteral("bare-b"), true);
        QVERIFY(engine->isFloating(b));
        const PhosphorProtocol::UnfloatRestoreResult unfloat =
            snap->calculateUnfloatRestore(QStringLiteral("bare-b"), kScreenA);
        QVERIFY(unfloat.found);
        QCOMPARE(unfloat.zoneIds, QStringList{zone2});

        snap->windowUnsnapped(QStringLiteral("bare-a"));
        const PhosphorProtocol::SnapAllResultList all =
            snap->calculateSnapAllWindows({QStringLiteral("bare-a")}, kScreenA);
        QCOMPARE(all.size(), 1);
        QCOMPARE(all.first().windowId, a);
        // A window named twice, by its bare id and by its canonical id, gets
        // one zone.
        const PhosphorProtocol::SnapAllResultList named2 =
            snap->calculateSnapAllWindows({QStringLiteral("bare-a"), a}, kScreenA);
        QCOMPARE(named2.size(), 1);
        QCOMPARE(named2.first().windowId, a);

        // The self-resize report gives the free frame of the window in its
        // zone the size that its client gave itself.
        service->recordFreeGeometry(a, kScreenA, freeFrame, true);
        snap->windowSnapped(QStringLiteral("bare-a"), zone1, kScreenA);
        QCOMPARE(engine->zoneForWindow(a), zone1);
        snap->windowResizedItselfInZone(QStringLiteral("bare-a"), 760, 540);
        QCOMPARE(service->validatedUnmanagedGeometry(a, kScreenA),
                 std::optional<QRect>(QRect(freeFrame.topLeft(), QSize(760, 540))));
        // The report has no reply, so a float can come first. A floating
        // window is not on its zone rect, and its report changes nothing.
        snap->setWindowFloat(QStringLiteral("bare-a"), true);
        QVERIFY(engine->isFloating(a));
        snap->windowResizedItselfInZone(QStringLiteral("bare-a"), 700, 500);
        QCOMPARE(service->validatedUnmanagedGeometry(a, kScreenA),
                 std::optional<QRect>(QRect(freeFrame.topLeft(), QSize(760, 540))));
        snap->setWindowFloat(QStringLiteral("bare-a"), false);
        QCOMPARE(engine->zoneForWindow(a), zone1);

        // The two resnap verbs. Each commits a batch that the compositor
        // applies by window id, so the batch must carry the canonical ids. A
        // bare id in the batch moved no window, and the placement store
        // recorded a second entry under the bare id.
        QSignalSpy batchSpy(runtime->windowTracker(), &PhosphorEngineRuntime::WindowTracker::applyGeometriesBatch);
        const auto batchIds = [&batchSpy]() {
            QStringList ids;
            for (const QList<QVariant>& call : std::as_const(batchSpy)) {
                const auto entries = call.at(0).value<PhosphorProtocol::WindowGeometryList>();
                for (const auto& entry : entries) {
                    ids.append(entry.windowId);
                }
            }
            return ids;
        };
        snap->setWindowFloat(QStringLiteral("bare-b"), false);
        snap->windowUnsnapped(QStringLiteral("bare-b"));
        // a keeps its recorded zone, and b, with no zone on record, takes
        // the free one.
        snap->resnapFromAutotileOrder({QStringLiteral("bare-b"), QStringLiteral("bare-a")}, kScreenA);
        QVERIFY(!service->placementStore().peekExact(QStringLiteral("bare-b")).has_value());
        QCOMPARE(engine->zoneForWindow(a), zone1);
        QCOMPARE(engine->zoneForWindow(b), zone2);
        QVERIFY(!batchIds().isEmpty());
        for (const QString& id : batchIds()) {
            QVERIFY2(id == a || id == b, qPrintable(id));
        }
        batchSpy.clear();
        PhosphorEngine::ZoneAssignmentEntry moveA;
        moveA.windowId = QStringLiteral("bare-a");
        moveA.targetZoneId = zone2;
        moveA.targetScreenId = kScreenA;
        PhosphorEngine::ZoneAssignmentEntry moveB = moveA;
        moveB.windowId = QStringLiteral("bare-b");
        moveB.targetZoneId = zone1;
        snap->handleBatchedResnap(PhosphorEngine::GeometryUtils::serializeZoneAssignments({moveA, moveB}));
        QVERIFY(!service->placementStore().peekExact(QStringLiteral("bare-a")).has_value());
        QCOMPARE(engine->zoneForWindow(a), zone2);
        QCOMPARE(engine->zoneForWindow(b), zone1);
        QVERIFY(!batchIds().isEmpty());
        for (const QString& id : batchIds()) {
            QVERIFY2(id == a || id == b, qPrintable(id));
        }

        // A caller that names one window twice, by its bare id and by its
        // canonical id, gives it one entry, at the place of its first name.
        // With no zone on record, the order of the windows gives the zones:
        // the first name of a comes before b, so a takes zone 1. The last
        // name would put a after b.
        snap->windowUnsnapped(QStringLiteral("bare-a"));
        snap->windowUnsnapped(QStringLiteral("bare-b"));
        batchSpy.clear();
        snap->resnapFromAutotileOrder({QStringLiteral("bare-a"), QStringLiteral("bare-b"), a}, kScreenA);
        QCOMPARE(batchIds().count(a), 1);
        QCOMPARE(batchIds().count(b), 1);
        QCOMPARE(engine->zoneForWindow(a), zone1);
        QCOMPARE(engine->zoneForWindow(b), zone2);
        batchSpy.clear();
        PhosphorEngine::ZoneAssignmentEntry againA = moveA;
        againA.targetZoneId = zone1;
        PhosphorEngine::ZoneAssignmentEntry canonicalA = moveA;
        canonicalA.windowId = a;
        canonicalA.targetZoneId = zone2;
        PhosphorEngine::ZoneAssignmentEntry againB = moveB;
        againB.targetZoneId = zone2;
        snap->handleBatchedResnap(
            PhosphorEngine::GeometryUtils::serializeZoneAssignments({againA, canonicalA, againB}));
        QCOMPARE(batchIds().count(a), 1);
        QCOMPARE(engine->zoneForWindow(a), zone1);
        QCOMPARE(engine->zoneForWindow(b), zone2);
    }

    /// getScreenStates reports the template that each scrolling strip runs,
    /// the default one included, and a new default changes the states. The
    /// settings app marks the template in use from this key.
    void screenStatesReportTheRunningTemplate()
    {
        auto runtime = createHeadlessRuntime();
        QVERIFY(runtime->init());
        runtime->start();
        const auto stopGuard = qScopeGuard([&runtime]() {
            runtime->stop();
        });
        QVERIFY(resetRules(*runtime));
        runtime->windowTracker()->seedScreenDesktop(kScreenA, 1);
        PhosphorZones::ScrollingTemplateStore* store = runtime->layoutManager()->scrollingTemplateStore();
        QVERIFY(store);
        const auto makeTemplate = [](const QString& name) {
            PhosphorZones::ScrollingTemplate templ;
            templ.id = QUuid::createUuid();
            templ.name = name;
            templ.columns = {{0.6, 0}, {0.4, 1}};
            return templ;
        };
        const QUuid first = store->saveTemplate(makeTemplate(QStringLiteral("First")));
        const QUuid second = store->saveTemplate(makeTemplate(QStringLiteral("Second")));
        QVERIFY(!first.isNull() && !second.isNull());
        runtime->settings()->setDefaultScrollingTemplate(first.toString());
        PhosphorZones::AssignmentEntry entry;
        entry.mode = PhosphorZones::AssignmentEntry::Scrolling;
        runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 0, QString(), entry);
        QCoreApplication::processEvents();

        PhosphorEngineRuntime::LayoutService* layouts = runtime->layoutService();
        const auto stateOf = [layouts](const QString& screenId) {
            const QJsonArray states = QJsonDocument::fromJson(layouts->getScreenStates().toUtf8()).array();
            for (const QJsonValue& value : states) {
                if (value.toObject().value(QLatin1String("screenId")).toString() == screenId) {
                    return value.toObject();
                }
            }
            return QJsonObject();
        };
        QCOMPARE(stateOf(kScreenA).value(QLatin1String("scrollingTemplateId")).toString(), QString());
        QCOMPARE(stateOf(kScreenA).value(QLatin1String("activeScrollingTemplateId")).toString(), first.toString());
        // A screen that does not scroll runs no template.
        QCOMPARE(stateOf(kScreenB).value(QLatin1String("activeScrollingTemplateId")).toString(), QString());

        // Run the checks the setup queued, then change the default only.
        layouts->scheduleScreenStatesCheck();
        QTest::qWait(50);
        QSignalSpy changed(layouts, &PhosphorEngineRuntime::LayoutService::screenStatesChanged);
        runtime->settings()->setDefaultScrollingTemplate(second.toString());
        QVERIFY(changed.wait());
        QCOMPARE(stateOf(kScreenA).value(QLatin1String("activeScrollingTemplateId")).toString(), second.toString());
    }

    /// Placement is off and the desktop gets another layout, so no window moves. A later change of any layout keeps the
    /// zone. The window goes to the zone with the same number when placement comes on, or when the desktop shows then.
    void zoneWaitsWhilePlacementIsOff_data()
    {
        QTest::addColumn<QString>("what");
        QTest::addColumn<bool>("isOffFirst");
        // When another desktop shows.
        QTest::addColumn<QString>("away");
        for (const char* const what : {"desktop", "monitor", "activity", "snapping"}) {
            const QString name = QString::fromLatin1(what);
            QTest::addRow("%s, off before the change", what) << name << true << QString();
            QTest::addRow("%s, off after the change", what) << name << false << QString();
            QTest::addRow("%s, on out of view", what) << name << true << QStringLiteral("on");
            QTest::addRow("%s, off and on out of view", what) << name << true << QStringLiteral("off and on");
        }
        for (const char* const what : {"monitor", "snapping"}) {
            QTest::addRow("%s, another desktop goes away", what)
                << QString::fromLatin1(what) << true << QStringLiteral("removed");
        }
        // The rule goes away, and no setting changes.
        QTest::addRow("desktop, on through the rules") << QStringLiteral("rules") << true << QString();
    }
    void zoneWaitsWhilePlacementIsOff()
    {
        using Mode = PhosphorZones::AssignmentEntry::Mode;
        QFETCH(const QString, what);
        QFETCH(const bool, isOffFirst);
        QFETCH(const QString, away);
        const QString activity = QStringLiteral("6e1b1a52-0000-4000-8000-000000000001");
        const int desktop = away == QLatin1String("removed") ? 2 : 1;
        FakeVirtualDesktopBackend* desktops = nullptr;
        auto runtime = createHeadlessRuntime(nullptr, 2, &desktops, nullptr, {activity});
        QVERIFY(runtime->init());
        runtime->start();
        const auto stopGuard = qScopeGuard([&runtime]() {
            runtime->stop();
        });
        QVERIFY(resetRules(*runtime));
        PhosphorEngineRuntime::Settings* const settings = runtime->settings();
        PhosphorEngineRuntime::WindowTracker* const tracker = runtime->windowTracker();
        PhosphorEngineRuntime::LayoutService* const layouts = runtime->layoutService();
        settings->setSnappingEnabled(true);
        // A screen that snaps would tile when snapping goes off.
        settings->setAutotileEnabled(false);
        tracker->seedScreenDesktop(kScreenA, desktop);
        tracker->seedScreenDesktop(kScreenB, desktop);
        const PhosphorZones::Layout* const before = installTwoZoneLayout(*runtime, kScreenA);
        const QString window = QStringLiteral("org.example.app|off1");
        pushWindow(*runtime, QStringLiteral("off1"), QStringLiteral("org.example.app"), QStringLiteral("Off 1"),
                   QRect(100, 100, 800, 600), desktop, WindowType::Normal, {{QString(MetaKey::IsMinimized), false}});
        const QString oldZone = before->zones().at(1)->id().toString();
        runtime->snapService()->windowSnapped(window, oldZone, kScreenA);
        QCOMPARE(tracker->getZoneForWindow(window), oldZone);
        const PhosphorZones::Layout* const beforeOfOther = installTwoZoneLayout(*runtime, kScreenB);
        const QString other = QStringLiteral("org.example.app|other1");
        pushWindow(*runtime, QStringLiteral("other1"), QStringLiteral("org.example.app"), QStringLiteral("Other 1"),
                   QRect(2700, 100, 800, 600), desktop, WindowType::Normal, {{QString(MetaKey::IsMinimized), false}});
        const QString zoneOfOther = beforeOfOther->zones().at(1)->id().toString();
        runtime->snapService()->windowSnapped(other, zoneOfOther, kScreenB);

        const auto setOff = [&](bool isOff) {
            const auto listOf = [isOff](const QString& entry) {
                return isOff ? QStringList{entry} : QStringList{};
            };
            if (what == QLatin1String("rules") && !isOff) {
                PhosphorRules::RuleStore file(PhosphorEngineRuntime::ConfigDefaults::rulesFilePath());
                file.load();
                const QList<PhosphorRules::Rule> rules = file.ruleSet().rules();
                const auto off = std::ranges::find_if(rules, [](const PhosphorRules::Rule& rule) {
                    return PhosphorEngineRules::ContextRuleBridge::disableRuleMode(rule).has_value();
                });
                return off != rules.cend() && runtime->ruleService()->removeRule(off->id.toString());
            }
            if (what == QLatin1String("desktop") || what == QLatin1String("rules")) {
                settings->setDisabledDesktops(Mode::Snapping, listOf(kScreenA + QStringLiteral("/1")));
                return true;
            }
            if (what == QLatin1String("monitor")) {
                settings->setDisabledMonitors(Mode::Snapping, listOf(kScreenA));
                return true;
            }
            if (what == QLatin1String("activity")) {
                settings->setDisabledActivities(Mode::Snapping, listOf(kScreenA + QLatin1Char('/') + activity));
                return true;
            }
            settings->setSnappingEnabled(!isOff);
            return true;
        };
        if (away == QLatin1String("off and on")) {
            tracker->screenDesktopChanged(kScreenA, 2);
            QCoreApplication::processEvents();
        }
        if (isOffFirst) {
            QVERIFY(setOff(true));
        }
        // The assignment changes, and no window moves yet.
        const PhosphorZones::Layout* const after = installTwoZoneLayout(*runtime, kScreenA);
        const QString newZone = after->zones().at(1)->id().toString();
        if (!isOffFirst) {
            QVERIFY(setOff(true));
        }
        const auto changeTheLayouts = [layouts] {
            const bool isMade =
                !layouts->createLayout(QStringLiteral("Unrelated"), QStringLiteral("columns")).isEmpty();
            QCoreApplication::processEvents();
            return isMade;
        };
        QVERIFY(changeTheLayouts());
        QCOMPARE(tracker->getZoneForWindow(window), oldZone);
        layouts->applyAssignmentChangesFor({kScreenA});
        QCOMPARE(tracker->getZoneForWindow(window), oldZone);

        if (away == QLatin1String("on")) {
            tracker->screenDesktopChanged(kScreenA, 2);
            QCoreApplication::processEvents();
        }
        // The other monitor is on all the time, unless snapping goes off for all. No layout change moved its window
        // yet.
        const bool isOtherOn = what != QLatin1String("snapping");
        if (isOtherOn) {
            installTwoZoneLayout(*runtime, kScreenB);
            QCOMPARE(tracker->getZoneForWindow(other), zoneOfOther);
            // The files of the layouts are read again some time after a write. This ends no zone.
            runtime->layoutManager()->loadLayouts();
            QCOMPARE(tracker->getZoneForWindow(other), zoneOfOther);
        }
        if (away == QLatin1String("removed")) {
            const QSignalSpy renumbered(runtime->virtualDesktopManager(),
                                        &PhosphorWorkspaces::VirtualDesktopManager::desktopsRenumbered);
            desktops->removeDesktopNow(QStringLiteral("desktop-1"));
            QTRY_COMPARE(renumbered.count(), 1);
            QCoreApplication::processEvents();
        }
        const QString lastUsed = tracker->service()->lastUsedZoneId();
        const QSignalSpy moves(tracker, &PhosphorEngineRuntime::WindowTracker::applyGeometriesBatch);
        QVERIFY(setOff(false));
        QCoreApplication::processEvents();
        if (away.startsWith(QLatin1String("o"))) {
            tracker->screenDesktopChanged(kScreenA, 1);
            QCoreApplication::processEvents();
        }
        QCOMPARE(tracker->getZoneForWindow(window), newZone);
        if (isOtherOn) {
            QCOMPARE(tracker->getZoneForWindow(other), zoneOfOther);
        }
        // The user did not snap the window now.
        QCOMPARE(tracker->service()->lastUsedZoneId(), lastUsed);
        QCOMPARE(moves.count(), 1);
        QCOMPARE(moves.at(0).at(1).toString(), QStringLiteral("restate"));
        QVERIFY(changeTheLayouts());
        QCOMPARE(tracker->getZoneForWindow(window), newZone);
    }

    /// A desktop gets another layout, and the windows move a moment later. A change of any layout in between keeps the
    /// zone, so the window goes to the zone with the same number.
    void zoneWaitsForTheMoveToAnotherLayout_data()
    {
        QTest::addColumn<bool>("isRuleEdit"); ///< In rules.json, or in a batch of a client
        QTest::addColumn<QString>("change");
        for (const bool isRuleEdit : {false, true}) {
            for (const char* const change :
                 {"new layout", "edited layout", "files read again", "files read again after a silent switch"}) {
                QTest::addRow("%s, %s", isRuleEdit ? "rules.json" : "batch", change)
                    << isRuleEdit << QString::fromLatin1(change);
            }
        }
    }
    void zoneWaitsForTheMoveToAnotherLayout()
    {
        QFETCH(const bool, isRuleEdit);
        QFETCH(const QString, change);
        auto runtime = createHeadlessRuntime();
        QVERIFY(runtime->init());
        runtime->start();
        const auto stopGuard = qScopeGuard([&runtime]() {
            runtime->stop();
        });
        QVERIFY(resetRules(*runtime));
        runtime->settings()->setSnappingEnabled(true);
        auto* const tracker = runtime->windowTracker();
        auto* const layouts = runtime->layoutService();
        auto* const registry = runtime->layoutManager();
        auto* const unrelated = installTwoZoneLayout(*runtime, kScreenA);
        const QString oldZone = installTwoZoneLayout(*runtime, kScreenB)->zones().at(1)->id().toString();
        auto* const next = installTwoZoneLayout(*runtime, kScreenA);
        const QString nextLayout = next->id().toString();
        const QString newZone = next->zones().at(1)->id().toString();
        const QString window = QStringLiteral("org.example.app|next1");
        pushWindow(*runtime, QStringLiteral("next1"), QStringLiteral("org.example.app"), QStringLiteral("Next 1"),
                   QRect(2700, 100, 800, 600), 1, WindowType::Normal, {{QString(MetaKey::IsMinimized), false}});
        runtime->snapService()->windowSnapped(window, oldZone, kScreenB);
        QCOMPARE(tracker->getZoneForWindow(window), oldZone);

        const auto changeTheLayouts = [&] {
            if (change == QLatin1String("edited layout")) {
                auto* const zone = new PhosphorZones::Zone(unrelated);
                zone->setZoneNumber(3);
                zone->setRelativeGeometry(QRectF(0.25, 0.25, 0.5, 0.5));
                unrelated->addZone(zone);
                return true;
            }
            if (change.startsWith(QLatin1String("files"))) {
                if (change.endsWith(QLatin1String("switch"))) {
                    // The runtime does this when it follows the assignment of a context.
                    const QSignalBlocker blocker(registry);
                    registry->setActiveLayout(registry->activeLayout() == unrelated ? next : unrelated);
                }
                registry->loadLayouts();
                return true;
            }
            return !layouts->createLayout(QStringLiteral("Unrelated"), QStringLiteral("columns")).isEmpty();
        };
        bool isChanged = false;
        QString zoneBetween;
        const auto changeInBetween = [&] {
            isChanged = changeTheLayouts();
            zoneBetween = tracker->getZoneForWindow(window);
        };
        if (isRuleEdit) {
            // The runtime learns of the edit first, and it moves the windows in the next turn of the event loop.
            const auto edited = connect(
                registry, &PhosphorZones::LayoutRegistry::outsideRuleEdit, this,
                [&] {
                    QTimer::singleShot(0, this, changeInBetween);
                },
                Qt::SingleShotConnection);
            const auto editGuard = qScopeGuard([&edited] {
                disconnect(edited);
            });
            QFile file(PhosphorEngineRuntime::ConfigDefaults::rulesFilePath());
            QVERIFY(file.open(QIODevice::ReadOnly));
            QByteArray rules = file.readAll();
            file.close();
            const QByteArray oldLayout = registry->layoutForScreen(kScreenB, 1, QString())->id().toString().toUtf8();
            QVERIFY(rules.contains(oldLayout));
            rules.replace(oldLayout, nextLayout.toUtf8());
            QSaveFile edit(file.fileName());
            QVERIFY(edit.open(QIODevice::WriteOnly));
            QCOMPARE(edit.write(rules), rules.size());
            QVERIFY(edit.commit());
            QTRY_VERIFY(isChanged);
        } else {
            layouts->setSaveBatchMode(true);
            layouts->setAssignmentEntry(kScreenB, 0, QString(), 0, nextLayout, QString());
            changeInBetween();
            QVERIFY(isChanged);
            layouts->applyAssignmentChanges();
        }
        QCOMPARE(zoneBetween, oldZone);
        QTRY_COMPARE(tracker->getZoneForWindow(window), newZone);
    }

    /// The file of the layout of a desktop is away for a time, so the desktop runs the default layout. When the file is
    /// back, the windows go to the zones of the layout that the desktop shows then.
    void windowsFollowALayoutWhoseFileComesBack_data()
    {
        QTest::addColumn<bool>("hasFewerZones"); ///< No zone for the window, and it has no free position
        QTest::newRow("as many zones") << false;
        QTest::newRow("fewer zones") << true;
    }
    void windowsFollowALayoutWhoseFileComesBack()
    {
        QFETCH(const bool, hasFewerZones);
        auto runtime = createHeadlessRuntime();
        QVERIFY(runtime->init());
        runtime->start();
        const auto stopGuard = qScopeGuard([&runtime]() {
            runtime->stop();
        });
        QVERIFY(resetRules(*runtime));
        runtime->settings()->setSnappingEnabled(true);
        auto* const tracker = runtime->windowTracker();
        auto* const registry = runtime->layoutManager();
        const PhosphorZones::Layout* const fallback = installTwoZoneLayout(*runtime, kScreenA);
        const QString fallbackId = fallback->id().toString();
        const QString fallbackZone = fallback->zones().at(1)->id().toString();
        runtime->settings()->setDefaultLayoutId(fallbackId);
        PhosphorZones::Layout* const own = installTwoZoneLayout(*runtime, kScreenB);
        const QString ownId = own->id().toString();
        const QString ownZone = hasFewerZones ? QString() : own->zones().at(1)->id().toString();
        if (hasFewerZones) {
            own->removeZone(own->zones().at(1));
        }
        const QString path = own->sourcePath();
        const auto shownLayout = [registry] {
            const PhosphorZones::Layout* const layout = registry->resolveLayoutForScreen(kScreenB);
            return layout ? layout->id().toString() : QString();
        };
        QCOMPARE(shownLayout(), ownId);

        QVERIFY(QFile::rename(path, path + QStringLiteral(".away")));
        registry->loadLayouts();
        QCOMPARE(shownLayout(), fallbackId);
        const QString window = QStringLiteral("org.example.app|file1");
        pushWindow(*runtime, QStringLiteral("file1"), QStringLiteral("org.example.app"), QStringLiteral("File 1"),
                   QRect(2700, 100, 800, 600), 1, WindowType::Normal, {{QString(MetaKey::IsMinimized), false}});
        runtime->snapService()->windowSnapped(window, fallbackZone, kScreenB);
        QCOMPARE(tracker->getZoneForWindow(window), fallbackZone);

        QVERIFY(QFile::rename(path + QStringLiteral(".away"), path));
        registry->loadLayouts();
        QCOMPARE(shownLayout(), ownId);
        QTRY_COMPARE(tracker->getZoneForWindow(window), ownZone);
    }

    /// A client gives a split monitor another layout. The windows are on its parts, and they go to the new zones.
    void windowsOfASplitMonitorFollowItsLayout()
    {
        auto runtime = createHeadlessRuntime();
        QVERIFY(runtime->init());
        runtime->start();
        const auto stopGuard = qScopeGuard([&runtime]() {
            runtime->stop();
        });
        QVERIFY(resetRules(*runtime));
        auto* const settings = runtime->settings();
        settings->setSnappingEnabled(true);
        const PhosphorScreens::VirtualScreenConfig split = twoPartsOfScreenA();
        settings->setVirtualScreenConfig(kScreenA, split);
        const auto clearSplit = qScopeGuard([settings] {
            settings->setVirtualScreenConfigs({});
            settings->save();
        });
        QCoreApplication::processEvents();
        QVERIFY(runtime->screenManager()->hasVirtualScreens(kScreenA));
        const PhosphorZones::Layout* const next = installTwoZoneLayout(*runtime, kScreenA);
        const QString nextLayout = next->id().toString();
        const QString newZone = next->zones().at(1)->id().toString();
        const QString oldZone = installTwoZoneLayout(*runtime, kScreenA)->zones().at(1)->id().toString();
        const QString window = QStringLiteral("org.example.app|part1");
        pushWindow(*runtime, QStringLiteral("part1"), QStringLiteral("org.example.app"), QStringLiteral("Part 1"),
                   QRect(100, 100, 400, 300), 1, WindowType::Normal, {{QString(MetaKey::IsMinimized), false}});
        runtime->snapService()->windowSnapped(window, oldZone, split.screens.at(0).id);
        QCOMPARE(runtime->windowTracker()->getZoneForWindow(window), oldZone);
        runtime->layoutService()->setAssignmentEntry(kScreenA, 0, QString(), 0, nextLayout, QString());
        QTRY_COMPARE(runtime->windowTracker()->getZoneForWindow(window), newZone);
    }

    void snapAssistCandidatesFromEngine()
    {
        auto runtime = createHeadlessRuntime();
        QVERIFY(runtime->init());
        runtime->start();
        const auto stopGuard = qScopeGuard([&runtime]() {
            runtime->stop();
        });

        runtime->settings()->setSnappingEnabled(true);
        QVERIFY(resetRules(*runtime));
        runtime->windowTracker()->seedScreenDesktop(kScreenA, 1);
        runtime->windowTracker()->seedScreenDesktop(kScreenB, 1);
        PhosphorZones::Layout* layout = installTwoZoneLayout(*runtime, kScreenA);
        QVERIFY(layout && layout->zoneCount() == 2);

        QVERIFY(installRules(*runtime,
                             {
                                 makeExcludeRule(QStringLiteral("org.example.excluded"),
                                                 PhosphorEngineRules::ActionType::ExcludePlacement),
                             }));

        // One snapped window + one unsnapped sibling of the same app + one unsnapped other app
        // + excluded / minimized / dialog / other-monitor windows.
        pushWindow(*runtime, QStringLiteral("t1"), QStringLiteral("org.example.term"), QStringLiteral("Term 1"),
                   QRect(100, 100, 800, 600));
        pushWindow(*runtime, QStringLiteral("t2"), QStringLiteral("org.example.term"), QStringLiteral("Term 2"),
                   QRect(150, 150, 800, 600));
        pushWindow(*runtime, QStringLiteral("ed1"), QStringLiteral("org.example.editor"), QStringLiteral("Editor"),
                   QRect(200, 200, 800, 600));
        pushWindow(*runtime, QStringLiteral("ex1"), QStringLiteral("org.example.excluded"), QStringLiteral("Excluded"),
                   QRect(250, 250, 800, 600));
        pushWindow(*runtime, QStringLiteral("m1"), QStringLiteral("org.example.min"), QStringLiteral("Minimized"),
                   QRect(300, 300, 800, 600), 1, WindowType::Normal, {{QString(MetaKey::IsMinimized), true}});
        pushWindow(*runtime, QStringLiteral("d1"), QStringLiteral("org.example.dialog"), QStringLiteral("Dialog"),
                   QRect(350, 350, 800, 600), 1, WindowType::Dialog);
        pushWindow(*runtime, QStringLiteral("b1"), QStringLiteral("org.example.other"), QStringLiteral("OtherScreen"),
                   QRect(2700, 100, 800, 600));

        const QString anchorId = QStringLiteral("org.example.term|t1");
        const QString zone1Id = layout->zones().first()->id().toString();

        // Anchor gate refuses when requireSnappedWindowId is not snapped yet.
        QVERIFY(runtime->windowTracker()->getSnapAssistCandidates(kScreenA, anchorId, anchorId).isEmpty());

        // Snap t1 into zone 1.
        runtime->snapService()->windowSnapped(anchorId, zone1Id, kScreenA);

        const auto candidates = runtime->windowTracker()->getSnapAssistCandidates(kScreenA, anchorId, anchorId);
        QCOMPARE(candidates.size(), 2);

        QHash<QString, PhosphorProtocol::SnapAssistCandidate> byId;
        for (const auto& c : candidates) {
            byId.insert(c.windowId, c);
        }
        QVERIFY(byId.contains(QStringLiteral("org.example.editor|ed1")));
        QVERIFY(byId.contains(QStringLiteral("org.example.term|t2")));
        QCOMPARE(byId.value(QStringLiteral("org.example.editor|ed1")).caption, QStringLiteral("Editor"));
        QCOMPARE(byId.value(QStringLiteral("org.example.editor|ed1")).icon, QStringLiteral("editor"));
        QCOMPARE(byId.value(QStringLiteral("org.example.term|t2")).caption, QStringLiteral("Term 2"));

        // Exclude parameter removes an explicit candidate.
        const auto filtered = runtime->windowTracker()->getSnapAssistCandidates(
            kScreenA, QStringLiteral("org.example.editor|ed1"), anchorId);
        QCOMPARE(filtered.size(), 1);
        QCOMPARE(filtered.first().windowId, QStringLiteral("org.example.term|t2"));
    }

    void transportExposesNewPolicyMethods()
    {
        auto runtime = createHeadlessRuntime();
        QVERIFY(runtime->init());
        runtime->start();
        const auto stopGuard = qScopeGuard([&runtime]() {
            runtime->stop();
        });

        QVERIFY(resetRules(*runtime));
        runtime->windowTracker()->seedScreenDesktop(kScreenA, 1);
        installTwoZoneLayout(*runtime, kScreenA);
        QVERIFY(installRules(*runtime,
                             {
                                 makeExcludeRule(QStringLiteral("org.example.excluded"),
                                                 PhosphorEngineRules::ActionType::ExcludePlacement),
                             }));
        pushWindow(*runtime, QStringLiteral("ok1"), QStringLiteral("org.example.ok"), QStringLiteral("Ok"),
                   QRect(100, 100, 800, 600));
        pushWindow(*runtime, QStringLiteral("ex1"), QStringLiteral("org.example.excluded"), QStringLiteral("Excluded"),
                   QRect(100, 100, 800, 600));

        EnginePlacementTransport transport(runtime.get());

        bool excludedOk = false;
        bool eligibleOk = false;
        bool candidatesOk = false;
        bool excludedResult = false;
        bool eligibleResult = false;
        PhosphorProtocol::SnapAssistCandidateList candidatesResult;
        int replies = 0;

        transport.callAsync(this, Interface::WindowTracking, QStringLiteral("isWindowExcluded"),
                            {QStringLiteral("org.example.excluded|ex1"), kScreenA}, [&](const TransportReply& reply) {
                                excludedOk = reply.ok;
                                if (reply.ok) {
                                    excludedResult = reply.argAt<bool>(0);
                                }
                                ++replies;
                            });
        transport.callAsync(this, Interface::WindowTracking, QStringLiteral("isWindowEligibleForTiling"),
                            {QStringLiteral("org.example.ok|ok1"), kScreenA}, [&](const TransportReply& reply) {
                                eligibleOk = reply.ok;
                                if (reply.ok) {
                                    eligibleResult = reply.argAt<bool>(0);
                                }
                                ++replies;
                            });
        transport.callAsync(this, Interface::WindowTracking, QStringLiteral("getSnapAssistCandidates"),
                            {kScreenA, QString(), QString()}, [&](const TransportReply& reply) {
                                candidatesOk = reply.ok;
                                if (reply.ok) {
                                    candidatesResult = reply.argAt<PhosphorProtocol::SnapAssistCandidateList>(0);
                                }
                                ++replies;
                            });

        QTRY_COMPARE(replies, 3);
        QVERIFY(excludedOk);
        QVERIFY(eligibleOk);
        QVERIFY(candidatesOk);
        QVERIFY(excludedResult);
        QVERIFY(eligibleResult);
        QCOMPARE(candidatesResult.size(), 1);
        QCOMPARE(candidatesResult.first().windowId, QStringLiteral("org.example.ok|ok1"));
    }

    void screenCrossingRouting()
    {
        FakePhysicalScreenSource* screenSource = nullptr;
        auto runtime = createHeadlessRuntime(&screenSource);
        QVERIFY(screenSource != nullptr);
        QVERIFY(runtime->init());
        runtime->start();
        const auto stopGuard = qScopeGuard([&runtime]() {
            runtime->stop();
        });

        runtime->settings()->setSnappingEnabled(true);
        QVERIFY(resetRules(*runtime));
        runtime->windowTracker()->seedScreenDesktop(kScreenA, 1);
        runtime->windowTracker()->seedScreenDesktop(kScreenB, 1);
        PhosphorZones::Layout* layoutA = installTwoZoneLayout(*runtime, kScreenA);
        installTwoZoneLayout(*runtime, kScreenB);
        QVERIFY(layoutA && layoutA->zoneCount() >= 1);

        const QString winA = QStringLiteral("org.example.app|cross1");
        pushWindow(*runtime, QStringLiteral("cross1"), QStringLiteral("org.example.app"), QStringLiteral("Cross 1"),
                   QRect(100, 100, 800, 600));
        runtime->snapService()->windowSnapped(winA, layoutA->zones().first()->id().toString(), kScreenA);
        QVERIFY(!runtime->windowTracker()->getZoneForWindow(winA).isEmpty());

        QSignalSpy stateSpy(runtime->windowTracker(), &PhosphorEngineRuntime::WindowTracker::windowStateChanged);

        // Same-screen crossing is a no-op (also verifying connector-name normalization).
        runtime->windowTracker()->reportWindowScreenCrossing(winA, QStringLiteral("DP-1"), kScreenA);
        QCOMPARE(stateSpy.count(), 0);
        QVERIFY(!runtime->windowTracker()->getZoneForWindow(winA).isEmpty());

        // Snap-to-snap crossing routes to windowScreenChanged and unsnaps the old monitor's zone.
        runtime->windowTracker()->setFrameGeometry(winA, 2700, 100, 800, 600);
        runtime->windowTracker()->reportWindowScreenCrossing(winA, QStringLiteral("DP-1"), QStringLiteral("DP-2"));
        QVERIFY(runtime->windowTracker()->getZoneForWindow(winA).isEmpty());
        QVERIFY(stateSpy.count() >= 1);
        const auto lastState = stateSpy.last().at(1).value<PhosphorProtocol::WindowStateEntry>();
        QCOMPARE(lastState.screenId, kScreenB);
        QCOMPARE(lastState.changeType, QStringLiteral("screen_changed"));

        // Snap-to-autotile crossing routes via windowCrossedScreens and drops old snap hold
        // while keeping autotile's arrival hold on screen B.
        PhosphorZones::AssignmentEntry autotileEntry;
        autotileEntry.mode = PhosphorZones::AssignmentEntry::Autotile;
        autotileEntry.tilingAlgorithm = QStringLiteral("bsp");
        runtime->layoutManager()->setAssignmentEntryDirect(kScreenB, 0, QString(), autotileEntry);
        QCoreApplication::processEvents();
        QVERIFY(runtime->tilingService()->managedScreens().contains(kScreenB));

        const QString winB = QStringLiteral("org.example.app|cross2");
        pushWindow(*runtime, QStringLiteral("cross2"), QStringLiteral("org.example.app"), QStringLiteral("Cross 2"),
                   QRect(100, 100, 800, 600));
        runtime->snapService()->windowSnapped(winB, layoutA->zones().first()->id().toString(), kScreenA);
        QVERIFY(!runtime->windowTracker()->getZoneForWindow(winB).isEmpty());
        runtime->windowTracker()->setFrameGeometry(winB, 2700, 100, 800, 600);
        runtime->tilingService()->windowOpened(winB, kScreenB, 0, 0);
        QCoreApplication::processEvents();
        QVERIFY(runtime->tilingService()->currentTilesJson(kScreenB).contains(winB));

        EnginePlacementTransport transport(runtime.get());
        bool crossingOk = false;
        int replies = 0;
        transport.callAsync(this, Interface::WindowTracking, QStringLiteral("reportWindowScreenCrossing"),
                            {winB, kScreenA, kScreenB}, [&](const TransportReply& reply) {
                                crossingOk = reply.ok;
                                ++replies;
                            });
        QTRY_COMPARE(replies, 1);
        QVERIFY(crossingOk);
        QVERIFY(runtime->windowTracker()->getZoneForWindow(winB).isEmpty());
        QVERIFY(runtime->tilingService()->currentTilesJson(kScreenB).contains(winB));

        // Distinguish windowCrossedScreens from windowScreenChanged: a floating window crossing
        // onto a tiling-managed screen must not undergo windowScreenChanged's floating handoff.
        const QString winFloat = QStringLiteral("org.example.app|crossFloat");
        pushWindow(*runtime, QStringLiteral("crossFloat"), QStringLiteral("org.example.app"),
                   QStringLiteral("Cross Float"), QRect(100, 100, 800, 600));
        runtime->windowTracker()->setWindowFloatingForScreen(winFloat, kScreenA, true);
        QVERIFY(runtime->windowTracker()->isWindowFloating(winFloat));
        stateSpy.clear();
        runtime->windowTracker()->setFrameGeometry(winFloat, 2700, 100, 800, 600);
        runtime->windowTracker()->reportWindowScreenCrossing(winFloat, kScreenA, kScreenB);
        QVERIFY(!runtime->windowTracker()->isWindowFloating(winFloat));
        QVERIFY(stateSpy.count() >= 1);
        const auto floatCrossState = stateSpy.last().at(1).value<PhosphorProtocol::WindowStateEntry>();
        QCOMPARE(floatCrossState.isFloating, false);
        QCOMPARE(floatCrossState.changeType, QStringLiteral("screen_changed"));

        // Autotile-to-snap direction (isTilingManaged(effectiveFrom)) also routes via windowCrossedScreens.
        const QString winFromTile = QStringLiteral("org.example.app|crossFromTile");
        pushWindow(*runtime, QStringLiteral("crossFromTile"), QStringLiteral("org.example.app"),
                   QStringLiteral("Cross From Tile"), QRect(2700, 100, 800, 600));
        runtime->windowTracker()->setWindowFloatingForScreen(winFromTile, kScreenB, true);
        QVERIFY(runtime->windowTracker()->isWindowFloating(winFromTile));
        runtime->windowTracker()->setFrameGeometry(winFromTile, 100, 100, 800, 600);
        runtime->windowTracker()->reportWindowScreenCrossing(winFromTile, kScreenB, kScreenA);
        QVERIFY(!runtime->windowTracker()->isWindowFloating(winFromTile));

        // Closing a window drops any held unknown-screen crossing report.
        const QString pendingScreenId = QStringLiteral("Acme:Pending:9999");
        const QString winHeld = QStringLiteral("org.example.app|crossHeld");
        pushWindow(*runtime, QStringLiteral("crossHeld"), QStringLiteral("org.example.app"),
                   QStringLiteral("Cross Held"), QRect(100, 100, 800, 600));
        runtime->snapService()->windowSnapped(winHeld, layoutA->zones().first()->id().toString(), kScreenA);
        runtime->windowTracker()->reportWindowScreenCrossing(winHeld, kScreenA, pendingScreenId);
        runtime->windowTracker()->windowClosed(winHeld, kScreenA);
        // Re-snap the same ID on kScreenA before the pending screen connects.
        // A surviving held crossing would replay and unsnap it.
        pushWindow(*runtime, QStringLiteral("crossHeld"), QStringLiteral("org.example.app"),
                   QStringLiteral("Cross Held"), QRect(100, 100, 800, 600));
        runtime->snapService()->windowSnapped(winHeld, layoutA->zones().first()->id().toString(), kScreenA);
        QVERIFY(!runtime->windowTracker()->getZoneForWindow(winHeld).isEmpty());
        stateSpy.clear();
        screenSource->addScreen(PhysicalScreen{
            .name = QStringLiteral("DP-3"),
            .identifier = pendingScreenId,
            .geometry = QRect(4480, 0, 1920, 1080),
            .qscreen = nullptr,
        });
        QCoreApplication::processEvents();
        QVERIFY(!runtime->windowTracker()->getZoneForWindow(winHeld).isEmpty());
        QCOMPARE(stateSpy.count(), 0);

        // Subdivided physical monitor: connector-to-connector same-monitor report is a no-op
        // even when a sibling virtual screen is tiling-managed.
        PhosphorScreens::VirtualScreenConfig splitCfg;
        splitCfg.physicalScreenId = kScreenA;
        splitCfg.screens = {
            PhosphorScreens::VirtualScreenDef{
                .id = QStringLiteral("%1/vs:0").arg(kScreenA),
                .physicalScreenId = kScreenA,
                .displayName = QStringLiteral("Left"),
                .region = QRectF(0.0, 0.0, 0.5, 1.0),
                .index = 0,
            },
            PhosphorScreens::VirtualScreenDef{
                .id = QStringLiteral("%1/vs:1").arg(kScreenA),
                .physicalScreenId = kScreenA,
                .displayName = QStringLiteral("Right"),
                .region = QRectF(0.5, 0.0, 0.5, 1.0),
                .index = 1,
            },
        };
        runtime->settings()->setVirtualScreenConfig(kScreenA, splitCfg);
        const auto clearSplitGuard = qScopeGuard([&runtime]() {
            runtime->settings()->setVirtualScreenConfigs({});
            runtime->settings()->save();
        });
        QCoreApplication::processEvents();
        QVERIFY(runtime->screenManager()->hasVirtualScreens(kScreenA));
        const QString vs0 = QStringLiteral("%1/vs:0").arg(kScreenA);
        const QString vs1 = QStringLiteral("%1/vs:1").arg(kScreenA);
        runtime->layoutManager()->setAssignmentEntryDirect(vs1, 0, QString(), autotileEntry);
        QCoreApplication::processEvents();
        QVERIFY(runtime->tilingService()->managedScreens().contains(vs1));
        const QString winSplit = QStringLiteral("org.example.app|crossSplit");
        pushWindow(*runtime, QStringLiteral("crossSplit"), QStringLiteral("org.example.app"),
                   QStringLiteral("Cross Split"), QRect(100, 100, 800, 600));
        runtime->windowTracker()->setWindowFloatingForScreen(winSplit, vs0, true);
        QVERIFY(runtime->windowTracker()->isWindowFloating(winSplit));
        stateSpy.clear();
        runtime->windowTracker()->reportWindowScreenCrossing(winSplit, QStringLiteral("DP-1"), QStringLiteral("DP-1"));
        QVERIFY(runtime->windowTracker()->isWindowFloating(winSplit));
        QCOMPARE(stateSpy.count(), 0);
    }

    void updatedWindowGeometriesPushedOnReapply()
    {
        auto runtime = createHeadlessRuntime();
        QVERIFY(runtime->init());
        runtime->start();
        const auto stopGuard = qScopeGuard([&runtime]() {
            runtime->stop();
        });

        runtime->settings()->setSnappingEnabled(true);
        runtime->settings()->setKeepWindowsInZonesOnResolutionChange(true);
        QVERIFY(resetRules(*runtime));
        runtime->windowTracker()->seedScreenDesktop(kScreenA, 1);
        PhosphorZones::Layout* layout = installTwoZoneLayout(*runtime, kScreenA);
        QVERIFY(layout && layout->zoneCount() >= 1);

        const QString winId = QStringLiteral("org.example.app|reapply1");
        pushWindow(*runtime, QStringLiteral("reapply1"), QStringLiteral("org.example.app"), QStringLiteral("Reapply"),
                   QRect(100, 100, 800, 600));
        runtime->snapService()->windowSnapped(winId, layout->zones().first()->id().toString(), kScreenA);

        QSignalSpy pushedSpy(runtime->windowTracker(),
                             &PhosphorEngineRuntime::WindowTracker::updatedWindowGeometriesReady);
        QSignalSpy legacySpy(runtime->windowTracker(),
                             &PhosphorEngineRuntime::WindowTracker::reapplyWindowGeometriesRequested);

        EnginePlacementTransport transport(runtime.get());
        PolicySignalReceiver sink;
        QVERIFY(transport.connectSignal(QString(Interface::WindowTracking),
                                        QStringLiteral("updatedWindowGeometriesReady"), &sink,
                                        SLOT(onUpdatedWindowGeometries(PhosphorProtocol::WindowGeometryList))));

        runtime->windowTracker()->requestReapplyWindowGeometries();
        QCOMPARE(pushedSpy.count(), 1);
        QCOMPARE(legacySpy.count(), 1);
        const auto pushed = pushedSpy.at(0).at(0).value<PhosphorProtocol::WindowGeometryList>();
        QCOMPARE(pushed.size(), 1);
        QCOMPARE(pushed.first().windowId, winId);
        QCOMPARE(pushed.first().screenId, kScreenA);
        QVERIFY(pushed.first().width > 0 && pushed.first().height > 0);
        QTRY_COMPARE(sink.updatedGeometries.size(), 1);
        QCOMPARE(sink.updatedGeometries.first().size(), 1);
        QCOMPARE(sink.updatedGeometries.first().first().windowId, winId);

        // When keepWindowsInZonesOnResolutionChange is off, requestReapplyWindowGeometries emits no geometry push.
        pushedSpy.clear();
        legacySpy.clear();
        sink.updatedGeometries.clear();
        runtime->settings()->setKeepWindowsInZonesOnResolutionChange(false);
        runtime->windowTracker()->requestReapplyWindowGeometries();
        QCoreApplication::processEvents();
        QCOMPARE(pushedSpy.count(), 0);
        QCOMPARE(legacySpy.count(), 1);
        QVERIFY(sink.updatedGeometries.isEmpty());
    }

    void untileDiffEmittedByEngine()
    {
        auto runtime = createHeadlessRuntime();
        QVERIFY(runtime->init());
        runtime->start();
        const auto stopGuard = qScopeGuard([&runtime]() {
            runtime->stop();
        });

        QVERIFY(resetRules(*runtime));
        runtime->windowTracker()->seedScreenDesktop(kScreenA, 1);
        runtime->windowTracker()->seedScreenDesktop(kScreenB, 1);

        const QString win1 = QStringLiteral("org.example.app|u1");
        const QString win2 = QStringLiteral("org.example.app|u2");
        const QString win3 = QStringLiteral("org.example.app|u3");
        const QString winDesk2 = QStringLiteral("org.example.app|u4");
        pushWindow(*runtime, QStringLiteral("u1"), QStringLiteral("org.example.app"), QStringLiteral("U1"),
                   QRect(100, 100, 800, 600), 1);
        pushWindow(*runtime, QStringLiteral("u2"), QStringLiteral("org.example.app"), QStringLiteral("U2"),
                   QRect(200, 100, 800, 600), 1);
        pushWindow(*runtime, QStringLiteral("u3"), QStringLiteral("org.example.app"), QStringLiteral("U3"),
                   QRect(300, 100, 800, 600), 1);
        pushWindow(*runtime, QStringLiteral("u4"), QStringLiteral("org.example.app"), QStringLiteral("U4"),
                   QRect(400, 100, 800, 600), 1);

        auto* tiling = runtime->tilingService();
        QStringList eventOrder;
        QList<QPair<QString, QStringList>> untiledEvents;
        QObject signalContext;
        connect(tiling, &PhosphorEngineRuntime::TilingService::windowsTileRequested, &signalContext,
                [&](const PhosphorProtocol::TileRequestList&) {
                    eventOrder.append(QStringLiteral("tile"));
                });
        connect(tiling, &PhosphorEngineRuntime::TilingService::windowsUntiledOnScreen, &signalContext,
                [&](const QString& screenId, const QStringList& windowIds) {
                    eventOrder.append(QStringLiteral("untile"));
                    untiledEvents.append({screenId, windowIds});
                });

        EnginePlacementTransport transport(runtime.get());
        PolicySignalReceiver sink;
        QVERIFY(transport.connectSignal(QString(Interface::Tiling), QStringLiteral("windowsUntiledOnScreen"), &sink,
                                        SLOT(onWindowsUntiled(QString, QStringList))));

        const auto makeBatchJson = [](const QJsonArray& arr) {
            return QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact));
        };
        const auto tileObj = [](const QString& wid, const QString& screen, bool floating = false,
                                bool immediate = false) {
            QJsonObject o;
            o[QLatin1String("windowId")] = wid;
            o[QLatin1String("screenId")] = screen;
            o[QLatin1String("floating")] = floating;
            if (!floating) {
                o[QLatin1String("x")] = 0;
                o[QLatin1String("y")] = 0;
                o[QLatin1String("width")] = 960;
                o[QLatin1String("height")] = 1080;
            }
            if (immediate) {
                o[QLatin1String("viewImmediate")] = true;
            }
            return o;
        };

        // Initial batch: u1, u2, u3, u4 tiled on screen A -> no untile diff.
        tiling->relayTileRequestsJson(makeBatchJson(
            {tileObj(win1, kScreenA), tileObj(win2, kScreenA), tileObj(win3, kScreenA), tileObj(winDesk2, kScreenA)}));
        QVERIFY(untiledEvents.isEmpty());

        // Floats-only batch emits no untile diff.
        tiling->relayTileRequestsJson(makeBatchJson({tileObj(win2, kScreenA, /*floating=*/true)}));
        QVERIFY(untiledEvents.isEmpty());

        // Re-seed u2 into tiled set, then verify viewImmediate heartbeat emits no untile diff.
        tiling->relayTileRequestsJson(makeBatchJson(
            {tileObj(win1, kScreenA), tileObj(win2, kScreenA), tileObj(win3, kScreenA), tileObj(winDesk2, kScreenA)}));
        tiling->relayTileRequestsJson(makeBatchJson({tileObj(win1, kScreenA, /*floating=*/false, /*immediate=*/true)}));
        QVERIFY(untiledEvents.isEmpty());

        // Move u4 onto desktop 2 and mark u3 as actively dragged. Move u1 to screen B and drop u2 on screen A.
        WindowMetadata desk2Meta;
        desk2Meta.appId = QStringLiteral("org.example.app");
        desk2Meta.title = QStringLiteral("U4");
        desk2Meta.windowType = WindowType::Normal;
        desk2Meta.virtualDesktop = 2;
        desk2Meta.positionX = 400;
        desk2Meta.positionY = 100;
        desk2Meta.width = 800;
        desk2Meta.height = 600;
        runtime->windowRegistry()->upsert(QStringLiteral("u4"), desk2Meta);
        runtime->windowTracker()->setInteractiveDragWindow(win3);

        eventOrder.clear();
        tiling->relayTileRequestsJson(makeBatchJson({tileObj(win1, kScreenB), tileObj(win3, kScreenA)}));
        // Only u2 should be emitted as untiled on screen A:
        // u1 moved to screen B in this batch, u3 stays tiled, u4 is on desktop 2.
        QCOMPARE(untiledEvents.size(), 1);
        QCOMPARE(untiledEvents.first().first, kScreenA);
        QCOMPARE(untiledEvents.first().second, QStringList{win2});
        QCOMPARE(eventOrder, QStringList({QStringLiteral("tile"), QStringLiteral("untile")}));
        QTRY_COMPARE(sink.untiledEvents.size(), 1);
        QCOMPARE(sink.untiledEvents.first().first, kScreenA);
        QCOMPARE(sink.untiledEvents.first().second, QStringList{win2});

        // Now drop u3 while it is still actively dragged: dragged window must not emit untile.
        untiledEvents.clear();
        tiling->relayTileRequestsJson(makeBatchJson({tileObj(win1, kScreenA)}));
        QVERIFY(untiledEvents.isEmpty());
        runtime->windowTracker()->setInteractiveDragWindow(QString());

        // Closing a window before the next batch must not emit untile for it.
        tiling->relayTileRequestsJson(makeBatchJson({tileObj(win1, kScreenA), tileObj(win2, kScreenA)}));
        tiling->windowClosed(win2);
        untiledEvents.clear();
        tiling->relayTileRequestsJson(makeBatchJson({tileObj(win1, kScreenA)}));
        QVERIFY(untiledEvents.isEmpty());

        // Floating a window via relayWindowFloatingChanged before the next batch must not emit untile for it.
        tiling->relayTileRequestsJson(makeBatchJson({tileObj(win1, kScreenA), tileObj(win2, kScreenA)}));
        tiling->relayWindowFloatingChanged(win2, true, kScreenA);
        untiledEvents.clear();
        tiling->relayTileRequestsJson(makeBatchJson({tileObj(win1, kScreenA)}));
        QVERIFY(untiledEvents.isEmpty());

        // Pruning a stale window must drop it from the tracked tiled set so the next batch does not untile it.
        tiling->relayTileRequestsJson(makeBatchJson({tileObj(win1, kScreenA), tileObj(win2, kScreenA)}));
        tiling->pruneStaleFloatBroadcasts({QStringLiteral("u1")});
        untiledEvents.clear();
        tiling->relayTileRequestsJson(makeBatchJson({tileObj(win1, kScreenA)}));
        QVERIFY(untiledEvents.isEmpty());

        // A window adopted by SnapEngine on screen B must not emit untile when screen A drops it.
        PhosphorZones::Layout* layoutB = installTwoZoneLayout(*runtime, kScreenB);
        QVERIFY(layoutB && layoutB->zoneCount() >= 1);
        tiling->relayTileRequestsJson(makeBatchJson({tileObj(win1, kScreenA), tileObj(win2, kScreenA)}));
        runtime->snapService()->windowSnapped(win2, layoutB->zones().first()->id().toString(), kScreenB);
        untiledEvents.clear();
        tiling->relayTileRequestsJson(makeBatchJson({tileObj(win1, kScreenA)}));
        QVERIFY(untiledEvents.isEmpty());
    }

    void preTileGeometrySingleStore()
    {
        auto runtime = createHeadlessRuntime();
        QVERIFY(runtime->init());
        runtime->start();
        const auto stopGuard = qScopeGuard([&runtime]() {
            runtime->stop();
        });

        QVERIFY(resetRules(*runtime));
        runtime->windowTracker()->seedScreenDesktop(kScreenA, 1);
        runtime->windowTracker()->seedScreenDesktop(kScreenB, 1);

        PhosphorZones::AssignmentEntry autotileEntry;
        autotileEntry.mode = PhosphorZones::AssignmentEntry::Autotile;
        autotileEntry.tilingAlgorithm = QStringLiteral("bsp");
        runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 0, QString(), autotileEntry);
        QCoreApplication::processEvents();

        const QString winId = QStringLiteral("org.example.pretile|pt1");
        pushWindow(*runtime, QStringLiteral("pt1"), QStringLiteral("org.example.pretile"), QStringLiteral("PreTile"),
                   QRect(120, 140, 820, 620));

        auto* tracker = runtime->windowTracker();
        // Store via connector name DP-1. The engine normalizes it to kScreenA in the single store.
        tracker->storePreTileGeometry(winId, 120, 140, 820, 620, QStringLiteral("DP-1"), true);

        const auto allPreTile = tracker->getPreTileGeometries();
        bool foundNormalized = false;
        for (const auto& entry : allPreTile) {
            if (entry.windowId == winId) {
                QCOMPARE(entry.screenId, kScreenA);
                QCOMPARE(QRect(entry.x, entry.y, entry.width, entry.height), QRect(120, 140, 820, 620));
                foundNormalized = true;
            }
        }
        QVERIFY(foundNormalized);

        // Tile in autotile mode (not snap-tracked): mode-neutral lookup still resolves pre-tile geometry.
        runtime->tilingService()->windowOpened(winId, kScreenA, 0, 0);
        QCoreApplication::processEvents();
        QVERIFY(tracker->hasPreTileGeometry(winId));

        int x = 0;
        int y = 0;
        int w = 0;
        int h = 0;
        QVERIFY(tracker->getValidatedPreTileGeometry(winId, x, y, w, h));
        QCOMPARE(QRect(x, y, w, h), QRect(120, 140, 820, 620));

        // Explicit same-screen query (also via connector name).
        QVERIFY(tracker->getValidatedPreTileGeometryForScreen(winId, QStringLiteral("DP-1"), x, y, w, h));
        QCOMPARE(QRect(x, y, w, h), QRect(120, 140, 820, 620));

        // Cross-output query on screen B keeps stored size at the window's live frame origin,
        // clamped inside screen B.
        tracker->setFrameGeometry(winId, 4200, 900, 600, 500);
        QVERIFY(tracker->getValidatedPreTileGeometryForScreen(winId, kScreenB, x, y, w, h));
        QCOMPARE(QSize(w, h), QSize(820, 620));
        const QRect screenBGeom(2560, 0, 1920, 1080);
        QVERIFY(screenBGeom.contains(QRect(x, y, w, h)));

        // Transport exposure for getValidatedPreTileGeometryForScreen.
        EnginePlacementTransport transport(runtime.get());
        bool callOk = false;
        bool found = false;
        int tx = 0;
        int ty = 0;
        int tw = 0;
        int th = 0;
        int replies = 0;
        transport.callAsync(this, Interface::WindowTracking, QStringLiteral("getValidatedPreTileGeometryForScreen"),
                            {winId, kScreenA}, [&](const TransportReply& reply) {
                                callOk = reply.ok;
                                if (reply.ok && reply.count() >= 5) {
                                    found = reply.argAt<bool>(0);
                                    tx = reply.argAt<int>(1);
                                    ty = reply.argAt<int>(2);
                                    tw = reply.argAt<int>(3);
                                    th = reply.argAt<int>(4);
                                }
                                ++replies;
                            });
        QTRY_COMPARE(replies, 1);
        QVERIFY(callOk);
        QVERIFY(found);
        QCOMPARE(QRect(tx, ty, tw, th), QRect(120, 140, 820, 620));

        // A window on non-primary screen B with an off-output frame resolves its owning engine screen instead of
        // primary screen A.
        runtime->layoutManager()->setAssignmentEntryDirect(kScreenB, 0, QString(), autotileEntry);
        QCoreApplication::processEvents();
        const QString parkedWin = QStringLiteral("org.example.pretile|ptParked");
        pushWindow(*runtime, QStringLiteral("ptParked"), QStringLiteral("org.example.pretile"),
                   QStringLiteral("Parked"), QRect(2700, 120, 700, 500));
        tracker->storePreTileGeometry(parkedWin, 2700, 120, 700, 500, kScreenB, true);
        runtime->tilingService()->windowOpened(parkedWin, kScreenB, 0, 0);
        QCoreApplication::processEvents();
        tracker->setFrameGeometry(parkedWin, 100, 5000, 700, 500);
        QVERIFY(tracker->hasPreTileGeometry(parkedWin));
        QVERIFY(tracker->getValidatedPreTileGeometry(parkedWin, x, y, w, h));
        QCOMPARE(QRect(x, y, w, h), QRect(2700, 120, 700, 500));

        // Subdivided monitor: connector-name lookup picks the on-output sibling virtual screen
        // even when an earlier virtual screen holds an off-output rectangle.
        PhosphorScreens::VirtualScreenConfig splitCfg;
        splitCfg.physicalScreenId = kScreenA;
        splitCfg.screens = {
            PhosphorScreens::VirtualScreenDef{
                .id = QStringLiteral("%1/vs:0").arg(kScreenA),
                .physicalScreenId = kScreenA,
                .displayName = QStringLiteral("Left"),
                .region = QRectF(0.0, 0.0, 0.5, 1.0),
                .index = 0,
            },
            PhosphorScreens::VirtualScreenDef{
                .id = QStringLiteral("%1/vs:1").arg(kScreenA),
                .physicalScreenId = kScreenA,
                .displayName = QStringLiteral("Right"),
                .region = QRectF(0.5, 0.0, 0.5, 1.0),
                .index = 1,
            },
        };
        runtime->settings()->setVirtualScreenConfig(kScreenA, splitCfg);
        const auto clearSplitGuard = qScopeGuard([&runtime]() {
            runtime->settings()->setVirtualScreenConfigs({});
            runtime->settings()->save();
        });
        QCoreApplication::processEvents();
        QVERIFY(runtime->screenManager()->hasVirtualScreens(kScreenA));

        const QString vsWin = QStringLiteral("org.example.pretile|ptSplit");
        // Place the live frame on screen B so resolveBusScreen("DP-1", vsWin, &guessed) guesses
        // and getValidatedPreTileGeometryForScreen enters the same-physical sibling loop.
        pushWindow(*runtime, QStringLiteral("ptSplit"), QStringLiteral("org.example.pretile"), QStringLiteral("Split"),
                   QRect(2700, 150, 600, 450));
        PhosphorEngine::WindowPlacement splitPlacement;
        splitPlacement.windowId = vsWin;
        splitPlacement.appId = QStringLiteral("org.example.pretile");
        splitPlacement.screenId = QStringLiteral("%1/vs:0").arg(kScreenA);
        splitPlacement.freeGeometryByScreen.insert(QStringLiteral("%1/vs:0").arg(kScreenA),
                                                   QRect(9000, 9000, 500, 400));
        splitPlacement.freeGeometryByScreen.insert(QStringLiteral("%1/vs:1").arg(kScreenA), QRect(1400, 150, 600, 450));
        tracker->service()->placementStore().record(splitPlacement);

        QVERIFY(tracker->getValidatedPreTileGeometryForScreen(vsWin, QStringLiteral("DP-1"), x, y, w, h));
        QCOMPARE(QRect(x, y, w, h), QRect(1400, 150, 600, 450));
        QVERIFY(
            tracker->getValidatedPreTileGeometryForScreen(vsWin, QStringLiteral("%1/vs:0").arg(kScreenA), x, y, w, h));
        QCOMPARE(QRect(x, y, w, h), QRect(1400, 150, 600, 450));
    }

    void windowContextEdgeClassification()
    {
        using namespace PhosphorEngineRuntime::WindowContextEdge;

        // Unseeded or missing in-view context returns Unclassifiable.
        QCOMPARE(classifyDesktops({}, false, {1}, 1, true).kind, Kind::Unclassifiable);
        QCOMPARE(classifyDesktops({1}, true, {2}, 0, true).kind, Kind::Unclassifiable);
        QCOMPARE(classifyActivities({QStringLiteral("act-1")}, true, {QStringLiteral("act-2")}, QString(), true).kind,
                 Kind::Unclassifiable);

        // Genuine move out of view marks Departed and genuineMove.
        const Edge departed = classifyDesktops({1}, true, {2}, 1, true);
        QCOMPARE(departed.kind, Kind::Departed);
        QVERIFY(departed.genuineMove);
        QVERIFY(departed.leftAnId);
        QVERIFY(!departed.becameEverywhere);
        QVERIFY(!departed.leftEverywhere);

        // Genuine move into view marks Arrived, genuineMove and onlyInView.
        const Edge arrived = classifyDesktops({1}, true, {2}, 2, true);
        QCOMPARE(arrived.kind, Kind::Arrived);
        QVERIFY(arrived.genuineMove);
        QVERIFY(arrived.onlyInView);

        // Sticking from a hidden desktop enters view with becameEverywhere.
        const Edge stuckFromHidden = classifyDesktops({1}, true, {}, 2, true);
        QCOMPARE(stuckFromHidden.kind, Kind::Arrived);
        QVERIFY(!stuckFromHidden.genuineMove);
        QVERIFY(stuckFromHidden.becameEverywhere);

        // Un-sticking onto the current desktop stays in view with leftEverywhere and onlyInView.
        const Edge unstuckInView = classifyDesktops({}, true, {2}, 2, true);
        QCOMPARE(unstuckInView.kind, Kind::StayedInView);
        QVERIFY(unstuckInView.leftEverywhere);
        QVERIFY(unstuckInView.onlyInView);

        // Hidden-to-hidden move marks StayedHidden with leftAnId.
        const Edge hiddenMove = classifyDesktops({2}, true, {3}, 1, true);
        QCOMPARE(hiddenMove.kind, Kind::StayedHidden);
        QVERIFY(hiddenMove.genuineMove);
        QVERIFY(hiddenMove.leftAnId);

        // Cross-axis hidden keeps an otherwise matching desktop edit StayedHidden.
        const Edge hiddenActivity = classifyDesktops({1}, true, {2}, 2, false);
        QCOMPARE(hiddenActivity.kind, Kind::StayedHidden);

        // Activity-axis move into view matches the desktop axis.
        const Edge actArrived = classifyActivities({QStringLiteral("act-1")}, true, {QStringLiteral("act-2")},
                                                   QStringLiteral("act-2"), true);
        QCOMPARE(actArrived.kind, Kind::Arrived);
        QVERIFY(actArrived.genuineMove);
        QVERIFY(actArrived.onlyInView);
    }

    void minimizeFloatPolicy()
    {
        auto runtime = createHeadlessRuntime();
        QVERIFY(runtime->init());
        runtime->start();
        const auto stopGuard = qScopeGuard([&runtime]() {
            runtime->stop();
        });

        runtime->settings()->setSnappingEnabled(true);
        runtime->settings()->setAutotileEnabled(true);
        QVERIFY(resetRules(*runtime));
        runtime->windowTracker()->seedScreenDesktop(kScreenA, 1);
        runtime->windowTracker()->seedScreenDesktop(kScreenB, 1);

        PhosphorZones::Layout* layoutA = installTwoZoneLayout(*runtime, kScreenA);
        QVERIFY(layoutA != nullptr);

        PhosphorEngineRuntime::WindowTracker* tracker = runtime->windowTracker();
        QVERIFY(!tracker->minimizeFloatPolicyEnabled());

        // Enable the engine-managed policy through EnginePlacementTransport.
        EnginePlacementTransport transport(runtime.get());
        bool setOk = false;
        bool enabledReply = false;
        int replies = 0;
        transport.callAsync(this, Interface::WindowTracking, QStringLiteral("setMinimizeFloatPolicy"), {true, 30, 40},
                            [&](const TransportReply& reply) {
                                setOk = reply.ok;
                                ++replies;
                            });
        QTRY_COMPARE(replies, 1);
        QVERIFY(setOk);

        transport.callAsync(this, Interface::WindowTracking, QStringLiteral("minimizeFloatPolicyEnabled"), {},
                            [&](const TransportReply& reply) {
                                if (reply.ok && reply.count() >= 1) {
                                    enabledReply = reply.argAt<bool>(0);
                                }
                                ++replies;
                            });
        QTRY_COMPARE(replies, 2);
        QVERIFY(enabledReply);
        QCOMPARE(tracker->minimizeFloatDebounceMs(), 30);
        QCOMPARE(tracker->unminimizeUnfloatGraceMs(), 40);

        auto pushMinState = [&](const QString& instanceId, const QString& appId, const QRect& rect, bool minimized) {
            QVariantMap ext;
            ext.insert(QStringLiteral("width"), rect.width());
            ext.insert(QStringLiteral("height"), rect.height());
            ext.insert(QStringLiteral("positionX"), rect.x());
            ext.insert(QStringLiteral("positionY"), rect.y());
            ext.insert(QStringLiteral("isMinimized"), minimized);
            ext.insert(QStringLiteral("isResizable"), true);
            ext.insert(QStringLiteral("isMovable"), true);
            tracker->setWindowMetadata(instanceId, appId, QString(), appId, QString(), 200, 1, QString(),
                                       static_cast<int>(PhosphorProtocol::WindowType::Normal), ext);
            tracker->setFrameGeometry(QStringLiteral("%1|%2").arg(appId, instanceId), rect.x(), rect.y(), rect.width(),
                                      rect.height());
        };

        // 1. Spurious minimize/unminimize pair inside the debounce window is coalesced with no float.
        const QString snapSpurious = QStringLiteral("org.example.min|minSpurious");
        pushMinState(QStringLiteral("minSpurious"), QStringLiteral("org.example.min"), QRect(100, 100, 800, 600),
                     false);
        runtime->snapService()->windowSnapped(snapSpurious, layoutA->zones().first()->id().toString(), kScreenA);
        QVERIFY(!tracker->isWindowFloating(snapSpurious));

        pushMinState(QStringLiteral("minSpurious"), QStringLiteral("org.example.min"), QRect(100, 100, 800, 600), true);
        QVERIFY(!tracker->isWindowFloating(snapSpurious));
        pushMinState(QStringLiteral("minSpurious"), QStringLiteral("org.example.min"), QRect(100, 100, 800, 600),
                     false);
        QTest::qWait(60);
        QVERIFY(!tracker->isWindowFloating(snapSpurious));
        QVERIFY(!tracker->service()->isSuspensionFloat(snapSpurious));
        QCOMPARE(tracker->getZoneForWindow(snapSpurious), layoutA->zones().first()->id().toString());

        // 2. Real minimize on a snapped window floats after debounce. Unminimize restores after grace.
        pushMinState(QStringLiteral("minSpurious"), QStringLiteral("org.example.min"), QRect(100, 100, 800, 600), true);
        QTRY_VERIFY_WITH_TIMEOUT(tracker->isWindowFloating(snapSpurious), 500);
        QVERIFY(tracker->service()->isSuspensionFloat(snapSpurious));

        // Re-minimizing inside the unminimize grace cancels the deferred restore.
        pushMinState(QStringLiteral("minSpurious"), QStringLiteral("org.example.min"), QRect(100, 100, 800, 600),
                     false);
        QVERIFY(tracker->isWindowFloating(snapSpurious));
        pushMinState(QStringLiteral("minSpurious"), QStringLiteral("org.example.min"), QRect(100, 100, 800, 600), true);
        QTest::qWait(80);
        QVERIFY(tracker->isWindowFloating(snapSpurious));
        QVERIFY(tracker->service()->isSuspensionFloat(snapSpurious));

        // Final unminimize waits for grace and then restores the snapped zone.
        pushMinState(QStringLiteral("minSpurious"), QStringLiteral("org.example.min"), QRect(100, 100, 800, 600),
                     false);
        QTRY_VERIFY_WITH_TIMEOUT(!tracker->isWindowFloating(snapSpurious), 500);
        QVERIFY(!tracker->service()->isSuspensionFloat(snapSpurious));
        QCOMPARE(tracker->getZoneForWindow(snapSpurious), layoutA->zones().first()->id().toString());

        // 3. Unmanaged free window on a snap screen stays unmanaged on minimize/unminimize
        // and does not lazily allocate a phantom SnapState on an unseen screen.
        const QString freeWin = QStringLiteral("org.example.min|minFree");
        pushMinState(QStringLiteral("minFree"), QStringLiteral("org.example.min"), QRect(200, 200, 640, 480), false);
        pushMinState(QStringLiteral("minFree"), QStringLiteral("org.example.min"), QRect(200, 200, 640, 480), true);
        QTest::qWait(60);
        QVERIFY(!tracker->isWindowFloating(freeWin));
        QVERIFY(!tracker->service()->isSuspensionFloat(freeWin));

        QVERIFY(tracker->snapEngine() != nullptr);
        QVERIFY(std::as_const(*tracker->snapEngine()).stateForScreen(kScreenB) == nullptr);
        const QString unseenFreeWin = QStringLiteral("org.example.min|minFreeB");
        pushMinState(QStringLiteral("minFreeB"), QStringLiteral("org.example.min"), QRect(2700, 150, 640, 480), false);
        pushMinState(QStringLiteral("minFreeB"), QStringLiteral("org.example.min"), QRect(2700, 150, 640, 480), true);
        QTest::qWait(60);
        QVERIFY(!tracker->isWindowFloating(unseenFreeWin));
        QVERIFY(!tracker->service()->isSuspensionFloat(unseenFreeWin));
        QVERIFY(std::as_const(*tracker->snapEngine()).stateForScreen(kScreenB) == nullptr);

        // 4. User-floated window keeps its user float across minimize and unminimize.
        const QString userFloat = QStringLiteral("org.example.min|minUserFloat");
        pushMinState(QStringLiteral("minUserFloat"), QStringLiteral("org.example.min"), QRect(300, 150, 700, 500),
                     false);
        tracker->setWindowFloatingForScreen(userFloat, kScreenA, true);
        QVERIFY(tracker->isWindowFloating(userFloat));
        QVERIFY(!tracker->service()->isSuspensionFloat(userFloat));

        pushMinState(QStringLiteral("minUserFloat"), QStringLiteral("org.example.min"), QRect(300, 150, 700, 500),
                     true);
        QTest::qWait(60);
        QVERIFY(tracker->isWindowFloating(userFloat));
        QVERIFY(!tracker->service()->isSuspensionFloat(userFloat));
        pushMinState(QStringLiteral("minUserFloat"), QStringLiteral("org.example.min"), QRect(300, 150, 700, 500),
                     false);
        QTest::qWait(80);
        QVERIFY(tracker->isWindowFloating(userFloat));

        // 5. Cross-mode swap while minimized (snap -> autotile) unfloats immediately without waiting for grace.
        tracker->setMinimizeFloatPolicy(true, 0, 5000);
        const QString crossModeWin = QStringLiteral("org.example.min|minCrossMode");
        pushMinState(QStringLiteral("minCrossMode"), QStringLiteral("org.example.min"), QRect(120, 120, 800, 600),
                     false);
        runtime->snapService()->windowSnapped(crossModeWin, layoutA->zones().at(1)->id().toString(), kScreenA);
        pushMinState(QStringLiteral("minCrossMode"), QStringLiteral("org.example.min"), QRect(120, 120, 800, 600),
                     true);
        QVERIFY(tracker->isWindowFloating(crossModeWin));
        QVERIFY(tracker->service()->isSuspensionFloat(crossModeWin));

        PhosphorZones::AssignmentEntry autotileEntry;
        autotileEntry.mode = PhosphorZones::AssignmentEntry::Autotile;
        autotileEntry.tilingAlgorithm = QStringLiteral("bsp");
        runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 0, QString(), autotileEntry);
        QCoreApplication::processEvents();

        // Unminimize commits immediately despite the 5000 ms grace because the screen changed mode.
        pushMinState(QStringLiteral("minCrossMode"), QStringLiteral("org.example.min"), QRect(120, 120, 800, 600),
                     false);
        QVERIFY(!tracker->isWindowFloating(crossModeWin));
        QVERIFY(!tracker->service()->isSuspensionFloat(crossModeWin));

        // 6. Window appearing already minimized on an autotile screen is claimed via metadata geometry alone.
        const QString preMinWin = QStringLiteral("org.example.min|minAtAppear");
        QVariantMap preMinExt;
        preMinExt.insert(QStringLiteral("width"), 800);
        preMinExt.insert(QStringLiteral("height"), 600);
        preMinExt.insert(QStringLiteral("positionX"), 100);
        preMinExt.insert(QStringLiteral("positionY"), 100);
        preMinExt.insert(QStringLiteral("isMinimized"), true);
        preMinExt.insert(QStringLiteral("isResizable"), true);
        preMinExt.insert(QStringLiteral("isMovable"), true);
        tracker->setWindowMetadata(QStringLiteral("minAtAppear"), QStringLiteral("org.example.min"), QString(),
                                   QStringLiteral("org.example.min"), QString(), 200, 1, QString(),
                                   static_cast<int>(PhosphorProtocol::WindowType::Normal), preMinExt);
        QVERIFY(tracker->isWindowFloating(preMinWin));
        QVERIFY(tracker->service()->isSuspensionFloat(preMinWin));

        // 7. Enabling the policy claims an already-minimized window present in WindowRegistry.
        tracker->setMinimizeFloatPolicy(false, 0, 0);
        const QString preexistingMin = QStringLiteral("org.example.min|minPreexisting");
        pushMinState(QStringLiteral("minPreexisting"), QStringLiteral("org.example.min"), QRect(120, 120, 800, 600),
                     true);
        QVERIFY(!tracker->isWindowFloating(preexistingMin));
        tracker->setMinimizeFloatPolicy(true, 0, 0);
        QVERIFY(tracker->isWindowFloating(preexistingMin));
        QVERIFY(tracker->service()->isSuspensionFloat(preexistingMin));

        // 8. Unminimize refusal on an excluded window clears suspension classification instead of stranding it.
        const QString refusedWin = QStringLiteral("org.example.minrefuse|minRefuse");
        pushMinState(QStringLiteral("minRefuse"), QStringLiteral("org.example.minrefuse"), QRect(140, 140, 800, 600),
                     false);
        runtime->tilingService()->windowOpened(refusedWin, kScreenA, 0, 0);
        QCoreApplication::processEvents();
        pushMinState(QStringLiteral("minRefuse"), QStringLiteral("org.example.minrefuse"), QRect(140, 140, 800, 600),
                     true);
        QVERIFY(tracker->isWindowFloating(refusedWin));
        QVERIFY(tracker->service()->isSuspensionFloat(refusedWin));
        QVERIFY(installRules(*runtime,
                             {makeExcludeRule(QStringLiteral("org.example.minrefuse"),
                                              PhosphorEngineRules::ActionType::ExcludePlacement)}));
        pushMinState(QStringLiteral("minRefuse"), QStringLiteral("org.example.minrefuse"), QRect(140, 140, 800, 600),
                     false);
        QVERIFY(!tracker->service()->isSuspensionFloat(refusedWin));
        QVERIFY(resetRules(*runtime));

        // 9. Closing a window with a pending timer cancels the timer without floating the closed window.
        tracker->setMinimizeFloatPolicy(true, 25, 25);
        const QString closingWin = QStringLiteral("org.example.min|minClosing");
        pushMinState(QStringLiteral("minClosing"), QStringLiteral("org.example.min"), QRect(100, 100, 800, 600), false);
        runtime->tilingService()->windowOpened(closingWin, kScreenA, 0, 0);
        QCoreApplication::processEvents();
        pushMinState(QStringLiteral("minClosing"), QStringLiteral("org.example.min"), QRect(100, 100, 800, 600), true);
        QVERIFY(!tracker->isWindowFloating(closingWin));
        tracker->windowClosed(closingWin, kScreenA);
        QTest::qWait(50);
        QVERIFY(!tracker->isWindowFloating(closingWin));
        QVERIFY(!tracker->service()->isSuspensionFloat(closingWin));
    }

    /// A window that opens maximized keeps the frame of its maximize: the
    /// floating record that it opens with floats it, but its free spot and its
    /// free size do not move it. A floating window that the user maximized
    /// opened again this way on its own workspace, and the free spot moved it
    /// off the output while the compositor still reported it maximized.
    void floatRestoreSkipsMaximizedWindow()
    {
        auto runtime = createHeadlessRuntime();
        QVERIFY(runtime->init());
        runtime->start();
        const auto stopGuard = qScopeGuard([&runtime]() {
            runtime->stop();
        });

        runtime->settings()->setAutotileEnabled(true);
        QVERIFY(resetRules(*runtime));
        PhosphorEngineRuntime::WindowTracker* tracker = runtime->windowTracker();
        tracker->seedScreenDesktop(kScreenA, 1);
        PhosphorZones::AssignmentEntry autotileEntry;
        autotileEntry.mode = PhosphorZones::AssignmentEntry::Autotile;
        autotileEntry.tilingAlgorithm = QStringLiteral("bsp");
        runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 1, QString(), autotileEntry);
        QCoreApplication::processEvents();

        const QString appId = QStringLiteral("org.example.maxfloat");
        const QRect freeSpot(150, 160, 840, 620);
        const auto recordFloat = [&](const QString& windowId) {
            PhosphorEngine::WindowPlacement placement;
            placement.windowId = windowId;
            placement.appId = appId;
            placement.screenId = kScreenA;
            placement.virtualDesktop = 1;
            PhosphorEngine::EngineSlot slot;
            slot.state = PhosphorEngine::WindowPlacement::stateFloating();
            placement.engines.insert(PhosphorEngine::WindowPlacement::autotileEngineId(), slot);
            placement.freeGeometryByScreen.insert(kScreenA, freeSpot);
            tracker->service()->placementStore().record(placement);
        };
        const auto openWith = [&](const QString& instanceId, const QRect& frame, bool maximized) {
            QVariantMap extended;
            extended.insert(QString(MetaKey::IsMaximized), maximized);
            extended.insert(QStringLiteral("isResizable"), true);
            extended.insert(QStringLiteral("isMovable"), true);
            pushWindow(*runtime, instanceId, appId, instanceId, frame, 1, WindowType::Normal, extended);
            runtime->tilingService()->windowOpened(QStringLiteral("%1|%2").arg(appId, instanceId), kScreenA, 0, 0);
            QCoreApplication::processEvents();
        };
        const auto movedTo = [](const QSignalSpy& spy, const QString& windowId, const QRect& rect) {
            for (const QList<QVariant>& args : spy) {
                if (args.at(0).toString() == windowId
                    && QRect(args.at(1).toInt(), args.at(2).toInt(), args.at(3).toInt(), args.at(4).toInt()) == rect) {
                    return true;
                }
            }
            return false;
        };

        // The control: a window that opens as it was floats back to its free spot.
        const QString plain = QStringLiteral("%1|mfPlain").arg(appId);
        recordFloat(plain);
        QSignalSpy plainSpy(tracker, &PhosphorEngineRuntime::WindowTracker::applyGeometryRequested);
        openWith(QStringLiteral("mfPlain"), QRect(600, 300, 500, 400), /*maximized=*/false);
        QVERIFY(tracker->isWindowFloating(plain));
        QVERIFY(movedTo(plainSpy, plain, freeSpot));

        // The same record under a maximized window: it floats, and no restore moves it.
        const QString maxed = QStringLiteral("%1|mfMaxed").arg(appId);
        recordFloat(maxed);
        QSignalSpy maxedSpy(tracker, &PhosphorEngineRuntime::WindowTracker::applyGeometryRequested);
        openWith(QStringLiteral("mfMaxed"), QRect(0, 0, 2560, 1440), /*maximized=*/true);
        QVERIFY(tracker->isWindowFloating(maxed));
        for (const QList<QVariant>& args : std::as_const(maxedSpy)) {
            QVERIFY2(args.at(0).toString() != maxed, "a restore moved the maximized window");
        }

        // The free size, the other half of a restore, follows the same rule. The
        // engine asks for it when it moves the window nowhere.
        PhosphorEngine::PlacementEngineBase* autotile = runtime->autotileEngine();
        QVERIFY(autotile);
        const QSize freeSize(700, 500);
        QSignalSpy sizeSpy(tracker, &PhosphorEngineRuntime::WindowTracker::applyGeometryRequested);
        Q_EMIT autotile->sizeRestoreRequested(plain, freeSize, kScreenA);
        QCOMPARE(sizeSpy.count(), 1);
        QCOMPARE(sizeSpy.at(0).at(0).toString(), plain);
        QCOMPARE(QSize(sizeSpy.at(0).at(3).toInt(), sizeSpy.at(0).at(4).toInt()), freeSize);
        QVERIFY(sizeSpy.at(0).at(7).toBool());
        sizeSpy.clear();
        Q_EMIT autotile->sizeRestoreRequested(maxed, freeSize, kScreenA);
        QCOMPARE(sizeSpy.count(), 0);
    }

    void windowContextEditSingleOperation()
    {
        auto runtime = createHeadlessRuntime(nullptr, /*desktopCount=*/3);
        QVERIFY(runtime->init());
        runtime->start();
        const auto stopGuard = qScopeGuard([&runtime]() {
            runtime->stop();
        });

        runtime->settings()->setSnappingEnabled(true);
        runtime->settings()->setAutotileEnabled(true);
        QVERIFY(resetRules(*runtime));
        PhosphorEngineRuntime::WindowTracker* tracker = runtime->windowTracker();
        PhosphorEngineRuntime::TilingService* tiling = runtime->tilingService();
        tracker->seedScreenDesktop(kScreenA, 1);

        // Desktop 1 on screen A uses Autotile. Desktop 2 on screen A uses Snapping.
        PhosphorZones::AssignmentEntry autotileEntry;
        autotileEntry.mode = PhosphorZones::AssignmentEntry::Autotile;
        autotileEntry.tilingAlgorithm = QStringLiteral("bsp");
        runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 1, QString(), autotileEntry);

        PhosphorZones::Layout* snapLayout = installTwoZoneLayout(*runtime, kScreenA);
        QVERIFY(snapLayout != nullptr);
        PhosphorZones::AssignmentEntry snapEntry;
        snapEntry.mode = PhosphorZones::AssignmentEntry::Snapping;
        snapEntry.snappingLayout = snapLayout->id().toString();
        runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 2, QString(), snapEntry);
        QCoreApplication::processEvents();

        auto upsertDesktopMeta = [&](const QString& instanceId, const QString& appId, const QRect& rect, int desktop,
                                     bool sticky = false) {
            PhosphorEngine::WindowMetadata meta;
            meta.appId = appId;
            meta.title = appId;
            meta.pid = 300;
            meta.virtualDesktop = sticky ? 0 : desktop;
            meta.isSticky = sticky;
            meta.windowType = PhosphorProtocol::WindowType::Normal;
            meta.width = rect.width();
            meta.height = rect.height();
            meta.positionX = rect.x();
            meta.positionY = rect.y();
            meta.isResizable = true;
            meta.isMovable = true;
            runtime->windowRegistry()->upsert(instanceId, meta);
            tracker->setFrameGeometry(QStringLiteral("%1|%2").arg(appId, instanceId), rect.x(), rect.y(), rect.width(),
                                      rect.height());
        };

        // 1. Tiled window moving from desktop 1 (autotile) to desktop 2 (snapping) restores pre-tile geometry.
        const QString winMoved = QStringLiteral("org.example.ctx|ctxMoved");
        upsertDesktopMeta(QStringLiteral("ctxMoved"), QStringLiteral("org.example.ctx"), QRect(150, 160, 840, 620), 1);
        tracker->storePreTileGeometry(winMoved, 150, 160, 840, 620, kScreenA, true);
        tiling->windowOpened(winMoved, kScreenA, 0, 0);
        QCoreApplication::processEvents();

        // Switch screen A to desktop 2, then move winMoved from desktop 1 to desktop 2.
        tracker->screenDesktopChanged(kScreenA, 2);
        QCoreApplication::processEvents();
        QSignalSpy geomSpy(tracker, &PhosphorEngineRuntime::WindowTracker::applyGeometryRequested);

        upsertDesktopMeta(QStringLiteral("ctxMoved"), QStringLiteral("org.example.ctx"), QRect(0, 0, 2560, 1440), 2);
        const QVariantMap movedVerdict =
            tiling->applyWindowContextEdit(winMoved, kScreenA, {1}, {2}, {}, {}, /*isActivityAxis=*/false);
        QCOMPARE(movedVerdict.value(QStringLiteral("kind")).toString(), QStringLiteral("arrived"));
        QCOMPARE(movedVerdict.value(QStringLiteral("action")).toString(), QStringLiteral("arrived_unmanaged"));
        QVERIFY(movedVerdict.value(QStringLiteral("genuineMove")).toBool());
        QVERIFY(movedVerdict.value(QStringLiteral("releaseLocalClaims")).toBool());
        QVERIFY(movedVerdict.value(QStringLiteral("restoredFreeGeometry")).toBool());
        QVERIFY(geomSpy.count() >= 1);
        QCOMPARE(geomSpy.last().at(0).toString(), winMoved);
        QCOMPARE(QRect(geomSpy.last().at(1).toInt(), geomSpy.last().at(2).toInt(), geomSpy.last().at(3).toInt(),
                       geomSpy.last().at(4).toInt()),
                 QRect(150, 160, 840, 620));

        // 2. Never-tiled free window moving onto desktop 2 does not restore stale pre-tile geometry.
        geomSpy.clear();
        const QString neverTiled = QStringLiteral("org.example.ctx|ctxNeverTiled");
        upsertDesktopMeta(QStringLiteral("ctxNeverTiled"), QStringLiteral("org.example.ctx"), QRect(200, 200, 600, 400),
                          1);
        tracker->storePreTileGeometry(neverTiled, 50, 50, 500, 400, kScreenA, true);
        upsertDesktopMeta(QStringLiteral("ctxNeverTiled"), QStringLiteral("org.example.ctx"), QRect(200, 200, 600, 400),
                          2);
        const QVariantMap freeVerdict =
            tiling->applyWindowContextEdit(neverTiled, kScreenA, {1}, {2}, {}, {}, /*isActivityAxis=*/false);
        QCOMPARE(freeVerdict.value(QStringLiteral("action")).toString(), QStringLiteral("arrived_unmanaged"));
        QVERIFY(!freeVerdict.value(QStringLiteral("restoredFreeGeometry")).toBool());
        QCOMPARE(geomSpy.count(), 0);

        // 3. Arrival on autotile desktop 1 adopts eligible window with focusArrival=true via transport.
        tracker->screenDesktopChanged(kScreenA, 1);
        QCoreApplication::processEvents();
        const QString arrivingWin = QStringLiteral("org.example.ctx|ctxArriving");
        upsertDesktopMeta(QStringLiteral("ctxArriving"), QStringLiteral("org.example.ctx"), QRect(100, 100, 800, 600),
                          2);
        upsertDesktopMeta(QStringLiteral("ctxArriving"), QStringLiteral("org.example.ctx"), QRect(100, 100, 800, 600),
                          1);

        EnginePlacementTransport transport(runtime.get());
        QVariantMap transportVerdict;
        int replies = 0;
        transport.callAsync(
            this, Interface::Tiling, QStringLiteral("applyWindowContextEdit"),
            {arrivingWin, kScreenA, QVariantList{2}, QVariantList{1}, QStringList{}, QStringList{}, false},
            [&](const TransportReply& reply) {
                if (reply.ok && reply.count() >= 1) {
                    transportVerdict = reply.argAt<QVariantMap>(0);
                }
                ++replies;
            });
        QTRY_COMPARE(replies, 1);
        QCOMPARE(transportVerdict.value(QStringLiteral("kind")).toString(), QStringLiteral("arrived"));
        QCOMPARE(transportVerdict.value(QStringLiteral("action")).toString(), QStringLiteral("arrived_tiled"));
        QVERIFY(transportVerdict.value(QStringLiteral("focusArrival")).toBool());

        // 4. Arrival excluded by a placement rule on desktop 1 returns arrived_excluded and releases claims.
        QVERIFY(installRules(*runtime,
                             {makeExcludeRule(QStringLiteral("org.example.blocked"),
                                              PhosphorEngineRules::ActionType::ExcludePlacement)}));

        const QString excludedWin = QStringLiteral("org.example.blocked|ctxExcluded");
        upsertDesktopMeta(QStringLiteral("ctxExcluded"), QStringLiteral("org.example.blocked"),
                          QRect(100, 100, 800, 600), 1);
        const QVariantMap exclVerdict =
            tiling->applyWindowContextEdit(excludedWin, kScreenA, {2}, {1}, {}, {}, /*isActivityAxis=*/false);
        QCOMPARE(exclVerdict.value(QStringLiteral("action")).toString(), QStringLiteral("arrived_excluded"));
        QVERIFY(exclVerdict.value(QStringLiteral("releaseLocalClaims")).toBool());

        // 5. Calling applyWindowContextEdit before setWindowMetadata still adopts an arrival on desktop 1.
        const QString preMetaWin = QStringLiteral("org.example.ctx|ctxPreMeta");
        upsertDesktopMeta(QStringLiteral("ctxPreMeta"), QStringLiteral("org.example.ctx"), QRect(100, 100, 800, 600),
                          2);
        const QVariantMap preMetaVerdict =
            tiling->applyWindowContextEdit(preMetaWin, kScreenA, {2}, {1}, {}, {}, /*isActivityAxis=*/false);
        QCOMPARE(preMetaVerdict.value(QStringLiteral("action")).toString(), QStringLiteral("arrived_tiled"));
        QVERIFY(preMetaVerdict.value(QStringLiteral("focusArrival")).toBool());

        // 6. Floating autotile window moved from desktop 1 to snapping desktop 2 does not restore pre-tile geometry.
        const QString floatedMove = QStringLiteral("org.example.ctx|ctxFloatedMove");
        upsertDesktopMeta(QStringLiteral("ctxFloatedMove"), QStringLiteral("org.example.ctx"),
                          QRect(180, 180, 760, 540), 1);
        tracker->storePreTileGeometry(floatedMove, 180, 180, 760, 540, kScreenA, true);
        tiling->windowOpened(floatedMove, kScreenA, 0, 0);
        QCoreApplication::processEvents();
        tracker->setWindowFloatingForScreen(floatedMove, kScreenA, true);
        QTRY_VERIFY(tracker->isWindowFloating(floatedMove));

        // 7. Multi-desktop span {1} -> {1, 2} onto unmanaged desktop 2 preserves background tiling on desktop 1.
        const QString spanWin = QStringLiteral("org.example.ctx|ctxSpan");
        upsertDesktopMeta(QStringLiteral("ctxSpan"), QStringLiteral("org.example.ctx"), QRect(200, 200, 760, 540), 1);
        tracker->storePreTileGeometry(spanWin, 200, 200, 760, 540, kScreenA, true);
        tiling->windowOpened(spanWin, kScreenA, 0, 0);
        QTRY_VERIFY(tiling->currentTilesJson(kScreenA).contains(spanWin));

        tracker->screenDesktopChanged(kScreenA, 2);
        QCoreApplication::processEvents();
        geomSpy.clear();

        upsertDesktopMeta(QStringLiteral("ctxFloatedMove"), QStringLiteral("org.example.ctx"),
                          QRect(350, 250, 760, 540), 2);
        const QVariantMap floatedVerdict =
            tiling->applyWindowContextEdit(floatedMove, kScreenA, {1}, {2}, {}, {}, /*isActivityAxis=*/false);
        QCOMPARE(floatedVerdict.value(QStringLiteral("action")).toString(), QStringLiteral("arrived_unmanaged"));
        QVERIFY(!floatedVerdict.value(QStringLiteral("restoredFreeGeometry")).toBool());
        QCOMPARE(geomSpy.count(), 0);

        PhosphorEngine::WindowMetadata spanMeta;
        spanMeta.appId = QStringLiteral("org.example.ctx");
        spanMeta.title = QStringLiteral("org.example.ctx");
        spanMeta.pid = 300;
        spanMeta.virtualDesktop = 1;
        spanMeta.virtualDesktops = {1, 2};
        spanMeta.isSticky = false;
        spanMeta.windowType = PhosphorProtocol::WindowType::Normal;
        spanMeta.width = 760;
        spanMeta.height = 540;
        spanMeta.positionX = 200;
        spanMeta.positionY = 200;
        spanMeta.isResizable = true;
        spanMeta.isMovable = true;
        runtime->windowRegistry()->upsert(QStringLiteral("ctxSpan"), spanMeta);
        const QVariantMap spanVerdict =
            tiling->applyWindowContextEdit(spanWin, kScreenA, {1}, {1, 2}, {}, {}, /*isActivityAxis=*/false);
        QCOMPARE(spanVerdict.value(QStringLiteral("kind")).toString(), QStringLiteral("arrived"));
        QCOMPARE(spanVerdict.value(QStringLiteral("action")).toString(), QStringLiteral("none"));
        QVERIFY(!spanVerdict.value(QStringLiteral("releaseLocalClaims")).toBool());
        QVERIFY(!spanVerdict.value(QStringLiteral("restoredFreeGeometry")).toBool());
        QCOMPARE(geomSpy.count(), 0);

        // Switching back to desktop 1 confirms spanWin kept its background tiling session.
        tracker->screenDesktopChanged(kScreenA, 1);
        QTRY_VERIFY(tiling->currentTilesJson(kScreenA).contains(spanWin));

        // 8. Subdivided monitor resolves connector name DP-1 to the window's active virtual screen.
        PhosphorScreens::VirtualScreenConfig splitCfg;
        splitCfg.physicalScreenId = kScreenA;
        splitCfg.screens = {
            PhosphorScreens::VirtualScreenDef{
                .id = QStringLiteral("%1/vs:0").arg(kScreenA),
                .physicalScreenId = kScreenA,
                .displayName = QStringLiteral("Left"),
                .region = QRectF(0.0, 0.0, 0.5, 1.0),
                .index = 0,
            },
            PhosphorScreens::VirtualScreenDef{
                .id = QStringLiteral("%1/vs:1").arg(kScreenA),
                .physicalScreenId = kScreenA,
                .displayName = QStringLiteral("Right"),
                .region = QRectF(0.5, 0.0, 0.5, 1.0),
                .index = 1,
            },
        };
        runtime->settings()->setVirtualScreenConfig(kScreenA, splitCfg);
        const auto clearSplitGuard = qScopeGuard([&runtime]() {
            runtime->settings()->setVirtualScreenConfigs({});
            runtime->settings()->save();
        });
        QCoreApplication::processEvents();
        runtime->layoutManager()->setAssignmentEntryDirect(QStringLiteral("%1/vs:0").arg(kScreenA), 1, QString(),
                                                           autotileEntry);
        QCoreApplication::processEvents();

        const QString splitArriving = QStringLiteral("org.example.ctx|ctxSplitArrive");
        upsertDesktopMeta(QStringLiteral("ctxSplitArrive"), QStringLiteral("org.example.ctx"),
                          QRect(100, 100, 600, 500), 1);
        const QVariantMap splitVerdict = tiling->applyWindowContextEdit(splitArriving, QStringLiteral("DP-1"), {2}, {1},
                                                                        {}, {}, /*isActivityAxis=*/false);
        QCOMPARE(splitVerdict.value(QStringLiteral("action")).toString(), QStringLiteral("arrived_tiled"));
        QVERIFY(splitVerdict.value(QStringLiteral("focusArrival")).toBool());
    }

    void desktopSwitchDemoteAndRestore()
    {
        auto runtime = createHeadlessRuntime(nullptr, /*desktopCount=*/3);
        QVERIFY(runtime->init());
        runtime->start();
        const auto stopGuard = qScopeGuard([&runtime]() {
            runtime->stop();
        });

        runtime->settings()->setSnappingEnabled(true);
        runtime->settings()->setAutotileEnabled(true);
        QVERIFY(resetRules(*runtime));
        PhosphorEngineRuntime::WindowTracker* tracker = runtime->windowTracker();
        PhosphorEngineRuntime::TilingService* tiling = runtime->tilingService();
        tracker->seedScreenDesktop(kScreenA, 1);

        // Desktop 1 and desktop 2 start as Autotile so windows on both desktops become tiled.
        PhosphorZones::AssignmentEntry autotileEntry;
        autotileEntry.mode = PhosphorZones::AssignmentEntry::Autotile;
        autotileEntry.tilingAlgorithm = QStringLiteral("bsp");
        runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 1, QString(), autotileEntry);
        runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 2, QString(), autotileEntry);
        QCoreApplication::processEvents();

        auto upsertWindow = [&](const QString& instanceId, const QString& appId, const QRect& rect, int desktop,
                                bool sticky = false, bool fullscreen = false) {
            PhosphorEngine::WindowMetadata meta;
            meta.appId = appId;
            meta.title = appId;
            meta.pid = 400;
            meta.virtualDesktop = sticky ? 0 : desktop;
            meta.isSticky = sticky;
            meta.isFullscreen = fullscreen;
            meta.windowType = PhosphorProtocol::WindowType::Normal;
            meta.width = rect.width();
            meta.height = rect.height();
            meta.positionX = rect.x();
            meta.positionY = rect.y();
            meta.isResizable = true;
            meta.isMovable = true;
            runtime->windowRegistry()->upsert(instanceId, meta);
            tracker->setFrameGeometry(QStringLiteral("%1|%2").arg(appId, instanceId), rect.x(), rect.y(), rect.width(),
                                      rect.height());
        };

        // Tile a window on desktop 1 (departing desktop).
        const QString winDesktop1 = QStringLiteral("org.example.sw|swD1");
        upsertWindow(QStringLiteral("swD1"), QStringLiteral("org.example.sw"), QRect(100, 100, 800, 600), 1);
        tracker->storePreTileGeometry(winDesktop1, 100, 100, 800, 600, kScreenA, true);
        tiling->windowOpened(winDesktop1, kScreenA, 0, 0);
        QCoreApplication::processEvents();

        // Prepare windows on desktop 2: one regular tiled window, one sticky window, one fullscreen window,
        // one floating window, and one never-tiled free window.
        tracker->screenDesktopChanged(kScreenA, 2);
        QCoreApplication::processEvents();

        const QString winRestore = QStringLiteral("org.example.sw|swRestore");
        const QString winSticky = QStringLiteral("org.example.sw|swSticky");
        const QString winFullscreen = QStringLiteral("org.example.sw|swFullscreen");
        const QString winFloating = QStringLiteral("org.example.sw|swFloating");
        const QString winFree = QStringLiteral("org.example.sw|swFree");

        upsertWindow(QStringLiteral("swRestore"), QStringLiteral("org.example.sw"), QRect(120, 130, 820, 610), 2);
        upsertWindow(QStringLiteral("swSticky"), QStringLiteral("org.example.sw"), QRect(140, 140, 800, 600), 0, true);
        upsertWindow(QStringLiteral("swFullscreen"), QStringLiteral("org.example.sw"), QRect(160, 160, 800, 600), 2,
                     false, false);
        upsertWindow(QStringLiteral("swFloating"), QStringLiteral("org.example.sw"), QRect(400, 300, 700, 500), 2);
        upsertWindow(QStringLiteral("swFree"), QStringLiteral("org.example.sw"), QRect(500, 350, 640, 480), 2);

        tracker->storePreTileGeometry(winRestore, 120, 130, 820, 610, kScreenA, true);
        tracker->storePreTileGeometry(winSticky, 140, 140, 800, 600, kScreenA, true);
        tracker->storePreTileGeometry(winFullscreen, 160, 160, 800, 600, kScreenA, true);
        tracker->storePreTileGeometry(winFloating, 400, 300, 700, 500, kScreenA, true);
        tracker->storePreTileGeometry(winFree, 500, 350, 640, 480, kScreenA, true);

        tiling->windowOpened(winRestore, kScreenA, 0, 0);
        tiling->windowOpened(winSticky, kScreenA, 0, 0);
        tiling->windowOpened(winFullscreen, kScreenA, 0, 0);
        tiling->windowOpened(winFloating, kScreenA, 0, 0);
        QTRY_VERIFY(tiling->currentTilesJson(kScreenA).contains(winRestore));

        // Transition winFullscreen to fullscreen after tiling, and float winFloating so Pass 2 handles each properly.
        upsertWindow(QStringLiteral("swFullscreen"), QStringLiteral("org.example.sw"), QRect(0, 0, 2560, 1440), 2,
                     false, true);
        tracker->setWindowFloatingForScreen(winFloating, kScreenA, true);
        QTRY_VERIFY(tracker->isWindowFloating(winFloating));

        // Switch to desktop 1, reassign desktop 2 to Snapping while out of view, then switch to desktop 2.
        tracker->screenDesktopChanged(kScreenA, 1);
        QCoreApplication::processEvents();

        PhosphorZones::Layout* snapLayout = installTwoZoneLayout(*runtime, kScreenA);
        QVERIFY(snapLayout != nullptr);
        PhosphorZones::AssignmentEntry snapEntry;
        snapEntry.mode = PhosphorZones::AssignmentEntry::Snapping;
        snapEntry.snappingLayout = snapLayout->id().toString();
        runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 2, QString(), snapEntry);
        QCoreApplication::processEvents();

        tracker->screenDesktopChanged(kScreenA, 2);
        QCoreApplication::processEvents();

        QSignalSpy geomSpy(tracker, &PhosphorEngineRuntime::WindowTracker::applyGeometryRequested);
        EnginePlacementTransport transport(runtime.get());
        QVariantMap switchResult;
        int replies = 0;
        transport.callAsync(this, Interface::Tiling, QStringLiteral("applyDesktopSwitch"), {QStringList{kScreenA}},
                            [&](const TransportReply& reply) {
                                if (reply.ok && reply.count() >= 1) {
                                    switchResult = reply.argAt<QVariantMap>(0);
                                }
                                ++replies;
                            });
        QTRY_COMPARE(replies, 1);

        const QStringList demoted = switchResult.value(QStringLiteral("demotedWindowIds")).toStringList();
        const QStringList restored = switchResult.value(QStringLiteral("restoredWindowIds")).toStringList();
        const QStringList fsDemoted = switchResult.value(QStringLiteral("fullscreenDemotedWindowIds")).toStringList();
        const QStringList geoRestored = switchResult.value(QStringLiteral("geometryRestoredWindowIds")).toStringList();

        QVERIFY(demoted.contains(winDesktop1));
        QCOMPARE(restored, QStringList{winRestore});
        QCOMPARE(fsDemoted, QStringList{winFullscreen});
        QCOMPARE(geoRestored, QStringList{winRestore});

        // Sticky, floating and never-tiled free windows are excluded from restore and demote lists.
        QVERIFY(!restored.contains(winSticky));
        QVERIFY(!restored.contains(winFloating));
        QVERIFY(!restored.contains(winFree));
        QVERIFY(!demoted.contains(winSticky));

        // Exactly one pre-tile geometry restore is emitted for winRestore.
        QCOMPARE(geomSpy.count(), 1);
        QCOMPARE(geomSpy.first().at(0).toString(), winRestore);
        QCOMPARE(QRect(geomSpy.first().at(1).toInt(), geomSpy.first().at(2).toInt(), geomSpy.first().at(3).toInt(),
                       geomSpy.first().at(4).toInt()),
                 QRect(120, 130, 820, 610));
    }

    /// Desktop 1 of 4 goes, so desktop 3 is desktop 2 now. The layout state of
    /// desktop 3 follows it: the session layout switch and the allowed
    /// desktops of the layout. The known desktop ids are saved at once with
    /// the moved state, not with the debounced save.
    void desktopRemovalMovesLayoutStateAndSavesAtOnce()
    {
        FakeVirtualDesktopBackend* desktops = nullptr;
        auto runtime = createHeadlessRuntime(nullptr, 4, &desktops);
        QVERIFY(desktops != nullptr);
        QVERIFY(runtime->init());
        runtime->start();
        const auto stopGuard = qScopeGuard([&runtime]() {
            runtime->stop();
        });
        PhosphorWorkspaces::VirtualDesktopManager* manager = runtime->virtualDesktopManager();
        QVERIFY(manager != nullptr);
        QTRY_COMPARE(manager->desktopCount(), 4);

        PhosphorZones::Layout* layout = installTwoZoneLayout(*runtime, kScreenA);
        QVERIFY(layout != nullptr);
        auto* other = new PhosphorZones::Layout(QStringLiteral("Other"), runtime->layoutManager());
        runtime->layoutManager()->addLayout(other);
        PhosphorZones::LayoutRegistry* registry = runtime->layoutManager();
        runtime->settings()->setSessionOnlyLayoutSwitches(true);
        layout->setAllowedDesktops({3});
        {
            const PhosphorZones::LayoutRegistry::LayoutSwitchScope layoutSwitch(registry);
            registry->assignLayout(kScreenA, 3, QString(), other);
        }
        QVERIFY(registry->hasSessionAssignment(kScreenA, 3, QString()));

        QSignalSpy renumbered(manager, &PhosphorWorkspaces::VirtualDesktopManager::desktopsRenumbered);
        desktops->removeDesktopNow(QStringLiteral("desktop-1"));
        QTRY_COMPARE(renumbered.count(), 1);

        QVERIFY(registry->hasSessionAssignment(kScreenA, 2, QString()));
        QCOMPARE(registry->layoutForScreen(kScreenA, 2, QString()), other);
        // Desktop 3 is the old desktop 4 now, which had no switch.
        QVERIFY(!registry->hasSessionAssignment(kScreenA, 3, QString()));
        QCOMPARE(layout->allowedDesktops(), QList<int>{2});
        PhosphorEngineRuntime::WindowTracker* tracker = runtime->windowTracker();
        QCOMPARE(tracker->knownDesktopIds(),
                 (QStringList{QStringLiteral("desktop-2"), QStringLiteral("desktop-3"), QStringLiteral("desktop-4")}));
        QVERIFY(tracker->service() != nullptr);
        using Service = PhosphorPlacement::WindowTrackingService;
        QCOMPARE(tracker->service()->peekDirty()
                     & (Service::DirtyKnownDesktops | Service::DirtyWindowPlacements | Service::DirtyScrollStrips),
                 0u);
    }

    /// Reproduces the desktop-move-with-follow race: a tiled window moves from
    /// desktop 5 to desktop 6 and its metadata + windowOpened arrive before
    /// screenDesktopChanged(screen, 6). Desktop 5 must not be polluted, the
    /// eligibility API still reports false while off-context, per-output
    /// isolation holds, and switching the window's screen to desktop 6 tiles
    /// the window with its updated minimum size so float toggling works.
    void windowOpenedBeforeDesktopSwitchTilesOnTargetDesktop()
    {
        auto runtime = createHeadlessRuntime(nullptr, /*desktopCount=*/6);
        QVERIFY(runtime->init());
        runtime->start();
        const auto stopGuard = qScopeGuard([&runtime]() {
            runtime->stop();
        });

        runtime->settings()->setAutotileEnabled(true);
        QVERIFY(resetRules(*runtime));
        PhosphorEngineRuntime::WindowTracker* tracker = runtime->windowTracker();
        PhosphorEngineRuntime::TilingService* tiling = runtime->tilingService();
        tracker->seedScreenDesktop(kScreenA, 5);
        tracker->seedScreenDesktop(kScreenB, 1);

        PhosphorZones::AssignmentEntry autotileEntry;
        autotileEntry.mode = PhosphorZones::AssignmentEntry::Autotile;
        autotileEntry.tilingAlgorithm = QStringLiteral("bsp");
        runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 5, QString(), autotileEntry);
        runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 6, QString(), autotileEntry);
        runtime->layoutManager()->setAssignmentEntryDirect(kScreenB, 6, QString(), autotileEntry);
        QCoreApplication::processEvents();
        QVERIFY(runtime->screenManager()->isPanelGeometryReady());

        const QString instanceId = QStringLiteral("move-260");
        const QString appId = QStringLiteral("org.example.term");
        const QString win = QStringLiteral("%1|%2").arg(appId, instanceId);
        pushWindow(*runtime, instanceId, appId, QStringLiteral("Term"), QRect(100, 100, 800, 600), /*desktop=*/5);
        tiling->windowOpened(win, kScreenA, 200, 150);
        QTRY_VERIFY(runtime->autotileEngine()->isWindowTiled(win));
        QTRY_VERIFY(tiling->currentTilesJson(kScreenA).contains(win));

        // 1. Compositor moves window to desktop 6 and pushes metadata before desktop switch.
        pushWindow(*runtime, instanceId, appId, QStringLiteral("Term"), QRect(100, 100, 800, 600), /*desktop=*/6);
        QCoreApplication::processEvents();
        QVERIFY(!runtime->autotileEngine()->isWindowTracked(win));

        // 2. windowOpened arrives while daemon still believes screen A is on desktop 5.
        QSignalSpy tileSpy(tiling, &PhosphorEngineRuntime::TilingService::windowsTileRequested);
        QVERIFY(!tracker->isWindowEligibleForTiling(win, kScreenA));
        QCOMPARE(tracker->tilingEligibilityForOpen(win, kScreenA),
                 PhosphorEngineRuntime::WindowTracker::TilingEligibilityVerdict::OffContext);
        tiling->windowOpened(win, kScreenA, 320, 240);
        QCoreApplication::processEvents();
        QCOMPARE(tiling->pendingOffContextOpensCount(), 1);
        QVERIFY(!runtime->autotileEngine()->isWindowTracked(win));
        QCOMPARE(tileSpy.count(), 0);

        // Minimum size updates while deferred must be preserved until dispatch.
        tiling->windowMinSizeUpdated(win, 400, 300);

        // Per-output isolation: switching screen B to desktop 6 must not flush screen A's open.
        tracker->screenDesktopChanged(kScreenB, 6);
        QCoreApplication::processEvents();
        QCOMPARE(tiling->pendingOffContextOpensCount(), 1);
        QVERIFY(!runtime->autotileEngine()->isWindowTracked(win));

        // 3. screenDesktopChanged(kScreenA, 6) arrives and switches context 5 -> 6.
        tracker->screenDesktopChanged(kScreenA, 6);
        QTRY_COMPARE(tiling->pendingOffContextOpensCount(), 0);
        QTRY_VERIFY(runtime->autotileEngine()->isWindowTiled(win));
        QTRY_VERIFY(tiling->currentTilesJson(kScreenA).contains(win));
        QCOMPARE(runtime->autotileEngine()->windowMinimumSize(win), QSize(400, 300));

        // Toggling float on the newly tiled window must find it in autotile state.
        tracker->setWindowFloatingForScreen(win, kScreenA, true);
        QTRY_VERIFY(tracker->isWindowFloating(win));
        tracker->setWindowFloatingForScreen(win, kScreenA, false);
        QTRY_VERIFY(!tracker->isWindowFloating(win));
        QVERIFY(runtime->autotileEngine()->isWindowTiled(win));
    }

    /// Same race in scrolling mode and across an autotile -> scrolling desktop
    /// switch, verifying both scrolling fullscreen exemption and target-desktop
    /// placement exclusion rules are evaluated against the destination context.
    void windowOpenedBeforeDesktopSwitchScrollAndCrossMode()
    {
        auto runtime = createHeadlessRuntime(nullptr, /*desktopCount=*/6);
        QVERIFY(runtime->init());
        runtime->start();
        const auto stopGuard = qScopeGuard([&runtime]() {
            runtime->stop();
        });

        runtime->settings()->setAutotileEnabled(true);
        QVERIFY(resetRules(*runtime));
        PhosphorEngineRuntime::WindowTracker* tracker = runtime->windowTracker();
        PhosphorEngineRuntime::TilingService* tiling = runtime->tilingService();

        PhosphorZones::ScrollingTemplateStore* store = runtime->layoutManager()->scrollingTemplateStore();
        QVERIFY(store != nullptr);
        PhosphorZones::ScrollingTemplate templ;
        templ.id = QUuid::createUuid();
        templ.name = QStringLiteral("Test Scroll");
        templ.columns = {{0.5, 0}, {0.5, 1}};
        const QUuid templateId = store->saveTemplate(templ);
        QVERIFY(!templateId.isNull());
        runtime->settings()->setDefaultScrollingTemplate(templateId.toString());

        PhosphorZones::AssignmentEntry scrollEntry;
        scrollEntry.mode = PhosphorZones::AssignmentEntry::Scrolling;
        scrollEntry.scrollingTemplateLayout = templateId.toString();
        PhosphorZones::AssignmentEntry autotileEntry;
        autotileEntry.mode = PhosphorZones::AssignmentEntry::Autotile;
        autotileEntry.tilingAlgorithm = QStringLiteral("bsp");

        // Part A: Scrolling -> Scrolling on screen A (desktops 5 -> 6).
        tracker->seedScreenDesktop(kScreenA, 5);
        runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 5, QString(), scrollEntry);
        runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 6, QString(), scrollEntry);
        QCoreApplication::processEvents();

        const QString scrollWin = QStringLiteral("org.example.scroll|sc-move");
        pushWindow(*runtime, QStringLiteral("sc-move"), QStringLiteral("org.example.scroll"), QStringLiteral("Scroll"),
                   QRect(100, 100, 800, 600), /*desktop=*/5);
        tiling->windowOpened(scrollWin, kScreenA, 0, 0);
        QTRY_VERIFY(runtime->scrollEngine()->isWindowTiled(scrollWin));

        pushWindow(*runtime, QStringLiteral("sc-move"), QStringLiteral("org.example.scroll"), QStringLiteral("Scroll"),
                   QRect(100, 100, 800, 600), /*desktop=*/6);
        QCoreApplication::processEvents();
        QVERIFY(!runtime->scrollEngine()->isWindowTracked(scrollWin));

        tiling->windowOpened(scrollWin, kScreenA, 0, 0);
        QCoreApplication::processEvents();
        QCOMPARE(tiling->pendingOffContextOpensCount(), 1);
        QVERIFY(!runtime->scrollEngine()->isWindowTracked(scrollWin));

        tracker->screenDesktopChanged(kScreenA, 6);
        QTRY_COMPARE(tiling->pendingOffContextOpensCount(), 0);
        QTRY_VERIFY(runtime->scrollEngine()->isWindowTiled(scrollWin));
        QTRY_VERIFY(tiling->currentTilesJson(kScreenA).contains(scrollWin));

        // Part B: Autotile (desktop 3) -> Scrolling (desktop 4) on screen B,
        // with a normal window, a fullscreen window (exempt in scrolling) and a
        // window excluded by a desktop-4 rule.
        tracker->seedScreenDesktop(kScreenB, 3);
        runtime->layoutManager()->setAssignmentEntryDirect(kScreenB, 3, QString(), autotileEntry);
        runtime->layoutManager()->setAssignmentEntryDirect(kScreenB, 4, QString(), scrollEntry);

        PhosphorRules::Rule desk4Exclude =
            makeExcludeRule(QStringLiteral("org.example.d4blocked"), PhosphorEngineRules::ActionType::ExcludePlacement);
        desk4Exclude.match = PhosphorRules::MatchExpression::makeAll({
            desk4Exclude.match,
            PhosphorRules::MatchExpression::makeLeaf(PhosphorRules::Field::VirtualDesktop,
                                                     PhosphorRules::Operator::Equals, 4),
        });
        QVERIFY(installRules(*runtime, {desk4Exclude}));
        QCoreApplication::processEvents();

        const QString crossWin = QStringLiteral("org.example.cross|cross-1");
        const QString fsWin = QStringLiteral("org.example.fs|fs-1");
        const QString blockedWin = QStringLiteral("org.example.d4blocked|blk-1");

        pushWindow(*runtime, QStringLiteral("cross-1"), QStringLiteral("org.example.cross"), QStringLiteral("Cross"),
                   QRect(2660, 100, 800, 600), /*desktop=*/3);
        tiling->windowOpened(crossWin, kScreenB, 0, 0);
        QTRY_VERIFY(runtime->autotileEngine()->isWindowTiled(crossWin));

        // Move all three to desktop 4 while screen B is still on autotile desktop 3.
        pushWindow(*runtime, QStringLiteral("cross-1"), QStringLiteral("org.example.cross"), QStringLiteral("Cross"),
                   QRect(2660, 100, 800, 600), /*desktop=*/4);
        pushWindow(*runtime, QStringLiteral("fs-1"), QStringLiteral("org.example.fs"), QStringLiteral("FS"),
                   QRect(2560, 0, 1920, 1080), /*desktop=*/4, WindowType::Normal,
                   {{QString(MetaKey::IsFullscreen), true}});
        pushWindow(*runtime, QStringLiteral("blk-1"), QStringLiteral("org.example.d4blocked"),
                   QStringLiteral("Blocked"), QRect(2660, 100, 800, 600), /*desktop=*/4);
        QCoreApplication::processEvents();

        tiling->windowOpened(crossWin, kScreenB, 0, 0);
        tiling->windowOpened(fsWin, kScreenB, 0, 0);
        tiling->windowOpened(blockedWin, kScreenB, 0, 0);
        QCoreApplication::processEvents();
        QCOMPARE(tiling->pendingOffContextOpensCount(), 3);
        QVERIFY(!runtime->autotileEngine()->isWindowTracked(crossWin));
        QVERIFY(!runtime->autotileEngine()->isWindowTracked(fsWin));

        tracker->screenDesktopChanged(kScreenB, 4);
        QTRY_COMPARE(tiling->pendingOffContextOpensCount(), 0);
        QTRY_VERIFY(runtime->scrollEngine()->isWindowTiled(crossWin));
        QTRY_VERIFY(runtime->scrollEngine()->isWindowTracked(fsWin));
        QVERIFY(!runtime->scrollEngine()->isWindowTracked(blockedWin));
        QVERIFY(!runtime->autotileEngine()->isWindowTracked(blockedWin));
    }

    /// Verifies non-regression of structural/minimized rejection for off-context
    /// opens, cleanup on close/release, metadata return to the shown desktop,
    /// multi-desktop spans and subdivided virtual screens.
    void offContextOpenCleanupAndNonRegression()
    {
        auto runtime = createHeadlessRuntime(nullptr, /*desktopCount=*/6);
        QVERIFY(runtime->init());
        runtime->start();
        const auto stopGuard = qScopeGuard([&runtime]() {
            runtime->stop();
        });

        runtime->settings()->setAutotileEnabled(true);
        QVERIFY(resetRules(*runtime));
        PhosphorEngineRuntime::WindowTracker* tracker = runtime->windowTracker();
        PhosphorEngineRuntime::TilingService* tiling = runtime->tilingService();
        tracker->seedScreenDesktop(kScreenA, 5);

        PhosphorZones::AssignmentEntry autotileEntry;
        autotileEntry.mode = PhosphorZones::AssignmentEntry::Autotile;
        autotileEntry.tilingAlgorithm = QStringLiteral("bsp");
        runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 5, QString(), autotileEntry);
        runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 6, QString(), autotileEntry);
        QCoreApplication::processEvents();

        // 1. Structurally ineligible or minimized off-context windows are rejected immediately, never parked.
        pushWindow(*runtime, QStringLiteral("off-dlg"), QStringLiteral("org.example.dlg"), QStringLiteral("Dlg"),
                   QRect(100, 100, 800, 600), /*desktop=*/6, WindowType::Dialog);
        pushWindow(*runtime, QStringLiteral("off-min"), QStringLiteral("org.example.min"), QStringLiteral("Min"),
                   QRect(100, 100, 800, 600), /*desktop=*/6, WindowType::Normal,
                   {{QString(MetaKey::IsMinimized), true}});
        pushWindow(*runtime, QStringLiteral("off-keep"), QStringLiteral("org.example.keep"), QStringLiteral("Keep"),
                   QRect(100, 100, 800, 600), /*desktop=*/6, WindowType::Normal, {{QString(MetaKey::KeepAbove), true}});

        tiling->windowOpened(QStringLiteral("org.example.dlg|off-dlg"), kScreenA, 0, 0);
        tiling->windowOpened(QStringLiteral("org.example.min|off-min"), kScreenA, 0, 0);
        tiling->windowOpened(QStringLiteral("org.example.keep|off-keep"), kScreenA, 0, 0);
        QCOMPARE(tiling->pendingOffContextOpensCount(), 0);

        // 2. Closing or releasing a parked off-context open clears it so a later switch never tiles it.
        const QString closedWin = QStringLiteral("org.example.app|off-closed");
        const QString releasedWin = QStringLiteral("org.example.app|off-released");
        pushWindow(*runtime, QStringLiteral("off-closed"), QStringLiteral("org.example.app"), QStringLiteral("Closed"),
                   QRect(100, 100, 800, 600), /*desktop=*/6);
        pushWindow(*runtime, QStringLiteral("off-released"), QStringLiteral("org.example.app"),
                   QStringLiteral("Released"), QRect(100, 100, 800, 600), /*desktop=*/6);
        tiling->windowOpened(closedWin, kScreenA, 0, 0);
        tiling->windowOpened(releasedWin, kScreenA, 0, 0);
        QCOMPARE(tiling->pendingOffContextOpensCount(), 2);

        tiling->windowClosed(closedWin);
        tiling->releaseWindowTracking(releasedWin);
        QCOMPARE(tiling->pendingOffContextOpensCount(), 0);

        // 3. A deferred open whose metadata moves back to the currently shown desktop flushes immediately.
        const QString retWin = QStringLiteral("org.example.app|off-return");
        pushWindow(*runtime, QStringLiteral("off-return"), QStringLiteral("org.example.app"), QStringLiteral("Ret"),
                   QRect(100, 100, 800, 600), /*desktop=*/6);
        tiling->windowOpened(retWin, kScreenA, 0, 0);
        QCOMPARE(tiling->pendingOffContextOpensCount(), 1);
        pushWindow(*runtime, QStringLiteral("off-return"), QStringLiteral("org.example.app"), QStringLiteral("Ret"),
                   QRect(100, 100, 800, 600), /*desktop=*/5);
        QTRY_COMPARE(tiling->pendingOffContextOpensCount(), 0);
        QTRY_VERIFY(runtime->autotileEngine()->isWindowTiled(retWin));

        // 4. Multi-desktop span {4, 6} arriving while on desktop 5 flushes when switching to desktop 6.
        const QString spanWin = QStringLiteral("org.example.app|off-span");
        pushWindow(*runtime, QStringLiteral("off-span"), QStringLiteral("org.example.app"), QStringLiteral("Span"),
                   QRect(100, 100, 800, 600), /*desktop=*/4, WindowType::Normal,
                   {{QString(MetaKey::VirtualDesktops), QVariantList{4, 6}}});
        tiling->windowOpened(spanWin, kScreenA, 0, 0);
        QCOMPARE(tiling->pendingOffContextOpensCount(), 1);

        tracker->screenDesktopChanged(kScreenA, 6);
        QTRY_COMPARE(tiling->pendingOffContextOpensCount(), 0);
        QTRY_VERIFY(runtime->autotileEngine()->isWindowTiled(spanWin));
        QVERIFY(!runtime->autotileEngine()->isWindowTracked(closedWin));
        QVERIFY(!runtime->autotileEngine()->isWindowTracked(releasedWin));

        // 5. Subdivided virtual screen flushes its deferred open when the physical output switches desktops.
        PhosphorScreens::VirtualScreenConfig splitCfg;
        splitCfg.physicalScreenId = kScreenA;
        splitCfg.screens = {
            PhosphorScreens::VirtualScreenDef{
                .id = QStringLiteral("%1/vs:0").arg(kScreenA),
                .physicalScreenId = kScreenA,
                .displayName = QStringLiteral("Left"),
                .region = QRectF(0.0, 0.0, 0.5, 1.0),
                .index = 0,
            },
            PhosphorScreens::VirtualScreenDef{
                .id = QStringLiteral("%1/vs:1").arg(kScreenA),
                .physicalScreenId = kScreenA,
                .displayName = QStringLiteral("Right"),
                .region = QRectF(0.5, 0.0, 0.5, 1.0),
                .index = 1,
            },
        };
        runtime->settings()->setVirtualScreenConfig(kScreenA, splitCfg);
        const auto clearSplitGuard = qScopeGuard([&runtime]() {
            runtime->settings()->setVirtualScreenConfigs({});
            runtime->settings()->save();
        });
        QCoreApplication::processEvents();
        const QString vs0 = QStringLiteral("%1/vs:0").arg(kScreenA);
        runtime->layoutManager()->setAssignmentEntryDirect(vs0, 5, QString(), autotileEntry);
        runtime->layoutManager()->setAssignmentEntryDirect(vs0, 6, QString(), autotileEntry);
        QCoreApplication::processEvents();

        const QString vsWin = QStringLiteral("org.example.app|off-vs");
        pushWindow(*runtime, QStringLiteral("off-vs"), QStringLiteral("org.example.app"), QStringLiteral("VS"),
                   QRect(100, 100, 600, 500), /*desktop=*/5);
        tiling->windowOpened(vsWin, vs0, 0, 0);
        QCOMPARE(tiling->pendingOffContextOpensCount(), 1);

        tracker->screenDesktopChanged(kScreenA, 5);
        QTRY_COMPARE(tiling->pendingOffContextOpensCount(), 0);
        QTRY_VERIFY(runtime->autotileEngine()->isWindowTiled(vsWin));
        QCOMPARE(runtime->autotileEngine()->screenForTrackedWindow(vsWin), vs0);
    }

    /// Verifies that parked off-context opens resolve their live effective
    /// screen across screen moves, physical/connector opens on a split screen,
    /// and virtual-screen split/unsplit transitions while parked.
    void offContextOpenScreenMoveAndVirtualScreenTransitions()
    {
        auto runtime = createHeadlessRuntime(nullptr, /*desktopCount=*/6);
        QVERIFY(runtime->init());
        runtime->start();
        const auto stopGuard = qScopeGuard([&runtime]() {
            runtime->stop();
        });

        runtime->settings()->setAutotileEnabled(true);
        QVERIFY(resetRules(*runtime));
        PhosphorEngineRuntime::WindowTracker* tracker = runtime->windowTracker();
        PhosphorEngineRuntime::TilingService* tiling = runtime->tilingService();
        tracker->seedScreenDesktop(kScreenA, 5);
        tracker->seedScreenDesktop(kScreenB, 5);

        PhosphorZones::AssignmentEntry autotileEntry;
        autotileEntry.mode = PhosphorZones::AssignmentEntry::Autotile;
        autotileEntry.tilingAlgorithm = QStringLiteral("bsp");
        runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 5, QString(), autotileEntry);
        runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 6, QString(), autotileEntry);
        runtime->layoutManager()->setAssignmentEntryDirect(kScreenB, 5, QString(), autotileEntry);
        runtime->layoutManager()->setAssignmentEntryDirect(kScreenB, 6, QString(), autotileEntry);
        QCoreApplication::processEvents();

        // 1. Window parked for screen A moves onto screen B while parked:
        //    switching screen A must not flush it; switching screen B tiles it on screen B.
        const QString movedWin = QStringLiteral("org.example.app|off-screen-move");
        pushWindow(*runtime, QStringLiteral("off-screen-move"), QStringLiteral("org.example.app"),
                   QStringLiteral("Moved"), QRect(100, 100, 800, 600), /*desktop=*/6);
        tiling->windowOpened(movedWin, kScreenA, 0, 0);
        QCOMPARE(tiling->pendingOffContextOpensCount(), 1);

        // Move window geometry onto screen B (2560..4480) while still parked on desktop 6.
        pushWindow(*runtime, QStringLiteral("off-screen-move"), QStringLiteral("org.example.app"),
                   QStringLiteral("Moved"), QRect(2700, 100, 800, 600), /*desktop=*/6);
        tracker->screenDesktopChanged(kScreenA, 6);
        QCoreApplication::processEvents();
        QCOMPARE(tiling->pendingOffContextOpensCount(), 1);
        QVERIFY(!runtime->autotileEngine()->isWindowTracked(movedWin));

        tracker->screenDesktopChanged(kScreenB, 6);
        QTRY_COMPARE(tiling->pendingOffContextOpensCount(), 0);
        QTRY_VERIFY(runtime->autotileEngine()->isWindowTiled(movedWin));
        QCOMPARE(runtime->autotileEngine()->screenForTrackedWindow(movedWin), kScreenB);

        // 2. Window parked on unsubdivided kScreenA; monitor is split into vs:0/vs:1 while parked.
        const QString splitWhileParkedWin = QStringLiteral("org.example.app|off-split-parked");
        pushWindow(*runtime, QStringLiteral("off-split-parked"), QStringLiteral("org.example.app"),
                   QStringLiteral("SplitParked"), QRect(100, 100, 600, 500), /*desktop=*/5);
        tiling->windowOpened(splitWhileParkedWin, kScreenA, 0, 0);
        QCOMPARE(tiling->pendingOffContextOpensCount(), 1);

        const QString vs0 = QStringLiteral("%1/vs:0").arg(kScreenA);
        const QString vs1 = QStringLiteral("%1/vs:1").arg(kScreenA);
        PhosphorScreens::VirtualScreenConfig splitCfg;
        splitCfg.physicalScreenId = kScreenA;
        splitCfg.screens = {
            PhosphorScreens::VirtualScreenDef{
                .id = vs0,
                .physicalScreenId = kScreenA,
                .displayName = QStringLiteral("Left"),
                .region = QRectF(0.0, 0.0, 0.5, 1.0),
                .index = 0,
            },
            PhosphorScreens::VirtualScreenDef{
                .id = vs1,
                .physicalScreenId = kScreenA,
                .displayName = QStringLiteral("Right"),
                .region = QRectF(0.5, 0.0, 0.5, 1.0),
                .index = 1,
            },
        };
        runtime->settings()->setVirtualScreenConfig(kScreenA, splitCfg);
        const auto clearSplitGuard = qScopeGuard([&runtime]() {
            runtime->settings()->setVirtualScreenConfigs({});
            runtime->settings()->save();
        });
        QCoreApplication::processEvents();
        runtime->layoutManager()->setAssignmentEntryDirect(vs0, 5, QString(), autotileEntry);
        runtime->layoutManager()->setAssignmentEntryDirect(vs0, 6, QString(), autotileEntry);
        runtime->layoutManager()->setAssignmentEntryDirect(vs1, 5, QString(), autotileEntry);
        runtime->layoutManager()->setAssignmentEntryDirect(vs1, 6, QString(), autotileEntry);
        QCoreApplication::processEvents();

        // 3. Physical connector open ("DP-1") on an already-subdivided screen resolves to vs:1 by frame center.
        const QString physOnSplitWin = QStringLiteral("org.example.app|off-phys-split");
        pushWindow(*runtime, QStringLiteral("off-phys-split"), QStringLiteral("org.example.app"),
                   QStringLiteral("PhysSplit"), QRect(1400, 100, 600, 500), /*desktop=*/5);
        tiling->windowOpened(physOnSplitWin, QStringLiteral("DP-1"), 0, 0);
        QCOMPARE(tiling->pendingOffContextOpensCount(), 2);

        tracker->screenDesktopChanged(kScreenA, 5);
        QTRY_COMPARE(tiling->pendingOffContextOpensCount(), 0);
        QTRY_VERIFY(runtime->autotileEngine()->isWindowTiled(splitWhileParkedWin));
        QCOMPARE(runtime->autotileEngine()->screenForTrackedWindow(splitWhileParkedWin), vs0);
        QTRY_VERIFY(runtime->autotileEngine()->isWindowTiled(physOnSplitWin));
        QCOMPARE(runtime->autotileEngine()->screenForTrackedWindow(physOnSplitWin), vs1);

        // 4. Window parked with vs:0 while subdivided, then monitor un-splits back to kScreenA before flush.
        const QString unsplitWin = QStringLiteral("org.example.app|off-unsplit");
        pushWindow(*runtime, QStringLiteral("off-unsplit"), QStringLiteral("org.example.app"),
                   QStringLiteral("Unsplit"), QRect(100, 100, 600, 500), /*desktop=*/6);
        tiling->windowOpened(unsplitWin, vs0, 0, 0);
        QCOMPARE(tiling->pendingOffContextOpensCount(), 1);

        runtime->settings()->setVirtualScreenConfigs({});
        runtime->settings()->save();
        QCoreApplication::processEvents();

        tracker->screenDesktopChanged(kScreenA, 6);
        QTRY_COMPARE(tiling->pendingOffContextOpensCount(), 0);
        QTRY_VERIFY(runtime->autotileEngine()->isWindowTiled(unsplitWin));
        QCOMPARE(runtime->autotileEngine()->screenForTrackedWindow(unsplitWin), kScreenA);
    }

    /// Verifies cross-engine membership release preserving parked opens,
    /// activity switch flushing off-activity opens, and desktop renumbering
    /// suppressing premature flushes until reseed completes.
    void offContextOpenMembershipReleaseAndActivityAndRenumber()
    {
        // Part A: Activity switch flushes an off-activity parked open.
        {
            FakeActivityBackend* activities = nullptr;
            auto runtime = createHeadlessRuntime(nullptr, /*desktopCount=*/2, nullptr, &activities,
                                                 {QStringLiteral("act-1"), QStringLiteral("act-2")});
            QVERIFY(activities != nullptr);
            QVERIFY(runtime->init());
            runtime->start();
            const auto stopGuard = qScopeGuard([&runtime]() {
                runtime->stop();
            });

            runtime->settings()->setAutotileEnabled(true);
            QVERIFY(resetRules(*runtime));
            PhosphorEngineRuntime::WindowTracker* tracker = runtime->windowTracker();
            PhosphorEngineRuntime::TilingService* tiling = runtime->tilingService();
            tracker->seedScreenDesktop(kScreenA, 1);

            PhosphorZones::AssignmentEntry autotileEntry;
            autotileEntry.mode = PhosphorZones::AssignmentEntry::Autotile;
            autotileEntry.tilingAlgorithm = QStringLiteral("bsp");
            runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 1, QStringLiteral("act-1"), autotileEntry);
            runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 1, QStringLiteral("act-2"), autotileEntry);
            QCoreApplication::processEvents();

            const QString actWin = QStringLiteral("org.example.act|off-act");
            tracker->setWindowMetadata(QStringLiteral("off-act"), QStringLiteral("org.example.act"),
                                       QStringLiteral("org.example.act"), QStringLiteral("Act"), QString(), 100, 1,
                                       QStringLiteral("act-2"), static_cast<int>(WindowType::Normal),
                                       {{QString(MetaKey::Width), 800},
                                        {QString(MetaKey::Height), 600},
                                        {QString(MetaKey::PositionX), 100},
                                        {QString(MetaKey::PositionY), 100}});
            tracker->setFrameGeometry(actWin, 100, 100, 800, 600);
            tiling->windowOpened(actWin, kScreenA, 0, 0);
            QCoreApplication::processEvents();
            QCOMPARE(tiling->pendingOffContextOpensCount(), 1);
            QVERIFY(!runtime->autotileEngine()->isWindowTracked(actWin));

            activities->setCurrentActivityNow(QStringLiteral("act-2"));
            QTRY_COMPARE(tiling->pendingOffContextOpensCount(), 0);
            QTRY_VERIFY(runtime->autotileEngine()->isWindowTiled(actWin));
        }

        // Part B: Internal per-engine membership release preserves a parked open for the destination desktop,
        // and desktop removal/renumbering flushes successor-desktop opens after reseed while keeping
        // still-off-context opens parked.
        {
            FakeVirtualDesktopBackend* desktops = nullptr;
            auto runtime = createHeadlessRuntime(nullptr, /*desktopCount=*/4, &desktops);
            QVERIFY(desktops != nullptr);
            QVERIFY(runtime->init());
            runtime->start();
            const auto stopGuard = qScopeGuard([&runtime]() {
                runtime->stop();
            });
            QTRY_COMPARE(runtime->virtualDesktopManager()->desktopCount(), 4);

            runtime->settings()->setAutotileEnabled(true);
            QVERIFY(resetRules(*runtime));
            PhosphorEngineRuntime::WindowTracker* tracker = runtime->windowTracker();
            PhosphorEngineRuntime::TilingService* tiling = runtime->tilingService();
            tracker->seedScreenDesktop(kScreenA, 1);

            PhosphorZones::AssignmentEntry autotileEntry;
            autotileEntry.mode = PhosphorZones::AssignmentEntry::Autotile;
            autotileEntry.tilingAlgorithm = QStringLiteral("bsp");
            runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 0, QString(), autotileEntry);
            QCoreApplication::processEvents();

            // 1. Cross-context internal per-engine membership release must preserve a parked open for the
            //    same window: winCross is held on background desktop 1 (span {1, 3}), parked as off-context
            //    while kScreenA is on desktop 2, then shrinks to {3}. The internal release from desktop 1
            //    (owner != nullptr) must leave the parked open intact so switching to desktop 3 tiles it.
            const QString winCross = QStringLiteral("org.example.ren|ren-cross");
            pushWindow(*runtime, QStringLiteral("ren-cross"), QStringLiteral("org.example.ren"),
                       QStringLiteral("Cross"), QRect(100, 100, 800, 600), /*desktop=*/1, WindowType::Normal,
                       {{QString(MetaKey::VirtualDesktops), QVariantList{1, 3}}});
            tiling->windowOpened(winCross, kScreenA, 0, 0);
            QTRY_VERIFY(runtime->autotileEngine()->isWindowTiled(winCross));

            tracker->screenDesktopChanged(kScreenA, 2);
            QCoreApplication::processEvents();
            tiling->windowOpened(winCross, kScreenA, 0, 0);
            QCOMPARE(tiling->pendingOffContextOpensCount(), 1);

            // Shrink span {1, 3} -> {3}: reconcileWindowMembership releases winCross from desktop 1 via
            // releaseWindowTrackingVia(winCross, autotileEngine), which must keep its parked open.
            pushWindow(*runtime, QStringLiteral("ren-cross"), QStringLiteral("org.example.ren"),
                       QStringLiteral("Cross"), QRect(100, 100, 800, 600), /*desktop=*/3);
            QCoreApplication::processEvents();
            QVERIFY(!runtime->autotileEngine()->isWindowTracked(winCross));
            QCOMPARE(tiling->pendingOffContextOpensCount(), 1);

            // 2. Desktop removal/renumbering: park winOn4 on desktop 4 while kScreenA is on desktop 2.
            //    Removing desktop 2 makes desktop 3 (winCross) the successor desktop 2 shown on kScreenA,
            //    and remaps desktop 4 (winOn4) to desktop 3 (still off-context).
            const QString winOn4 = QStringLiteral("org.example.ren|ren-d4");
            pushWindow(*runtime, QStringLiteral("ren-d4"), QStringLiteral("org.example.ren"), QStringLiteral("D4"),
                       QRect(100, 100, 800, 600), /*desktop=*/4);
            tiling->windowOpened(winOn4, kScreenA, 0, 0);
            QCOMPARE(tiling->pendingOffContextOpensCount(), 2);

            QSignalSpy renumbered(runtime->virtualDesktopManager(),
                                  &PhosphorWorkspaces::VirtualDesktopManager::desktopsRenumbered);
            desktops->removeDesktopNow(QStringLiteral("desktop-2"));
            QTRY_COMPARE(renumbered.count(), 1);

            // winCross (remapped 3 -> 2) flushes and tiles after reseed; winOn4 (remapped 4 -> 3) stays parked.
            QTRY_VERIFY(runtime->autotileEngine()->isWindowTiled(winCross));
            QCOMPARE(tiling->pendingOffContextOpensCount(), 1);
            QVERIFY(!runtime->autotileEngine()->isWindowTracked(winOn4));

            tracker->screenDesktopChanged(kScreenA, 3);
            QTRY_COMPARE(tiling->pendingOffContextOpensCount(), 0);
            QTRY_VERIFY(runtime->autotileEngine()->isWindowTiled(winOn4));
        }
    }

    /// Verifies non-fullscreen transient rejection while off-context, capacity
    /// eviction at kMaxPendingOpens, and cleanup via pruneStaleFloatBroadcasts,
    /// onTrackedWindowDestroyed and clearEngine.
    void offContextOpenTransientCapacityAndCleanupPaths()
    {
        auto runtime = createHeadlessRuntime(nullptr, /*desktopCount=*/6);
        QVERIFY(runtime->init());
        runtime->start();
        const auto stopGuard = qScopeGuard([&runtime]() {
            runtime->stop();
        });

        runtime->settings()->setAutotileEnabled(true);
        QVERIFY(resetRules(*runtime));
        PhosphorEngineRuntime::WindowTracker* tracker = runtime->windowTracker();
        PhosphorEngineRuntime::TilingService* tiling = runtime->tilingService();
        tracker->seedScreenDesktop(kScreenA, 5);

        PhosphorZones::AssignmentEntry autotileEntry;
        autotileEntry.mode = PhosphorZones::AssignmentEntry::Autotile;
        autotileEntry.tilingAlgorithm = QStringLiteral("bsp");
        runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 5, QString(), autotileEntry);
        runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 6, QString(), autotileEntry);
        QCoreApplication::processEvents();

        // 1. Non-fullscreen transient off-context window is rejected immediately as Ineligible.
        const QString transientWin = QStringLiteral("org.example.tr|off-tr");
        pushWindow(*runtime, QStringLiteral("off-tr"), QStringLiteral("org.example.tr"), QStringLiteral("Transient"),
                   QRect(100, 100, 800, 600), /*desktop=*/6, WindowType::Normal,
                   {{QString(MetaKey::IsTransient), true}});
        QCOMPARE(tracker->tilingEligibilityForOpen(transientWin, kScreenA),
                 PhosphorEngineRuntime::WindowTracker::TilingEligibilityVerdict::Ineligible);
        tiling->windowOpened(transientWin, kScreenA, 0, 0);
        QCOMPARE(tiling->pendingOffContextOpensCount(), 0);

        // 2. Cleanup via onTrackedWindowDestroyed and pruneStaleFloatBroadcasts.
        const QString destroyedWin = QStringLiteral("org.example.app|off-destroy");
        const QString prunedWin = QStringLiteral("org.example.app|off-prune");
        const QString keptWin = QStringLiteral("org.example.app|off-keep-alive");
        pushWindow(*runtime, QStringLiteral("off-destroy"), QStringLiteral("org.example.app"), QStringLiteral("D"),
                   QRect(100, 100, 800, 600), /*desktop=*/6);
        pushWindow(*runtime, QStringLiteral("off-prune"), QStringLiteral("org.example.app"), QStringLiteral("P"),
                   QRect(100, 100, 800, 600), /*desktop=*/6);
        pushWindow(*runtime, QStringLiteral("off-keep-alive"), QStringLiteral("org.example.app"), QStringLiteral("K"),
                   QRect(100, 100, 800, 600), /*desktop=*/6);
        tiling->windowOpened(destroyedWin, kScreenA, 0, 0);
        tiling->windowOpened(prunedWin, kScreenA, 0, 0);
        tiling->windowOpened(keptWin, kScreenA, 0, 0);
        QCOMPARE(tiling->pendingOffContextOpensCount(), 3);

        tiling->onTrackedWindowDestroyed(destroyedWin);
        QCOMPARE(tiling->pendingOffContextOpensCount(), 2);

        tiling->pruneStaleFloatBroadcasts({QStringLiteral("off-keep-alive")});
        QCOMPARE(tiling->pendingOffContextOpensCount(), 1);
        tiling->windowClosed(keptWin);
        QCOMPARE(tiling->pendingOffContextOpensCount(), 0);

        // 3. Capacity eviction at pendingWindowOpensCapacity(): oldest entry is dropped.
        const int cap = PhosphorEngineRuntime::TilingService::pendingWindowOpensCapacity();
        for (int i = 0; i <= cap; ++i) {
            const QString inst = QStringLiteral("cap-%1").arg(i);
            const QString wid = QStringLiteral("org.example.cap|%1").arg(inst);
            pushWindow(*runtime, inst, QStringLiteral("org.example.cap"), inst, QRect(100, 100, 800, 600),
                       /*desktop=*/6);
            tiling->windowOpened(wid, kScreenA, 0, 0);
        }
        QCOMPARE(tiling->pendingOffContextOpensCount(), cap);
        // Pruning all except cap-0 and cap-<cap> leaves only cap-<cap>, proving cap-0 was evicted.
        tiling->pruneStaleFloatBroadcasts({QStringLiteral("cap-0"), QStringLiteral("cap-%1").arg(cap)});
        QCOMPARE(tiling->pendingOffContextOpensCount(), 1);

        // 4. clearEngine clears remaining deferred off-context opens.
        tiling->clearEngine();
        QCOMPARE(tiling->pendingOffContextOpensCount(), 0);
    }
};

QTEST_MAIN(TestEnginePolicy)
#include "test_engine_policy.moc"
