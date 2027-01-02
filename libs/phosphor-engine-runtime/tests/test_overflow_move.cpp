// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "parted_test_main.h"

#include <PhosphorEngine/AutotileContractTypes.h>
#include <PhosphorEngine/EngineTypes.h>
#include <PhosphorEngine/GeometryUtils.h>
#include <PhosphorEngine/NavigationContext.h>
#include <PhosphorEngine/PlacementEngineBase.h>
#include <PhosphorEngine/WindowPlacement.h>
#include <PhosphorPlacement/WindowTrackingService.h>
#include <PhosphorEngineRules/ActionParams.h>
#include <PhosphorEngineRules/ActionTypes.h>
#include <PhosphorEngineRules/MatchFields.h>
#include <PhosphorEngineRules/Registration.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/Constants.h>
#include <PhosphorEngineRuntime/DragResolver.h>
#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/LayoutService.h>
#include <PhosphorEngineRuntime/RuleService.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/SettingsService.h>
#include <PhosphorEngineRuntime/SnapService.h>
#include <PhosphorEngineRuntime/TilingService.h>
#include <PhosphorEngineRuntime/WindowTracker.h>
#include <PhosphorLayer/ILayerShellTransport.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorProtocol/ServiceConstants.h>
#include <PhosphorProtocol/WindowTypeEnum.h>
#include <PhosphorProtocol/WindowTypes.h>
#include <PhosphorRules/FieldRegistry.h>
#include <PhosphorRules/MatchExpression.h>
#include <PhosphorRules/Rule.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorScreens/IPhysicalScreenSource.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorScreens/VirtualScreen.h>
#include <PhosphorSnapEngine/SnapEngine.h>
#include <PhosphorWorkspaces/IActivityBackend.h>
#include <PhosphorWorkspaces/IVirtualDesktopBackend.h>
#include <PhosphorWorkspaces/VirtualDesktopManager.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/LayoutUtils.h>
#include <PhosphorZones/Zone.h>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRect>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QUuid>
#include <QtTest/QtTest>

#include <array>
#include <cmath>
#include <functional>
#include <memory>
#include <ranges>
#include <utility>

namespace OverflowMoveTest {

using PhosphorEngine::AutotileConfig;
using PhosphorEngine::AutotileOverflowBehavior;
using PhosphorEngine::SnappingOverflowBehavior;
using PhosphorEngineRuntime::EngineRuntime;
using PhosphorEngineRuntime::Settings;
using PhosphorEngineRuntime::SettingsService;
using PhosphorEngineRuntime::WindowTracker;
using PhosphorProtocol::WindowType;
using PhosphorScreens::IPhysicalScreenSource;
using PhosphorScreens::PhysicalScreen;
namespace MetaKey = PhosphorProtocol::Service::WindowMetadataKey;

const QString kScreenA = QStringLiteral("Acme:DisplayA:1001");
const QString kScreenB = QStringLiteral("Acme:DisplayB:2002");

QString desktopId(int n)
{
    return QStringLiteral("desktop-%1").arg(n);
}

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

    void removeScreen(const QString& identifier)
    {
        for (qsizetype i = 0; i < m_screens.size(); ++i) {
            if (m_screens.at(i).identifier == identifier) {
                const PhysicalScreen removed = m_screens.takeAt(i);
                Q_EMIT screenRemoved(removed);
                return;
            }
        }
    }

