// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorCompositor/IPlacementTransport.h>
#include <PhosphorEngine/WindowRegistry.h>
#include <PhosphorEngineRules/ActionTypes.h>
#include <PhosphorEngineRules/MatchFields.h>
#include <PhosphorEngineRules/Registration.h>
#include <PhosphorEngineRuntime/EnginePlacementTransport.h>
#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/RuleService.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/ShortcutManager.h>
#include <PhosphorEngineRuntime/SnapService.h>
#include <PhosphorEngineRuntime/TilingService.h>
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
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/Zone.h>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRect>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QUuid>
#include <QtTest/QtTest>

#include <memory>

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

std::unique_ptr<EngineRuntime> createHeadlessRuntime(FakePhysicalScreenSource** outScreenSource = nullptr)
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
};

QTEST_MAIN(TestEnginePolicy)
#include "test_engine_policy.moc"
