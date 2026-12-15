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
#include <QJsonDocument>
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

std::unique_ptr<EngineRuntime> createHeadlessRuntime()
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
    platform.physicalScreens = std::make_unique<FakePhysicalScreenSource>(QVector<PhysicalScreen>{screenA, screenB});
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
};

QTEST_MAIN(TestEnginePolicy)
#include "test_engine_policy.moc"