    /// A second output of the same model gives the first one a new identifier, before it is there.
    void setIdentifier(const QString& name, const QString& identifier)
    {
        for (PhysicalScreen& screen : m_screens) {
            if (screen.name == name) {
                screen.identifier = identifier;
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

class RemovableDesktopBackend final : public PhosphorWorkspaces::IVirtualDesktopBackend
{
public:
    explicit RemovableDesktopBackend(int count)
    {
        for (int i = 1; i <= count; ++i) {
            m_snapshot.desktops.append(PhosphorWorkspaces::DesktopEntry{.position = i - 1,
                                                                        .id = desktopId(i),
                                                                        .name = QStringLiteral("Desktop %1").arg(i)});
        }
        m_snapshot.currentId = desktopId(1);
        m_snapshot.rows = 1;
    }

    bool removeDesktopNow(const QString& id)
    {
        qsizetype removedAt = -1;
        for (qsizetype i = 0; i < m_snapshot.desktops.size(); ++i) {
            if (m_snapshot.desktops.at(i).id == id) {
                removedAt = i;
            }
        }
        if (removedAt < 0) {
            return false;
        }
        m_snapshot.desktops.removeAt(removedAt);
        if (m_snapshot.currentId == id && !m_snapshot.desktops.isEmpty()) {
            m_snapshot.currentId = m_snapshot.desktops.value(qMin(removedAt, m_snapshot.desktops.size() - 1)).id;
        }
        for (qsizetype i = removedAt; i < m_snapshot.desktops.size(); ++i) {
            m_snapshot.desktops[i].position = int(i);
            Q_EMIT desktopDataChanged(m_snapshot.desktops.at(i).id, int(i), m_snapshot.desktops.at(i).name);
        }
        Q_EMIT desktopRemoved(id);
        Q_EMIT countChanged(int(m_snapshot.desktops.size()));
        return true;
    }

    QString currentDesktopId() const
    {
        return m_snapshot.currentId;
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
            done(std::optional<Snapshot>(m_snapshot));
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

class LateActivityBackend final : public PhosphorWorkspaces::IActivityBackend
{
    Q_OBJECT
public:
    void connectToSource() override
    {
    }
    bool isRunning() const override
    {
        return !m_current.isEmpty();
    }
    QString currentActivity() const override
    {
        return m_current;
    }
    QStringList activities() const override
    {
        return m_activities;
    }
    QString activityName(const QString& id) const override
    {
        return id;
    }
    QString activityIcon(const QString&) const override
    {
        return {};
    }
    void enter(const QString& activity)
    {
        if (activity == m_current) {
            return;
        }
        const bool starts = m_current.isEmpty();
        m_current = activity;
        if (starts) {
            Q_EMIT runningChanged(true);
        } else {
            Q_EMIT currentActivityChanged(activity);
        }
    }

private:
    QString m_current;
    QStringList m_activities{QStringLiteral("home"), QStringLiteral("work")};
};

struct World
{
    FakePhysicalScreenSource* screenSource = nullptr;
    RemovableDesktopBackend* desktops = nullptr;
    LateActivityBackend* activities = nullptr;
    std::unique_ptr<EngineRuntime> runtime;
    bool started = false;

    static PhysicalScreen screenA()
    {
        return PhysicalScreen{
            .name = QStringLiteral("DP-1"),
            .identifier = kScreenA,
            .geometry = QRect(0, 0, 2560, 1440),
            .qscreen = nullptr,
        };
    }

    explicit World(int screenCount = 2, int desktopCount = 2, bool isScreenAAway = false, bool withActivities = false)
    {
        QVector<PhysicalScreen> screens;
        if (!isScreenAAway) {
            screens.append(screenA());
        }
        if (screenCount >= 2) {
            screens.append(PhysicalScreen{
                .name = QStringLiteral("DP-2"),
                .identifier = kScreenB,
                .geometry = QRect(2560, 0, 1920, 1080),
                .qscreen = nullptr,
            });
        }

        EngineRuntime::Platform platform;
        platform.layerShell = std::make_unique<StubLayerShellTransport>();
        auto src = std::make_unique<FakePhysicalScreenSource>(screens);
        screenSource = src.get();
        platform.physicalScreens = std::move(src);

        auto desk = std::make_unique<RemovableDesktopBackend>(desktopCount);
        desktops = desk.get();
        platform.desktops = std::move(desk);
        if (withActivities) {
            auto act = std::make_unique<LateActivityBackend>();
            activities = act.get();
            platform.activities = std::move(act);
        }
        platform.useGeometrySensors = false;
        platform.discoverModePlugins = true;
        platform.hostCapabilities = {QStringLiteral("zones"), QStringLiteral("tiling"), QStringLiteral("scrolling"),
                                     QStringLiteral("drag-insert")};
#ifdef PHOSPHOR_CORE_MODE_PLUGIN_DIR
        platform.pluginSearchDirs = {QStringLiteral(PHOSPHOR_CORE_MODE_PLUGIN_DIR)};
#else
        platform.modePlugins = EngineRuntime::defaultBuiltInModePlugins();
#endif
        runtime = std::make_unique<EngineRuntime>(std::move(platform));
    }

    ~World()
    {
        if (started) {
            runtime->stop();
        }
    }

    bool start()
    {
        if (!runtime->init()) {
            return false;
        }
        runtime->start();
        started = true;
        for (const PhysicalScreen& screen : screenSource->screens()) {
            runtime->windowTracker()->seedScreenDesktop(screen.identifier, 1);
        }
        return runtime->ruleService()->setAllRules(QStringLiteral("{\"rules\":[]}"));
    }

    PhosphorSnapEngine::SnapEngine* snap() const
    {
        return runtime->windowTracker()->snapEngine();
    }

    void assignAutotile(const QString& screenId, const QString& algorithmId = QStringLiteral("bsp")) const
    {
        PhosphorZones::AssignmentEntry entry;
        entry.mode = PhosphorZones::AssignmentEntry::Autotile;
        entry.tilingAlgorithm = algorithmId;
        runtime->layoutManager()->setAssignmentEntryDirect(screenId, 0, QString(), entry);
        QCoreApplication::processEvents();
    }

    void assignTiling(const QString& screenId, bool isScrolling) const
    {
        if (isScrolling) {
            assignScrolling(screenId);
        } else {
            assignAutotile(screenId);
        }
    }

    void assignScrolling(const QString& screenId) const
    {
        PhosphorZones::AssignmentEntry entry;
        entry.mode = PhosphorZones::AssignmentEntry::Scrolling;
        runtime->layoutManager()->setAssignmentEntryDirect(screenId, 0, QString(), entry);
        QCoreApplication::processEvents();
    }

    PhosphorZones::Layout* assignTwoZoneSnapping(const QString& screenId, bool layoutAutoAssign = false) const
    {
        auto* registry = runtime->layoutManager();
        auto* layout = new PhosphorZones::Layout(QStringLiteral("Two Halves %1").arg(screenId), registry);
        layout->setAutoAssign(layoutAutoAssign);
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

    QString pushWindow(const QString& instanceId, const QString& appId, const QRect& frame, int desktop = 1,
                       bool sticky = false) const
    {
        QVariantMap extended;
        extended.insert(QString(MetaKey::Width), frame.width());
        extended.insert(QString(MetaKey::Height), frame.height());
        extended.insert(QString(MetaKey::PositionX), frame.x());
        extended.insert(QString(MetaKey::PositionY), frame.y());
        runtime->windowTracker()->setWindowMetadata(instanceId, appId, appId, instanceId, QString(), 100, desktop,
                                                    QString(), static_cast<int>(WindowType::Normal), extended);
        const QString wid = QStringLiteral("%1|%2").arg(appId, instanceId);
        runtime->windowTracker()->setFrameGeometry(wid, frame.x(), frame.y(), frame.width(), frame.height());
        if (sticky) {
            runtime->windowTracker()->setWindowSticky(wid, true);
        }
        return wid;
    }

    /// Say that a window is not minimized. The tracker treats a window with an
    /// unknown state as minimized and keeps its old record at the close.
    void showWindow(const QString& instanceId, const QString& appId, bool isMinimized = false) const
    {
        runtime->windowTracker()->setWindowMetadata(instanceId, appId, appId, instanceId, QString(), 100, 1, QString(),
                                                    static_cast<int>(WindowType::Normal),
                                                    {{QStringLiteral("isMinimized"), isMinimized}});
    }

    /// The first entry of @p numbers is the primary desktop. A list of one entry does not count without it.
    void showOnDesktops(const QString& instanceId, const QString& appId, const QVariantList& numbers,
                        bool isMinimized = false) const
    {
        const QVariantMap extended{{QStringLiteral("isMinimized"), isMinimized},
                                   {QString(MetaKey::VirtualDesktops), numbers}};
        runtime->windowTracker()->setWindowMetadata(instanceId, appId, appId, instanceId, QString(), 100,
                                                    numbers.constFirst().toInt(), QString(),
                                                    static_cast<int>(WindowType::Normal), extended);
    }

    /// A rule with @p action for the windows of org.example.routed.
    bool addRule(const QString& action, const QJsonObject& params) const
    {
        PhosphorRules::Rule rule;
        rule.id = QUuid::createUuid();
        rule.name = action;
        rule.match = PhosphorRules::MatchExpression::makeLeaf(
            PhosphorRules::Field::AppId, PhosphorRules::Operator::Equals, QStringLiteral("org.example.routed"));
        rule.actions = {PhosphorRules::RuleAction{action, params}};
        const bool isAdded = runtime->ruleService()->addRule(
            QString::fromUtf8(QJsonDocument(rule.toJson()).toJson(QJsonDocument::Compact)));
        QCoreApplication::processEvents();
        return isAdded;
    }

    bool routeTo(const QString& screenId) const
    {
        return addRule(QString(PhosphorEngineRules::ActionType::RouteToScreen),
                       {{QString(PhosphorEngineRules::ActionParam::TargetScreenId), screenId}});
    }

    void openSnapWindow(const QString& wid, const QString& screenId, bool sticky = false) const
    {
        int x = 0;
        int y = 0;
        int w = 0;
        int h = 0;
        bool shouldSnap = false;
        runtime->snapService()->resolveWindowRestore(wid, screenId, sticky, 0, x, y, w, h, shouldSnap);
        QCoreApplication::processEvents();
    }
};

} // namespace OverflowMoveTest

using namespace OverflowMoveTest;

const QRect kOlderFree(300, 300, 700, 500);

/// Gives the saved session the form of an older program: no places of each desktop and activity.
bool makeSessionFileOlder()
{
    QFile file(PhosphorEngineRuntime::ConfigDefaults::sessionFilePath());
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    const std::function<QJsonValue(const QJsonValue&)> older = [&older](const QJsonValue& value) -> QJsonValue {
        if (value.isArray()) {
            QJsonArray list;
            for (const QJsonValue& entry : value.toArray()) {
                list.append(older(entry));
            }
            return list;
        }
        QJsonObject object = value.toObject();
        if (!value.isObject()) {
            return value;
        }
        object.remove(QLatin1String("placeByDesktop"));
        object.remove(QLatin1String("waiting"));
        for (auto it = object.begin(); it != object.end(); ++it) {
            it.value() = older(it.value());
        }
        return object;
    };
    const QByteArray before = file.readAll();
    file.close();
    const QByteArray after = QJsonDocument(older(QJsonDocument::fromJson(before).object()).toObject()).toJson();
    return before.contains("placeByDesktop") && file.open(QIODevice::WriteOnly | QIODevice::Truncate)
        && file.write(after) == after.size();
}

/// The record of a closed window that the user floated.
PhosphorEngine::WindowPlacement floatRecord(const QString& window, const QString& app, const QString& screenId,
                                            const QString& engineId)
{
    PhosphorEngine::WindowPlacement record;
    record.windowId = window;
    record.appId = app;
    record.screenId = screenId;
    record.virtualDesktop = 1;
    PhosphorEngine::EngineSlot slot;
    slot.state = PhosphorEngine::WindowPlacement::stateFloating();
    slot.userFloat = true;
    record.engines.insert(engineId, slot);
    record.freeGeometryByScreen.insert(screenId, kOlderFree);
    return record;
}

/// A program that restarts while the first monitor can be away. It has the same mode on both monitors.
struct Session
{
    enum Mode {
        Snapping,
        Autotile,
        Scrolling
    };
    Mode mode = Snapping;
    int desktopCount = 2;
    QStringList layouts;
    std::unique_ptr<World> world;

    bool start(bool isScreenAAway)
    {
        world.reset();
        world = std::make_unique<World>(2, desktopCount, isScreenAAway);
        if (!world->start()) {
            return false;
        }
        int index = 0;
        for (const QString& screenId : {QString(kScreenA), QString(kScreenB)}) {
            if (mode != Snapping) {
                world->assignTiling(screenId, mode == Scrolling);
            } else if (layouts.size() < 2) {
                layouts.append(world->assignTwoZoneSnapping(screenId)->id().toString());
            } else {
                world->runtime->layoutManager()->assignLayoutById(screenId, 0, QString(), layouts.at(index++));
            }
        }
        QCoreApplication::processEvents();
        return true;
    }
    WindowTracker* tracker() const
    {
        return world->runtime->windowTracker();
    }
    QString zone(int layout, int index) const
    {
        const auto* const known = world->runtime->layoutManager()->layoutById(QUuid::fromString(layouts.at(layout)));
        return known ? known->zones().at(index)->id().toString() : QString();
    }
    /// The compositor tells of a window on @p desktops with its frame on @p screenId.
    QString describe(const QString& instance, const QString& screenId, const QVariantList& desktops = {1},
                     bool isMinimized = false) const
    {
        const QString app = QStringLiteral("org.example.app");
        const QRect frame(screenId == kScreenA ? 100 : 2700, 100, 800, 600);
        const QString window = QStringLiteral("%1|%2").arg(app, instance);
        const QVariantMap extended{
            {QStringLiteral("isMinimized"), isMinimized}, {QString(MetaKey::VirtualDesktops), desktops},
            {QString(MetaKey::PositionX), frame.x()},     {QString(MetaKey::PositionY), frame.y()},
            {QString(MetaKey::Width), frame.width()},     {QString(MetaKey::Height), frame.height()},
        };
        tracker()->setWindowMetadata(instance, app, app, instance, QString(), 100, desktops.constFirst().toInt(),
                                     QString(), static_cast<int>(WindowType::Normal), extended);
        tracker()->setFrameGeometry(window, frame.x(), frame.y(), frame.width(), frame.height());
        return window;
    }
    /// The start of the compositor side: it tells of all windows, and which ones live, before it announces one.
    void describeAll(const QStringList& instances, const QString& screenId, bool isMinimized = false) const
    {
        QStringList windows;
        for (const QString& instance : instances) {
            windows.append(describe(instance, screenId, {1}, isMinimized));
        }
        tracker()->pruneStaleWindows(windows);
        QCoreApplication::processEvents();
    }
    /// It tells of the window and announces it.
    QString announce(const QString& instance, const QString& screenId, const QVariantList& desktops = {1},
                     bool isMinimized = false) const
    {
        const QString window = describe(instance, screenId, desktops, isMinimized);
        if (mode == Snapping) {
            int x = 0;
            int y = 0;
            int width = 0;
            int height = 0;
            bool isSnapped = false;
            world->runtime->snapService()->resolveWindowRestore(
                window, screenId, false, static_cast<int>(PhosphorEngine::RestoreReason::DaemonRestartSweep), x, y,
                width, height, isSnapped);
        } else {
            world->runtime->tilingService()->windowOpened(window, screenId, 0, 0);
        }
        QCoreApplication::processEvents();
        return window;
    }
    /// The compositor moves @p window between the monitors, because the first one goes away or comes back.
    /// @p countAtDeparture is the count of the moves by the user when the monitor went away.
    /// @p isLateSource is for a compositor that moves the window before it looks: it names the monitor of now as the
    /// one that the window left.
    quint32 settle(const QString& window, bool isBack, bool isShown = true, int moveResizeCount = 0,
                   int countAtDeparture = 0, bool isLateSource = false) const
    {
        PhosphorProtocol::OutputSettleRow row;
        row.windowId = window;
        row.outputUuid = isBack ? QStringLiteral("uuid-a") : QStringLiteral("uuid-b");
        row.screenId = isBack ? kScreenA : kScreenB;
        row.sourceScreenId = isBack ? kScreenB : kScreenA;
        row.sourceConnected = isBack;
        if (isLateSource) {
            row.sourceScreenId = row.screenId;
            row.sourceConnected = true;
        }
        row.placeableNow = isShown;
        row.moveResizeCount = moveResizeCount;
        row.hasS0 = true;
        row.s0Uuid = QStringLiteral("uuid-a");
        row.s0ScreenId = kScreenA;
        row.s0MoveResizeCount = countAtDeparture;
        const QRect frame(isBack ? 100 : 2700, 100, 800, 600);
        tracker()->setFrameGeometry(window, frame.x(), frame.y(), frame.width(), frame.height());
        const auto verdicts = tracker()->reportOutputSettle({row});
        QCoreApplication::processEvents();
        return verdicts.isEmpty() ? 0 : static_cast<quint32>(verdicts.constFirst().verdict);
    }
    void removeScreenA(const QStringList& windows) const
    {
        world->screenSource->removeScreen(kScreenA);
        QCoreApplication::processEvents();
        for (const QString& window : windows) {
            settle(window, false);
        }
    }
    void returnScreenA() const
    {
        world->screenSource->addScreen(World::screenA());
        tracker()->seedScreenDesktop(kScreenA, 1);
        QCoreApplication::processEvents();
    }
    QList<PhosphorEngine::WaitingPlaces> waiting(const QString& window) const
    {
        const auto record = tracker()->service()->placementStore().peekExact(window);
        return record ? record->waiting : QList<PhosphorEngine::WaitingPlaces>{};
    }
};

/// The places that the batches in @p moves give to @p window.
QList<QRect> targetsOf(const QSignalSpy& moves, const QString& window)
{
    QList<QRect> targets;
    for (const auto& move : moves) {
        for (const PhosphorEngine::ZoneAssignmentEntry& entry :
             PhosphorEngine::GeometryUtils::deserializeZoneAssignments(move.first().toString())) {
            if (entry.windowId == window) {
                targets.append(entry.targetGeometry);
            }
        }
    }
    return targets;
}

class TestOverflowMove : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_dataDir;
    std::unique_ptr<QTemporaryDir> m_xdgDir;

    // A window frame that is out of view sits below all outputs.
    static constexpr QRect kFrameBelow{100, 1441, 800, 600};

    static bool isIn(const PhosphorEngine::PlacementEngineBase* engine, const QString& screenId, const QString& window,
                     bool isFloating)
    {
        const PhosphorEngine::IPlacementState* const state = engine->stateForContext(screenId, 1, QString());
        return state && state->containsWindow(window) && state->isFloating(window) == isFloating;
    }

private Q_SLOTS:
    void initTestCase()
    {
        QVERIFY(m_dataDir.isValid());
        const QString algoDir = m_dataDir.path() + QStringLiteral("/phosphor-works/algorithms");
        QVERIFY(QDir().mkpath(algoDir));
        QVERIFY(QFile::copy(QStringLiteral(PHOSPHOR_ENGINE_DATA_DIR "/algorithms/bsp.luau"),
                            algoDir + QStringLiteral("/bsp.luau")));
        QVERIFY(QFile::copy(QStringLiteral(PHOSPHOR_ENGINE_DATA_DIR "/algorithms/master-stack.luau"),
                            algoDir + QStringLiteral("/master-stack.luau")));
        QVERIFY(QFile::copy(QStringLiteral(PHOSPHOR_ENGINE_DATA_DIR "/algorithms/dwindle-memory.luau"),
                            algoDir + QStringLiteral("/dwindle-memory.luau")));
        qputenv("XDG_DATA_DIRS", m_dataDir.path().toUtf8());
        PhosphorPaths::setAppDirectoryName(QStringLiteral("test-overflow-move"));
        PhosphorEngineRules::registerAllActions(PhosphorRules::ActionRegistry::instance());
        PhosphorEngineRules::registerPlacementFields(PhosphorRules::FieldRegistry::instance());
    }

    void init()
    {
        m_xdgDir = std::make_unique<QTemporaryDir>();
        QVERIFY(m_xdgDir->isValid());
        const QString root = m_xdgDir->path();
        for (const char* sub : {"config", "data", "state", "cache"}) {
            QVERIFY(QDir().mkpath(root + QLatin1Char('/') + QLatin1String(sub)));
        }
        qputenv("XDG_CONFIG_HOME", (root + QStringLiteral("/config")).toUtf8());
        qputenv("XDG_DATA_HOME", (root + QStringLiteral("/data")).toUtf8());
        qputenv("XDG_STATE_HOME", (root + QStringLiteral("/state")).toUtf8());
        qputenv("XDG_CACHE_HOME", (root + QStringLiteral("/cache")).toUtf8());
    }

    void cleanup()
    {
        m_xdgDir.reset();
    }

    /// A minimized window keeps its zone, but the shortcuts for windows pass over it.
    void snapNavigationPassesOverMinimizedWindows()
    {
        World world(2, 1);
        QVERIFY(world.start());
        auto* const layoutA = world.assignTwoZoneSnapping(kScreenA);
        auto* const layoutB = world.assignTwoZoneSnapping(kScreenB);
        auto* const tracker = world.runtime->windowTracker();
        const auto zone = [](const PhosphorZones::Layout* layout, int index) {
            return layout->zones().at(index)->id().toString();
        };
        const auto setMinimized = [&](const QString& instance, bool minimized) {
            const QString appId = QStringLiteral("org.example.") + instance;
            tracker->setWindowMetadata(instance, appId, appId, instance, QString(), 100, 1, QString(),
                                       static_cast<int>(WindowType::Normal),
                                       {{QStringLiteral("isMinimized"), minimized}});
        };
        const auto open = [&](const QString& instance, const QString& zoneId, const QString& screenId) {
            const QString wid =
                world.pushWindow(instance, QStringLiteral("org.example.") + instance, QRect(10, 10, 600, 400));
            setMinimized(instance, false);
            world.snap()->commitSnap(wid, zoneId, screenId);
            return wid;
        };
        const QString left = open(QStringLiteral("left"), zone(layoutA, 0), kScreenA);
        // This one sorts before the other window of its zone.
        const QString first = open(QStringLiteral("aaa"), zone(layoutA, 1), kScreenA);
        const QString second = open(QStringLiteral("bbb"), zone(layoutA, 1), kScreenA);
        const QString other = open(QStringLiteral("other"), zone(layoutB, 0), kScreenB);

        QSignalSpy activated(world.snap(), &PhosphorSnapEngine::SnapEngine::activateWindowRequested);
        const auto target = [&](const auto& action) {
            activated.clear();
            action();
            return activated.isEmpty() ? QString() : activated.first().first().toString();
        };
        const auto focusRight = [&](const QString& from, const QString& screenId) {
            return target([&]() {
                world.snap()->focusInDirection(QStringLiteral("right"), {from, screenId});
            });
        };
        const auto cycle = [&](const QString& from) {
            return target([&]() {
                world.snap()->cycleFocus(true, {from, kScreenA});
            });
        };
        QCOMPARE(focusRight(left, kScreenA), first);
        QCOMPARE(cycle(second), first);
        QCOMPARE(world.snap()->windowInZoneOnScreen(zone(layoutB, 0), kScreenB), other);

        setMinimized(QStringLiteral("aaa"), true);
        QCOMPARE(focusRight(left, kScreenA), second);
        QCOMPARE(cycle(second), QString());
        // The calling window can be the minimized one.
        QCOMPARE(cycle(first), second);
        const QString last = open(QStringLiteral("ccc"), zone(layoutA, 1), kScreenA);
        QCOMPARE(cycle(first), second);
        QCOMPARE(target([&]() {
                     world.snap()->cycleFocus(false, {first, kScreenA});
                 }),
                 last);
        setMinimized(QStringLiteral("ccc"), true);
        setMinimized(QStringLiteral("bbb"), true);
        QCOMPARE(focusRight(left, kScreenA), QString());
        // Nothing trades places with a window that nobody sees.
        world.snap()->swapFocusedInDirection(QStringLiteral("right"), {left, kScreenA});
        QCOMPARE(tracker->getZoneForWindow(left), zone(layoutA, 1));
        QCOMPARE(tracker->getZoneForWindow(first), zone(layoutA, 1));
        world.snap()->commitSnap(left, zone(layoutA, 0), kScreenA);
        setMinimized(QStringLiteral("other"), true);
        QCOMPARE(world.snap()->windowInZoneOnScreen(zone(layoutB, 0), kScreenB), QString());

        setMinimized(QStringLiteral("aaa"), false);
        QCOMPARE(focusRight(left, kScreenA), first);
        QCOMPARE(tracker->getZoneForWindow(second), zone(layoutA, 1));
    }

    void settings_roundTripAndValidation()
    {
        World world(1, 2);
        QVERIFY(world.start());
        Settings* settings = world.runtime->settings();
        SettingsService* service = world.runtime->settingsService();
        QVERIFY(settings != nullptr);
        QVERIFY(service != nullptr);

        // Autotile overflow behavior: values 0..4 round-trip through Settings and SettingsService.
        for (int v : {0, 1, 2, 3, 4}) {
            QVERIFY(service->setSetting(QStringLiteral("autotileOverflowBehavior"), v));
            QCOMPARE(static_cast<int>(settings->autotileOverflowBehavior()), v);
            const auto readBack = service->getSetting(QStringLiteral("autotileOverflowBehavior"));
            QVERIFY(readBack.has_value());
            QCOMPARE(readBack->toInt(), v);
        }
        // Value 5 is rejected by SettingsService and falls back to Float (0) through the schema.
        QVERIFY(!service->setSetting(QStringLiteral("autotileOverflowBehavior"), 5));
        settings->setAutotileOverflowBehavior(static_cast<AutotileOverflowBehavior>(5));
        QCOMPARE(settings->autotileOverflowBehavior(), AutotileOverflowBehavior::Float);

        // Autotile follow window toggle round-trips.
        QCOMPARE(settings->autotileOverflowFollowWindow(), false);
        QVERIFY(service->setSetting(QStringLiteral("autotileOverflowFollowWindow"), true));
        QCOMPARE(settings->autotileOverflowFollowWindow(), true);

        // Snapping overflow behavior: values 0, 2, 3, 4 round-trip. Values 1 and 5 are rejected by
        // SettingsService and fall back to Leave (0) through the schema.
        for (int v : {0, 2, 3, 4}) {
            QVERIFY(service->setSetting(QStringLiteral("snappingOverflowBehavior"), v));
            QCOMPARE(static_cast<int>(settings->snappingOverflowBehavior()), v);
            const auto readBack = service->getSetting(QStringLiteral("snappingOverflowBehavior"));
            QVERIFY(readBack.has_value());
            QCOMPARE(readBack->toInt(), v);
        }
        QVERIFY(!service->setSetting(QStringLiteral("snappingOverflowBehavior"), 1));
        settings->setSnappingOverflowBehavior(static_cast<SnappingOverflowBehavior>(1));
        QCOMPARE(settings->snappingOverflowBehavior(), SnappingOverflowBehavior::Leave);
        settings->setSnappingOverflowBehavior(SnappingOverflowBehavior::NextScreen);
        QCOMPARE(settings->snappingOverflowBehavior(), SnappingOverflowBehavior::NextScreen);
        QVERIFY(!service->setSetting(QStringLiteral("snappingOverflowBehavior"), 5));
        settings->setSnappingOverflowBehavior(static_cast<SnappingOverflowBehavior>(5));
        QCOMPARE(settings->snappingOverflowBehavior(), SnappingOverflowBehavior::Leave);

        // Snapping follow window toggle round-trips.
        QCOMPARE(settings->snappingOverflowFollowWindow(), false);
        QVERIFY(service->setSetting(QStringLiteral("snappingOverflowFollowWindow"), true));
        QCOMPARE(settings->snappingOverflowFollowWindow(), true);

        // AutotileConfig JSON round-trip for all enum values plus unknown string fallback.
        for (auto behavior : {AutotileOverflowBehavior::Float, AutotileOverflowBehavior::Unlimited,
                              AutotileOverflowBehavior::NextScreen, AutotileOverflowBehavior::NextDesktop,
                              AutotileOverflowBehavior::NextScreenThenDesktop}) {
            AutotileConfig cfg;
            cfg.overflowBehavior = behavior;
            const QJsonObject json = cfg.toJson();
            const AutotileConfig restored = AutotileConfig::fromJson(json);
            QCOMPARE(restored.overflowBehavior, behavior);
        }
        QJsonObject bogusJson = AutotileConfig{}.toJson();
        bogusJson.insert(QStringLiteral("overflowBehavior"), QStringLiteral("invalidValue"));
        QCOMPARE(AutotileConfig::fromJson(bogusJson).overflowBehavior, AutotileOverflowBehavior::Float);
    }

    void snapping_autoAssignOnAndOff()
    {
        World world(2, 2);
        QVERIFY(world.start());
        world.assignTwoZoneSnapping(kScreenA, false);
        world.assignTwoZoneSnapping(kScreenB, false);

        Settings* settings = world.runtime->settings();
        settings->setSnappingOverflowBehavior(SnappingOverflowBehavior::NextScreen);
        settings->setAutoAssignAllLayouts(false);
        QCoreApplication::processEvents();

        // With auto-assign OFF, opening windows on A must NOT trigger overflow moves.
        QSignalSpy moveSpy(world.runtime->windowTracker(), &WindowTracker::windowWorkspaceMoveRequested);
        const QString off1 =
            world.pushWindow(QStringLiteral("off1"), QStringLiteral("org.example.app"), QRect(100, 100, 800, 600));
        world.openSnapWindow(off1, kScreenA);
        QCOMPARE(moveSpy.count(), 0);

        // Turn auto-assign ON: w1 & w2 fill zones 1 & 2 on kScreenA, then w3 overflows to kScreenB.
        settings->setAutoAssignAllLayouts(true);
        QCoreApplication::processEvents();

        const QString w1 =
            world.pushWindow(QStringLiteral("w1"), QStringLiteral("org.example.app"), QRect(100, 100, 800, 600));
        const QString w2 =
            world.pushWindow(QStringLiteral("w2"), QStringLiteral("org.example.app"), QRect(120, 120, 800, 600));
        world.openSnapWindow(w1, kScreenA);
        world.openSnapWindow(w2, kScreenA);
        QCOMPARE(moveSpy.count(), 0);

        QSignalSpy osdSpy(world.runtime->windowTracker(), &WindowTracker::overflowMoveOsdRequested);
        const QString w3 =
            world.pushWindow(QStringLiteral("w3"), QStringLiteral("org.example.app"), QRect(140, 140, 800, 600));
        int snapX = 0;
        int snapY = 0;
        int snapW = 0;
        int snapH = 0;
        bool shouldSnap = false;
        world.runtime->snapService()->resolveWindowRestore(w3, kScreenA, false, 0, snapX, snapY, snapW, snapH,
                                                           shouldSnap);
        // Snapping screen moves return the destination screen's zone geometry directly
        // (no separate windowWorkspaceMoveRequested leg) and emit the source-screen OSD.
        QVERIFY(shouldSnap);
        QVERIFY(snapX >= 2560);
        QCOMPARE(moveSpy.count(), 0);
        QCOMPARE(osdSpy.count(), 1);
        QCOMPARE(osdSpy.first().at(0).toString(), kScreenA);
        QCOMPARE(osdSpy.first().at(1).toString(), kScreenB);
        QCOMPARE(osdSpy.first().at(3).toBool(), false);
        QVERIFY(!world.snap()->zoneForWindow(w3).isEmpty());

        // Fill screen B's remaining empty zone, switch to NextScreenThenDesktop with follow off ->
        // w5 overflows to desktop 2 + OSD.
        const QString b2 =
            world.pushWindow(QStringLiteral("b2"), QStringLiteral("org.example.app"), QRect(2620, 120, 800, 600));
        world.openSnapWindow(b2, kScreenB);

        settings->setSnappingOverflowBehavior(SnappingOverflowBehavior::NextScreenThenDesktop);
        settings->setSnappingOverflowFollowWindow(false);
        QCoreApplication::processEvents();

        moveSpy.clear();
        osdSpy.clear();
        const QString w5 =
            world.pushWindow(QStringLiteral("w5"), QStringLiteral("org.example.app"), QRect(160, 160, 800, 600));
        world.openSnapWindow(w5, kScreenA);
        QCOMPARE(moveSpy.count(), 1);
        QCOMPARE(moveSpy.first().at(0).toString(), w5);
        QCOMPARE(moveSpy.first().at(2).toInt(), 2);
        QCOMPARE(osdSpy.count(), 1);
        QCOMPARE(osdSpy.first().at(2).toInt(), 2);
        QCOMPARE(osdSpy.first().at(3).toBool(), true);

        // Disabled target monitor skipped under NextScreen -> no move.
        settings->setDisabledMonitors(PhosphorZones::AssignmentEntry::Snapping, {kScreenB});
        settings->setSnappingOverflowBehavior(SnappingOverflowBehavior::NextScreen);
        QCoreApplication::processEvents();

        moveSpy.clear();
        osdSpy.clear();
        const QString w6 =
            world.pushWindow(QStringLiteral("w6"), QStringLiteral("org.example.app"), QRect(180, 180, 800, 600));
        shouldSnap = false;
        world.runtime->snapService()->resolveWindowRestore(w6, kScreenA, false, 0, snapX, snapY, snapW, snapH,
                                                           shouldSnap);
        QVERIFY(!shouldSnap);
        QCOMPARE(moveSpy.count(), 0);
        QCOMPARE(osdSpy.count(), 0);

        // Removing target desktop while a snapping desktop overflow move is pending cancels and floats w5.
        QVERIFY(!world.snap()->isFloating(w5));
        QVERIFY(world.desktops->removeDesktopNow(desktopId(2)));
        QCoreApplication::processEvents();
        QVERIFY(world.snap()->isFloating(w5));
    }

    // The user floated a window, the screen changed to snapping, and the
    // engine starts again. The window's own float keeps it out of the zones.
    void restartOnASnappingScreenKeepsTheOwnFloat_data()
    {
        QTest::addColumn<QString>("engine");
        QTest::addColumn<int>("order");
        QTest::newRow("autotile") << QString(PhosphorEngine::WindowPlacement::autotileEngineId()) << 0;
        QTest::newRow("scrolling") << QString(PhosphorEngine::WindowPlacement::scrollingEngineId()) << -1;
    }

    void restartOnASnappingScreenKeepsTheOwnFloat()
    {
        QFETCH(QString, engine);
        QFETCH(int, order);
        World world(2, 2);
        QVERIFY(world.start());
        world.assignTwoZoneSnapping(kScreenA);
        world.runtime->settings()->setAutoAssignAllLayouts(true);
        QCoreApplication::processEvents();

        const QString app = QStringLiteral("org.example.app");
        const QString window = world.pushWindow(QStringLiteral("own"), app, QRect(100, 100, 800, 600));
        PhosphorEngine::WindowPlacement p;
        p.windowId = window;
        p.appId = app;
        p.screenId = kScreenA;
        PhosphorEngine::EngineSlot slot;
        slot.state = PhosphorEngine::WindowPlacement::stateFloating();
        slot.userFloat = true;
        slot.order = order;
        p.engines.insert(engine, slot);
        QVERIFY(world.runtime->windowTracker()->service()->placementStore().record(p));

        const auto snaps = [&](const QString& windowId) {
            int x = 0;
            int y = 0;
            int w = 0;
            int h = 0;
            bool shouldSnap = false;
            world.runtime->snapService()->resolveWindowRestore(
                windowId, kScreenA, false, static_cast<int>(PhosphorEngine::RestoreReason::DaemonRestartSweep), x, y, w,
                h, shouldSnap);
            return shouldSnap;
        };
        QVERIFY2(!snaps(window), "the own float takes no zone");
        QVERIFY(world.snap()->zoneForWindow(window).isEmpty());
        QVERIFY(world.snap()->isFloating(window));
        // A window with no record takes a zone here, so the float is what keeps the first one out.
        QVERIFY(snaps(
            world.pushWindow(QStringLiteral("other"), QStringLiteral("org.example.other"), QRect(120, 120, 800, 600))));
    }

    // A snapping screen takes nothing from another window's record that
    // holds only a tiling engine's float (a pop-out that closed outside
    // autotile, before the screen changed to snapping).
    void snapOpenRefusesAnotherWindowsEngineFloat()
    {
        World world(2, 2);
        QVERIFY(world.start());
        auto& store = world.runtime->windowTracker()->service()->placementStore();
        const QString autotile = QString(PhosphorEngine::WindowPlacement::autotileEngineId());
        const QRect frame(100, 100, 488, 666);
        // The record of a window that closed on this screen while it ran
        // autotile: the window is gone, and the record holds its autotile slot.
        const auto closedFloat = [&](const QString& instance, bool engineDecided) {
            const QString wid = QStringLiteral("org.example.browser|") + instance;
            PhosphorEngine::WindowPlacement p;
            p.windowId = wid;
            p.appId = QStringLiteral("org.example.browser");
            p.screenId = kScreenA;
            PhosphorEngine::EngineSlot slot;
            slot.state = PhosphorEngine::WindowPlacement::stateFloating();
            slot.engineDecided = engineDecided;
            p.engines.insert(autotile, slot);
            p.freeGeometryByScreen.insert(kScreenA, frame);
            return store.record(p) ? wid : QString();
        };
        const QString popout = closedFloat(QStringLiteral("popout"), true);
        QVERIFY(!popout.isEmpty());

        // Nor from a user float of the tiling engine that never moved: it says
        // nothing about a window on a snapping screen.
        PhosphorEngine::WindowPlacement unmoved;
        unmoved.windowId = QStringLiteral("org.example.browser|unmoved");
        unmoved.appId = QStringLiteral("org.example.browser");
        unmoved.screenId = kScreenA;
        PhosphorEngine::EngineSlot unmovedSlot;
        unmovedSlot.state = PhosphorEngine::WindowPlacement::stateFloating();
        unmovedSlot.userFloat = true;
        unmoved.engines.insert(QString(PhosphorEngine::WindowPlacement::scrollingEngineId()), unmovedSlot);
        QVERIFY(store.record(unmoved));
        // Autotile also records where the tile of the float was.
        PhosphorEngine::WindowPlacement unmovedTile = unmoved;
        unmovedTile.windowId = QStringLiteral("org.example.browser|unmovedTile");
        unmovedTile.engines.clear();
        unmovedSlot.order = 0;
        unmovedTile.engines.insert(autotile, unmovedSlot);
        QVERIFY(store.record(unmovedTile));

        const QString main =
            world.pushWindow(QStringLiteral("main"), QStringLiteral("org.example.browser"), QRect(0, 0, 1200, 900));
        QSignalSpy sizeSpy(world.snap(), &PhosphorSnapEngine::SnapEngine::sizeRestoreRequested);
        world.openSnapWindow(main, kScreenA);
        QVERIFY2(store.peekExact(popout), "the main window takes nothing from the pop-out's record");
        QVERIFY2(store.peekExact(unmoved.windowId), "a snapping open leaves a float of the scrolling engine alone");
        QVERIFY2(store.peekExact(unmovedTile.windowId), "a snapping open leaves a float of autotile alone");
        for (const QList<QVariant>& args : std::as_const(sizeSpy)) {
            QVERIFY2(args.at(1).toSize() != frame.size(), "the main window does not take the pop-out's size");
        }
        const auto mainRecord = store.peekExact(main);
        QVERIFY2(!mainRecord || !mainRecord->slotFor(autotile).engineDecided,
                 "the main window does not inherit the pop-out's engine float");

        // A user float of the app is still taken.
        const QString user = closedFloat(QStringLiteral("user"), false);
        QVERIFY(!user.isEmpty());
        const QString next =
            world.pushWindow(QStringLiteral("next"), QStringLiteral("org.example.browser"), QRect(0, 0, 1200, 900));
        world.openSnapWindow(next, kScreenA);
        QVERIFY2(!store.peekExact(user), "a user float of the app still restores the next window");
    }

    // The places on a monitor that goes away wait for it over restarts of the program.
    void placesWaitForAnAbsentMonitor_data()
    {
        QTest::addColumn<int>("mode");
        QTest::addColumn<bool>("goesInTheSession");
        QTest::addColumn<int>("restartsWithoutIt");
        const QList<std::pair<int, QByteArray>> modes{{Session::Snapping, "snapping"}};
        for (const auto& [mode, name] : modes) {
            for (const bool isLive : {true, false}) {
                for (const int restarts : {0, 1, 2}) {
                    if (isLive || restarts > 0) {
                        QTest::addRow("%s, goes away %s, %d restarts without it", name.constData(),
                                      isLive ? "in the session" : "while the program does not run", restarts)
                            << mode << isLive << restarts;
                    }
                }
            }
        }
    }

    void placesWaitForAnAbsentMonitor()
    {
        QFETCH(int, mode);
        QFETCH(bool, goesInTheSession);
        QFETCH(int, restartsWithoutIt);
        Session session;
        session.mode = static_cast<Session::Mode>(mode);
        QVERIFY(session.start(false));
        const QStringList instances{QStringLiteral("one"), QStringLiteral("two")};
        QStringList windows;
        for (int i = 0; i < 2; ++i) {
            windows.append(session.announce(instances.at(i), kScreenA));
            if (mode == Session::Snapping) {
                session.world->runtime->snapService()->windowSnapped(windows.at(i), session.zone(0, 1 - i), kScreenA);
                QCoreApplication::processEvents();
            }
        }
        if (goesInTheSession) {
            session.removeScreenA(windows);
        }
        for (int i = 0; i < restartsWithoutIt; ++i) {
            QVERIFY(session.start(true));
            session.describeAll(instances, kScreenB);
            for (const QString& instance : instances) {
                session.announce(instance, kScreenB);
            }
        }
        if (restartsWithoutIt == 0) {
            // It comes back while the program does not run.
            QVERIFY(session.start(false));
            session.describeAll(instances, kScreenA);
            for (const QString& instance : {instances.at(1), instances.at(0)}) {
                session.announce(instance, kScreenA);
            }
        } else {
            session.returnScreenA();
            for (const QString& window : {windows.at(1), windows.at(0)}) {
                QCOMPARE(session.settle(window, true),
                         static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
            }
        }
        for (int i = 0; i < 2; ++i) {
            const QString& window = windows.at(i);
            QCOMPARE(session.tracker()->service()->zonesForWindow(window), QStringList{session.zone(0, 1 - i)});
            QCOMPARE(session.tracker()->service()->screenForWindow(window), kScreenA);
            QCOMPARE(session.waiting(window).size(), 0);
        }
    }

    // The window left the one desktop where it had a place while the program did not run. The place does not come back
    // with the window.
    void placeThatEndedDoesNotComeBack()
    {
        Session session;
        QVERIFY(session.start(false));
        const QString instance = QStringLiteral("one");
        const QString window = session.announce(instance, kScreenA);
        session.world->runtime->snapService()->windowSnapped(window, session.zone(0, 1), kScreenA);
        QCoreApplication::processEvents();
        QVERIFY(session.start(true));
        session.describe(instance, kScreenB, {2});
        session.tracker()->pruneStaleWindows({window});
        QCOMPARE(session.waiting(window).size(), 0);
        session.announce(instance, kScreenB, {1});
        QCOMPARE(session.waiting(window).size(), 0);
    }

    // The user moves the window without a zone while the monitor is away, so the record still names that monitor. The
    // place does not come back at the next arrival.
    void placeDoesNotComeBackAfterAMove()
    {
        Session session;
        QVERIFY(session.start(false));
        const QString instance = QStringLiteral("one");
        const QString window = session.announce(instance, kScreenA);
        session.world->runtime->snapService()->windowSnapped(window, session.zone(0, 1), kScreenA);
        QCoreApplication::processEvents();
        QVERIFY(session.start(true));
        session.describeAll({instance}, kScreenB);
        QCOMPARE(session.waiting(window).size(), 1);
        PhosphorProtocol::OutputSettleRow row;
        row.windowId = window;
        row.outputUuid = QStringLiteral("uuid-b");
        row.screenId = kScreenB;
        row.sourceScreenId = kScreenB;
        row.kwinOnly = false;
        session.tracker()->reportOutputSettle({row});
        QCoreApplication::processEvents();
        QCOMPARE(session.waiting(window).size(), 0);
        session.announce(instance, kScreenB);
        QCOMPARE(session.waiting(window).size(), 0);
    }

    // The monitor is back, and the user drags the window to another zone there before the compositor reports the
    // return.
    void newPlaceOnTheReturnedMonitorStays()
    {
        Session session;
        QVERIFY(session.start(false));
        const QString window = session.announce(QStringLiteral("one"), kScreenA);
        session.world->runtime->snapService()->windowSnapped(window, session.zone(0, 1), kScreenA);
        QCoreApplication::processEvents();
        session.removeScreenA({window});
        session.returnScreenA();
        session.world->runtime->snapService()->windowSnapped(window, session.zone(0, 0), kScreenA);
        QCoreApplication::processEvents();
        session.settle(window, true, /*isShown=*/true, /*moveResizeCount=*/1);
        const auto record = session.tracker()->service()->placementStore().peekExact(window);
        QVERIFY(record);
        QCOMPARE(record->slotFor(PhosphorEngine::WindowPlacement::snapEngineId()).zoneIds,
                 QStringList{session.zone(0, 0)});
    }

    // The monitor comes back and the window does not, so the user moves it there. The state of the window when the
    // monitor goes away again is the one that counts.
    void placeWaitsForASecondAbsence_data()
    {
        QTest::addColumn<int>("mode");
        QTest::addColumn<bool>("isMovedWhileAway");
        QTest::addColumn<bool>("isReported");
        QTest::addColumn<bool>("isLateSource");
        const std::array<std::pair<const char*, Session::Mode>, 1> modes{{{"snapping", Session::Snapping}}};
        for (const auto& [name, mode] : modes) {
            for (const bool isMoved : {false, true}) {
                const char* const what = isMoved ? "moved while away" : "not touched";
                QTest::addRow("%s, %s", name, what) << static_cast<int>(mode) << isMoved << true << false;
                QTest::addRow("%s, %s, the report names the other monitor", name, what)
                    << static_cast<int>(mode) << isMoved << true << true;
                // The monitor is back before the report, or no monitor was on in between.
                QTest::addRow("%s, %s, no report while it is away", name, what)
                    << static_cast<int>(mode) << isMoved << false << false;
            }
        }
    }
    void placeWaitsForASecondAbsence()
    {
        using Verdict = PhosphorProtocol::OutputSettleVerdict;
        QFETCH(const int, mode);
        QFETCH(const bool, isMovedWhileAway);
        QFETCH(const bool, isReported);
        QFETCH(const bool, isLateSource);
        Session session;
        session.mode = static_cast<Session::Mode>(mode);
        QVERIFY(session.start(false));
        const QString instance = QStringLiteral("one");
        const auto placeOnA = [&](int zone) {
            const QString window = session.announce(instance, kScreenA);
            if (mode == Session::Snapping) {
                session.world->runtime->snapService()->windowSnapped(window, session.zone(0, zone), kScreenA);
                QCoreApplication::processEvents();
            }
            return window;
        };
        const QString window = placeOnA(1);
        session.removeScreenA({window});
        session.returnScreenA();
        placeOnA(0);

        session.world->screenSource->removeScreen(kScreenA);
        QCoreApplication::processEvents();
        if (isReported) {
            QCOMPARE(session.settle(window, false, true, 1, 1, isLateSource),
                     static_cast<quint32>(Verdict::EvacueeFloat));
        }
        QCOMPARE(session.waiting(window).size(), 1);
        session.returnScreenA();
        // After a report of the departure, the state in the report of the return does not count.
        const quint32 verdict = session.settle(window, true, true, isMovedWhileAway ? 2 : 1, isReported ? 7 : 1);
        if (isMovedWhileAway) {
            QVERIFY(verdict != static_cast<quint32>(Verdict::Readopt));
            return;
        }
        QCOMPARE(verdict, static_cast<quint32>(Verdict::Readopt));
        QCOMPARE(session.tracker()->service()->zonesForWindow(window), QStringList{session.zone(0, 0)});
    }

    // The program starts without the monitor, with the file of an older program. The zone waits all the same.
    void placeOfAnOldFileWaitsForAnAbsentMonitor()
    {
        Session session;
        QVERIFY(session.start(false));
        const QString window = session.announce(QStringLiteral("one"), kScreenA);
        session.world->runtime->snapService()->windowSnapped(window, session.zone(0, 1), kScreenA);
        QCoreApplication::processEvents();
        session.world.reset();
        QVERIFY(makeSessionFileOlder());
        QVERIFY(session.start(true));
        session.announce(QStringLiteral("one"), kScreenB);
        session.returnScreenA();
        QCOMPARE(session.settle(window, true), static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
        QCOMPARE(session.tracker()->service()->zonesForWindow(window), QStringList{session.zone(0, 1)});
    }

    // A float waits too, and says who made it.
    void floatWaitsForAnAbsentMonitor_data()
    {
        QTest::addColumn<int>("mode");
        QTest::addColumn<bool>("isDrag");
        QTest::newRow("snapping") << int(Session::Snapping) << false;
        QTest::newRow("snapping, drag") << int(Session::Snapping) << true;
    }

    void floatWaitsForAnAbsentMonitor()
    {
        QFETCH(int, mode);
        QFETCH(bool, isDrag);
        Session session;
        session.mode = static_cast<Session::Mode>(mode);
        QVERIFY(session.start(false));
        const QString window = session.announce(QStringLiteral("one"), kScreenA);
        if (mode == Session::Snapping) {
            session.world->runtime->snapService()->windowSnapped(window, session.zone(0, 1), kScreenA);
        }
        // The KWin effect reports a drag without the name of a caller.
        session.tracker()->setWindowFloatingForScreen(window, kScreenA, true,
                                                      isDrag ? QString() : QStringLiteral("test"));
        QCoreApplication::processEvents();
        QVERIFY(session.tracker()->isWindowFloating(window));
        session.removeScreenA({window});
        QVERIFY(session.start(true));
        session.announce(QStringLiteral("one"), kScreenB);
        session.returnScreenA();
        QCOMPARE(session.settle(window, true), static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
        QVERIFY(session.tracker()->isWindowFloating(window));
        const auto record = session.tracker()->service()->placementStore().peekExact(window);
        QVERIFY(record);
        QCOMPARE(record->screenId, kScreenA);
        QCOMPARE(record->slotFor(PhosphorEngine::WindowPlacement::snapEngineId()).isSnapFloatOfUser({1, QString()}),
                 !isDrag);
        session.tracker()->setWindowFloatingForScreen(window, kScreenA, false, QStringLiteral("test"));
        QCoreApplication::processEvents();
        QCOMPARE(session.tracker()->service()->zonesForWindow(window), QStringList{session.zone(0, 1)});
    }

    // The user moves the window while the monitor is away. It then has nothing left there, also after a restart.
    void placeEndsWhenTheUserMovesTheWindow()
    {
        for (const bool goesInTheSession : {true, false}) {
            Session session;
            QVERIFY(session.start(false));
            const QString window = session.announce(QStringLiteral("one"), kScreenA);
            session.world->runtime->snapService()->windowSnapped(window, session.zone(0, 1), kScreenA);
            QCoreApplication::processEvents();
            if (goesInTheSession) {
                session.removeScreenA({window});
            } else {
                QVERIFY(session.start(true));
                session.announce(QStringLiteral("one"), kScreenB);
            }
            QCOMPARE(session.waiting(window).size(), 1);
            session.world->runtime->snapService()->windowSnapped(window, session.zone(1, 0), kScreenB);
            QCoreApplication::processEvents();
            QCOMPARE(session.waiting(window).size(), 0);
            QVERIFY(session.start(true));
            session.announce(QStringLiteral("one"), kScreenB);
            QCOMPARE(session.waiting(window).size(), 0);
            QCOMPARE(session.tracker()->service()->zonesForWindow(window), QStringList{session.zone(1, 0)});
        }
    }

    // The window leaves a desktop while the monitor is away, in the session or while the program does not run. Its
    // place there ends, and the one on the other desktop waits.
    void placeEndsOnADesktopThatTheWindowLeaves_data()
    {
        QTest::addColumn<bool>("goesInTheSession");
        QTest::addColumn<bool>("leavesInTheSession");
        for (const bool goes : {true, false}) {
            for (const bool leaves : {true, false}) {
                QTest::addRow("goes away %s, leaves %s", goes ? "in the session" : "while stopped",
                              leaves ? "in the session" : "while stopped")
                    << goes << leaves;
            }
        }
    }

    void placeEndsOnADesktopThatTheWindowLeaves()
    {
        QFETCH(bool, goesInTheSession);
        QFETCH(bool, leavesInTheSession);
        Session session;
        QVERIFY(session.start(false));
        const QString instance = QStringLiteral("one");
        const QString window = session.announce(instance, kScreenA, {1, 2});
        for (const int desktop : {2, 1}) {
            session.world->runtime->virtualDesktopManager()->updateScreenDesktop(kScreenA, desktop);
            QCoreApplication::processEvents();
            session.world->runtime->snapService()->windowSnapped(window, session.zone(0, desktop - 1), kScreenA);
            QCoreApplication::processEvents();
        }
        if (goesInTheSession) {
            session.removeScreenA({window});
        }
        QVERIFY(session.start(true));
        if (leavesInTheSession) {
            session.announce(instance, kScreenB, {1, 2});
            QCOMPARE(session.waiting(window).size(), 1);
            QCOMPARE(session.waiting(window).constFirst().places.value(QStringLiteral("snap")).size(), 2);
        }
        session.announce(instance, kScreenB, {1});
        const auto waiting = session.waiting(window);
        QCOMPARE(waiting.size(), 1);
        const auto places = waiting.constFirst().places.value(QStringLiteral("snap"));
        QCOMPARE(places.size(), 1);
        QCOMPARE(places.constFirst().context.desktop, 1);
        QCOMPARE(places.constFirst().place.zoneIds, QStringList{session.zone(0, 0)});
    }

    // The window has a zone on desktop 2, and its zone on desktop 3 waits for a layout. Desktop 1 shows. The monitor
    // goes away and comes back. The compositor gets the zone of desktop 2 again, as for a window without the waiting
    // one.
    void zoneOfAHiddenDesktop_isToldAgainBesideAWaitingZone_data()
    {
        QTest::addColumn<bool>("isWaiting");
        QTest::newRow("one zone") << false;
        QTest::newRow("a zone waits beside it") << true;
    }
    void zoneOfAHiddenDesktop_isToldAgainBesideAWaitingZone()
    {
        QFETCH(bool, isWaiting);
        Session session;
        session.desktopCount = 3;
        QVERIFY(session.start(false));
        const QString instance = QStringLiteral("one");
        const QVariantList desktops = isWaiting ? QVariantList{2, 3} : QVariantList{2};
        const QString window = session.announce(instance, kScreenA, desktops);
        const auto show = [&session](int desktop) {
            session.world->runtime->virtualDesktopManager()->updateScreenDesktop(kScreenA, desktop);
            QCoreApplication::processEvents();
        };
        for (const QVariant& desktop : desktops | std::views::reverse) {
            show(desktop.toInt());
            session.world->runtime->snapService()->windowSnapped(window, session.zone(0, desktop.toInt() - 2),
                                                                 kScreenA);
            QCoreApplication::processEvents();
        }
        QVERIFY(session.start(false));
        session.world->runtime->layoutManager()->assignLayoutById(kScreenA, 3, QString(), session.layouts.at(1));
        QCoreApplication::processEvents();
        session.announce(instance, kScreenA, desktops);
        show(1);

        session.world->screenSource->removeScreen(kScreenA);
        QCoreApplication::processEvents();
        session.settle(window, false, /*isShown=*/false);
        session.returnScreenA();
        show(1);
        QSignalSpy told(session.world->snap(), &PhosphorSnapEngine::SnapEngine::restatementGeometryRequested);
        QCOMPARE(session.settle(window, true, /*isShown=*/false),
                 static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
        QCOMPARE(told.count(), 1);
        QCOMPARE(told.constFirst().at(5).toString(), session.zone(0, 0));
    }

    // Snapping holds a zone on desktop 1, and the record has a further one there, of an activity. The monitor goes away
    // in the session. Only the zone that snapping holds waits for it.
    void zoneInTheRecordAlone_doesNotWaitBesideAHeldOne()
    {
        Session session;
        QVERIFY(session.start(false));
        const QString window = session.announce(QStringLiteral("one"), kScreenA, {1, 2});
        session.world->runtime->snapService()->windowSnapped(window, session.zone(0, 0), kScreenA);
        QCoreApplication::processEvents();
        const QString snapping = PhosphorEngine::WindowPlacement::snapEngineId();
        QVERIFY(session.tracker()->service()->placementStore().recordPlace(
            window, snapping, kScreenA, {1, QStringLiteral("work")}, {false, {session.zone(0, 1)}}));
        session.removeScreenA({window});
        const auto waiting = session.waiting(window);
        QCOMPARE(waiting.size(), 1);
        const auto places = waiting.constFirst().places.value(snapping);
        QCOMPARE(places.size(), 1);
        QCOMPARE(places.constFirst().place.zoneIds, QStringList{session.zone(0, 0)});
    }

    // The record tells of a float without an activity, which is the last one, and of a place in an activity. The
    // program starts without the monitor. Both wait for it.
    void floatWithoutAnActivity_waitsBesideAPlaceOfAnActivity_data()
    {
        QTest::addColumn<int>("mode");
        QTest::newRow("snapping") << int(Session::Snapping);
    }
    void floatWithoutAnActivity_waitsBesideAPlaceOfAnActivity()
    {
        QFETCH(int, mode);
        Session session;
        session.mode = static_cast<Session::Mode>(mode);
        QVERIFY(session.start(true));
        const QString window = QStringLiteral("org.example.app|one");
        const QString engine = PhosphorEngine::WindowPlacement::snapEngineId();
        PhosphorEngine::WindowPlacement record =
            floatRecord(window, QStringLiteral("org.example.app"), kScreenA, engine);
        record.engines[engine].placeByContext.insert({1, QString()}, {true, {}, false});
        record.engines[engine].placeByContext.insert({1, QStringLiteral("play")},
                                                     {false, QStringList{session.zone(0, 0)}});
        QVERIFY(session.tracker()->service()->placementStore().record(record));
        session.describe(QStringLiteral("one"), kScreenB, {1});
        session.tracker()->pruneStaleWindows({window});
        const auto waiting = session.waiting(window);
        QCOMPARE(waiting.size(), 1);
        const auto places = waiting.constFirst().places.value(engine);
        QCOMPARE(places.size(), 2);
        const auto unnamed = std::ranges::find(places, QString(), [](const PhosphorEngine::WaitingPlace& place) {
            return place.context.activity;
        });
        QVERIFY(unnamed != places.cend());
        QVERIFY(unnamed->place.isFloat);
    }

    // The zone of desktop 2 waits for its layout when the window leaves desktop 1, so its record is released and keeps
    // that zone. Then the monitor goes away. The zone waits for the monitor too.
    void releasedRecord_keepsItsZoneForAnAbsentMonitor_data()
    {
        QTest::addColumn<bool>("goesInTheSession");
        QTest::newRow("goes away in the session") << true;
        QTest::newRow("goes away while stopped") << false;
    }

    void releasedRecord_keepsItsZoneForAnAbsentMonitor()
    {
        QFETCH(bool, goesInTheSession);
        Session session;
        QVERIFY(session.start(false));
        const QString instance = QStringLiteral("one");
        const QString window = session.announce(instance, kScreenA, {1, 2});
        for (const int desktop : {2, 1}) {
            session.world->runtime->virtualDesktopManager()->updateScreenDesktop(kScreenA, desktop);
            QCoreApplication::processEvents();
            session.world->runtime->snapService()->windowSnapped(window, session.zone(0, desktop - 1), kScreenA);
            QCoreApplication::processEvents();
        }
        const auto giveSecondDesktop = [&session](int layout) {
            session.world->runtime->layoutManager()->assignLayoutById(kScreenA, 2, QString(),
                                                                      session.layouts.at(layout));
            QCoreApplication::processEvents();
        };
        QVERIFY(session.start(false));
        giveSecondDesktop(1);
        session.announce(instance, kScreenA, {1, 2});
        session.describe(instance, kScreenA, {2});
        QCoreApplication::processEvents();
        const auto record = session.tracker()->service()->placementStore().peekExact(window);
        QVERIFY(record);
        const auto slot = record->slotFor(PhosphorEngine::WindowPlacement::snapEngineId());
        QCOMPARE(slot.state, QString(PhosphorEngine::WindowPlacement::stateReleased()));
        QCOMPARE(slot.zonesIn({2, QString()}), QStringList{session.zone(0, 1)});
        if (goesInTheSession) {
            session.world->screenSource->removeScreen(kScreenA);
            QCoreApplication::processEvents();
            session.settle(window, false, /*isShown=*/false);
        } else {
            QVERIFY(session.start(true));
            session.describe(instance, kScreenB, {2});
            session.tracker()->pruneStaleWindows({window});
        }
        const auto waiting = session.waiting(window);
        QCOMPARE(waiting.size(), 1);
        const auto places = waiting.constFirst().places.value(QStringLiteral("snap"));
        QCOMPARE(places.size(), 1);
        QCOMPARE(places.constFirst().context.desktop, 2);
        QCOMPARE(places.constFirst().place.zoneIds, QStringList{session.zone(0, 1)});
        QVERIFY(!waiting.constFirst().isFloatOfUser);

        session.returnScreenA();
        giveSecondDesktop(0);
        session.world->runtime->virtualDesktopManager()->updateScreenDesktop(kScreenA, 2);
        QCoreApplication::processEvents();
        QCOMPARE(session.settle(window, true), static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
        QCOMPARE(session.tracker()->service()->zonesForWindow(window), QStringList{session.zone(0, 1)});
    }

    // The window has a zone on desktop 2, which does not show. The program starts again while desktop 2 has another
    // layout or tiles. The zone waits until the layout is back.
    void zoneOfAHiddenDesktop_waitsForItsLayoutAfterARestart_data()
    {
        QTest::addColumn<bool>("tiles");
        QTest::newRow("another layout") << false;
        QTest::newRow("tiling") << true;
    }
    void zoneOfAHiddenDesktop_waitsForItsLayoutAfterARestart()
    {
        QFETCH(bool, tiles);
        Session session;
        QVERIFY(session.start(false));
        const QString instance = QStringLiteral("one");
        const QString window = session.announce(instance, kScreenA, {2});
        const auto show = [&session](int desktop) {
            session.world->runtime->virtualDesktopManager()->updateScreenDesktop(kScreenA, desktop);
            QCoreApplication::processEvents();
        };
        const auto giveSecondDesktop = [&session](const QString& layout) {
            session.world->runtime->layoutManager()->assignLayoutById(kScreenA, 2, QString(), layout);
            QCoreApplication::processEvents();
        };
        show(2);
        session.world->runtime->snapService()->windowSnapped(window, session.zone(0, 1), kScreenA);
        QCoreApplication::processEvents();
        QVERIFY(session.start(false));
        show(1);
        giveSecondDesktop(tiles ? QStringLiteral("autotile:bsp") : session.layouts.at(1));
        session.announce(instance, kScreenA, {2});
        giveSecondDesktop(session.layouts.at(0));
        show(2);
        QCOMPARE(session.tracker()->service()->zonesForWindow(window), QStringList{session.zone(0, 1)});
    }

    // Desktop 2 gets another layout or tiles while the monitor is away. The monitor comes back before the first layout
    // of desktop 2 does. The zone of desktop 2 waits for that layout.
    void zoneWaitsForItsLayout_whenTheMonitorIsBackFirst_data()
    {
        QTest::addColumn<QVariantList>("desktops");
        QTest::addColumn<bool>("stopsBeforeTheLayout");
        QTest::addColumn<bool>("tiles");
        QTest::newRow("a zone on each desktop") << QVariantList{1, 2} << false << false;
        QTest::newRow("a zone on the hidden desktop only") << QVariantList{2} << false << false;
        QTest::newRow("a zone on each desktop, restart") << QVariantList{1, 2} << true << false;
        QTest::newRow("a zone on the hidden desktop only, restart") << QVariantList{2} << true << false;
    }
    void zoneWaitsForItsLayout_whenTheMonitorIsBackFirst()
    {
        QFETCH(QVariantList, desktops);
        QFETCH(bool, stopsBeforeTheLayout);
        QFETCH(bool, tiles);
        Session session;
        QVERIFY(session.start(false));
        const QString instance = QStringLiteral("one");
        const QString window = session.announce(instance, kScreenA, desktops);
        const auto show = [&session](int desktop) {
            session.world->runtime->virtualDesktopManager()->updateScreenDesktop(kScreenA, desktop);
            QCoreApplication::processEvents();
        };
        const auto giveSecondDesktop = [&session](const QString& layout) {
            session.world->runtime->layoutManager()->assignLayoutById(kScreenA, 2, QString(), layout);
            QCoreApplication::processEvents();
        };
        for (const QVariant& desktop : desktops | std::views::reverse) {
            show(desktop.toInt());
            session.world->runtime->snapService()->windowSnapped(window, session.zone(0, desktop.toInt() - 1),
                                                                 kScreenA);
            QCoreApplication::processEvents();
        }
        show(1);
        const QString other = tiles ? QStringLiteral("autotile:bsp") : session.layouts.at(1);
        const bool isShown = desktops.contains(1);
        session.world->screenSource->removeScreen(kScreenA);
        QCoreApplication::processEvents();
        session.settle(window, false, isShown);
        giveSecondDesktop(other);
        session.returnScreenA();
        session.settle(window, true, isShown);
        QCOMPARE(session.tracker()->service()->zonesForWindow(window),
                 isShown ? QStringList{session.zone(0, 0)} : QStringList{});
        if (stopsBeforeTheLayout) {
            QVERIFY(session.start(false));
            giveSecondDesktop(other);
            session.announce(instance, kScreenA, desktops);
        }
        giveSecondDesktop(session.layouts.at(0));
        show(2);
        QCOMPARE(session.tracker()->service()->zonesForWindow(window), QStringList{session.zone(0, 1)});
    }

    // The window floats on desktop 1 and has a zone on desktop 2. The monitor goes away, and the user looks at desktop
    // 2 on the other monitor. When the monitor is back, desktop 1 tiles and desktop 2 has another layout. The zone
    // waits for its layout.
    void zoneWaitsForItsLayout_afterALookAtTheOtherMonitor()
    {
        Session session;
        QVERIFY(session.start(false));
        const QString window = session.announce(QStringLiteral("one"), kScreenA, {1, 2});
        const auto show = [&session](const QString& screenId, int desktop) {
            session.world->runtime->virtualDesktopManager()->updateScreenDesktop(screenId, desktop);
            QCoreApplication::processEvents();
        };
        const auto give = [&session](int desktop, const QString& layout) {
            session.world->runtime->layoutManager()->assignLayoutById(kScreenA, desktop, QString(), layout);
            QCoreApplication::processEvents();
        };
        for (const int desktop : {2, 1}) {
            show(kScreenA, desktop);
            session.world->runtime->snapService()->windowSnapped(window, session.zone(0, desktop - 1), kScreenA);
            QCoreApplication::processEvents();
        }
        session.tracker()->setWindowFloating(window, true);
        QCoreApplication::processEvents();
        session.world->screenSource->removeScreen(kScreenA);
        QCoreApplication::processEvents();
        session.settle(window, false);
        show(kScreenB, 2);
        show(kScreenB, 1);
        give(1, QStringLiteral("autotile:bsp"));
        give(2, session.layouts.at(1));
        session.returnScreenA();
        session.settle(window, true);
        give(2, session.layouts.at(0));
        show(kScreenA, 2);
        QCOMPARE(session.tracker()->service()->zonesForWindow(window), QStringList{session.zone(0, 1)});
    }

    // The desktop that shows gets another layout while the monitor is away. When the first layout is back, the window
    // stays where it is.
    void layoutThatIsBackInView_movesNoWindow()
    {
        Session session;
        QVERIFY(session.start(false));
        const QString window = session.announce(QStringLiteral("one"), kScreenA, {1});
        const auto give = [&session](const QString& layout) {
            session.world->runtime->layoutManager()->assignLayoutById(kScreenA, 1, QString(), layout);
            QCoreApplication::processEvents();
        };
        session.world->runtime->snapService()->windowSnapped(window, session.zone(0, 0), kScreenA);
        QCoreApplication::processEvents();
        session.world->screenSource->removeScreen(kScreenA);
        QCoreApplication::processEvents();
        session.settle(window, false);
        give(session.layouts.at(1));
        session.returnScreenA();
        session.settle(window, true);
        QVERIFY(session.tracker()->service()->zonesForWindow(window).isEmpty());
        give(session.layouts.at(0));
        session.world->runtime->virtualDesktopManager()->updateScreenDesktop(kScreenA, 2);
        QCoreApplication::processEvents();
        session.world->runtime->virtualDesktopManager()->updateScreenDesktop(kScreenA, 1);
        QCoreApplication::processEvents();
        QVERIFY(session.tracker()->service()->zonesForWindow(window).isEmpty());
    }

    // The window waits for its monitor, and only its desktops change. That is no move by the user on this monitor, so
    // the place on the desktops that it keeps waits on.
    void newDesktopsOfAWindow_keepTheWaitingPlace_data()
    {
        QTest::addColumn<QVariantList>("before");
        QTest::addColumn<QVariantList>("after");
        QTest::addColumn<int>("mode");
        QTest::addColumn<bool>("isFloat");
        for (const auto& [name, mode] : {std::pair("snapping", Session::Snapping)}) {
            for (const bool isFloat : {false, true}) {
                const char* const what = isFloat ? "float" : "place";
                QTest::addRow("%s, %s, one more desktop", name, what)
                    << QVariantList{1} << QVariantList{1, 2} << int(mode) << isFloat;
                QTest::addRow("%s, %s, not on the desktop in view", name, what)
                    << QVariantList{1, 2} << QVariantList{2} << int(mode) << isFloat;
                QTest::addRow("%s, %s, only on the desktop in view", name, what)
                    << QVariantList{1, 2} << QVariantList{1} << int(mode) << isFloat;
            }
        }
    }
    void newDesktopsOfAWindow_keepTheWaitingPlace()
    {
        QFETCH(const QVariantList, before);
        QFETCH(const QVariantList, after);
        QFETCH(const int, mode);
        QFETCH(const bool, isFloat);
        Session session;
        session.mode = static_cast<Session::Mode>(mode);
        QVERIFY(session.start(false));
        const QString instance = QStringLiteral("one");
        const QString window = session.announce(instance, kScreenA, before);
        for (const QVariant& desktop : before | std::views::reverse) {
            session.world->runtime->virtualDesktopManager()->updateScreenDesktop(kScreenA, desktop.toInt());
            QCoreApplication::processEvents();
            if (mode == Session::Snapping) {
                session.world->runtime->snapService()->windowSnapped(window, session.zone(0, desktop.toInt() - 1),
                                                                     kScreenA);
                QCoreApplication::processEvents();
            }
            if (isFloat) {
                session.tracker()->setWindowFloating(window, true);
                QCoreApplication::processEvents();
            }
        }
        session.removeScreenA({window});
        QCOMPARE(session.waiting(window).size(), 1);
        session.describe(instance, kScreenB, after);
        QCoreApplication::processEvents();
        QCOMPARE(session.waiting(window).size(), 1);
    }

    // The monitor came back and the user gave the window a new zone there. The older place of the time before does not
    // replace it after a restart or a second absence.
    void newZoneOnTheReturnedMonitor_replacesTheWaitingOne_data()
    {
        QTest::addColumn<bool>("isOnHiddenDesktop");
        QTest::addColumn<bool>("goesAwayAgain");
        QTest::addColumn<int>("restarts");
        for (const bool isHidden : {false, true}) {
            for (const bool goes : {false, true}) {
                for (const int restarts : {0, 1}) {
                    QTest::addRow("the new zone is %s, %s, %d restarts", isHidden ? "out of view" : "in view",
                                  goes ? "a second absence" : "no second absence", restarts)
                        << isHidden << goes << restarts;
                }
            }
        }
    }
    void newZoneOnTheReturnedMonitor_replacesTheWaitingOne()
    {
        QFETCH(const bool, isOnHiddenDesktop);
        QFETCH(const bool, goesAwayAgain);
        QFETCH(const int, restarts);
        Session session;
        QVERIFY(session.start(false));
        const QString instance = QStringLiteral("one");
        const QString window = session.announce(instance, kScreenA, {1, 2});
        const int desktop = isOnHiddenDesktop ? 2 : 1;
        const auto show = [&session](int number) {
            session.world->runtime->virtualDesktopManager()->updateScreenDesktop(kScreenA, number);
            QCoreApplication::processEvents();
        };
        const auto snapOn = [&](int number, int zone) {
            show(number);
            session.world->runtime->snapService()->windowSnapped(window, session.zone(0, zone), kScreenA);
            QCoreApplication::processEvents();
        };
        snapOn(desktop, 0);
        show(1);
        session.removeScreenA({window});
        session.returnScreenA();
        // The compositor left the window on the other monitor, and the user moves it back.
        session.describe(instance, kScreenA, {1, 2});
        snapOn(desktop, 1);
        show(1);
        if (goesAwayAgain) {
            session.world->screenSource->removeScreen(kScreenA);
            QCoreApplication::processEvents();
            session.settle(window, false, true, 1, 1);
        }
        for (int i = 0; i < restarts; ++i) {
            QVERIFY(session.start(goesAwayAgain));
            session.announce(instance, goesAwayAgain ? kScreenB : kScreenA, {1, 2});
        }
        if (goesAwayAgain) {
            session.returnScreenA();
            session.settle(window, true, true, 1, 1);
        }
        show(desktop);
        QCOMPARE(session.tracker()->service()->zonesForWindow(window), QStringList{session.zone(0, 1)});
    }

    // The window has a place on each desktop of the monitor that came back. A new zone by the user ends the wait: the
    // window gets its place on the other desktop back. A move to the monitor or an automatic zone does not end it.
    void newZoneOnTheReturnedMonitor_keepsTheOtherDesktop_data()
    {
        QTest::addColumn<bool>("floatsInView");
        QTest::addColumn<int>("shown");
        QTest::addColumn<QString>("action");
        for (const bool isFloat : {false, true}) {
            for (const int shown : {1, 2}) {
                for (const char* const action :
                     {"a new zone", "only a move", "an automatic zone", "a move into a zone", "a zone out of view"}) {
                    QTest::addRow("%s on desktop 1, desktop %d shows, %s", isFloat ? "a float" : "a zone", shown,
                                  action)
                        << isFloat << shown << QString::fromLatin1(action);
                }
            }
        }
    }
    void newZoneOnTheReturnedMonitor_keepsTheOtherDesktop()
    {
        QFETCH(const bool, floatsInView);
        QFETCH(const int, shown);
        QFETCH(const QString, action);
        const bool isSnapped = action == QStringLiteral("a new zone");
        Session session;
        QVERIFY(session.start(false));
        const QString instance = QStringLiteral("one");
        const QString window = session.announce(instance, kScreenA, {1, 2});
        const auto show = [&session](int desktop) {
            session.world->runtime->virtualDesktopManager()->updateScreenDesktop(kScreenA, desktop);
            QCoreApplication::processEvents();
        };
        const auto snapTo = [&](int zone) {
            session.world->runtime->snapService()->windowSnapped(window, session.zone(0, zone), kScreenA);
            QCoreApplication::processEvents();
        };
        for (const int desktop : {2, 1}) {
            show(desktop);
            snapTo(0);
        }
        if (floatsInView) {
            session.tracker()->setWindowFloating(window, true);
            QCoreApplication::processEvents();
        }
        const auto waitsFor = [&](int desktop) {
            const QList<PhosphorEngine::WaitingPlaces> waiting = session.waiting(window);
            return std::ranges::any_of(waiting, [&](const PhosphorEngine::WaitingPlaces& each) {
                const auto places = each.places.value(PhosphorEngine::WindowPlacement::snapEngineId());
                return each.physicalId == kScreenA
                    && std::ranges::any_of(places, [&](const PhosphorEngine::WaitingPlace& place) {
                           return place.context.desktop == desktop;
                       });
            });
        };
        session.removeScreenA({window});
        session.returnScreenA();
        QVERIFY(waitsFor(1) && waitsFor(2));
        show(shown);
        // The compositor left the window on the other monitor, and the user moves it back.
        session.describe(instance, kScreenA, {1, 2});
        session.tracker()->windowScreenChanged(window, kScreenA);
        QCoreApplication::processEvents();
        if (isSnapped) {
            snapTo(1);
        } else if (action == QStringLiteral("an automatic zone")) {
            for (PhosphorZones::Layout* const layout : session.world->runtime->layoutManager()->layouts()) {
                layout->setAutoAssign(true);
            }
            int x = 0;
            int y = 0;
            int width = 0;
            int height = 0;
            bool isPlaced = false;
            session.world->runtime->snapService()->snapToEmptyZone(window, kScreenA, false, x, y, width, height,
                                                                   isPlaced);
            QVERIFY(isPlaced || floatsInView);
            QCoreApplication::processEvents();
        } else if (action == QStringLiteral("a move into a zone")) {
            // The program itself moves a window like this, for example back to its workspace.
            PhosphorEngine::IPlacementEngine::HandoffContext move;
            move.windowId = window;
            move.toScreenId = kScreenA;
            move.sourceZoneIds = {session.zone(0, 1)};
            session.world->snap()->handoffReceive(move);
            QCoreApplication::processEvents();
        } else if (action == QStringLiteral("a zone out of view")) {
            // As the move over the edge to the next desktop does it.
            session.world->snap()->commitSnap(window, session.zone(0, 1), kScreenA,
                                              PhosphorEngine::SnapIntent::UserInitiated, 3 - shown);
            QCoreApplication::processEvents();
        }
        QCOMPARE(waitsFor(1), !isSnapped);
        QCOMPARE(waitsFor(2), !isSnapped);
        if (isSnapped) {
            const auto zones = [&] {
                return session.tracker()->service()->zonesForWindow(window);
            };
            QCOMPARE(zones(), QStringList{session.zone(0, 1)});
            show(3 - shown);
            const bool isFloatThere = floatsInView && shown == 2;
            QCOMPARE(session.tracker()->isWindowFloating(window), isFloatThere);
            QCOMPARE(zones(), isFloatThere ? QStringList() : QStringList{session.zone(0, 0)});
            show(shown);
            QCOMPARE(zones(), QStringList{session.zone(0, 1)});
        }
    }

    // The window has a zone on each desktop of the monitor that came back. The user gives it a new one on desktop 1,
    // and the monitor goes away again before desktop 2 showed. Each desktop has its last zone when the monitor is back.
    void secondAbsence_keepsTheZoneOfEachDesktop_data()
    {
        QTest::addColumn<bool>("isStopped");
        QTest::addColumn<bool>("isSnapped");
        QTest::addColumn<bool>("isAway");
        for (const bool isStopped : {false, true}) {
            for (const bool isSnapped : {false, true}) {
                QTest::addRow("%s, %s", isStopped ? "the program does not run" : "the program runs",
                              isSnapped ? "a new zone" : "no new zone")
                    << isStopped << isSnapped << true;
            }
        }
        QTest::addRow("only a restart, a new zone") << true << true << false;
    }
    void secondAbsence_keepsTheZoneOfEachDesktop()
    {
        QFETCH(const bool, isStopped);
        QFETCH(const bool, isSnapped);
        QFETCH(const bool, isAway);
        Session session;
        QVERIFY(session.start(false));
        const QString instance = QStringLiteral("one");
        const QString window = session.announce(instance, kScreenA, {1, 2});
        const auto show = [&session](int desktop) {
            session.world->runtime->virtualDesktopManager()->updateScreenDesktop(kScreenA, desktop);
            QCoreApplication::processEvents();
        };
        const auto snapTo = [&](int zone) {
            session.world->runtime->snapService()->windowSnapped(window, session.zone(0, zone), kScreenA);
            QCoreApplication::processEvents();
        };
        for (const int desktop : {2, 1}) {
            show(desktop);
            snapTo(0);
        }
        session.removeScreenA({window});
        session.returnScreenA();
        if (isSnapped) {
            session.describe(instance, kScreenA, {1, 2});
            snapTo(1);
        }
        const int moves = isSnapped ? 1 : 0;
        if (isStopped) {
            QVERIFY(session.start(isAway));
            session.announce(instance, isAway ? kScreenB : kScreenA, {1, 2});
        } else {
            session.world->screenSource->removeScreen(kScreenA);
            QCoreApplication::processEvents();
            session.settle(window, false, true, moves, moves);
        }
        if (isAway) {
            session.returnScreenA();
            session.settle(window, true, true, moves, moves);
        }
        show(1);
        QCOMPARE(session.tracker()->service()->zonesForWindow(window), QStringList{session.zone(0, isSnapped ? 1 : 0)});
        show(2);
        QCOMPARE(session.tracker()->service()->zonesForWindow(window), QStringList{session.zone(0, 0)});
    }

    // Two windows are on the monitor that goes away. When it is back, only the second one goes back to it. The monitor
    // goes away again, and the place of the first window waits on.
    void secondAbsence_keepsThePlaceOfAWindowThatStayedAway_data()
    {
        QTest::addColumn<int>("mode");
        QTest::addColumn<bool>("isFloat");
        QTest::addColumn<bool>("isOtherBack");
        for (const auto& [name, mode] : {std::pair("snapping", Session::Snapping)}) {
            for (const bool isFloat : {false, true}) {
                for (const bool isOtherBack : {false, true}) {
                    QTest::addRow("%s, %s, the other window %s", name, isFloat ? "a float" : "a place",
                                  isOtherBack ? "went back" : "stayed away too")
                        << int(mode) << isFloat << isOtherBack;
                }
            }
        }
    }
    void secondAbsence_keepsThePlaceOfAWindowThatStayedAway()
    {
        QFETCH(const int, mode);
        QFETCH(const bool, isFloat);
        QFETCH(const bool, isOtherBack);
        Session session;
        session.mode = static_cast<Session::Mode>(mode);
        QVERIFY(session.start(false));
        QStringList windows;
        for (const QString& instance : {QStringLiteral("one"), QStringLiteral("two")}) {
            const QString window = session.announce(instance, kScreenA);
            windows.append(window);
            if (mode == Session::Snapping) {
                session.world->runtime->snapService()->windowSnapped(window, session.zone(0, windows.size() - 1),
                                                                     kScreenA);
                QCoreApplication::processEvents();
            }
        }
        if (isFloat) {
            session.tracker()->setWindowFloating(windows.at(0), true);
            QCoreApplication::processEvents();
        }
        const auto waits = [&](const QString& window) {
            return std::ranges::contains(session.waiting(window), QString(kScreenA),
                                         &PhosphorEngine::WaitingPlaces::physicalId);
        };
        session.removeScreenA(windows);
        QVERIFY(waits(windows.at(0)) && waits(windows.at(1)));
        session.returnScreenA();
        if (isOtherBack) {
            session.settle(windows.at(1), true);
            QVERIFY(!waits(windows.at(1)));
        }
        QVERIFY(waits(windows.at(0)));
        session.world->screenSource->removeScreen(kScreenA);
        QCoreApplication::processEvents();
        if (isOtherBack) {
            session.settle(windows.at(1), false);
        }
        QVERIFY(waits(windows.at(0)));
        QVERIFY(waits(windows.at(1)));
        session.returnScreenA();
        for (const QString& window : std::as_const(windows)) {
            session.settle(window, true);
        }
        for (const QString& window : std::as_const(windows)) {
            const bool floats = isFloat && window == windows.at(0);
            if (floats) {
                QVERIFY(session.tracker()->isWindowFloating(window));
            } else {
                QCOMPARE(session.tracker()->service()->zonesForWindow(window),
                         QStringList{session.zone(0, windows.indexOf(window))});
            }
        }
    }

    // The window has a zone on the left part of a split monitor, on desktop 1, and one on desktop 2 on one of the
    // parts. The monitor comes back, and the user gives the window a zone on the left part. The window stays in it.
    void newZoneOnAPartOfTheReturnedMonitor_keepsTheWindow_data()
    {
        QTest::addColumn<int>("partOfDesktop2");
        QTest::newRow("the same part") << 0;
        QTest::newRow("the other part") << 1;
    }
    void newZoneOnAPartOfTheReturnedMonitor_keepsTheWindow()
    {
        QFETCH(const int, partOfDesktop2);
        Session session;
        QVERIFY(session.start(false));
        PhosphorScreens::VirtualScreenConfig split;
        split.physicalScreenId = kScreenA;
        QStringList parts;
        for (int i = 0; i < 2; ++i) {
            parts.append(PhosphorIdentity::VirtualScreenId::make(kScreenA, i));
            split.screens.append(PhosphorScreens::VirtualScreenDef{.id = parts.constLast(),
                                                                   .physicalScreenId = kScreenA,
                                                                   .displayName = QStringLiteral("Part %1").arg(i),
                                                                   .region = QRectF(i * 0.5, 0.0, 0.5, 1.0),
                                                                   .index = i});
        }
        QVERIFY(session.world->runtime->settings()->setVirtualScreenConfig(kScreenA, split));
        QTRY_VERIFY(session.world->runtime->screenManager()->hasVirtualScreens(kScreenA));
        for (const QString& part : std::as_const(parts)) {
            session.world->runtime->layoutManager()->assignLayoutById(part, 0, QString(), session.layouts.at(0));
        }
        QCoreApplication::processEvents();
        const QString instance = QStringLiteral("one");
        const QString window = session.announce(instance, parts.at(0), {1, 2});
        const auto show = [&](int desktop) {
            for (const QString& screenId : QStringList{kScreenA} + parts) {
                session.world->runtime->virtualDesktopManager()->updateScreenDesktop(screenId, desktop);
            }
            QCoreApplication::processEvents();
        };
        const auto snapTo = [&](int zone, int part) {
            session.world->runtime->snapService()->windowSnapped(window, session.zone(0, zone), parts.at(part));
            QCoreApplication::processEvents();
        };
        const auto zones = [&] {
            return session.tracker()->service()->zonesForWindow(window);
        };
        show(2);
        snapTo(0, partOfDesktop2);
        QCOMPARE(zones(), QStringList{session.zone(0, 0)});
        show(1);
        snapTo(0, 0);
        QCOMPARE(zones(), QStringList{session.zone(0, 0)});
        session.removeScreenA({window});
        session.returnScreenA();
        QTRY_VERIFY(session.world->runtime->screenManager()->hasVirtualScreens(kScreenA));
        show(1);
        session.describe(instance, kScreenA, {1, 2});
        snapTo(1, 0);
        QCOMPARE(zones(), QStringList{session.zone(0, 1)});
        QCOMPARE(session.world->snap()->screenForTrackedWindow(window), parts.at(0));
        show(2);
        if (partOfDesktop2 == 0) {
            QCOMPARE(zones(), QStringList{session.zone(0, 0)});
        }
        show(1);
        QCOMPARE(zones(), QStringList{session.zone(0, 1)});
        QCOMPARE(session.world->snap()->screenForTrackedWindow(window), parts.at(0));
    }

    // The float of a window on two desktops is one of the desktop in view. The zone on the other one stays in use.
    void floatOnTheDesktopInView_keepsTheZoneOfTheOtherOne()
    {
        World world(1, 2);
        QVERIFY(world.start());
        auto* const layout = world.assignTwoZoneSnapping(kScreenA);
        auto* const tracker = world.runtime->windowTracker();
        const QString app = QStringLiteral("org.example.app");
        const QString window = world.pushWindow(QStringLiteral("now"), app, QRect(100, 100, 800, 600));
        world.showOnDesktops(QStringLiteral("now"), app, {1, 2});
        const QUuid zone = layout->zones().first()->id();
        world.snap()->commitSnap(window, zone.toString(), kScreenA);
        QCoreApplication::processEvents();
        const auto isUsedOn = [&](int desktop) {
            return tracker->service()->buildOccupiedZoneSet(kScreenA, desktop).contains(zone);
        };
        QVERIFY(isUsedOn(1));

        tracker->screenDesktopChanged(kScreenA, 2);
        QCoreApplication::processEvents();
        tracker->setWindowFloating(window, true);
        QCoreApplication::processEvents();
        QVERIFY(tracker->isWindowFloating(window));
        QVERIFY(isUsedOn(1));
        QVERIFY(!isUsedOn(2));
        const QString other = layout->zones().at(1)->id().toString();
        QCOMPARE(tracker->service()->findEmptyZoneInLayout(layout, kScreenA, 1), other);
        QCOMPARE(tracker->service()->findEmptyZoneInLayout(layout, kScreenA, 2), zone.toString());

        tracker->screenDesktopChanged(kScreenA, 1);
        QCoreApplication::processEvents();
        QVERIFY(isUsedOn(1));
    }

    // The window floats on one of its desktops. The zone on the other one stays in use while a third is in view.
    void floatOnAHiddenDesktop_keepsTheZoneOfTheOtherOne_data()
    {
        QTest::addColumn<int>("floated");
        QTest::addColumn<int>("snappedFirst");
        for (const int floated : {1, 2}) {
            for (const int snappedFirst : {1, 2}) {
                QTest::addRow("floats on %d, snapped first on %d", floated, snappedFirst) << floated << snappedFirst;
            }
        }
    }
    void floatOnAHiddenDesktop_keepsTheZoneOfTheOtherOne()
    {
        QFETCH(int, floated);
        QFETCH(int, snappedFirst);
        const int kept = 3 - floated;
        World world(1, 3);
        QVERIFY(world.start());
        const auto* const layout = world.assignTwoZoneSnapping(kScreenA);
        auto* const tracker = world.runtime->windowTracker();
        const auto show = [&](int desktop) {
            tracker->screenDesktopChanged(kScreenA, desktop);
            QCoreApplication::processEvents();
        };
        const QString app = QStringLiteral("org.example.app");
        const QString window = world.pushWindow(QStringLiteral("now"), app, QRect(100, 100, 800, 600));
        world.showOnDesktops(QStringLiteral("now"), app, {1, 2});
        const QUuid zone = layout->zones().first()->id();
        for (const int desktop : {snappedFirst, 3 - snappedFirst}) {
            show(desktop);
            world.snap()->commitSnap(window, zone.toString(), kScreenA);
            QCoreApplication::processEvents();
        }
        show(floated);
        tracker->setWindowFloating(window, true);
        QCoreApplication::processEvents();
        const auto isUsedOn = [&](int desktop) {
            return tracker->service()->buildOccupiedZoneSet(kScreenA, desktop).contains(zone);
        };
        QVERIFY(!isUsedOn(floated));
        QVERIFY(isUsedOn(kept));

        show(3);
        QVERIFY(!isUsedOn(floated));
        QVERIFY(isUsedOn(kept));
    }

    /// On a split physical monitor where vs:0 runs Snapping and vs:1 runs Opt-Out
    /// (autotile:none), calling setWindowFloatingForScreen with vs:1 on a window
    /// whose record belongs to live vs:0 must not wipe vs:0's snap float or
    /// placeByContext user floats.
    void optOutSiblingVirtualScreenDoesNotWipeLiveSnapFloat()
    {
        using Mode = PhosphorZones::AssignmentEntry::Mode;
        using PhosphorEngine::DesktopContext;
        using PhosphorEngine::DesktopPlace;
        using PhosphorEngine::WindowPlacement;
        World world(1, 2);
        QVERIFY(world.start());
        const QString layoutId = world.assignTwoZoneSnapping(kScreenA)->id().toString();
        const auto choose = [&](const QString& screenId, Mode mode, const QString& algo = QStringLiteral("bsp")) {
            PhosphorZones::AssignmentEntry entry;
            entry.mode = mode;
            entry.snappingLayout = layoutId;
            entry.tilingAlgorithm = algo;
            world.runtime->layoutManager()->setAssignmentEntryDirect(screenId, 0, QString(), entry);
            QCoreApplication::processEvents();
        };
        PhosphorScreens::VirtualScreenConfig split;
        split.physicalScreenId = kScreenA;
        QStringList parts;
        for (int i = 0; i < 2; ++i) {
            parts.append(kScreenA + QStringLiteral("/vs:%1").arg(i));
            split.screens.append(PhosphorScreens::VirtualScreenDef{.id = parts.constLast(),
                                                                   .physicalScreenId = kScreenA,
                                                                   .displayName = QStringLiteral("Part %1").arg(i),
                                                                   .region = QRectF(i * 0.5, 0.0, 0.5, 1.0),
                                                                   .index = i});
        }
        QVERIFY(world.runtime->settings()->setVirtualScreenConfig(kScreenA, split));
        QTRY_COMPARE(world.runtime->screenManager()->effectiveScreenIds(), parts);
        QCoreApplication::processEvents();

        const QString vs0 = parts.at(0);
        const QString vs1 = parts.at(1);
        choose(vs0, Mode::Snapping);
        choose(vs1, Mode::Autotile, QString(PhosphorZones::NoTilingAlgorithm));

        const QString app = QStringLiteral("org.example.siblingoptout");
        const QString window = world.pushWindow(QStringLiteral("now"), app, kOlderFree);
        world.showOnDesktops(QStringLiteral("now"), app, QVariantList{1, 2});
        auto* const tracker = world.runtime->windowTracker();
        auto* const service = tracker->service();
        service->recordFreeGeometry(window, vs0, kOlderFree, true);
        tracker->setWindowFloatingForScreen(window, vs0, true);
        QCoreApplication::processEvents();
        service->recordPlace(window, WindowPlacement::snapEngineId(), vs0, DesktopContext{1, QString()},
                             DesktopPlace{true, {}});
        service->recordPlace(window, WindowPlacement::snapEngineId(), vs0, DesktopContext{2, QString()},
                             DesktopPlace{true, {}});

        const auto beforeRec = service->placementStore().peekExact(window);
        QVERIFY(beforeRec.has_value());
        QCOMPARE(beforeRec->screenId, vs0);
        QCOMPARE(beforeRec->slotFor(WindowPlacement::snapEngineId()).state, WindowPlacement::stateFloating());
        QVERIFY(world.snap()->isFloating(window));

        // Call setWindowFloatingForScreen with live sibling opt-out screen vs:1.
        tracker->setWindowFloatingForScreen(window, vs1, true);
        QCoreApplication::processEvents();

        QVERIFY(world.snap()->isFloating(window));
        const auto afterRec = service->placementStore().peekExact(window);
        QVERIFY(afterRec.has_value());
        QCOMPARE(afterRec->screenId, vs0);
        const PhosphorEngine::EngineSlot snapSlot = afterRec->slotFor(WindowPlacement::snapEngineId());
        QCOMPARE(snapSlot.state, WindowPlacement::stateFloating());
        QVERIFY(snapSlot.placeByContext.contains(DesktopContext{1, QString()}));
        QVERIFY(snapSlot.placeByContext.contains(DesktopContext{2, QString()}));
        QVERIFY(snapSlot.placeByContext.value(DesktopContext{1, QString()}).isFloatOfUser());
        QVERIFY(snapSlot.placeByContext.value(DesktopContext{2, QString()}).isFloatOfUser());
    }

    /// A restart gives a window that is new to snapping a free zone too. The window with no zone comes first in the
    /// sweep.
    void aWindowNewToSnappingGetsAFreeZoneAfterARestart_data()
    {
        QTest::addColumn<QString>("engine");
        QTest::addColumn<QString>("what");
        QTest::addColumn<int>("zoneNumber"); // 0 is no zone.
        for (const QLatin1StringView engine : {PhosphorEngine::WindowPlacement::autotileEngineId(),
                                               PhosphorEngine::WindowPlacement::scrollingEngineId()}) {
            for (const auto& [what, zoneNumber] : QList<std::pair<const char*, int>>{{"new", 1},
                                                                                     {"option off", 0},
                                                                                     {"user float", 0},
                                                                                     {"a zone before", 2},
                                                                                     {"zone 1 is kept", 2},
                                                                                     {"no free zone", 0}}) {
                QTest::addRow("%s, %s", engine.data(), what)
                    << QString(engine) << QString::fromLatin1(what) << zoneNumber;
            }
        }
    }
    void aWindowNewToSnappingGetsAFreeZoneAfterARestart()
    {
        using PhosphorEngine::WindowPlacement;
        QFETCH(const QString, engine);
        QFETCH(const QString, what);
        QFETCH(const int, zoneNumber);
        World world(1, 1);
        QVERIFY(world.start());
        const PhosphorZones::Layout* const layout = world.assignTwoZoneSnapping(kScreenA);
        const auto zone = [&](int number) {
            return layout->zoneByNumber(number)->id().toString();
        };
        auto* const tracker = world.runtime->windowTracker();
        world.runtime->settings()->setAutoAssignAllLayouts(what != QStringLiteral("option off"));
        QCoreApplication::processEvents();
        QStringList windows;
        const auto add = [&](const QString& id, bool isFloat, const QString& snapZone) {
            const QString app = QStringLiteral("org.example.") + id;
            const QString window = world.pushWindow(id, app, QRect(100, 100, 800, 600));
            world.showWindow(id, app);
            WindowPlacement record;
            record.windowId = window;
            record.appId = app;
            record.screenId = kScreenA;
            record.virtualDesktop = 1;
            record.freeGeometryByScreen.insert(kScreenA, QRect(300, 300, 700, 500));
            PhosphorEngine::EngineSlot tile;
            tile.state = WindowPlacement::stateTiled();
            record.engines.insert(engine, tile);
            if (!snapZone.isEmpty()) {
                PhosphorEngine::EngineSlot slot;
                slot.state = isFloat ? WindowPlacement::stateFloating() : WindowPlacement::stateSnapped();
                slot.zoneIds = QStringList{snapZone};
                record.engines.insert(QString(WindowPlacement::snapEngineId()), slot);
            }
            windows.append(window);
            return tracker->service()->placementStore().record(record);
        };
        const bool wasThere = what == QStringLiteral("user float") || what == QStringLiteral("a zone before");
        QVERIFY(add(QStringLiteral("now"), what == QStringLiteral("user float"), wasThere ? zone(2) : QString()));
        const int otherCount = what == QStringLiteral("zone 1 is kept") ? 1
            : what == QStringLiteral("no free zone")                    ? 2
                                                                        : 0;
        for (int i = 1; i <= otherCount; ++i) {
            QVERIFY(add(QStringLiteral("other%1").arg(i), false, zone(i)));
        }
        for (const QString& window : std::as_const(windows)) {
            int x = 0;
            int y = 0;
            int w = 0;
            int h = 0;
            bool shouldSnap = false;
            world.runtime->snapService()->resolveWindowRestore(
                window, kScreenA, false, static_cast<int>(PhosphorEngine::RestoreReason::DaemonRestartSweep), x, y, w,
                h, shouldSnap);
            QCoreApplication::processEvents();
        }
        const auto* const service = tracker->service();
        QCOMPARE(service->zoneForWindow(windows.first()), zoneNumber > 0 ? zone(zoneNumber) : QString());
        QCOMPARE(tracker->isWindowFloating(windows.first()), zoneNumber == 0);
        for (int i = 1; i <= otherCount; ++i) {
            QCOMPARE(service->zoneForWindow(windows.at(i)), zone(i));
        }
    }

    // When SnapEngine::setCurrentActivity transitions from empty to a known activity,
    // an existing explicit-activity placement must be preserved instead of clobbered
    // by an activity-less entry.
    void setCurrentActivityPreservesExistingExplicitActivityPlacement()
    {
        World world(2, 2, /*isScreenAAway=*/false, /*withActivities=*/true);
        QVERIFY(world.start());
        const auto* const layout = world.assignTwoZoneSnapping(kScreenA);
        QCoreApplication::processEvents();

        const QString app = QStringLiteral("org.example.app");
        const QString instance = QStringLiteral("act");
        const QString window = world.pushWindow(instance, app, QRect(100, 100, 800, 600));
        world.showWindow(instance, app);

        // While the activity is still unknown (empty), readopt an explicit-activity placement
        // for "home" and also snap under the empty activity on the same screen and desktop.
        const QString emptyActZone = layout->zones().at(0)->id().toString();
        const QString homeZone = layout->zones().at(1)->id().toString();
        world.snap()->restoreParked(
            window, kScreenA,
            {PhosphorEngine::WaitingPlace{kScreenA, {1, QStringLiteral("home")}, {false, {homeZone}, false}}});
        QVERIFY(world.snap()->readoptParked(window, kScreenA, kScreenA));

        world.runtime->snapService()->windowSnapped(window, emptyActZone, kScreenA);
        QCoreApplication::processEvents();
        const auto* const emptyBefore = world.snap()->stateForContext(kScreenA, 1, QString());
        const auto* const homeBefore = world.snap()->stateForContext(kScreenA, 1, QStringLiteral("home"));
        QVERIFY(emptyBefore && emptyBefore->containsWindow(window));
        QVERIFY(homeBefore && homeBefore->containsWindow(window));

        // Activity becomes known late: "home" must keep homeZone instead of being clobbered.
        world.activities->enter(QStringLiteral("home"));
        QCoreApplication::processEvents();
        QCOMPARE(world.snap()->zoneForWindow(window), homeZone);
        const auto* const emptyAfter = world.snap()->stateForContext(kScreenA, 1, QString());
        QVERIFY(!emptyAfter || !emptyAfter->containsWindow(window));
    }

    // Desktop 2 has layout A and a window in one of its zones. After a restart
    // or a monitor absence, desktop 2 gets layout B and is viewed (making the
    // window a member without a zone). When desktop 2 gets layout A again while
    // hidden, the window gets its zone back.
    void zoneReturns_whenLayoutComesBackWhileDesktopIsHidden_data()
    {
        QTest::addColumn<QString>("event");
        QTest::addColumn<QVariantList>("desktops");
        for (const char* const event : {"no restart", "a restart", "an absence"}) {
            QTest::addRow("%s, a zone on both desktops", event) << QString::fromLatin1(event) << QVariantList{1, 2};
            QTest::addRow("%s, a zone on the hidden desktop only", event)
                << QString::fromLatin1(event) << QVariantList{2};
        }
    }
    void zoneReturns_whenLayoutComesBackWhileDesktopIsHidden()
    {
        QFETCH(const QString, event);
        QFETCH(const QVariantList, desktops);
        Session session;
        QVERIFY(session.start(false));
        const QString instance = QStringLiteral("one");
        const QString window = session.announce(instance, kScreenA, desktops);
        const auto show = [&session](int desktop) {
            session.world->runtime->virtualDesktopManager()->updateScreenDesktop(kScreenA, desktop);
            QCoreApplication::processEvents();
        };
        const auto giveSecondDesktop = [&session](const QString& layout) {
            session.world->runtime->layoutManager()->assignLayoutById(kScreenA, 2, QString(), layout);
            QCoreApplication::processEvents();
        };
        for (const QVariant& desktop : desktops | std::views::reverse) {
            show(desktop.toInt());
            session.world->runtime->snapService()->windowSnapped(window, session.zone(0, desktop.toInt() - 1),
                                                                 kScreenA);
            QCoreApplication::processEvents();
        }
        show(1);

        const bool isShownOn1 = desktops.contains(1);
        if (event == QLatin1String("a restart")) {
            QVERIFY(session.start(false));
            giveSecondDesktop(session.layouts.at(1));
            session.announce(instance, kScreenA, desktops);
        } else if (event == QLatin1String("an absence")) {
            session.world->screenSource->removeScreen(kScreenA);
            QCoreApplication::processEvents();
            session.settle(window, false, isShownOn1);
            giveSecondDesktop(session.layouts.at(1));
            session.returnScreenA();
            session.settle(window, true, isShownOn1);
        } else {
            giveSecondDesktop(session.layouts.at(1));
        }

        // Look at desktop 2 while it has layout B, then switch back to desktop 1.
        show(2);
        if (event != QLatin1String("no restart")) {
            QVERIFY(session.tracker()->service()->zonesForWindow(window).isEmpty());
        }
        show(1);

        // Give desktop 2 layout A again while desktop 2 is hidden.
        giveSecondDesktop(session.layouts.at(0));

        // Return to desktop 2: the window must be back in its zone.
        show(2);
        QCOMPARE(session.tracker()->service()->zonesForWindow(window), QStringList{session.zone(0, 1)});
    }

    // Desktop 2 has layout A and a window in one of its zones.
    // After a restart or monitor absence, desktop 2 shows layout B.
    // Optional state saving runs while desktop 2 shows layout B.
    // When desktop 2 gets layout A again in view, the window reclaims its zone.
    void zoneReturns_whenLayoutComesBackInView_data()
    {
        QTest::addColumn<QString>("event");
        QTest::addColumn<bool>("saveInView");
        QTest::addRow("no restart") << QStringLiteral("no restart") << false;
        QTest::addRow("a restart") << QStringLiteral("a restart") << false;
        QTest::addRow("a restart, and a save") << QStringLiteral("a restart") << true;
        QTest::addRow("an absence") << QStringLiteral("an absence") << false;
    }
    void zoneReturns_whenLayoutComesBackInView()
    {
        QFETCH(const QString, event);
        QFETCH(const bool, saveInView);
        Session session;
        QVERIFY(session.start(false));
        const QString instance = QStringLiteral("one");
        const QString window = session.announce(instance, kScreenA, {1, 2});
        const auto show = [&session](int desktop) {
            session.world->runtime->virtualDesktopManager()->updateScreenDesktop(kScreenA, desktop);
            QCoreApplication::processEvents();
        };
        const auto giveSecondDesktop = [&session](const QString& layout) {
            session.world->runtime->layoutManager()->assignLayoutById(kScreenA, 2, QString(), layout);
            QCoreApplication::processEvents();
        };
        for (const int desktop : {2, 1}) {
            show(desktop);
            session.world->runtime->snapService()->windowSnapped(window, session.zone(0, desktop - 1), kScreenA);
            QCoreApplication::processEvents();
        }
        show(1);

        if (event == QLatin1String("a restart")) {
            QVERIFY(session.start(false));
            giveSecondDesktop(session.layouts.at(1));
            session.announce(instance, kScreenA, {1, 2});
        } else if (event == QLatin1String("an absence")) {
            session.world->screenSource->removeScreen(kScreenA);
            QCoreApplication::processEvents();
            session.settle(window, false, true);
            giveSecondDesktop(session.layouts.at(1));
            session.returnScreenA();
            session.settle(window, true, true);
        } else {
            giveSecondDesktop(session.layouts.at(1));
        }

        // Look at desktop 2 while it has layout B.
        show(2);
        if (event != QLatin1String("no restart")) {
            QVERIFY(session.tracker()->service()->zonesForWindow(window).isEmpty());
        }
        if (saveInView) {
            session.tracker()->saveStateNow();
            QCoreApplication::processEvents();
        }

        // Give desktop 2 layout A again while desktop 2 is in view.
        QSignalSpy moves(session.world->snap(), &PhosphorSnapEngine::SnapEngine::resnapToNewLayoutRequested);
        QVERIFY(session.world->runtime->layoutService()
                    ->chooseMode(kScreenA, 2, QString(), static_cast<int>(PhosphorZones::AssignmentEntry::Snapping),
                                 session.layouts.at(0))
                    .has_value());
        QCoreApplication::processEvents();

        QCOMPARE(session.tracker()->service()->zonesForWindow(window), QStringList{session.zone(0, 1)});
        const QRect expectedGeo = session.tracker()->service()->zoneGeometry(session.zone(0, 1), kScreenA);
        QVERIFY(targetsOf(moves, window).contains(expectedGeo));
    }

    // A user move, resize, float, or unsnap clears a waiting zone in the current
    // snapping context. A canceled drag or compositor-driven geometry change
    // keeps it waiting.
    void waitingZone_clearedByUserAction_preservedByCompositorMove_data()
    {
        QTest::addColumn<QString>("action");
        QTest::addColumn<bool>("shouldReclaim");
        QTest::addRow("interactive drag move") << QStringLiteral("interactive_drag") << false;
        QTest::addRow("drag resolver move") << QStringLiteral("drag_resolver") << false;
        QTest::addRow("pending drag zero displacement") << QStringLiteral("pending_zero_move") << true;
        QTest::addRow("canceled drag") << QStringLiteral("cancelled_drag") << true;
        QTest::addRow("activated drag outside zone") << QStringLiteral("activated_drag_outside") << false;
        QTest::addRow("activated drag canceled") << QStringLiteral("activated_drag_canceled") << true;
        QTest::addRow("user resize") << QStringLiteral("resize") << false;
        QTest::addRow("user float toggle") << QStringLiteral("float_toggle") << false;
        QTest::addRow("user float bus") << QStringLiteral("float_bus") << false;
        QTest::addRow("snap service float") << QStringLiteral("snap_service_float") << false;
        QTest::addRow("user unsnap bus") << QStringLiteral("unsnap_bus") << false;
        QTest::addRow("user restore keyboard") << QStringLiteral("restore_key") << false;
        QTest::addRow("user drag-out unsnap") << QStringLiteral("drag_out_unsnap") << false;
        QTest::addRow("compositor move") << QStringLiteral("compositor_move") << true;
    }
    void waitingZone_clearedByUserAction_preservedByCompositorMove()
    {
        QFETCH(const QString, action);
        QFETCH(const bool, shouldReclaim);
        Session session;
        QVERIFY(session.start(false));
        const QString instance = QStringLiteral("one");
        const QString window = session.announce(instance, kScreenA, {1, 2});
        const auto show = [&session](int desktop) {
            session.world->runtime->virtualDesktopManager()->updateScreenDesktop(kScreenA, desktop);
            QCoreApplication::processEvents();
        };
        const auto giveSecondDesktop = [&session](const QString& layout) {
            session.world->runtime->layoutManager()->assignLayoutById(kScreenA, 2, QString(), layout);
            QCoreApplication::processEvents();
        };
        for (const int desktop : {2, 1}) {
            show(desktop);
            session.world->runtime->snapService()->windowSnapped(window, session.zone(0, desktop - 1), kScreenA);
            QCoreApplication::processEvents();
        }
        QVERIFY(session.start(false));
        giveSecondDesktop(session.layouts.at(1));
        session.announce(instance, kScreenA, {1, 2});

        // View desktop 2 with layout B so the window is a member with no zone.
        show(2);
        QVERIFY(session.tracker()->service()->zonesForWindow(window).isEmpty());

        auto* const tracker = session.tracker();
        if (action == QLatin1String("interactive_drag")) {
            tracker->setInteractiveDragWindow(window);
            tracker->setFrameGeometry(window, 320, 220, 800, 600);
            tracker->setInteractiveDragWindow(QString());
        } else if (action == QLatin1String("drag_resolver")) {
            auto* const drag = session.world->runtime->dragResolver();
            drag->beginDrag(window, 100, 100, 800, 600, kScreenA, 1);
            tracker->setFrameGeometry(window, 320, 220, 800, 600);
            drag->endDrag(window, 400, 300, 0, 0, /*cancelled=*/false);
        } else if (action == QLatin1String("pending_zero_move")) {
            auto* const drag = session.world->runtime->dragResolver();
            drag->beginDrag(window, 100, 100, 800, 600, kScreenA, 1);
            drag->endDrag(window, 150, 120, 0, 0, /*cancelled=*/false);
        } else if (action == QLatin1String("cancelled_drag")) {
            auto* const drag = session.world->runtime->dragResolver();
            drag->beginDrag(window, 100, 100, 800, 600, kScreenA, 1);
            tracker->setFrameGeometry(window, 320, 220, 800, 600);
            drag->endDrag(window, 400, 300, 0, 0, /*cancelled=*/true);
        } else if (action == QLatin1String("activated_drag_outside")) {
            session.world->runtime->settings()->setDragActivationGraceMs(0);
            auto* const drag = session.world->runtime->dragResolver();
            drag->beginDrag(window, 100, 100, 800, 600, kScreenA, int(Qt::LeftButton));
            drag->updateDragCursor(window, 400, 300, int(Qt::AltModifier), int(Qt::LeftButton));
            drag->updateDragCursor(window, 400, 300, 0, int(Qt::LeftButton));
            tracker->setFrameGeometry(window, 320, 220, 800, 600);
            const auto outcome = drag->endDrag(window, 400, 300, 0, 0, /*cancelled=*/false);
            QCOMPARE(outcome.action, PhosphorProtocol::DragOutcome::NoOp);
        } else if (action == QLatin1String("activated_drag_canceled")) {
            auto* const drag = session.world->runtime->dragResolver();
            drag->beginDrag(window, 100, 100, 800, 600, kScreenA, int(Qt::LeftButton));
            drag->updateDragCursor(window, 400, 300, int(Qt::AltModifier), int(Qt::LeftButton));
            tracker->setFrameGeometry(window, 320, 220, 800, 600);
            const auto outcome = drag->endDrag(window, 400, 300, int(Qt::AltModifier), 0, /*cancelled=*/true);
            QCOMPARE(outcome.action, PhosphorProtocol::DragOutcome::CancelSnap);
        } else if (action == QLatin1String("resize")) {
            tracker->notifyWindowResized(window, 100, 100, 800, 600, 100, 100, 960, 720);
        } else if (action == QLatin1String("float_toggle")) {
            session.world->runtime->snapService()->toggleFloatForWindow(window, kScreenA);
        } else if (action == QLatin1String("float_bus")) {
            tracker->setWindowFloating(window, true);
        } else if (action == QLatin1String("snap_service_float")) {
            session.world->runtime->snapService()->setWindowFloat(window, true);
        } else if (action == QLatin1String("unsnap_bus")) {
            session.world->runtime->snapService()->windowUnsnapped(window);
        } else if (action == QLatin1String("restore_key")) {
            tracker->windowActivated(window, kScreenA);
            PhosphorEngine::NavigationContext ctx;
            ctx.windowId = window;
            ctx.screenId = kScreenA;
            session.world->snap()->restoreFocusedWindow(ctx);
        } else if (action == QLatin1String("drag_out_unsnap")) {
            tracker->notifyDragOutUnsnap(window);
        } else if (action == QLatin1String("compositor_move")) {
            tracker->setFrameGeometry(window, 350, 250, 800, 600);
        }
        QCoreApplication::processEvents();

        // Give desktop 2 layout A again while in view.
        giveSecondDesktop(session.layouts.at(0));

        if (shouldReclaim) {
            QCOMPARE(tracker->service()->zonesForWindow(window), QStringList{session.zone(0, 1)});
        } else {
            QVERIFY(tracker->service()->zonesForWindow(window).isEmpty());
        }
        // Desktop 1's own zone must stay intact either way.
        show(1);
        QCOMPARE(tracker->service()->zonesForWindow(window), QStringList{session.zone(0, 0)});
    }

    // Maximized, axis-maximized, fullscreen, minimized, and currently dragged
    // windows are never pulled out of their state when the layout comes back.
    void waitingZone_waitsWhileWindowIsBusy_data()
    {
        QTest::addColumn<QString>("state");
        QTest::addRow("maximized") << QStringLiteral("maximized");
        QTest::addRow("axis maximized") << QStringLiteral("axis_maximized");
        QTest::addRow("fullscreen") << QStringLiteral("fullscreen");
        QTest::addRow("minimized") << QStringLiteral("minimized");
        QTest::addRow("dragged") << QStringLiteral("dragged");
    }
    void waitingZone_waitsWhileWindowIsBusy()
    {
        QFETCH(const QString, state);
        Session session;
        QVERIFY(session.start(false));
        const QString instance = QStringLiteral("one");
        const QString app = QStringLiteral("org.example.app");
        const QString window = session.announce(instance, kScreenA, {1, 2});
        const auto show = [&session](int desktop) {
            session.world->runtime->virtualDesktopManager()->updateScreenDesktop(kScreenA, desktop);
            QCoreApplication::processEvents();
        };
        const auto giveSecondDesktop = [&session](const QString& layout) {
            session.world->runtime->layoutManager()->assignLayoutById(kScreenA, 2, QString(), layout);
            QCoreApplication::processEvents();
        };
        for (const int desktop : {2, 1}) {
            show(desktop);
            session.world->runtime->snapService()->windowSnapped(window, session.zone(0, desktop - 1), kScreenA);
            QCoreApplication::processEvents();
        }
        QVERIFY(session.start(false));
        giveSecondDesktop(session.layouts.at(1));
        session.announce(instance, kScreenA, {1, 2});
        show(2);
        QVERIFY(session.tracker()->service()->zonesForWindow(window).isEmpty());

        auto* const tracker = session.tracker();
        if (state == QLatin1String("dragged")) {
            tracker->setInteractiveDragWindow(window);
        } else {
            QVariantMap extended{
                {QString(MetaKey::VirtualDesktops), QVariantList{1, 2}},
                {QString(MetaKey::PositionX), 100},
                {QString(MetaKey::PositionY), 100},
                {QString(MetaKey::Width), 800},
                {QString(MetaKey::Height), 600},
            };
            if (state == QLatin1String("maximized")) {
                extended.insert(QString(MetaKey::IsMaximized), true);
            } else if (state == QLatin1String("axis_maximized")) {
                extended.insert(QString(MetaKey::IsAxisMaximized), true);
            } else if (state == QLatin1String("fullscreen")) {
                extended.insert(QString(MetaKey::IsFullscreen), true);
            } else if (state == QLatin1String("minimized")) {
                extended.insert(QString(MetaKey::IsMinimized), true);
            }
            tracker->setWindowMetadata(instance, app, app, instance, QString(), 100, 1, QString(),
                                       static_cast<int>(WindowType::Normal), extended);
        }
        QCoreApplication::processEvents();

        QSignalSpy moves(session.world->snap(), &PhosphorSnapEngine::SnapEngine::resnapToNewLayoutRequested);
        giveSecondDesktop(session.layouts.at(0));

        QVERIFY(targetsOf(moves, window).isEmpty());
        QVERIFY(tracker->service()->zonesForWindow(window).isEmpty());
        // The waiting zone stays recorded for later rather than being dropped.
        const auto rec = tracker->service()->placementStore().peekExact(window);
        QVERIFY(rec.has_value());
        QCOMPARE(rec->slotFor(PhosphorEngine::WindowPlacement::snapEngineId()).zonesIn({2, QString()}),
                 QStringList{session.zone(0, 1)});
    }

    // Layout removal, layout edits, and re-enabling snapping trigger late reclamation.
    // Unrelated desktop switches and rule changes do not trigger reclamation.
    void waitingZone_triggersOnAllLayoutChangesAndNotOnUnrelatedEvents_data()
    {
        QTest::addColumn<QString>("trigger");
        QTest::addRow("layout removal falls back to default") << QStringLiteral("layout_removal");
        QTest::addRow("layout modified restores zone") << QStringLiteral("layout_modified");
        QTest::addRow("snapping enabled toggled on") << QStringLiteral("snapping_enabled");
        QTest::addRow("unrelated desktop switch does not trigger") << QStringLiteral("unrelated_switch");
        QTest::addRow("unrelated rule change does not trigger") << QStringLiteral("unrelated_rule");
    }
    void waitingZone_triggersOnAllLayoutChangesAndNotOnUnrelatedEvents()
    {
        QFETCH(const QString, trigger);
        Session session;
        QVERIFY(session.start(false));
        const QString instance = QStringLiteral("one");
        const QString window = session.announce(instance, kScreenA, {1, 2});
        const auto show = [&session](int desktop) {
            session.world->runtime->virtualDesktopManager()->updateScreenDesktop(kScreenA, desktop);
            QCoreApplication::processEvents();
        };
        const auto giveSecondDesktop = [&session](const QString& layout) {
            session.world->runtime->layoutManager()->assignLayoutById(kScreenA, 2, QString(), layout);
            QCoreApplication::processEvents();
        };
        for (const int desktop : {2, 1}) {
            show(desktop);
            session.world->runtime->snapService()->windowSnapped(window, session.zone(0, desktop - 1), kScreenA);
            QCoreApplication::processEvents();
        }
        QVERIFY(session.start(false));
        auto* const lm = session.world->runtime->layoutManager();
        QJsonObject savedZoneJson;
        const QString expectedZoneId = session.zone(0, 1);
        if (trigger == QLatin1String("layout_modified")) {
            // Keep layout A on desktop 2, but remove its waiting zone before
            // desktop 2 is viewed, then add the zone back via layoutModified.
            auto* const layoutA = lm->layoutById(QUuid::fromString(session.layouts.at(0)));
            QVERIFY(layoutA != nullptr);
            auto* const targetZone = layoutA->zoneById(QUuid::fromString(expectedZoneId));
            QVERIFY(targetZone != nullptr);
            savedZoneJson = targetZone->toJson();
            layoutA->removeZone(targetZone);
            QCoreApplication::processEvents();
        } else if (trigger == QLatin1String("layout_removal")) {
            // Let screen A resolve through the global default layout (layout B)
            // so removing layout B makes the default fall back to layout A.
            lm->clearAssignment(kScreenA, 0, QString());
            session.world->runtime->settings()->setDefaultLayoutId(session.layouts.at(1));
            Q_EMIT session.world->runtime->settings()->settingsChanged();
            QCoreApplication::processEvents();
        } else {
            giveSecondDesktop(session.layouts.at(1));
        }
        session.announce(instance, kScreenA, {1, 2});
        show(2);
        QVERIFY(session.tracker()->service()->zonesForWindow(window).isEmpty());

        if (trigger == QLatin1String("layout_removal")) {
            // Removing the default layout B falls back to the remaining layout A.
            const QUuid layoutBId = QUuid::fromString(session.layouts.at(1));
            QVERIFY(lm->removeLayoutById(layoutBId));
            QCoreApplication::processEvents();
            QCOMPARE(session.tracker()->service()->zonesForWindow(window), QStringList{expectedZoneId});
        } else if (trigger == QLatin1String("layout_modified")) {
            // Restore the waiting zone to layout A in place via layoutModified.
            auto* const layoutA = lm->layoutById(QUuid::fromString(session.layouts.at(0)));
            QVERIFY(layoutA != nullptr);
            auto* const restoredZone = PhosphorZones::Zone::fromJson(savedZoneJson, layoutA);
            QVERIFY(restoredZone != nullptr);
            layoutA->addZone(restoredZone);
            QCoreApplication::processEvents();
            QCOMPARE(session.tracker()->service()->zonesForWindow(window), QStringList{expectedZoneId});
        } else if (trigger == QLatin1String("from_autotile")) {
            giveSecondDesktop(QStringLiteral("autotile:bsp"));
            QVERIFY(session.tracker()->service()->zonesForWindow(window).isEmpty());
            giveSecondDesktop(session.layouts.at(0));
            QCOMPARE(session.tracker()->service()->zonesForWindow(window), QStringList{session.zone(0, 1)});
        } else if (trigger == QLatin1String("snapping_enabled")) {
            auto* const settings = session.world->runtime->settings();
            settings->setSnappingEnabled(false);
            Q_EMIT settings->settingsChanged();
            QCoreApplication::processEvents();
            giveSecondDesktop(session.layouts.at(0));
            QVERIFY(session.tracker()->service()->zonesForWindow(window).isEmpty());
            settings->setSnappingEnabled(true);
            Q_EMIT settings->settingsChanged();
            QCoreApplication::processEvents();
            QCOMPARE(session.tracker()->service()->zonesForWindow(window), QStringList{session.zone(0, 1)});
        } else if (trigger == QLatin1String("unrelated_switch") || trigger == QLatin1String("unrelated_rule")) {
            // Maximize the window while layout A returns, then unmaximize it.
            // Desktop 2 now runs layout A while the waiting zone stays recorded.
            // A plain desktop switch or an unrelated rule edit must not reclaim it.
            const QString app = QStringLiteral("org.example.app");
            auto setMaximized = [&](bool maximized) {
                const QVariantMap ext{
                    {QString(MetaKey::VirtualDesktops), QVariantList{1, 2}},
                    {QString(MetaKey::PositionX), 100},
                    {QString(MetaKey::PositionY), 100},
                    {QString(MetaKey::Width), 800},
                    {QString(MetaKey::Height), 600},
                    {QString(MetaKey::IsMaximized), maximized},
                };
                session.tracker()->setWindowMetadata(instance, app, app, instance, QString(), 100, 1, QString(),
                                                     static_cast<int>(WindowType::Normal), ext);
                QCoreApplication::processEvents();
            };
            setMaximized(true);
            giveSecondDesktop(session.layouts.at(0));
            QVERIFY(session.tracker()->service()->zonesForWindow(window).isEmpty());
            setMaximized(false);

            QSignalSpy moves(session.world->snap(), &PhosphorSnapEngine::SnapEngine::resnapToNewLayoutRequested);
            if (trigger == QLatin1String("unrelated_switch")) {
                show(1);
                moves.clear();
                show(2);
            } else {
                QVERIFY(session.world->addRule(QString(PhosphorEngineRules::ActionType::Exclude), {}));
            }
            QVERIFY(targetsOf(moves, window).isEmpty());
            QVERIFY(session.tracker()->service()->zonesForWindow(window).isEmpty());
        }
    }

    // Reclaiming an occupied zone stacks like normal layout switching.
    // With restoreWindowsToZonesOnLogin off, a fresh open forgets waiting zones,
    // while a restarted open window still reclaims them.
    void waitingZone_occupiedZoneAndRestoreSetting()
    {
        // Part 1: Occupied zone stacks when layout A returns.
        {
            Session session;
            QVERIFY(session.start(false));
            const QString w1 = session.announce(QStringLiteral("one"), kScreenA, {1, 2});
            const QString w2 = session.announce(QStringLiteral("two"), kScreenA, {2});
            const auto show = [&session](int desktop) {
                session.world->runtime->virtualDesktopManager()->updateScreenDesktop(kScreenA, desktop);
                QCoreApplication::processEvents();
            };
            const auto giveSecondDesktop = [&session](const QString& layout) {
                session.world->runtime->layoutManager()->assignLayoutById(kScreenA, 2, QString(), layout);
                QCoreApplication::processEvents();
            };
            show(2);
            session.world->runtime->snapService()->windowSnapped(w1, session.zone(0, 1), kScreenA);
            QCoreApplication::processEvents();
            show(1);
            session.world->runtime->snapService()->windowSnapped(w1, session.zone(0, 0), kScreenA);
            QCoreApplication::processEvents();

            QVERIFY(session.start(false));
            giveSecondDesktop(session.layouts.at(1));
            session.announce(QStringLiteral("one"), kScreenA, {1, 2});
            session.announce(QStringLiteral("two"), kScreenA, {2});
            show(2);
            QVERIFY(session.tracker()->service()->zonesForWindow(w1).isEmpty());
            // Another window snaps into layout B's zone 2, which resnaps to layout A's zone 2.
            session.world->runtime->snapService()->windowSnapped(w2, session.zone(1, 1), kScreenA);
            QCoreApplication::processEvents();

            QVERIFY(session.world->runtime->layoutService()
                        ->chooseMode(kScreenA, 2, QString(), static_cast<int>(PhosphorZones::AssignmentEntry::Snapping),
                                     session.layouts.at(0))
                        .has_value());
            QCoreApplication::processEvents();
            // Both w2 (resnapped) and w1 (reclaimed) share zone(0, 1), matching multi-window zone stacking.
            QCOMPARE(session.tracker()->service()->zonesForWindow(w2), QStringList{session.zone(0, 1)});
            QCOMPARE(session.tracker()->service()->zonesForWindow(w1), QStringList{session.zone(0, 1)});
        }

        // Part 2: restoreWindowsToZonesOnLogin=false forgets remembered zones on
        // genuine open (RestoreReason::Open), while DaemonRestartSweep keeps them.
        {
            Session session;
            QVERIFY(session.start(false));
            const QString instance = QStringLiteral("one");
            const QString window = session.announce(instance, kScreenA, {1, 2});
            const auto show = [&session](int desktop) {
                session.world->runtime->virtualDesktopManager()->updateScreenDesktop(kScreenA, desktop);
                QCoreApplication::processEvents();
            };
            const auto giveSecondDesktop = [&session](const QString& layout) {
                session.world->runtime->layoutManager()->assignLayoutById(kScreenA, 2, QString(), layout);
                QCoreApplication::processEvents();
            };
            for (const int desktop : {2, 1}) {
                show(desktop);
                session.world->runtime->snapService()->windowSnapped(window, session.zone(0, desktop - 1), kScreenA);
                QCoreApplication::processEvents();
            }

            // Restart with restoreWindowsToZonesOnLogin=false: DaemonRestartSweep preserves and reclaims.
            QVERIFY(session.start(false));
            session.world->runtime->settings()->setRestoreWindowsToZonesOnLogin(false);
            giveSecondDesktop(session.layouts.at(1));
            session.announce(instance, kScreenA, {1, 2});
            show(2);
            QVERIFY(session.tracker()->service()->zonesForWindow(window).isEmpty());
            giveSecondDesktop(session.layouts.at(0));
            QCOMPARE(session.tracker()->service()->zonesForWindow(window), QStringList{session.zone(0, 1)});

            // Genuine open with restoreWindowsToZonesOnLogin=false forgets remembered zones.
            QVERIFY(session.start(false));
            session.world->runtime->settings()->setRestoreWindowsToZonesOnLogin(false);
            giveSecondDesktop(session.layouts.at(1));
            const QString reopened = session.describe(instance, kScreenA, {1, 2});
            int x = 0;
            int y = 0;
            int width = 0;
            int height = 0;
            bool isSnapped = false;
            session.world->runtime->snapService()->resolveWindowRestore(
                reopened, kScreenA, false, static_cast<int>(PhosphorEngine::RestoreReason::Open), x, y, width, height,
                isSnapped);
            QCoreApplication::processEvents();
            show(2);
            QVERIFY(session.tracker()->service()->zonesForWindow(reopened).isEmpty());
            giveSecondDesktop(session.layouts.at(0));
            QVERIFY(session.tracker()->service()->zonesForWindow(reopened).isEmpty());
        }
    }

    // Two consecutive visits to a reclaimed hidden desktop while maximized or
    // fullscreen must not yank the window or leave SnapState out of sync.
    void waitingZone_reclaimedHiddenDesktopBusyTwiceDoesNotYank_data()
    {
        QTest::addColumn<QString>("state");
        QTest::addRow("maximized") << QStringLiteral("maximized");
        QTest::addRow("fullscreen") << QStringLiteral("fullscreen");
    }
    void waitingZone_reclaimedHiddenDesktopBusyTwiceDoesNotYank()
    {
        QFETCH(const QString, state);
        Session session;
        QVERIFY(session.start(false));
        const QString instance = QStringLiteral("one");
        const QString app = QStringLiteral("org.example.app");
        const QString window = session.announce(instance, kScreenA, {1, 2});
        const auto show = [&session](int desktop) {
            session.world->runtime->virtualDesktopManager()->updateScreenDesktop(kScreenA, desktop);
            QCoreApplication::processEvents();
        };
        const auto giveSecondDesktop = [&session](const QString& layout) {
            session.world->runtime->layoutManager()->assignLayoutById(kScreenA, 2, QString(), layout);
            QCoreApplication::processEvents();
        };
        for (const int desktop : {2, 1}) {
            show(desktop);
            session.world->runtime->snapService()->windowSnapped(window, session.zone(0, desktop - 1), kScreenA);
            QCoreApplication::processEvents();
        }
        QVERIFY(session.start(false));
        giveSecondDesktop(session.layouts.at(1));
        session.announce(instance, kScreenA, {1, 2});
        show(2);
        QVERIFY(session.tracker()->service()->zonesForWindow(window).isEmpty());
        show(1);

        // Reclaim desktop 2 while hidden, placing an untold entry for desktop 2.
        giveSecondDesktop(session.layouts.at(0));

        auto setBusy = [&](bool busy) {
            QVariantMap ext{
                {QString(MetaKey::VirtualDesktops), QVariantList{1, 2}},
                {QString(MetaKey::PositionX), 100},
                {QString(MetaKey::PositionY), 100},
                {QString(MetaKey::Width), 800},
                {QString(MetaKey::Height), 600},
            };
            if (state == QLatin1String("maximized")) {
                ext.insert(QString(MetaKey::IsMaximized), busy);
            } else {
                ext.insert(QString(MetaKey::IsFullscreen), busy);
            }
            session.tracker()->setWindowMetadata(instance, app, app, instance, QString(), 100, 1, QString(),
                                                 static_cast<int>(WindowType::Normal), ext);
            QCoreApplication::processEvents();
        };
        setBusy(true);

        // Visit 1 while busy: no geometry applied and SnapState stays unsnapped.
        QSignalSpy moves(session.world->snap(), &PhosphorSnapEngine::SnapEngine::resnapToNewLayoutRequested);
        show(2);
        QVERIFY(targetsOf(moves, window).isEmpty());
        QVERIFY(session.tracker()->service()->zonesForWindow(window).isEmpty());

        // Visit 2 while still busy: still no yank and SnapState stays unsnapped.
        show(1);
        moves.clear();
        show(2);
        QVERIFY(targetsOf(moves, window).isEmpty());
        QVERIFY(session.tracker()->service()->zonesForWindow(window).isEmpty());

        // The waiting zone stays in the record for a later layout return.
        const auto rec = session.tracker()->service()->placementStore().peekExact(window);
        QVERIFY(rec.has_value());
        QCOMPARE(rec->slotFor(PhosphorEngine::WindowPlacement::snapEngineId()).zonesIn({2, QString()}),
                 QStringList{session.zone(0, 1)});

        // Once no longer busy, switching layout B -> A reclaims cleanly.
        setBusy(false);
        giveSecondDesktop(session.layouts.at(1));
        giveSecondDesktop(session.layouts.at(0));
        QCOMPARE(session.tracker()->service()->zonesForWindow(window), QStringList{session.zone(0, 1)});
    }

    // Bridge minimize float preserves a waiting zone, and an immediate desktop
    // switch flushes pending layout-change reclamation before processEvents().
    void waitingZone_bridgeMinimizeFloatAndImmediateDesktopSwitchFlush()
    {
        // Part 1: Bridge minimize float keeps the waiting zone recorded.
        {
            Session session;
            QVERIFY(session.start(false));
            const QString instance = QStringLiteral("one");
            const QString app = QStringLiteral("org.example.app");
            const QString window = session.announce(instance, kScreenA, {1, 2});
            const auto show = [&session](int desktop) {
                session.world->runtime->virtualDesktopManager()->updateScreenDesktop(kScreenA, desktop);
                QCoreApplication::processEvents();
            };
            const auto giveSecondDesktop = [&session](const QString& layout) {
                session.world->runtime->layoutManager()->assignLayoutById(kScreenA, 2, QString(), layout);
                QCoreApplication::processEvents();
            };
            for (const int desktop : {2, 1}) {
                show(desktop);
                session.world->runtime->snapService()->windowSnapped(window, session.zone(0, desktop - 1), kScreenA);
                QCoreApplication::processEvents();
            }
            QVERIFY(session.start(false));
            giveSecondDesktop(session.layouts.at(1));
            session.announce(instance, kScreenA, {1, 2});
            show(2);
            QVERIFY(session.tracker()->service()->zonesForWindow(window).isEmpty());

            const auto setMinimized = [&](bool minimized) {
                const QVariantMap ext{
                    {QString(MetaKey::VirtualDesktops), QVariantList{1, 2}},
                    {QString(MetaKey::PositionX), 100},
                    {QString(MetaKey::PositionY), 100},
                    {QString(MetaKey::Width), 800},
                    {QString(MetaKey::Height), 600},
                    {QString(MetaKey::IsMinimized), minimized},
                };
                session.tracker()->setWindowMetadata(instance, app, app, instance, QString(), 100, 1, QString(),
                                                     static_cast<int>(WindowType::Normal), ext);
                QCoreApplication::processEvents();
            };
            setMinimized(true);
            session.tracker()->setWindowFloatingForScreen(window, kScreenA, true);
            QCoreApplication::processEvents();

            const auto recAfterMin = session.tracker()->service()->placementStore().peekExact(window);
            QVERIFY(recAfterMin.has_value());
            QCOMPARE(recAfterMin->slotFor(PhosphorEngine::WindowPlacement::snapEngineId()).zonesIn({2, QString()}),
                     QStringList{session.zone(0, 1)});

            // By contrast, a non-minimized bridge float clears the waiting zone.
            setMinimized(false);
            session.tracker()->setWindowFloatingForScreen(window, kScreenA, true);
            QCoreApplication::processEvents();

            const auto recAfterVisibleFloat = session.tracker()->service()->placementStore().peekExact(window);
            QVERIFY(recAfterVisibleFloat.has_value());
            QVERIFY(recAfterVisibleFloat->slotFor(PhosphorEngine::WindowPlacement::snapEngineId())
                        .zonesIn({2, QString()})
                        .isEmpty());
        }

        // Part 2: Pending scheduleReclaimForLayoutChanges flushes on immediate
        // screenDesktopChanged before QCoreApplication::processEvents().
        {
            Session session;
            QVERIFY(session.start(false));
            const QString instance = QStringLiteral("one");
            const QString window = session.announce(instance, kScreenA, {1, 2});
            const auto show = [&session](int desktop) {
                session.world->runtime->virtualDesktopManager()->updateScreenDesktop(kScreenA, desktop);
                QCoreApplication::processEvents();
            };
            const auto giveSecondDesktop = [&session](const QString& layout) {
                session.world->runtime->layoutManager()->assignLayoutById(kScreenA, 2, QString(), layout);
                QCoreApplication::processEvents();
            };
            for (const int desktop : {2, 1}) {
                show(desktop);
                session.world->runtime->snapService()->windowSnapped(window, session.zone(0, desktop - 1), kScreenA);
                QCoreApplication::processEvents();
            }
            QVERIFY(session.start(false));
            giveSecondDesktop(session.layouts.at(1));
            session.announce(instance, kScreenA, {1, 2});
            show(2);
            QVERIFY(session.tracker()->service()->zonesForWindow(window).isEmpty());
            show(1);

            // Queue layout A on desktop 2 without processing events, then switch
            // directly to desktop 2 so screenDesktopChanged flushes the pending
            // reclaim before applyMembershipWork runs.
            QSignalSpy moves(session.world->snap(), &PhosphorSnapEngine::SnapEngine::resnapToNewLayoutRequested);
            session.world->runtime->layoutManager()->assignLayoutById(kScreenA, 2, QString(), session.layouts.at(0));
            session.world->runtime->virtualDesktopManager()->updateScreenDesktop(kScreenA, 2);
            QCoreApplication::processEvents();

            QCOMPARE(session.tracker()->service()->zonesForWindow(window), QStringList{session.zone(0, 1)});
            const QRect expectedGeo = session.tracker()->service()->zoneGeometry(session.zone(0, 1), kScreenA);
            QVERIFY(targetsOf(moves, window).contains(expectedGeo));
        }
    }
};

PARTED_TEST_MAIN(TestOverflowMove)
#include "test_overflow_move.moc"
