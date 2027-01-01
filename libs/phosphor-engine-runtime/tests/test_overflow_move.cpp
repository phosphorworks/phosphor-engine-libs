// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "parted_test_main.h"

#include <PhosphorEngine/EngineTypes.h>
#include <PhosphorEngine/GeometryUtils.h>
#include <PhosphorEngine/NavigationContext.h>
#include <PhosphorEngine/OverflowTarget.h>
#include <PhosphorEngine/PlacementEngineBase.h>
#include <PhosphorEngine/WindowPlacement.h>
#include <PhosphorPlacement/WindowTrackingService.h>
#include <PhosphorEngineRules/ActionParams.h>
#include <PhosphorEngineRules/ActionTypes.h>
#include <PhosphorEngineRules/MatchFields.h>
#include <PhosphorEngineRules/Registration.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/ControlService.h>
#include <PhosphorEngineRuntime/DragResolver.h>
#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/LayoutService.h>
#include <PhosphorEngineRuntime/RuleService.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/SettingsService.h>
#include <PhosphorEngineRuntime/ShortcutManager.h>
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
#include <PhosphorScrollEngine/ScrollEngine.h>
#include <PhosphorScrollEngine/ScrollModePlugin.h>
#include <PhosphorScrollEngine/ScrollTypes.h>
#include <PhosphorSnapEngine/SnapEngine.h>
#include <PhosphorTileEngine/AutotileConfig.h>
#include <PhosphorTileEngine/AutotileEngine.h>
#include <PhosphorTiles/AutotileConstants.h>
#include <PhosphorTiles/SplitTree.h>
#include <PhosphorTiles/TilingState.h>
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

using PhosphorEngine::SnappingOverflowBehavior;
using PhosphorEngineRuntime::EngineRuntime;
using PhosphorEngineRuntime::Settings;
using PhosphorEngineRuntime::SettingsService;
using PhosphorEngineRuntime::WindowTracker;
using PhosphorProtocol::WindowType;
using PhosphorScreens::IPhysicalScreenSource;
using PhosphorScreens::PhysicalScreen;
using PhosphorTileEngine::AutotileConfig;
using PhosphorTileEngine::AutotileEngine;
using PhosphorTiles::AutotileOverflowBehavior;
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
        auto modePlugins = EngineRuntime::defaultBuiltInModePlugins();
        modePlugins.append(std::make_shared<PhosphorScrollEngine::ScrollModePlugin>());
        platform.modePlugins = std::move(modePlugins);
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

    AutotileEngine* autotile() const
    {
        return dynamic_cast<AutotileEngine*>(runtime->autotileEngine());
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

    void openAutotileWindow(const QString& wid, const QString& screenId) const
    {
        runtime->tilingService()->windowOpened(wid, screenId, 0, 0);
        QCoreApplication::processEvents();
    }

    bool isAutotileFloating(const QString& screenId, const QString& wid) const
    {
        const auto* state = dynamic_cast<const PhosphorTiles::TilingState*>(autotile()->stateForScreen(screenId));
        return state && state->floatingWindows().contains(wid);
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
    const PhosphorEngine::PlacementEngineBase* tilingEngine() const
    {
        return mode == Scrolling
            ? static_cast<const PhosphorEngine::PlacementEngineBase*>(world->runtime->scrollEngine())
            : world->runtime->autotileEngine();
    }
    /// The columns of the strip of the first monitor: the windows of each one and its width.
    QList<std::pair<QStringList, QJsonValue>> columns() const
    {
        const auto* const engine = dynamic_cast<const PhosphorScrollEngine::ScrollEngine*>(tilingEngine());
        QList<std::pair<QStringList, QJsonValue>> result;
        const QJsonObject strips = engine ? engine->serializeStripState() : QJsonObject();
        for (const QJsonValue& value :
             strips.value(kScreenA + QStringLiteral("|1|")).toObject().value(QLatin1String("columns")).toArray()) {
            QStringList windows;
            for (const QJsonValue& tile : value.toObject().value(QLatin1String("tiles")).toArray()) {
                windows.append(tile.toObject().value(QLatin1String("windowId")).toString());
            }
            result.append({windows, value.toObject().value(QLatin1String("width"))});
        }
        return result;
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

    // A column that is partly in view can have the center of its frame on the next output. One that is out of view is
    // below all outputs.
    static constexpr QRect kFrameOnB{3000, 100, 800, 600};
    static constexpr QRect kFrameBelow{100, 1441, 800, 600};

    static bool isIn(const PhosphorEngine::PlacementEngineBase* engine, const QString& screenId, const QString& window,
                     bool isFloating)
    {
        const PhosphorEngine::IPlacementState* const state = engine->stateForContext(screenId, 1, QString());
        return state && state->containsWindow(window) && state->isFloating(window) == isFloating;
    }

    /// A window in the strip of an output. Qt has one screen here, and it is none of the outputs.
    struct Column
    {
        World world{2, 2};
        QString app = QStringLiteral("org.example.app");
        QString instance = QStringLiteral("now");
        QString window;

        bool open(const QString& screenId, const QRect& frame, bool nextScrolls = true)
        {
            if (!world.start()) {
                return false;
            }
            const bool isOnA = screenId == kScreenA;
            world.assignScrolling(screenId);
            world.assignTiling(isOnA ? kScreenB : kScreenA, nextScrolls);
            tracker()->setMinimizeFloatPolicy(true, 0, 0);
            window = world.pushWindow(instance, app, QRect(isOnA ? 100 : 2700, 100, 800, 600));
            world.showWindow(instance, app);
            world.openAutotileWindow(window, screenId);
            setFrame(frame);
            return isIn(engine(), screenId, window, false);
        }
        PhosphorEngineRuntime::WindowTracker* tracker() const
        {
            return world.runtime->windowTracker();
        }
        const PhosphorEngine::PlacementEngineBase* engine() const
        {
            return world.runtime->scrollEngine();
        }
        void setFrame(const QRect& frame) const
        {
            tracker()->setFrameGeometry(window, frame.x(), frame.y(), frame.width(), frame.height());
            QCoreApplication::processEvents();
        }
        void setMinimized(bool isMinimized) const
        {
            world.showWindow(instance, app, isMinimized);
            QCoreApplication::processEvents();
        }
        void setFloating(bool isFloating) const
        {
            tracker()->setWindowFloating(window, isFloating);
            QCoreApplication::processEvents();
        }
    };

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

    /// The same is true for the tiles of the next screen and of the next desktop.
    void tileNavigationPassesOverMinimizedWindows()
    {
        World world(2, 2);
        QVERIFY(world.start());
        world.assignAutotile(kScreenA);
        world.assignAutotile(kScreenB);
        auto* const tracker = world.runtime->windowTracker();
        const QString appId = QStringLiteral("org.example.app");
        const auto setMinimized = [&](const QString& instance, int desktop, bool minimized) {
            tracker->setWindowMetadata(instance, appId, appId, instance, QString(), 100, desktop, QString(),
                                       static_cast<int>(WindowType::Normal),
                                       {{QStringLiteral("isMinimized"), minimized}});
        };
        const auto open = [&](const QString& instance, const QString& screenId, int x) {
            const QString wid = world.pushWindow(instance, appId, QRect(x, 10, 600, 400));
            world.showWindow(instance, appId);
            world.openAutotileWindow(wid, screenId);
            return wid;
        };
        const QString source = open(QStringLiteral("source"), kScreenA, 10);
        const QStringList others{open(QStringLiteral("one"), kScreenB, 2600),
                                 open(QStringLiteral("two"), kScreenB, 3600)};
        auto* const engine = world.autotile();
        QCOMPARE(engine->screenForTrackedWindow(others.at(0)), kScreenB);
        QCOMPARE(engine->screenForTrackedWindow(others.at(1)), kScreenB);

        QSignalSpy activated(engine, &AutotileEngine::activateWindowRequested);
        const auto focusRight = [&]() {
            activated.clear();
            engine->focusInDirection(QStringLiteral("right"), {source, kScreenA});
            return activated.isEmpty() ? QString() : activated.first().first().toString();
        };
        const QString nearest = focusRight();
        QVERIFY(others.contains(nearest));
        const QString farther = others.at(nearest == others.at(0) ? 1 : 0);
        setMinimized(nearest.section(QLatin1Char('|'), 1), 1, true);
        QCOMPARE(focusRight(), farther);
        setMinimized(farther.section(QLatin1Char('|'), 1), 1, true);
        QCOMPARE(focusRight(), QString());

        // No window of the next screen shows, so the focus goes to the next desktop.
        tracker->screenDesktopChanged(kScreenA, 2);
        QCoreApplication::processEvents();
        QStringList next;
        for (const QString& instance : {QStringLiteral("three"), QStringLiteral("four")}) {
            next.append(world.pushWindow(instance, appId, QRect(10, 10, 600, 400), 2));
            setMinimized(instance, 2, false);
            world.openAutotileWindow(next.last(), kScreenA);
        }
        tracker->screenDesktopChanged(kScreenA, 1);
        QCoreApplication::processEvents();
        const QString entry = focusRight();
        QVERIFY(next.contains(entry));
        setMinimized(entry.section(QLatin1Char('|'), 1), 2, true);
        QCOMPARE(focusRight(), next.at(entry == next.at(0) ? 1 : 0));
    }

    /// The same is true when the next screen has another mode.
    void crossModeNavigationPassesOverMinimizedWindows()
    {
        World world(2, 1);
        QVERIFY(world.start());
        auto* const layoutA = world.assignTwoZoneSnapping(kScreenA);
        world.assignAutotile(kScreenB);
        auto* const tracker = world.runtime->windowTracker();
        const QString appId = QStringLiteral("org.example.app");
        const QString snapped = world.pushWindow(QStringLiteral("snapped"), appId, QRect(1300, 10, 600, 400));
        world.showWindow(QStringLiteral("snapped"), appId);
        world.snap()->commitSnap(snapped, layoutA->zones().at(1)->id().toString(), kScreenA);
        const QString tiled = world.pushWindow(QStringLiteral("tiled"), appId, QRect(2600, 10, 600, 400));
        world.showWindow(QStringLiteral("tiled"), appId);
        world.openAutotileWindow(tiled, kScreenB);
        QCOMPARE(world.autotile()->screenForTrackedWindow(tiled), kScreenB);

        QSignalSpy activated(tracker, &PhosphorEngineRuntime::WindowTracker::activateWindowRequested);
        world.snap()->focusInDirection(QStringLiteral("right"), {snapped, kScreenA});
        QCOMPARE(activated.count(), 1);
        QCOMPARE(activated.first().first().toString(), tiled);

        activated.clear();
        tracker->setWindowMetadata(QStringLiteral("tiled"), appId, appId, QStringLiteral("tiled"), QString(), 100, 1,
                                   QString(), static_cast<int>(WindowType::Normal),
                                   {{QStringLiteral("isMinimized"), true}});
        world.snap()->focusInDirection(QStringLiteral("right"), {snapped, kScreenA});
        QCOMPARE(activated.count(), 0);
        // The window goes to the other screen, and the minimized one stays there.
        world.snap()->swapFocusedInDirection(QStringLiteral("right"), {snapped, kScreenA});
        QCoreApplication::processEvents();
        QCOMPARE(world.autotile()->screenForTrackedWindow(snapped), kScreenB);
        QCOMPARE(world.autotile()->screenForTrackedWindow(tiled), kScreenB);
    }

    /// The window in view on a scrolling screen is minimized, so the focus goes to the nearest one that is not.
    void crossModeFocusFindsTheShownWindowOfAStrip()
    {
        World world(2, 1);
        QVERIFY(world.start());
        auto* const layoutA = world.assignTwoZoneSnapping(kScreenA);
        world.assignScrolling(kScreenB);
        auto* const tracker = world.runtime->windowTracker();
        auto* const scroll = qobject_cast<PhosphorScrollEngine::ScrollEngine*>(world.runtime->scrollEngine());
        QVERIFY(scroll);
        const QString appId = QStringLiteral("org.example.app");
        const QString snapped = world.pushWindow(QStringLiteral("snapped"), appId, QRect(1300, 10, 600, 400));
        world.showWindow(QStringLiteral("snapped"), appId);
        world.snap()->commitSnap(snapped, layoutA->zones().at(1)->id().toString(), kScreenA);
        QStringList columns;
        for (const QString& instance : {QStringLiteral("one"), QStringLiteral("two")}) {
            columns.append(world.pushWindow(instance, appId, QRect(2600, 10, 600, 400)));
            world.showWindow(instance, appId);
            world.openAutotileWindow(columns.last(), kScreenB);
            scroll->windowFocused(columns.last(), kScreenB);
            scroll->setColumnWidth(PhosphorScrollEngine::ColumnWidth::makeProportion(1.0), kScreenB);
        }
        const QString right = QStringLiteral("right");
        QCOMPARE(scroll->entryWindowForCrossing(kScreenB, right), columns.at(1));

        tracker->setWindowMetadata(QStringLiteral("two"), appId, appId, QStringLiteral("two"), QString(), 100, 1,
                                   QString(), static_cast<int>(WindowType::Normal),
                                   {{QStringLiteral("isMinimized"), true}});
        QCOMPARE(scroll->entryWindowForCrossing(kScreenB, right), QString());
        QSignalSpy activated(tracker, &WindowTracker::activateWindowRequested);
        world.snap()->focusInDirection(right, {snapped, kScreenA});
        QCOMPARE(activated.count(), 1);
        QCOMPARE(activated.first().first().toString(), columns.at(0));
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

    void autotile_nextScreen_movesBeforeInsertWithoutTouchingTiled()
    {
        World world(2, 2);
        QVERIFY(world.start());
        world.assignAutotile(kScreenA);
        world.assignAutotile(kScreenB);
        QVERIFY(world.autotile()->effectiveAlgorithm(kScreenA) != nullptr);

        Settings* settings = world.runtime->settings();
        settings->setAutotileMaxWindows(2);
        settings->setAutotileInsertPosition(PhosphorTiles::AutotileInsertPosition::AsMaster);
        settings->setAutotileOverflowBehavior(AutotileOverflowBehavior::NextScreen);
        QCoreApplication::processEvents();

        const QString w1 =
            world.pushWindow(QStringLiteral("w1"), QStringLiteral("org.example.app"), QRect(100, 100, 800, 600));
        const QString w2 =
            world.pushWindow(QStringLiteral("w2"), QStringLiteral("org.example.app"), QRect(120, 120, 800, 600));
        world.openAutotileWindow(w1, kScreenA);
        world.openAutotileWindow(w2, kScreenA);

        const auto* stateA =
            dynamic_cast<const PhosphorTiles::TilingState*>(world.autotile()->stateForScreen(kScreenA));
        QVERIFY(stateA != nullptr);
        QCOMPARE(stateA->tiledWindowCount(), 2);
        const QStringList orderBefore = stateA->tiledWindows();

        // Screen B has no tiled windows yet.
        const auto* stateBBefore =
            dynamic_cast<const PhosphorTiles::TilingState*>(world.autotile()->stateForScreen(kScreenB));
        QCOMPARE(stateBBefore ? stateBBefore->tiledWindowCount() : 0, 0);

        QSignalSpy moveSpy(world.runtime->windowTracker(), &WindowTracker::windowWorkspaceMoveRequested);
        QSignalSpy osdSpy(world.runtime->windowTracker(), &WindowTracker::overflowMoveOsdRequested);

        const QString w3 =
            world.pushWindow(QStringLiteral("w3"), QStringLiteral("org.example.app"), QRect(140, 140, 800, 600));
        world.openAutotileWindow(w3, kScreenA);

        // Move issued to kScreenB. Screen-move OSD emitted. Source tiles remain untouched.
        QCOMPARE(moveSpy.count(), 1);
        QCOMPARE(moveSpy.first().at(0).toString(), w3);
        QCOMPARE(moveSpy.first().at(3).toString(), kScreenB);
        QCOMPARE(osdSpy.count(), 1);
        QCOMPARE(osdSpy.first().at(1).toString(), kScreenB);
        QCOMPARE(osdSpy.first().at(3).toBool(), false);

        QCOMPARE(stateA->tiledWindows(), orderBefore);
        QVERIFY(!stateA->containsWindow(w3));
        // Non-creating lookup: screen B still has no windows until w3 arrives there.
        const auto* stateBAfterMove =
            dynamic_cast<const PhosphorTiles::TilingState*>(world.autotile()->stateForScreen(kScreenB));
        QCOMPARE(stateBAfterMove ? stateBAfterMove->tiledWindowCount() : 0, 0);

        // Simulate compositor placing w3 on screen B.
        world.pushWindow(QStringLiteral("w3"), QStringLiteral("org.example.app"), QRect(2600, 100, 800, 600));
        world.openAutotileWindow(w3, kScreenB);

        const auto* stateB =
            dynamic_cast<const PhosphorTiles::TilingState*>(world.autotile()->stateForScreen(kScreenB));
        QVERIFY(stateB != nullptr);
        QCOMPARE(stateB->tiledWindows(), QStringList{w3});

        // Closing w1 on screen A must NOT pull w3 back from screen B (never entered OverflowManager).
        moveSpy.clear();
        world.autotile()->windowClosed(w1);
        QCoreApplication::processEvents();
        QCOMPARE(moveSpy.count(), 0);
        QCOMPARE(stateA->tiledWindows(), QStringList{w2});
        QCOMPARE(stateB->tiledWindows(), QStringList{w3});
    }

    void autotile_lowerMaxWindows_floatsOnlyNeverMoves()
    {
        World world(2, 2);
        QVERIFY(world.start());
        world.assignAutotile(kScreenA);
        world.assignAutotile(kScreenB);
        QVERIFY(world.autotile()->effectiveAlgorithm(kScreenA) != nullptr);

        Settings* settings = world.runtime->settings();
        settings->setAutotileMaxWindows(3);
        settings->setAutotileOverflowBehavior(AutotileOverflowBehavior::NextScreen);
        QCoreApplication::processEvents();

        for (int i = 1; i <= 3; ++i) {
            const QString id = QStringLiteral("w%1").arg(i);
            const QString wid = world.pushWindow(id, QStringLiteral("org.example.app"), QRect(100, 100, 800, 600));
            world.openAutotileWindow(wid, kScreenA);
        }

        const auto* stateA =
            dynamic_cast<const PhosphorTiles::TilingState*>(world.autotile()->stateForScreen(kScreenA));
        QVERIFY(stateA != nullptr);
        QCOMPARE(stateA->tiledWindowCount(), 3);

        QSignalSpy moveSpy(world.runtime->windowTracker(), &WindowTracker::windowWorkspaceMoveRequested);
        settings->setAutotileMaxWindows(2);
        QCoreApplication::processEvents();

        QCOMPARE(moveSpy.count(), 0);
        QCOMPARE(stateA->tiledWindowCount(), 2);
        QCOMPARE(stateA->floatingWindows().size(), 1);
    }

    void autotile_nextDesktop_osdAndFollowWindow()
    {
        World world(1, 2);
        QVERIFY(world.start());
        world.assignAutotile(kScreenA);

        Settings* settings = world.runtime->settings();
        settings->setAutotileMaxWindows(2);
        settings->setAutotileOverflowBehavior(AutotileOverflowBehavior::NextDesktop);
        settings->setAutotileOverflowFollowWindow(false);
        QCoreApplication::processEvents();

        const QString w1 =
            world.pushWindow(QStringLiteral("w1"), QStringLiteral("org.example.app"), QRect(100, 100, 800, 600));
        const QString w2 =
            world.pushWindow(QStringLiteral("w2"), QStringLiteral("org.example.app"), QRect(120, 120, 800, 600));
        world.openAutotileWindow(w1, kScreenA);
        world.openAutotileWindow(w2, kScreenA);

        QSignalSpy moveSpy(world.runtime->windowTracker(), &WindowTracker::windowWorkspaceMoveRequested);
        QSignalSpy osdSpy(world.runtime->windowTracker(), &WindowTracker::overflowMoveOsdRequested);
        QSignalSpy activateSpy(world.runtime->windowTracker(), &WindowTracker::activateWindowRequested);

        // Follow off: move to desktop 2, emit OSD, do not switch desktop or activate.
        const QString w3 =
            world.pushWindow(QStringLiteral("w3"), QStringLiteral("org.example.app"), QRect(140, 140, 800, 600));
        world.openAutotileWindow(w3, kScreenA);

        QCOMPARE(moveSpy.count(), 1);
        QCOMPARE(moveSpy.first().at(0).toString(), w3);
        QCOMPARE(moveSpy.first().at(2).toInt(), 2);
        QCOMPARE(osdSpy.count(), 1);
        QCOMPARE(osdSpy.first().at(2).toInt(), 2);
        QCOMPARE(osdSpy.first().at(3).toBool(), true);
        QCOMPARE(world.desktops->currentDesktopId(), desktopId(1));
        QCOMPARE(activateSpy.count(), 0);
        // Non-creating lookup: desktop 2 has no state until the window arrives there.
        world.autotile()->setCurrentDesktopForScreen(kScreenA, 2);
        const AutotileEngine* constEngine = world.autotile();
        QVERIFY(constEngine->stateForScreen(kScreenA) == nullptr);
        world.autotile()->setCurrentDesktopForScreen(kScreenA, 1);

        // Follow on: move to desktop 2, switch desktop to 2 and activate window, no OSD.
        moveSpy.clear();
        osdSpy.clear();
        activateSpy.clear();
        settings->setAutotileOverflowFollowWindow(true);
        QCoreApplication::processEvents();

        const QString w4 =
            world.pushWindow(QStringLiteral("w4"), QStringLiteral("org.example.app"), QRect(160, 160, 800, 600));
        world.openAutotileWindow(w4, kScreenA);

        QCOMPARE(moveSpy.count(), 1);
        QCOMPARE(moveSpy.first().at(0).toString(), w4);
        QCOMPARE(moveSpy.first().at(2).toInt(), 2);
        QCOMPARE(osdSpy.count(), 0);
        QCOMPARE(world.desktops->currentDesktopId(), desktopId(2));
        QCOMPARE(activateSpy.count(), 1);
        QCOMPARE(activateSpy.first().at(0).toString(), w4);
    }

    void autotile_exclusions_andAntiChain()
    {
        World world(2, 2);
        QVERIFY(world.start());
        world.assignAutotile(kScreenA);
        // Screen B is in Snapping mode (cross-mode target must be skipped).
        world.assignTwoZoneSnapping(kScreenB);

        Settings* settings = world.runtime->settings();
        settings->setAutotileMaxWindows(2);
        settings->setAutotileOverflowBehavior(AutotileOverflowBehavior::NextScreen);
        QCoreApplication::processEvents();

        const QString w1 =
            world.pushWindow(QStringLiteral("w1"), QStringLiteral("org.example.app"), QRect(100, 100, 800, 600));
        const QString w2 =
            world.pushWindow(QStringLiteral("w2"), QStringLiteral("org.example.app"), QRect(120, 120, 800, 600));
        world.openAutotileWindow(w1, kScreenA);
        world.openAutotileWindow(w2, kScreenA);

        QSignalSpy moveSpy(world.runtime->windowTracker(), &WindowTracker::windowWorkspaceMoveRequested);
        const QString wCross =
            world.pushWindow(QStringLiteral("wCross"), QStringLiteral("org.example.app"), QRect(140, 140, 800, 600));
        world.openAutotileWindow(wCross, kScreenA);
        QCOMPARE(moveSpy.count(), 0);
        QVERIFY(world.isAutotileFloating(kScreenA, wCross));

        // Now switch Screen B to Autotile too, so moves are eligible.
        world.assignAutotile(kScreenB);
        moveSpy.clear();

        // Sticky window must not overflow-move.
        const QString wSticky = world.pushWindow(QStringLiteral("wSticky"), QStringLiteral("org.example.app"),
                                                 QRect(150, 150, 800, 600), 1, true);
        world.openAutotileWindow(wSticky, kScreenA);
        QCOMPARE(moveSpy.count(), 0);

        // Rule-routed window (RouteToScreen -> kScreenA) must not overflow-move.
        PhosphorRules::Rule routeRule;
        routeRule.id = QUuid::createUuid();
        routeRule.name = QStringLiteral("Pin to A");
        routeRule.enabled = true;
        routeRule.priority = 10;
        routeRule.match = PhosphorRules::MatchExpression::makeLeaf(
            PhosphorRules::Field::AppId, PhosphorRules::Operator::Equals, QStringLiteral("org.example.pinned"));
        PhosphorRules::RuleAction action;
        action.type = QString(PhosphorEngineRules::ActionType::RouteToScreen);
        action.params = QJsonObject{{QString(PhosphorEngineRules::ActionParam::TargetScreenId), kScreenA}};
        routeRule.actions.append(action);
        QVERIFY(world.runtime->ruleService()->addRule(
            QString::fromUtf8(QJsonDocument(routeRule.toJson()).toJson(QJsonDocument::Compact))));
        QCoreApplication::processEvents();

        QSignalSpy overflowSpy(world.autotile(), &PhosphorEngine::PlacementEngineBase::overflowMoveRequested);
        const QString wPinned = world.pushWindow(QStringLiteral("wPinned"), QStringLiteral("org.example.pinned"),
                                                 QRect(160, 160, 800, 600));
        world.openAutotileWindow(wPinned, kScreenA);
        QCOMPARE(overflowSpy.count(), 0);
        for (const QList<QVariant>& call : std::as_const(moveSpy)) {
            QVERIFY(call.at(3).toString() != kScreenB);
        }
        moveSpy.clear();

        // Anti-chain: move wMove from A to B, then fill B before arrival. Arrival on full B floats without bouncing.
        const QString wMove =
            world.pushWindow(QStringLiteral("wMove"), QStringLiteral("org.example.app"), QRect(170, 170, 800, 600));
        world.openAutotileWindow(wMove, kScreenA);
        QCOMPARE(moveSpy.count(), 1);
        QCOMPARE(moveSpy.first().at(3).toString(), kScreenB);

        const QString b1 =
            world.pushWindow(QStringLiteral("b1"), QStringLiteral("org.example.app"), QRect(2600, 100, 800, 600));
        const QString b2 =
            world.pushWindow(QStringLiteral("b2"), QStringLiteral("org.example.app"), QRect(2620, 120, 800, 600));
        world.openAutotileWindow(b1, kScreenB);
        world.openAutotileWindow(b2, kScreenB);

        moveSpy.clear();
        world.openAutotileWindow(wMove, kScreenB);
        QCOMPARE(moveSpy.count(), 0);
        QVERIFY(world.isAutotileFloating(kScreenB, wMove));
    }

    /// A rule names a screen. Each announce routes a window that no engine placed, unless the host ended the routing of
    /// its open. A window that opens again with the same ID is routed.
    void anAnnounceRoutesNoWindowWhoseRoutingEnded_data()
    {
        QTest::addColumn<bool>("isEnded");
        QTest::addColumn<QString>("then");
        QTest::addColumn<bool>("isOpen");
        QTest::addColumn<QString>("screen");
        QTest::newRow("announced again") << false << QString() << false << kScreenB;
        QTest::newRow("ended, announced again") << true << QString() << false << kScreenA;
        QTest::newRow("announced as an open") << false << QString() << true << kScreenB;
        QTest::newRow("ended, announced as an open") << true << QString() << true << kScreenA;
        QTest::newRow("ended, closed, opened again") << true << QStringLiteral("close") << false << kScreenB;
        QTest::newRow("ended, gone, opened again") << true << QStringLiteral("prune") << false << kScreenB;
        QTest::newRow("another class") << false << QStringLiteral("class") << false << kScreenB;
        QTest::newRow("ended, another class") << true << QStringLiteral("class") << false << kScreenA;
    }
    void anAnnounceRoutesNoWindowWhoseRoutingEnded()
    {
        QFETCH(const bool, isEnded);
        QFETCH(const QString, then);
        QFETCH(const bool, isOpen);
        QFETCH(const QString, screen);
        World world(2, 2);
        QVERIFY(world.start());
        world.assignAutotile(kScreenA);
        world.assignAutotile(kScreenB);
        QVERIFY(world.routeTo(kScreenB));
        const auto push = [&](const QString& app = QStringLiteral("org.example.routed")) {
            return world.pushWindow(QStringLiteral("routed"), app, QRect(100, 100, 800, 600));
        };
        QString window = then == u"class" ? push(QStringLiteral("org.example.before")) : push();
        auto* const tracker = world.runtime->windowTracker();
        if (isEnded) {
            tracker->endOpenRouting(window);
        }
        if (then == u"close") {
            tracker->windowClosed(window, kScreenA);
        } else if (then == u"prune") {
            tracker->pruneStaleWindows({QStringLiteral("org.example.other|other")});
        }
        if (!then.isEmpty()) {
            window = push();
        }
        if (isOpen) {
            world.runtime->tilingService()->windowOpened(window, kScreenA, 0, 0);
        } else {
            world.runtime->tilingService()->windowReannounced(window, kScreenA, 0, 0);
        }
        QCoreApplication::processEvents();
        QCOMPARE(world.autotile()->screenForTrackedWindow(window), screen);
    }

    /// An older window of the app closed on the right part of a split screen. A window that a rule places on the left
    /// part does not take its place, also when the host ended the routing. A window without a rule does.
    void aWindowOfARuleTakesNoOlderPlace_data()
    {
        QTest::addColumn<QString>("action");
        QTest::addColumn<bool>("isEnded");
        const QString screen = QString(PhosphorEngineRules::ActionType::RouteToScreen);
        const QString zone = QString(PhosphorEngineRules::ActionType::SnapToZone);
        QTest::newRow("no rule") << QString() << false;
        QTest::newRow("no rule, ended") << QString() << true;
        QTest::newRow("screen") << screen << false;
        QTest::newRow("screen, ended") << screen << true;
        QTest::newRow("zone") << zone << false;
        QTest::newRow("zone, ended") << zone << true;
    }
    void aWindowOfARuleTakesNoOlderPlace()
    {
        QFETCH(const QString, action);
        QFETCH(const bool, isEnded);
        World world(1, 1);
        QVERIFY(world.start());
        const QString left = PhosphorIdentity::VirtualScreenId::make(kScreenA, 0);
        const QString right = PhosphorIdentity::VirtualScreenId::make(kScreenA, 1);
        PhosphorScreens::VirtualScreenConfig config{kScreenA, {}};
        config.screens.append({left, kScreenA, QStringLiteral("Left"), QRectF(0, 0, 0.5, 1), 0});
        config.screens.append({right, kScreenA, QStringLiteral("Right"), QRectF(0.5, 0, 0.5, 1), 1});
        QVERIFY(world.runtime->settings()->setVirtualScreenConfig(kScreenA, config));
        QTRY_COMPARE(world.runtime->screenManager()->effectiveScreenIds(), (QStringList{left, right}));
        world.assignAutotile(left);
        world.assignAutotile(right);

        const QString app = QStringLiteral("org.example.routed");
        const QString older = world.pushWindow(QStringLiteral("older"), app, QRect(1400, 100, 800, 600));
        world.showWindow(QStringLiteral("older"), app);
        world.openAutotileWindow(older, right);
        QCOMPARE(world.autotile()->screenForTrackedWindow(older), right);
        world.runtime->tilingService()->windowClosed(older);
        world.runtime->windowTracker()->windowClosed(older, right);
        QCoreApplication::processEvents();

        if (action == PhosphorEngineRules::ActionType::RouteToScreen) {
            QVERIFY(world.routeTo(left));
        } else if (!action.isEmpty()) {
            QVERIFY(world.addRule(action, {{QString(PhosphorEngineRules::ActionParam::Zones), QJsonArray{1}}}));
        }
        const QString window = world.pushWindow(QStringLiteral("now"), app, QRect(100, 100, 800, 600));
        world.showWindow(QStringLiteral("now"), app);
        if (isEnded) {
            world.runtime->windowTracker()->endOpenRouting(window);
        }
        world.openAutotileWindow(window, left);
        QCOMPARE(world.autotile()->screenForTrackedWindow(window), action.isEmpty() ? right : left);
    }

    /// The user moved a window away from the monitor of its rule. An announce from before the move does not take it
    /// back, also when the host ended the routing.
    void aLateAnnounceTakesNoWindowOfARuleBack_data()
    {
        QTest::addColumn<bool>("isScrolling");
        QTest::addColumn<bool>("isEnded");
        QTest::addColumn<bool>("isRecorded");
        QTest::addColumn<QString>("announced");
        QTest::addColumn<bool>("isOpen");
        QTest::newRow("tiling, routed") << false << false << true << kScreenA << false;
        QTest::newRow("tiling, ended") << false << true << true << kScreenA << false;
        QTest::newRow("scrolling, routed") << true << false << true << kScreenA << false;
        QTest::newRow("scrolling, ended") << true << true << true << kScreenA << false;
        // The tile engine tells of the move at once, and that writes the record. The scroll engine does not.
        QTest::newRow("scrolling, routed, before the record") << true << false << false << kScreenA << false;
        QTest::newRow("scrolling, ended, before the record") << true << true << false << kScreenA << false;
        QTest::newRow("scrolling, routed, before the record, on its new output")
            << true << false << false << kScreenB << false;
        QTest::newRow("tiling, ended, a late open") << false << true << true << kScreenA << true;
        QTest::newRow("scrolling, ended, a late open") << true << true << true << kScreenA << true;
        QTest::newRow("scrolling, ended, a late open before the record") << true << true << false << kScreenA << true;
    }
    void aLateAnnounceTakesNoWindowOfARuleBack()
    {
        QFETCH(const bool, isScrolling);
        QFETCH(const bool, isEnded);
        QFETCH(const bool, isRecorded);
        QFETCH(const QString, announced);
        QFETCH(const bool, isOpen);
        World world(2, 2);
        QVERIFY(world.start());
        world.assignTiling(kScreenA, isScrolling);
        world.assignTiling(kScreenB, isScrolling);
        QVERIFY(world.routeTo(kScreenA));
        const QString app = QStringLiteral("org.example.routed");
        const QString window = world.pushWindow(QStringLiteral("routed"), app, QRect(100, 100, 800, 600));
        world.showWindow(QStringLiteral("routed"), app);
        auto* const tracker = world.runtime->windowTracker();
        PhosphorEngine::PlacementEngineBase* const engine =
            isScrolling ? world.runtime->scrollEngine() : world.runtime->autotileEngine();
        if (isEnded) {
            tracker->endOpenRouting(window);
        }
        world.openAutotileWindow(window, kScreenA);
        QCOMPARE(engine->heldScreenForWindow(window), kScreenA);
        PhosphorEngine::IPlacementEngine::HandoffContext move;
        move.windowId = window;
        move.fromEngineId = engine->engineId();
        move.toScreenId = kScreenB;
        engine->handoffReceive(move);
        if (isRecorded) {
            tracker->captureWindowPlacement(window, kScreenB, /*fromStateChange=*/true);
        }
        QCoreApplication::processEvents();
        QCOMPARE(engine->heldScreenForWindow(window), kScreenB);
        const auto record = tracker->service()->placementStore().peekExact(window);
        QCOMPARE(record && !record->engines.isEmpty(), isRecorded);

        if (isOpen) {
            world.runtime->tilingService()->windowOpened(window, announced, 0, 0);
        } else {
            world.runtime->tilingService()->windowReannounced(window, announced, 0, 0);
        }
        QCOMPARE(tracker->wasPlacedByAnyEngine(window), isRecorded);
        QCoreApplication::processEvents();
        QCOMPARE(engine->heldScreenForWindow(window), kScreenB);
    }

    /// The user moved a window from the output of its rule to a desktop out of view on another output. A late announce
    /// does not run the rule again, also before the next save.
    void aLateAnnounceRoutesNoWindowOfAHiddenDesktop_data()
    {
        QTest::addColumn<bool>("isScrolling");
        QTest::addColumn<bool>("isRecorded");
        // The tile engine tells of the move at once, and that writes the record.
        QTest::newRow("tiling, recorded") << false << true;
        QTest::newRow("scrolling, recorded") << true << true;
        QTest::newRow("scrolling, before the record") << true << false;
    }
    void aLateAnnounceRoutesNoWindowOfAHiddenDesktop()
    {
        QFETCH(const bool, isScrolling);
        QFETCH(const bool, isRecorded);
        World world(2, 2);
        QVERIFY(world.start());
        const QString ruled = QStringLiteral("Acme:DisplayC:3003");
        world.screenSource->addScreen(PhysicalScreen{
            .name = QStringLiteral("DP-3"),
            .identifier = ruled,
            .geometry = QRect(4480, 0, 1920, 1080),
            .qscreen = nullptr,
        });
        auto* const tracker = world.runtime->windowTracker();
        tracker->seedScreenDesktop(ruled, 1);
        for (const QString& screen : {kScreenA, kScreenB, ruled}) {
            world.assignTiling(screen, isScrolling);
        }
        QVERIFY(world.routeTo(ruled));
        const QString app = QStringLiteral("org.example.routed");
        const QString window = world.pushWindow(QStringLiteral("routed"), app, QRect(100, 100, 800, 600));
        world.showWindow(QStringLiteral("routed"), app);
        PhosphorEngine::PlacementEngineBase* const engine =
            isScrolling ? world.runtime->scrollEngine() : world.runtime->autotileEngine();
        world.openAutotileWindow(window, kScreenA);
        QCOMPARE(engine->heldScreenForWindow(window), ruled);

        PhosphorEngine::IPlacementEngine::HandoffContext move;
        move.windowId = window;
        move.fromEngineId = engine->engineId();
        move.toScreenId = kScreenB;
        move.toDesktop = 2;
        engine->handoffReceive(move);
        tracker->setWindowMetadata(QStringLiteral("routed"), app, app, QStringLiteral("routed"), QString(), 100, 2,
                                   QString(), static_cast<int>(WindowType::Normal),
                                   {{QStringLiteral("isMinimized"), false}});
        tracker->setFrameGeometry(window, 2700, 100, 800, 600);
        // The first output shows the desktop of the window, so the announce does not wait there.
        tracker->seedScreenDesktop(kScreenA, 2);
        if (isRecorded) {
            tracker->captureWindowPlacement(window, kScreenB, /*fromStateChange=*/true);
        }
        QCoreApplication::processEvents();
        const auto held = engine->heldKeyForWindow(window);
        QVERIFY(held);
        QCOMPARE(held->screenId, kScreenB);
        QCOMPARE(held->desktop, 2);
        QCOMPARE(engine->heldScreenForWindow(window), QString());
        QCOMPARE(tracker->wasPlacedByAnyEngine(window), isRecorded);

        QSignalSpy moved(tracker, &WindowTracker::windowOutputMoveExpected);
        world.runtime->tilingService()->windowReannounced(window, kScreenA, 0, 0);
        QCoreApplication::processEvents();
        const auto after = engine->heldKeyForWindow(window);
        QCOMPARE(moved.count(), 0);
        QVERIFY(after);
        // The announce itself takes the window, because the engine does not show it anywhere.
        QCOMPARE(after->screenId, kScreenA);
        QCOMPARE(after->desktop, 2);
    }

    /// Scrolling holds a window on a desktop out of view, before its record is there. An older window of the app closed
    /// on a split monitor, as a tile on the right part or as a float on the left one. A late announce on the left part
    /// takes the window there as a tile, and the record of the older one stays free for the next window.
    void aLateAnnounceOfAHiddenWindowTakesNoOlderPlace_data()
    {
        QTest::addColumn<bool>("isScrolling");
        QTest::addColumn<bool>("isFloat");
        QTest::addColumn<bool>("hasRule");
        for (const bool isScrolling : {false, true}) {
            for (const bool isFloat : {false, true}) {
                for (const bool hasRule : {false, true}) {
                    QTest::addRow("%s, an older %s%s", isScrolling ? "scrolling" : "tiling", isFloat ? "float" : "tile",
                                  hasRule ? ", a rule" : "")
                        << isScrolling << isFloat << hasRule;
                }
            }
        }
    }
    void aLateAnnounceOfAHiddenWindowTakesNoOlderPlace()
    {
        QFETCH(const bool, isScrolling); // The split monitor
        QFETCH(const bool, isFloat);
        QFETCH(const bool, hasRule);
        World world(2, 2);
        QVERIFY(world.start());
        const QString left = PhosphorIdentity::VirtualScreenId::make(kScreenA, 0);
        const QString right = PhosphorIdentity::VirtualScreenId::make(kScreenA, 1);
        PhosphorScreens::VirtualScreenConfig config{kScreenA, {}};
        config.screens.append({left, kScreenA, QStringLiteral("Left"), QRectF(0, 0, 0.5, 1), 0});
        config.screens.append({right, kScreenA, QStringLiteral("Right"), QRectF(0.5, 0, 0.5, 1), 1});
        QVERIFY(world.runtime->settings()->setVirtualScreenConfig(kScreenA, config));
        QTRY_COMPARE(world.runtime->screenManager()->effectiveScreenIds(), (QStringList{left, right, kScreenB}));
        world.assignTiling(left, isScrolling);
        world.assignTiling(right, isScrolling);
        world.assignTiling(kScreenB, /*isScrolling=*/true);

        const QString app = QStringLiteral("org.example.routed");
        auto* const tracker = world.runtime->windowTracker();
        auto* const scrolling = world.runtime->scrollEngine();
        PhosphorEngine::PlacementEngineBase* const engine =
            isScrolling ? world.runtime->scrollEngine() : world.runtime->autotileEngine();
        const QString place = isFloat ? left : right;
        const QString older =
            world.pushWindow(QStringLiteral("older"), app, QRect(isFloat ? 100 : 1400, 100, 800, 600));
        world.showWindow(QStringLiteral("older"), app);
        world.openAutotileWindow(older, place);
        QCOMPARE(engine->heldScreenForWindow(older), place);
        if (isFloat) {
            tracker->setWindowFloatingForScreen(older, left, true);
            QCoreApplication::processEvents();
            QVERIFY(tracker->isWindowFloating(older));
        }
        world.runtime->tilingService()->windowClosed(older);
        tracker->windowClosed(older, place);
        QCoreApplication::processEvents();
        if (hasRule) {
            QVERIFY(world.routeTo(left));
        }

        const QString window = world.pushWindow(QStringLiteral("now"), app, QRect(2700, 100, 800, 600));
        world.showWindow(QStringLiteral("now"), app);
        PhosphorEngine::IPlacementEngine::HandoffContext move;
        move.windowId = window;
        move.fromEngineId = scrolling->engineId();
        move.toScreenId = kScreenB;
        move.toDesktop = 2;
        scrolling->handoffReceive(move);
        QCoreApplication::processEvents();
        QCOMPARE(scrolling->heldScreenForWindow(window), QString());
        QVERIFY(scrolling->heldKeyForWindow(window));
        QVERIFY(!tracker->wasPlacedByAnyEngine(window));

        world.runtime->tilingService()->windowReannounced(window, left, 0, 0);
        QCoreApplication::processEvents();
        QCOMPARE(engine->heldScreenForWindow(window), left);
        QVERIFY(!tracker->isWindowFloating(window));
        if (!isScrolling) {
            QVERIFY(!scrolling->heldKeyForWindow(window));
        }

        if (!hasRule) {
            const QString next = world.pushWindow(QStringLiteral("next"), app, QRect(100, 100, 800, 600));
            world.showWindow(QStringLiteral("next"), app);
            world.openAutotileWindow(next, left);
            QCoreApplication::processEvents();
            QCOMPARE(engine->heldScreenForWindow(next), place);
            QCOMPARE(tracker->isWindowFloating(next), isFloat);
        }
    }

    /// The hidden hold of the late announce is a float. The record of the older float is for the next window.
    void aLateAnnounceOfAHiddenFloatKeepsTheOlderRecord_data()
    {
        QTest::addColumn<bool>("isEngineFloat");
        QTest::addColumn<QString>("olderScreen");
        QTest::newRow("a float of the user") << false << kScreenB;
        QTest::newRow("a float of the engine") << true << kScreenB;
        QTest::newRow("a float of the engine, the older float where the window comes") << true << kScreenA;
    }
    void aLateAnnounceOfAHiddenFloatKeepsTheOlderRecord()
    {
        using PhosphorEngine::WindowPlacement;
        QFETCH(const bool, isEngineFloat);
        QFETCH(const QString, olderScreen);
        World world(2, 2);
        QVERIFY(world.start());
        world.assignTiling(kScreenA, /*isScrolling=*/false);
        world.assignTiling(kScreenB, /*isScrolling=*/true);
        const QString app = QStringLiteral("org.example.app");
        auto* const tracker = world.runtime->windowTracker();
        auto* const scrolling = world.runtime->scrollEngine();
        const QString older = QStringLiteral("org.example.app|older");
        auto& store = tracker->service()->placementStore();
        QVERIFY(store.record(floatRecord(older, app, olderScreen,
                                         olderScreen == kScreenA ? WindowPlacement::autotileEngineId()
                                                                 : WindowPlacement::scrollingEngineId())));

        // The frame of the float of the engine is still that of the other output.
        const QString window =
            world.pushWindow(QStringLiteral("now"), app, QRect(isEngineFloat ? 100 : 2700, 100, 800, 600));
        world.showWindow(QStringLiteral("now"), app);
        PhosphorEngine::IPlacementEngine::HandoffContext move;
        move.windowId = window;
        move.fromEngineId = scrolling->engineId();
        move.toScreenId = kScreenB;
        move.toDesktop = 2;
        move.wasFloating = true;
        move.isEngineFloat = isEngineFloat;
        scrolling->handoffReceive(move);
        QCoreApplication::processEvents();
        QVERIFY(scrolling->heldKeyForWindow(window) && scrolling->heldScreenForWindow(window).isEmpty());
        // The record of the float can wait for the next save.
        (void)store.take(window, QString());

        world.runtime->tilingService()->windowReannounced(window, kScreenA, 0, 0);
        QCoreApplication::processEvents();
        const auto own = store.peekExact(window);
        QVERIFY(own && !own->freeGeometryByScreen.values().contains(kOlderFree));
        QVERIFY(store.peekExact(older));
    }

    /// A rule sends a new window from a snapping output to a tiling one, where the app has a float. The window gets
    /// that float, also when it took the older float of the app on the snapping output first. In the file of an older
    /// program, that float can have a zone on another desktop. The window does not keep that zone.
    void aRoutedNewWindowGetsTheFloatOfItsApp_data()
    {
        QTest::addColumn<bool>("scrolls");
        QTest::addColumn<bool>("hasFloatBefore");
        QTest::addColumn<bool>("wasTiledBefore");
        QTest::addColumn<bool>("hasZoneElsewhere");
        for (const bool scrolls : {false, true}) {
            const char* const mode = scrolls ? "scrolling" : "tiling";
            QTest::addRow("%s", mode) << scrolls << false << false << false;
            QTest::addRow("%s, a float on the first output", mode) << scrolls << true << false << false;
            QTest::addRow("%s, a float on the first output that was a tile there too", mode)
                << scrolls << true << true << false;
            QTest::addRow("%s, a float on the first output with a zone on another desktop", mode)
                << scrolls << true << false << true;
        }
    }
    void aRoutedNewWindowGetsTheFloatOfItsApp()
    {
        using PhosphorEngine::WindowPlacement;
        QFETCH(const bool, scrolls);
        QFETCH(const bool, hasFloatBefore);
        QFETCH(const bool, wasTiledBefore);
        QFETCH(const bool, hasZoneElsewhere);
        World world(2, 2);
        QVERIFY(world.start());
        const QString zone = world.assignTwoZoneSnapping(kScreenA)->zones().at(1)->id().toString();
        world.assignTiling(kScreenB, scrolls);
        QVERIFY(world.routeTo(kScreenB));
        const QString app = QStringLiteral("org.example.routed");
        const QString target = scrolls ? WindowPlacement::scrollingEngineId() : WindowPlacement::autotileEngineId();
        auto* const tracker = world.runtime->windowTracker();
        auto& store = tracker->service()->placementStore();
        QVERIFY(store.record(floatRecord(QStringLiteral("org.example.routed|there"), app, kScreenB, target)));
        if (hasFloatBefore) {
            auto here =
                floatRecord(QStringLiteral("org.example.routed|here"), app, kScreenA, WindowPlacement::snapEngineId());
            if (wasTiledBefore) {
                PhosphorEngine::EngineSlot tile;
                tile.state = WindowPlacement::stateTiled();
                here.engines.insert(WindowPlacement::autotileEngineId(), tile);
            }
            if (hasZoneElsewhere) {
                here.engines[WindowPlacement::snapEngineId()].zonesByDesktop.insert(2, {zone});
            }
            QVERIFY(store.record(here));
        }
        const QString window = world.pushWindow(QStringLiteral("now"), app, QRect(100, 100, 800, 600));
        world.showWindow(QStringLiteral("now"), app);
        tracker->setFrameGeometry(window, 100, 100, 800, 600);
        world.openSnapWindow(window, kScreenA);
        QCoreApplication::processEvents();
        const PhosphorEngine::PlacementEngineBase* const engine = scrolls
            ? static_cast<PhosphorEngine::PlacementEngineBase*>(world.runtime->scrollEngine())
            : world.runtime->autotileEngine();
        QCOMPARE(engine->heldScreenForWindow(window), kScreenB);
        QVERIFY(tracker->isWindowFloating(window));
        QVERIFY(!store.peekExact(QStringLiteral("org.example.routed|there")));
        if (hasZoneElsewhere) {
            QVERIFY(!store.peekExact(QStringLiteral("org.example.routed|here")));
            tracker->captureWindowPlacement(window, kScreenB, /*fromStateChange=*/true);
            const auto own = store.peekExact(window);
            QVERIFY(own);
            const PhosphorEngine::EngineSlot slot = own->slotFor(WindowPlacement::snapEngineId());
            QVERIFY(slot.zoneIds.isEmpty() && slot.zonesByDesktop.isEmpty() && slot.placeByContext.isEmpty());
            QCOMPARE(tracker->service()->zonesForWindow(window), QStringList{});
        }
    }

    /// The rules send a new window to a desktop out of view on a tiling output, so no engine takes it yet. It took an
    /// older float of the app at its open. The rules do not send it a second time, and on that desktop it gets the
    /// float that the app has there.
    void aNewWindowSentOutOfViewIsSentOnce_data()
    {
        QTest::addColumn<bool>("comesBack");
        QTest::newRow("its desktop comes into view") << false;
        QTest::newRow("the user moves it back") << true;
    }
    void aNewWindowSentOutOfViewIsSentOnce()
    {
        using PhosphorEngine::WindowPlacement;
        QFETCH(const bool, comesBack);
        World world(2, 2);
        QVERIFY(world.start());
        world.assignTwoZoneSnapping(kScreenA);
        world.assignTiling(kScreenB, /*isScrolling=*/true);
        QVERIFY(world.routeTo(kScreenB));
        QVERIFY(world.addRule(QString(PhosphorEngineRules::ActionType::RouteToDesktop),
                              {{QString(PhosphorEngineRules::ActionParam::TargetDesktop), 2}}));
        const QString app = QStringLiteral("org.example.routed");
        auto* const tracker = world.runtime->windowTracker();
        auto& store = tracker->service()->placementStore();
        QVERIFY(store.record(floatRecord(QStringLiteral("org.example.routed|there"), app, kScreenB,
                                         WindowPlacement::scrollingEngineId())));
        QVERIFY(store.record(
            floatRecord(QStringLiteral("org.example.routed|here"), app, kScreenA, WindowPlacement::snapEngineId())));
        const QString window = world.pushWindow(QStringLiteral("now"), app, QRect(100, 100, 800, 600));
        world.showWindow(QStringLiteral("now"), app);
        tracker->setFrameGeometry(window, 100, 100, 800, 600);
        QSignalSpy moves(tracker, &PhosphorEngineRuntime::WindowTracker::windowOutputMoveExpected);
        world.openSnapWindow(window, kScreenA);
        QCOMPARE(moves.count(), 1);
        QVERIFY(!world.runtime->scrollEngine()->heldKeyForWindow(window));

        const QString place = comesBack ? kScreenA : kScreenB;
        if (comesBack) {
            world.assignTiling(kScreenA, /*isScrolling=*/true);
        }
        world.runtime->tilingService()->windowReannounced(window, place, 0, 0);
        QCoreApplication::processEvents();
        QCOMPARE(moves.count(), 1);
        QCOMPARE(world.runtime->scrollEngine()->heldScreenForWindow(window), place);
        QCOMPARE(tracker->isWindowFloating(window), !comesBack);
    }

    /// The user floated an older window of the app in one mode. A window that was placed in another mode comes to that
    /// mode, by a change of the mode, after a restart or when it opens again. It gets the same as a window whose app
    /// has no older one, and not the float. This is so too when its own record holds nothing to restore.
    void aWindowOfAnotherModeTakesNoOlderFloat_data()
    {
        QTest::addColumn<QString>("from");
        QTest::addColumn<QString>("to");
        QTest::addColumn<QString>("when");
        for (const char* const from : {"snap", "autotile", "scrolling"}) {
            for (const char* const to : {"snap", "autotile", "scrolling"}) {
                for (const char* const when : {"mode change", "restart", "open again", "restart, an empty record",
                                               "open again, an empty record"}) {
                    if (qstrcmp(from, to) != 0) {
                        QTest::addRow("%s to %s, %s", from, to, when)
                            << QString::fromLatin1(from) << QString::fromLatin1(to) << QString::fromLatin1(when);
                    }
                }
            }
        }
    }
    void aWindowOfAnotherModeTakesNoOlderFloat()
    {
        using PhosphorEngine::WindowPlacement;
        QFETCH(const QString, from);
        QFETCH(const QString, to);
        QFETCH(const QString, when);
        World world(1, 1);
        QVERIFY(world.start());
        world.runtime->settings()->setAutoAssignAllLayouts(true);
        auto* const tracker = world.runtime->windowTracker();
        const auto useMode = [&](const QString& mode) {
            if (mode == WindowPlacement::snapEngineId()) {
                world.assignTwoZoneSnapping(kScreenA);
            } else {
                world.assignTiling(kScreenA, mode == WindowPlacement::scrollingEngineId());
            }
        };
        const auto announce = [&](const QString& window, const QString& mode, bool isOpen) {
            if (mode == WindowPlacement::snapEngineId()) {
                int x = 0;
                int y = 0;
                int w = 0;
                int h = 0;
                bool shouldSnap = false;
                const auto reason =
                    isOpen ? PhosphorEngine::RestoreReason::Open : PhosphorEngine::RestoreReason::DaemonRestartSweep;
                world.runtime->snapService()->resolveWindowRestore(window, kScreenA, false, static_cast<int>(reason), x,
                                                                   y, w, h, shouldSnap);
            } else if (isOpen) {
                world.runtime->tilingService()->windowOpened(window, kScreenA, 0, 0);
            } else {
                world.runtime->tilingService()->windowReannounced(window, kScreenA, 0, 0);
            }
            QCoreApplication::processEvents();
        };
        const auto recordOf = [&](const QString& window, const QString& app, const QString& mode, const QString& state,
                                  const QRect& free) {
            WindowPlacement record;
            record.windowId = window;
            record.appId = app;
            record.screenId = kScreenA;
            record.virtualDesktop = 1;
            PhosphorEngine::EngineSlot slot;
            slot.state = state;
            slot.userFloat = state == WindowPlacement::stateFloating();
            record.engines.insert(mode, slot);
            if (free.isValid()) {
                record.freeGeometryByScreen.insert(kScreenA, free);
            }
            return record;
        };
        const QString app = QStringLiteral("org.example.app");
        const QString older = QStringLiteral("org.example.app|older");
        const QRect olderFree(300, 300, 700, 500);
        auto& store = tracker->service()->placementStore();
        const bool isChange = when == QStringLiteral("mode change");
        const bool isOpen = when.startsWith(QStringLiteral("open again"));
        const bool isEmpty = when.endsWith(QStringLiteral("an empty record"));
        useMode(isChange ? from : to);
        const auto place = [&](const QString& id, const QString& appId) {
            const QString window = world.pushWindow(id, appId, QRect(100, 100, 800, 600));
            world.showWindow(id, appId);
            if (isChange) {
                announce(window, from, /*isOpen=*/true);
                tracker->captureWindowPlacement(window, kScreenA, /*fromStateChange=*/true);
            } else {
                const bool isReleased = isEmpty || from == WindowPlacement::snapEngineId();
                (void)store.record(
                    recordOf(window, appId, from,
                             QString(isReleased ? WindowPlacement::stateReleased() : WindowPlacement::stateTiled()),
                             isEmpty ? QRect() : QRect(100, 100, 800, 600)));
            }
            return window;
        };
        const QString window = place(QStringLiteral("own"), app);
        const QString other = place(QStringLiteral("other"), QStringLiteral("org.example.other"));
        const auto own = store.peekExact(window);
        QVERIFY(own && own->engines.contains(from) && !own->engines.contains(to));
        QVERIFY(store.record(recordOf(older, app, to, QString(WindowPlacement::stateFloating()), olderFree)));
        if (isChange) {
            useMode(to);
        }
        announce(window, to, isOpen);
        announce(other, to, isOpen);
        QCOMPARE(tracker->isWindowFloating(window), tracker->isWindowFloating(other));
        const auto now = store.peekExact(window);
        QVERIFY(now && now->freeGeometryFor(kScreenA) != olderFree);
        QVERIFY(store.peekExact(older));

        // The float is still there for a new window of the app.
        const QString next = world.pushWindow(QStringLiteral("next"), app, QRect(100, 100, 800, 600));
        world.showWindow(QStringLiteral("next"), app);
        announce(next, to, /*isOpen=*/true);
        QVERIFY(tracker->isWindowFloating(next));
    }

    /// Two windows of one app are open at a restart. The one that floats in this mode floats again, and the one from
    /// another mode does not, in each order.
    void aRestartGivesEachWindowItsOwnFloat_data()
    {
        QTest::addColumn<QString>("from");
        QTest::addColumn<bool>("isScrolling");
        QTest::addColumn<bool>("isFloatFirst");
        for (const char* const from : {"snap", "autotile", "scrolling"}) {
            for (const bool isScrolling : {false, true}) {
                for (const bool isFloatFirst : {false, true}) {
                    if (qstrcmp(from, isScrolling ? "scrolling" : "autotile") != 0) {
                        QTest::addRow("%s to %s, %s first", from, isScrolling ? "scrolling" : "autotile",
                                      isFloatFirst ? "the float" : "the other one")
                            << QString::fromLatin1(from) << isScrolling << isFloatFirst;
                    }
                }
            }
        }
    }
    void aRestartGivesEachWindowItsOwnFloat()
    {
        using PhosphorEngine::WindowPlacement;
        QFETCH(const QString, from);
        QFETCH(const bool, isScrolling);
        QFETCH(const bool, isFloatFirst);
        World world(1, 1);
        QVERIFY(world.start());
        world.assignTiling(kScreenA, isScrolling);
        const QString to =
            QString(isScrolling ? WindowPlacement::scrollingEngineId() : WindowPlacement::autotileEngineId());
        const QString app = QStringLiteral("org.example.app");
        auto* const tracker = world.runtime->windowTracker();
        const QStringList ids{QStringLiteral("floats"), QStringLiteral("other")};
        for (const QString& id : ids) {
            const bool isFloat = id == ids.first();
            WindowPlacement record;
            record.windowId = app + QLatin1Char('|') + id;
            record.appId = app;
            record.screenId = kScreenA;
            record.virtualDesktop = 1;
            PhosphorEngine::EngineSlot slot;
            slot.state = QString(isFloat ? WindowPlacement::stateFloating() : WindowPlacement::stateReleased());
            slot.userFloat = isFloat;
            record.engines.insert(isFloat ? to : from, slot);
            record.freeGeometryByScreen.insert(kScreenA, QRect(300, 300, 700, 500));
            QVERIFY(tracker->service()->placementStore().record(record));
        }
        // The runtime hears of the second window after the first one has its place.
        for (const QString& id : isFloatFirst ? ids : QStringList{ids.last(), ids.first()}) {
            const QString window = world.pushWindow(id, app, QRect(100, 100, 800, 600));
            world.showWindow(id, app);
            world.runtime->tilingService()->windowReannounced(window, kScreenA, 0, 0);
            QCoreApplication::processEvents();
            QCOMPARE(tracker->isWindowFloating(window), id == ids.first());
        }
    }

    /// A window opens on a tiling output before the runtime is ready, and its rule names a snapping output. The tiling
    /// engine takes the window first and leaves the rule to the snap channel, whose first sweep then applies it.
    void aSnapRuleRunsAfterATilingEngineTookTheWindow_data()
    {
        QTest::addColumn<bool>("isScrolling");
        QTest::newRow("tiling") << false;
        QTest::newRow("scrolling") << true;
    }
    void aSnapRuleRunsAfterATilingEngineTookTheWindow()
    {
        QFETCH(const bool, isScrolling);
        World world(2, 1);
        QVERIFY(world.start());
        world.assignTiling(kScreenA, isScrolling);
        world.assignTwoZoneSnapping(kScreenB);
        QVERIFY(world.routeTo(kScreenB));
        const QString app = QStringLiteral("org.example.routed");
        const QString window = world.pushWindow(QStringLiteral("routed"), app, QRect(100, 100, 800, 600));
        world.showWindow(QStringLiteral("routed"), app);
        PhosphorEngine::PlacementEngineBase* const engine =
            isScrolling ? world.runtime->scrollEngine() : world.runtime->autotileEngine();
        auto* const tracker = world.runtime->windowTracker();
        world.runtime->tilingService()->windowReannounced(window, kScreenA, 0, 0);
        QCoreApplication::processEvents();
        QCOMPARE(engine->heldScreenForWindow(window), kScreenA);

        QSignalSpy moved(tracker, &WindowTracker::windowOutputMoveExpected);
        int x = 0;
        int y = 0;
        int width = 0;
        int height = 0;
        bool shouldSnap = false;
        world.runtime->snapService()->resolveWindowRestore(window, kScreenA, false,
                                                           int(PhosphorEngine::RestoreReason::DaemonRestartSweep), x, y,
                                                           width, height, shouldSnap);
        QCoreApplication::processEvents();
        QCOMPARE(moved.count(), 1);
        QCOMPARE(moved.first().at(0).toString(), window);
        QCOMPARE(moved.first().at(1).toString(), kScreenB);
    }

    /// One mode runs on the parts of a split monitor, and another one holds the window on the next monitor. A late
    /// announce on a part does not give the window the place that an older window of the app had on the other part.
    void aLateAnnounceOnASplitMonitorTakesNoHeldWindow_data()
    {
        QTest::addColumn<bool>("isSplitScrolling");
        QTest::addColumn<bool>("isOpen");
        QTest::newRow("tiling parts") << false << false;
        QTest::newRow("scrolling parts") << true << false;
        QTest::newRow("tiling parts, a late open") << false << true;
        QTest::newRow("scrolling parts, a late open") << true << true;
    }
    void aLateAnnounceOnASplitMonitorTakesNoHeldWindow()
    {
        QFETCH(const bool, isSplitScrolling);
        QFETCH(const bool, isOpen);
        World world(2, 1);
        QVERIFY(world.start());
        const QString left = PhosphorIdentity::VirtualScreenId::make(kScreenA, 0);
        const QString right = PhosphorIdentity::VirtualScreenId::make(kScreenA, 1);
        PhosphorScreens::VirtualScreenConfig config{kScreenA, {}};
        config.screens.append({left, kScreenA, QStringLiteral("Left"), QRectF(0, 0, 0.5, 1), 0});
        config.screens.append({right, kScreenA, QStringLiteral("Right"), QRectF(0.5, 0, 0.5, 1), 1});
        QVERIFY(world.runtime->settings()->setVirtualScreenConfig(kScreenA, config));
        QTRY_COMPARE(world.runtime->screenManager()->effectiveScreenIds(), (QStringList{left, right, kScreenB}));
        world.assignTiling(left, isSplitScrolling);
        world.assignTiling(right, isSplitScrolling);
        world.assignTiling(kScreenB, !isSplitScrolling);
        PhosphorEngine::PlacementEngineBase* const splitEngine =
            isSplitScrolling ? world.runtime->scrollEngine() : world.runtime->autotileEngine();
        PhosphorEngine::PlacementEngineBase* const holder =
            isSplitScrolling ? world.runtime->autotileEngine() : world.runtime->scrollEngine();

        const QString app = QStringLiteral("org.example.app");
        const QString older = world.pushWindow(QStringLiteral("older"), app, QRect(1400, 100, 800, 600));
        world.showWindow(QStringLiteral("older"), app);
        world.openAutotileWindow(older, right);
        QCOMPARE(splitEngine->heldScreenForWindow(older), right);
        world.runtime->tilingService()->windowClosed(older);
        world.runtime->windowTracker()->windowClosed(older, right);
        QCoreApplication::processEvents();

        const QString window = world.pushWindow(QStringLiteral("now"), app, QRect(2700, 100, 800, 600));
        world.showWindow(QStringLiteral("now"), app);
        world.openAutotileWindow(window, kScreenB);
        QCOMPARE(holder->heldScreenForWindow(window), kScreenB);

        if (isOpen) {
            world.runtime->tilingService()->windowOpened(window, left, 0, 0);
        } else {
            world.runtime->tilingService()->windowReannounced(window, left, 0, 0);
        }
        QCoreApplication::processEvents();
        QCOMPARE(splitEngine->heldScreenForWindow(window), QString());
        QCOMPARE(holder->heldScreenForWindow(window), kScreenB);
        if (isOpen) {
            return;
        }

        // The place of the older window is still free for the next one that opens on the monitor.
        const QString next = world.pushWindow(QStringLiteral("next"), app, QRect(100, 100, 800, 600));
        world.showWindow(QStringLiteral("next"), app);
        world.openAutotileWindow(next, left);
        QCOMPARE(splitEngine->heldScreenForWindow(next), right);
    }

    void autotile_targetRemovalWhilePending_cancelsAndFloats()
    {
        World world(2, 2);
        QVERIFY(world.start());
        world.assignAutotile(kScreenA);
        world.assignAutotile(kScreenB);
        QVERIFY(world.autotile()->effectiveAlgorithm(kScreenA) != nullptr);

        Settings* settings = world.runtime->settings();
        settings->setAutotileMaxWindows(2);
        settings->setAutotileOverflowBehavior(AutotileOverflowBehavior::NextScreen);
        QCoreApplication::processEvents();

        const QString w1 =
            world.pushWindow(QStringLiteral("w1"), QStringLiteral("org.example.app"), QRect(100, 100, 800, 600));
        const QString w2 =
            world.pushWindow(QStringLiteral("w2"), QStringLiteral("org.example.app"), QRect(120, 120, 800, 600));
        world.openAutotileWindow(w1, kScreenA);
        world.openAutotileWindow(w2, kScreenA);

        QSignalSpy moveSpy(world.runtime->windowTracker(), &WindowTracker::windowWorkspaceMoveRequested);
        const QString w3 =
            world.pushWindow(QStringLiteral("w3"), QStringLiteral("org.example.app"), QRect(140, 140, 800, 600));
        world.openAutotileWindow(w3, kScreenA);
        QCOMPARE(moveSpy.count(), 1);
        QVERIFY(!world.isAutotileFloating(kScreenA, w3));

        // Remove target screen B while move is still pending: w3 must be floated on A instead of stuck.
        world.screenSource->removeScreen(kScreenB);
        QCoreApplication::processEvents();
        QVERIFY(world.isAutotileFloating(kScreenA, w3));
        // It floats because it does not fit, so its record is no float of the user.
        const auto captured = world.autotile()->capturePlacement(w3);
        QVERIFY(captured);
        QCOMPARE(captured->slotFor(QString(PhosphorEngine::WindowPlacement::autotileEngineId())).state,
                 QString(PhosphorEngine::WindowPlacement::stateTiled()));

        // Now test desktop removal while pending under NextDesktop.
        moveSpy.clear();
        settings->setAutotileOverflowBehavior(AutotileOverflowBehavior::NextDesktop);
        QCoreApplication::processEvents();

        const QString w4 =
            world.pushWindow(QStringLiteral("w4"), QStringLiteral("org.example.app"), QRect(160, 160, 800, 600));
        world.openAutotileWindow(w4, kScreenA);
        QCOMPARE(moveSpy.count(), 1);
        QVERIFY(!world.isAutotileFloating(kScreenA, w4));

        QVERIFY(world.desktops->removeDesktopNow(desktopId(2)));
        QCoreApplication::processEvents();
        QVERIFY(world.isAutotileFloating(kScreenA, w4));
    }

    void autotile_nextScreenToUnlimited_backfillsOverflowFloats()
    {
        World world(1, 2);
        QVERIFY(world.start());
        world.assignAutotile(kScreenA);

        Settings* settings = world.runtime->settings();
        settings->setAutotileMaxWindows(2);
        settings->setAutotileOverflowBehavior(AutotileOverflowBehavior::NextScreen);
        QCoreApplication::processEvents();

        const QString w1 =
            world.pushWindow(QStringLiteral("w1"), QStringLiteral("org.example.app"), QRect(100, 100, 800, 600));
        const QString w2 =
            world.pushWindow(QStringLiteral("w2"), QStringLiteral("org.example.app"), QRect(120, 120, 800, 600));
        const QString w3 =
            world.pushWindow(QStringLiteral("w3"), QStringLiteral("org.example.app"), QRect(140, 140, 800, 600));
        world.openAutotileWindow(w1, kScreenA);
        world.openAutotileWindow(w2, kScreenA);
        world.openAutotileWindow(w3, kScreenA);
        QVERIFY(world.isAutotileFloating(kScreenA, w3));

        // Switching from a move mode to Unlimited must backfill overflow-floated windows.
        settings->setAutotileOverflowBehavior(AutotileOverflowBehavior::Unlimited);
        QCoreApplication::processEvents();
        QVERIFY(!world.isAutotileFloating(kScreenA, w3));
        const auto* stateA =
            dynamic_cast<const PhosphorTiles::TilingState*>(world.autotile()->stateForScreen(kScreenA));
        QVERIFY(stateA != nullptr);
        QCOMPARE(stateA->tiledWindowCount(), 3);
    }

    void autotile_burstOpens_respectPendingCapacity()
    {
        World world(2, 2);
        QVERIFY(world.start());
        world.assignAutotile(kScreenA);
        world.assignAutotile(kScreenB);

        Settings* settings = world.runtime->settings();
        settings->setAutotileMaxWindows(2);
        settings->setAutotileOverflowBehavior(AutotileOverflowBehavior::NextScreenThenDesktop);
        QCoreApplication::processEvents();

        // Fill A (2/2) and put 1 window on B (1/2, leaving 1 free slot on B).
        world.openAutotileWindow(
            world.pushWindow(QStringLiteral("a1"), QStringLiteral("org.example.app"), QRect(100, 100, 800, 600)),
            kScreenA);
        world.openAutotileWindow(
            world.pushWindow(QStringLiteral("a2"), QStringLiteral("org.example.app"), QRect(120, 120, 800, 600)),
            kScreenA);
        world.openAutotileWindow(
            world.pushWindow(QStringLiteral("b1"), QStringLiteral("org.example.app"), QRect(2600, 100, 800, 600)),
            kScreenB);

        QSignalSpy moveSpy(world.runtime->windowTracker(), &WindowTracker::windowWorkspaceMoveRequested);
        const QString w3 =
            world.pushWindow(QStringLiteral("w3"), QStringLiteral("org.example.app"), QRect(140, 140, 800, 600));
        const QString w4 =
            world.pushWindow(QStringLiteral("w4"), QStringLiteral("org.example.app"), QRect(160, 160, 800, 600));
        world.openAutotileWindow(w3, kScreenA);
        world.openAutotileWindow(w4, kScreenA);

        // First burst window reserves screen B's last slot. Second spills to desktop 2.
        QCOMPARE(moveSpy.count(), 2);
        QCOMPARE(moveSpy.at(0).at(0).toString(), w3);
        QCOMPARE(moveSpy.at(0).at(3).toString(), kScreenB);
        QCOMPARE(moveSpy.at(1).at(0).toString(), w4);
        QCOMPARE(moveSpy.at(1).at(2).toInt(), 2);
    }

    void autotile_closeWhilePending_doesNotResurrectOnTargetRemoval()
    {
        World world(2, 2);
        QVERIFY(world.start());
        world.assignAutotile(kScreenA);
        world.assignAutotile(kScreenB);

        Settings* settings = world.runtime->settings();
        settings->setAutotileMaxWindows(2);
        settings->setAutotileOverflowBehavior(AutotileOverflowBehavior::NextScreen);
        QCoreApplication::processEvents();

        world.openAutotileWindow(
            world.pushWindow(QStringLiteral("w1"), QStringLiteral("org.example.app"), QRect(100, 100, 800, 600)),
            kScreenA);
        world.openAutotileWindow(
            world.pushWindow(QStringLiteral("w2"), QStringLiteral("org.example.app"), QRect(120, 120, 800, 600)),
            kScreenA);

        const QString w3 =
            world.pushWindow(QStringLiteral("w3"), QStringLiteral("org.example.app"), QRect(140, 140, 800, 600));
        world.openAutotileWindow(w3, kScreenA);
        QVERIFY(world.autotile()->hasPendingOverflowMove(w3));

        // Closing the window while pending must drop its tracking so screen removal does not resurrect it.
        world.runtime->windowTracker()->windowClosed(w3, kScreenA);
        QCoreApplication::processEvents();
        QVERIFY(!world.autotile()->hasPendingOverflowMove(w3));

        world.screenSource->removeScreen(kScreenB);
        QCoreApplication::processEvents();
        QVERIFY(!world.isAutotileFloating(kScreenA, w3));
    }

    void autotile_candidateDesktopExclusion_skipsExcludedDesktop()
    {
        World world(1, 3);
        QVERIFY(world.start());
        world.assignAutotile(kScreenA);

        Settings* settings = world.runtime->settings();
        settings->setAutotileMaxWindows(2);
        settings->setAutotileOverflowBehavior(AutotileOverflowBehavior::NextDesktop);
        QCoreApplication::processEvents();

        // Exclude org.example.app on desktop 2.
        PhosphorRules::Rule exclRule;
        exclRule.id = QUuid::createUuid();
        exclRule.name = QStringLiteral("Exclude desktop 2");
        exclRule.enabled = true;
        exclRule.priority = 10;
        exclRule.match = PhosphorRules::MatchExpression::makeAll({
            PhosphorRules::MatchExpression::makeLeaf(PhosphorRules::Field::AppId, PhosphorRules::Operator::Equals,
                                                     QStringLiteral("org.example.app")),
            PhosphorRules::MatchExpression::makeLeaf(PhosphorRules::Field::VirtualDesktop,
                                                     PhosphorRules::Operator::Equals, QStringLiteral("2")),
        });
        PhosphorRules::RuleAction exclAction;
        exclAction.type = QString(PhosphorEngineRules::ActionType::Exclude);
        exclRule.actions.append(exclAction);
        QVERIFY(world.runtime->ruleService()->addRule(
            QString::fromUtf8(QJsonDocument(exclRule.toJson()).toJson(QJsonDocument::Compact))));
        QCoreApplication::processEvents();

        world.openAutotileWindow(
            world.pushWindow(QStringLiteral("w1"), QStringLiteral("org.example.app"), QRect(100, 100, 800, 600)),
            kScreenA);
        world.openAutotileWindow(
            world.pushWindow(QStringLiteral("w2"), QStringLiteral("org.example.app"), QRect(120, 120, 800, 600)),
            kScreenA);

        QSignalSpy moveSpy(world.runtime->windowTracker(), &WindowTracker::windowWorkspaceMoveRequested);
        const QString w3 =
            world.pushWindow(QStringLiteral("w3"), QStringLiteral("org.example.app"), QRect(140, 140, 800, 600));
        world.openAutotileWindow(w3, kScreenA);

        // Desktop 2 is excluded by rule so overflow move skips to desktop 3.
        QCOMPARE(moveSpy.count(), 1);
        QCOMPARE(moveSpy.first().at(2).toInt(), 3);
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

        // Cross-mode target skipped: switch screen B to Autotile under NextScreen -> no move.
        world.assignAutotile(kScreenB);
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

    void closedTiledSameAppStillOverflowMoves()
    {
        World world(2, 2);
        QVERIFY(world.start());
        world.assignAutotile(kScreenA);
        world.assignAutotile(kScreenB);

        auto* settings = world.runtime->settings();
        settings->setAutotileMaxWindows(2);
        settings->setAutotileOverflowBehavior(AutotileOverflowBehavior::NextDesktop);
        settings->setAutotileOverflowFollowWindow(false);
        QCoreApplication::processEvents();

        // Open and close a tiled window of org.example.sameapp so a stateTiled()
        // record remains in WindowPlacementStore's app bucket.
        const QString prior =
            world.pushWindow(QStringLiteral("prior"), QStringLiteral("org.example.sameapp"), QRect(50, 50, 400, 300));
        world.openAutotileWindow(prior, kScreenA);
        world.runtime->tilingService()->windowClosed(prior);
        world.runtime->windowTracker()->windowClosed(prior, kScreenA);
        QCoreApplication::processEvents();

        // Open 3 fresh windows of the same app: the 3rd must still overflow-move
        // to desktop 2 (the closed tiled record is not a restorable float).
        const QString d1 =
            world.pushWindow(QStringLiteral("d1"), QStringLiteral("org.example.sameapp"), QRect(60, 60, 400, 300));
        const QString d2 =
            world.pushWindow(QStringLiteral("d2"), QStringLiteral("org.example.sameapp"), QRect(70, 70, 400, 300));
        world.openAutotileWindow(d1, kScreenA);
        world.openAutotileWindow(d2, kScreenA);

        QSignalSpy moveSpy(world.runtime->windowTracker(), &WindowTracker::windowWorkspaceMoveRequested);
        const QString d3 =
            world.pushWindow(QStringLiteral("d3"), QStringLiteral("org.example.sameapp"), QRect(80, 80, 400, 300));
        world.openAutotileWindow(d3, kScreenA);

        QCOMPARE(moveSpy.count(), 1);
        QCOMPARE(moveSpy.first().at(0).toString(), d3);
        QCOMPARE(moveSpy.first().at(2).toInt(), 2);
    }

    // An engine float of the app (here a window that closed outside the
    // engine) is no restore for another window: insertWindow's reopen refuses
    // it, so the overflow query must not count it as one either, and the 3rd
    // window still overflow-moves.
    void closedEngineFloatSameAppStillOverflowMoves()
    {
        World world(2, 2);
        QVERIFY(world.start());
        world.assignAutotile(kScreenA);
        world.assignAutotile(kScreenB);

        auto* settings = world.runtime->settings();
        settings->setAutotileMaxWindows(2);
        settings->setAutotileOverflowBehavior(AutotileOverflowBehavior::NextDesktop);
        settings->setAutotileOverflowFollowWindow(false);
        QCoreApplication::processEvents();

        const QString popout =
            world.pushWindow(QStringLiteral("popout"), QStringLiteral("org.example.sameapp"), QRect(50, 50, 400, 300));
        world.runtime->windowTracker()->storePreTileGeometry(popout, 50, 50, 400, 300, kScreenA, true);
        world.runtime->windowTracker()->windowClosed(popout, kScreenA);
        QCoreApplication::processEvents();
        const auto rec = world.runtime->windowTracker()->service()->placementStore().peekExact(popout);
        QVERIFY(rec);
        QVERIFY(rec->slotFor(QString(PhosphorEngine::WindowPlacement::autotileEngineId())).engineDecided);

        const QString d1 =
            world.pushWindow(QStringLiteral("d1"), QStringLiteral("org.example.sameapp"), QRect(60, 60, 400, 300));
        const QString d2 =
            world.pushWindow(QStringLiteral("d2"), QStringLiteral("org.example.sameapp"), QRect(70, 70, 400, 300));
        world.openAutotileWindow(d1, kScreenA);
        world.openAutotileWindow(d2, kScreenA);
        QVERIFY(!world.isAutotileFloating(kScreenA, d1));

        QSignalSpy moveSpy(world.runtime->windowTracker(), &WindowTracker::windowWorkspaceMoveRequested);
        const QString d3 =
            world.pushWindow(QStringLiteral("d3"), QStringLiteral("org.example.sameapp"), QRect(80, 80, 400, 300));
        world.openAutotileWindow(d3, kScreenA);

        QCOMPARE(moveSpy.count(), 1);
        QCOMPARE(moveSpy.first().at(0).toString(), d3);
    }

    // The close capture of a window that no engine tracks on an autotile
    // screen. A record with no engine slot, as a pop-out that was taken out
    // of tiling before a save, is marked as the engine's float. So is a user
    // float that an exclude rule matches at close. A user float that no rule
    // matches stays the user's, also one moved from a snapping screen.
    void closeOutsideTheEngineMarksTheFloat()
    {
        World world(2, 2);
        QVERIFY(world.start());
        world.assignAutotile(kScreenA);
        QCoreApplication::processEvents();
        auto* tracker = world.runtime->windowTracker();
        auto& store = tracker->service()->placementStore();
        const QString autotile = QString(PhosphorEngine::WindowPlacement::autotileEngineId());
        const auto slotOf = [&](const QString& windowId) {
            const auto rec = store.peekExact(windowId);
            return rec ? rec->slotFor(autotile) : PhosphorEngine::EngineSlot{};
        };
        // A window whose minimize state the registry knows to be false, so
        // the close takes the engine-miss fallback, not the minimize preserve.
        const auto pushVisible = [&](const QString& instance, const QString& appId, const QRect& frame) {
            const QString wid = world.pushWindow(instance, appId, frame);
            QVariantMap ext;
            ext.insert(QString(MetaKey::Width), frame.width());
            ext.insert(QString(MetaKey::Height), frame.height());
            ext.insert(QStringLiteral("isMinimized"), false);
            tracker->setWindowMetadata(instance, appId, appId, instance, QString(), 100, 1, QString(),
                                       static_cast<int>(WindowType::Normal), ext);
            return wid;
        };
        const auto userFloat = [&](const QString& windowId, const QString& appId, const QRect& frame,
                                   const QString& engine = QString()) {
            PhosphorEngine::WindowPlacement p;
            p.windowId = windowId;
            p.appId = appId;
            p.screenId = kScreenA;
            PhosphorEngine::EngineSlot slot;
            slot.state = PhosphorEngine::WindowPlacement::stateFloating();
            p.engines.insert(engine.isEmpty() ? autotile : engine, slot);
            p.freeGeometryByScreen.insert(kScreenA, frame);
            return store.record(p);
        };

        const QRect frame(100, 100, 488, 666);
        const QString popout = pushVisible(QStringLiteral("popout"), QStringLiteral("org.example.browser"), frame);
        tracker->storePreTileGeometry(popout, frame.x(), frame.y(), frame.width(), frame.height(), kScreenA, true);
        tracker->windowClosed(popout, kScreenA);
        QCOMPARE(slotOf(popout).state, QString(PhosphorEngine::WindowPlacement::stateFloating()));
        QVERIFY2(slotOf(popout).engineDecided, "a record with no autotile slot closes as the engine's float");

        // The same pop-out minimized when it closes takes the minimize preserve.
        const QString minimized =
            world.pushWindow(QStringLiteral("minimized"), QStringLiteral("org.example.browser"), frame);
        tracker->storePreTileGeometry(minimized, frame.x(), frame.y(), frame.width(), frame.height(), kScreenA, true);
        QVariantMap minimizedExt;
        minimizedExt.insert(QString(MetaKey::Width), frame.width());
        minimizedExt.insert(QString(MetaKey::Height), frame.height());
        minimizedExt.insert(QStringLiteral("isMinimized"), true);
        tracker->setWindowMetadata(QStringLiteral("minimized"), QStringLiteral("org.example.browser"),
                                   QStringLiteral("org.example.browser"), QStringLiteral("minimized"), QString(), 100,
                                   1, QString(), static_cast<int>(WindowType::Normal), minimizedExt);
        tracker->windowClosed(minimized, kScreenA);
        QCOMPARE(slotOf(minimized).state, QString(PhosphorEngine::WindowPlacement::stateFloating()));
        QVERIFY2(slotOf(minimized).engineDecided, "a minimized close outside the engine is the engine's float too");

        PhosphorRules::Rule rule;
        rule.id = QUuid::createUuid();
        rule.name = QStringLiteral("Exclude ruled");
        rule.enabled = true;
        rule.priority = 10;
        rule.match = PhosphorRules::MatchExpression::makeLeaf(
            PhosphorRules::Field::AppId, PhosphorRules::Operator::Equals, QStringLiteral("org.example.ruled"));
        PhosphorRules::RuleAction action;
        action.type = QString(PhosphorEngineRules::ActionType::ExcludePlacement);
        rule.actions.append(action);
        QVERIFY(world.runtime->ruleService()->addRule(
            QString::fromUtf8(QJsonDocument(rule.toJson()).toJson(QJsonDocument::Compact))));
        QCoreApplication::processEvents();

        const QString ruled = pushVisible(QStringLiteral("ruled"), QStringLiteral("org.example.ruled"), frame);
        QVERIFY(userFloat(ruled, QStringLiteral("org.example.ruled"), frame));
        tracker->windowClosed(ruled, kScreenA);
        QVERIFY2(slotOf(ruled).engineDecided, "a float that an exclude rule matches at close is the engine's");

        // The same for a window that the engine never had. The older float of the user stays as it is.
        const QString older = QStringLiteral("org.example.ruled|older");
        PhosphorEngine::WindowPlacement old;
        old.windowId = older;
        old.appId = QStringLiteral("org.example.ruled");
        old.screenId = kScreenA;
        PhosphorEngine::EngineSlot floatOfUser;
        floatOfUser.state = PhosphorEngine::WindowPlacement::stateFloating();
        floatOfUser.userFloat = true;
        old.engines.insert(autotile, floatOfUser);
        old.freeGeometryByScreen.insert(kScreenA, QRect(40, 50, 600, 400));
        QVERIFY(store.record(old));
        const QString unknown = pushVisible(QStringLiteral("unknown"), QStringLiteral("org.example.ruled"), frame);
        PhosphorEngine::WindowPlacement free;
        free.windowId = unknown;
        free.appId = QStringLiteral("org.example.ruled");
        free.screenId = kScreenA;
        PhosphorEngine::EngineSlot unchosen;
        unchosen.state = PhosphorEngine::WindowPlacement::stateFloating();
        unchosen.isUnchosen = true;
        free.engines.insert(QString(PhosphorEngine::WindowPlacement::snapEngineId()), unchosen);
        free.freeGeometryByScreen.insert(kScreenA, frame);
        QVERIFY(store.record(free));
        tracker->windowClosed(unknown, kScreenA);
        QVERIFY2(slotOf(unknown).engineDecided, "an excluded window that the engine never had closes as its float");
        QVERIFY2(slotOf(older).isUserFloat(), "the older float of the user stays");

        const QString user = pushVisible(QStringLiteral("user"), QStringLiteral("org.example.user"), frame);
        QVERIFY(userFloat(user, QStringLiteral("org.example.user"), frame));
        tracker->windowClosed(user, kScreenA);
        QCOMPARE(slotOf(user).state, QString(PhosphorEngine::WindowPlacement::stateFloating()));
        QVERIFY2(!slotOf(user).engineDecided, "a user float that no rule matches stays the user's");

        // A user float of a snapping screen that the user moved to this
        // screen, where the engine never adopted it, stays the user's.
        const QString moved = pushVisible(QStringLiteral("moved"), QStringLiteral("org.example.moved"), frame);
        QVERIFY(userFloat(moved, QStringLiteral("org.example.moved"), frame,
                          QString(PhosphorEngine::WindowPlacement::snapEngineId())));
        tracker->windowClosed(moved, kScreenA);
        QCOMPARE(slotOf(moved).state, QString(PhosphorEngine::WindowPlacement::stateFloating()));
        QVERIFY2(!slotOf(moved).engineDecided, "a user float moved from a snapping screen stays the user's");
    }

    // The engine never had a window that closes on its screen, and the user did
    // not float it. The close leaves no float, and the app's older float of the
    // user stays as it is.
    void closeUnknownToTheEngineKeepsTheOlderFloat_data()
    {
        QTest::addColumn<bool>("isMinimized");
        QTest::newRow("visible") << false;
        QTest::newRow("minimized") << true;
    }
    void closeUnknownToTheEngineKeepsTheOlderFloat()
    {
        QFETCH(const bool, isMinimized);
        World world(2, 2);
        QVERIFY(world.start());
        world.assignAutotile(kScreenA);
        QCoreApplication::processEvents();
        auto* const tracker = world.runtime->windowTracker();
        auto& store = tracker->service()->placementStore();
        const QString app = QStringLiteral("org.example.app");
        const QString autotile = QString(PhosphorEngine::WindowPlacement::autotileEngineId());
        const auto recordFloat = [&](const QString& windowId, const QString& engine, bool isOfUser, const QRect& rect) {
            PhosphorEngine::WindowPlacement placement;
            placement.windowId = windowId;
            placement.appId = app;
            placement.screenId = kScreenA;
            PhosphorEngine::EngineSlot slot;
            slot.state = PhosphorEngine::WindowPlacement::stateFloating();
            slot.userFloat = isOfUser;
            if (!isOfUser) {
                slot.isUnchosen = true;
            }
            placement.engines.insert(engine, slot);
            placement.freeGeometryByScreen.insert(kScreenA, rect);
            return store.record(placement);
        };
        const QString older = app + QStringLiteral("|older");
        const QRect frameOfUser(40, 50, 600, 400);
        QVERIFY(recordFloat(older, autotile, true, frameOfUser));
        const QRect frame(100, 100, 488, 666);
        const QString window = world.pushWindow(QStringLiteral("now"), app, frame);
        QVariantMap extended{{QString(MetaKey::Width), frame.width()}, {QString(MetaKey::Height), frame.height()}};
        extended.insert(QStringLiteral("isMinimized"), isMinimized);
        tracker->setWindowMetadata(QStringLiteral("now"), app, app, QStringLiteral("now"), QString(), 100, 1, QString(),
                                   static_cast<int>(WindowType::Normal), extended);
        QVERIFY(recordFloat(window, QString(PhosphorEngine::WindowPlacement::snapEngineId()), false, frame));
        tracker->windowClosed(window, kScreenA);

        const auto closed = store.peekExact(window);
        QVERIFY(!closed || !closed->engines.contains(autotile));
        const auto kept = store.peekExact(older);
        QVERIFY(kept && kept->slotFor(autotile).isUserFloat());
        QCOMPARE(kept->freeGeometryByScreen.value(kScreenA), frameOfUser);
    }

    // The record names a desktop that the window left. The float that the user
    // made on the other desktop in snapping still goes to the next window.
    void closeOnAnotherDesktopKeepsTheFloatOfSnapping_data()
    {
        closeUnknownToTheEngineKeepsTheOlderFloat_data();
    }
    void closeOnAnotherDesktopKeepsTheFloatOfSnapping()
    {
        QFETCH(const bool, isMinimized);
        World world(2, 2);
        QVERIFY(world.start());
        world.assignAutotile(kScreenA);
        QCoreApplication::processEvents();
        auto* const tracker = world.runtime->windowTracker();
        auto& store = tracker->service()->placementStore();
        const QString app = QStringLiteral("org.example.app");
        const QRect frame(100, 100, 488, 666);
        const QString window = world.pushWindow(QStringLiteral("now"), app, frame);
        QVariantMap extended{{QString(MetaKey::Width), frame.width()}, {QString(MetaKey::Height), frame.height()}};
        extended.insert(QStringLiteral("isMinimized"), isMinimized);
        tracker->setWindowMetadata(QStringLiteral("now"), app, app, QStringLiteral("now"), QString(), 100, 1, QString(),
                                   static_cast<int>(WindowType::Normal), extended);
        PhosphorEngine::WindowPlacement placement;
        placement.windowId = window;
        placement.appId = app;
        placement.screenId = kScreenA;
        placement.virtualDesktop = 2;
        PhosphorEngine::EngineSlot slot;
        slot.state = PhosphorEngine::WindowPlacement::stateFloating();
        slot.placeByContext.insert({1, QString()}, true);
        placement.engines.insert(QString(PhosphorEngine::WindowPlacement::snapEngineId()), slot);
        placement.freeGeometryByScreen.insert(kScreenA, frame);
        QVERIFY(store.record(placement));
        tracker->windowClosed(window, kScreenA);

        const auto closed = store.peekExact(window);
        QVERIFY(closed);
        QCOMPARE(closed->slotFor(QString(PhosphorEngine::WindowPlacement::autotileEngineId())).state,
                 QString(PhosphorEngine::WindowPlacement::stateFloating()));
    }

    // A window that the user floated closes on its tile, because it never
    // moved. Its float replaces the older float of the app, whether the close
    // reaches the engine or the window tracker first.
    void closeOfAnUnmovedFloatFoldsTheOlderFloat_data()
    {
        QTest::addColumn<bool>("engineFirst");
        QTest::newRow("engine first") << true;
        QTest::newRow("tracker first") << false;
    }

    void closeOfAnUnmovedFloatFoldsTheOlderFloat()
    {
        QFETCH(bool, engineFirst);
        World world(2, 2);
        QVERIFY(world.start());
        world.assignAutotile(kScreenA);
        auto* tracker = world.runtime->windowTracker();
        auto& store = tracker->service()->placementStore();
        const QString app = QStringLiteral("org.example.app");
        const QString autotile = QString(PhosphorEngine::WindowPlacement::autotileEngineId());

        const QString window = world.pushWindow(QStringLiteral("now"), app, QRect(100, 100, 800, 600));
        world.showWindow(QStringLiteral("now"), app);
        world.openAutotileWindow(window, kScreenA);
        const QRect tile = world.autotile()->lastManagedRect(window);
        QVERIFY(tile.isValid());
        tracker->setFrameGeometry(window, tile.x(), tile.y(), tile.width(), tile.height());

        PhosphorEngine::WindowPlacement old;
        old.windowId = app + QStringLiteral("|old");
        old.appId = app;
        old.screenId = kScreenA;
        PhosphorEngine::EngineSlot slot;
        slot.state = PhosphorEngine::WindowPlacement::stateFloating();
        slot.userFloat = true;
        old.engines.insert(autotile, slot);
        QVERIFY(store.record(old));

        tracker->setWindowFloatingForScreen(window, kScreenA, true);
        QCoreApplication::processEvents();
        QVERIFY(world.isAutotileFloating(kScreenA, window));
        QVERIFY2(store.peekExact(old.windowId), "an open window folds nothing");
        if (engineFirst) {
            world.runtime->tilingService()->windowClosed(window);
        }
        tracker->windowClosed(window, kScreenA);
        QCoreApplication::processEvents();

        const auto closed = store.peekExact(window);
        QVERIFY(closed);
        QVERIFY(closed->slotFor(autotile).userFloat);
        QVERIFY2(!store.peekExact(old.windowId), "the older float of the app goes");
    }

    // The user floats a window in tiling or scrolling, and it closes at once.
    // The next window of the app opens as a float. A float in the other mode
    // or a place in snapping does not do that.
    void aFloatThatClosesAtOnceGoesToTheNextWindow_data()
    {
        QTest::addColumn<bool>("isScrolling");
        QTest::addColumn<QString>("before");
        QTest::addColumn<QString>("floats");
        QTest::addColumn<bool>("engineFirst");
        for (const bool isScrolling : {false, true}) {
            for (const char* const before : {"nothing", "other float", "zone", "free in snapping"}) {
                for (const char* const floats : {"no float", "window", "screen"}) {
                    for (const bool engineFirst : {true, false}) {
                        QTest::addRow("%s, %s, %s, %s", isScrolling ? "scrolling" : "tiling", before, floats,
                                      engineFirst ? "engine first" : "tracker first")
                            << isScrolling << QString::fromLatin1(before) << QString::fromLatin1(floats) << engineFirst;
                    }
                }
            }
        }
    }
    void aFloatThatClosesAtOnceGoesToTheNextWindow()
    {
        QFETCH(const bool, isScrolling);
        QFETCH(const QString, before);
        QFETCH(const QString, floats);
        QFETCH(const bool, engineFirst);
        World world(2, 2);
        QVERIFY(world.start());
        auto* const tracker = world.runtime->windowTracker();
        const QString app = QStringLiteral("org.example.app");
        const QRect frame(100, 100, 800, 600);
        PhosphorZones::Layout* zones = nullptr;
        if (before == u"nothing") {
            world.assignTiling(kScreenA, isScrolling);
        } else if (before == u"other float") {
            world.assignTiling(kScreenA, !isScrolling);
        } else {
            zones = world.assignTwoZoneSnapping(kScreenA);
        }
        const QString window = world.pushWindow(QStringLiteral("now"), app, frame);
        world.showWindow(QStringLiteral("now"), app);
        if (zones) {
            if (before == u"zone") {
                world.snap()->commitSnap(window, zones->zones().first()->id().toString(), kScreenA);
                QVERIFY(!world.snap()->zoneForWindow(window).isEmpty());
            } else {
                world.openSnapWindow(window, kScreenA);
                QVERIFY(world.snap()->zoneForWindow(window).isEmpty());
            }
        } else {
            world.openAutotileWindow(window, kScreenA);
        }
        if (before == u"other float") {
            tracker->setWindowFloatingForScreen(window, kScreenA, true);
            QCoreApplication::processEvents();
            QVERIFY(tracker->isWindowFloating(window));
        }
        if (before != u"nothing") {
            world.assignTiling(kScreenA, isScrolling);
            world.runtime->tilingService()->windowReannounced(window, kScreenA, 0, 0);
            QCoreApplication::processEvents();
        }
        QVERIFY(!tracker->isWindowFloating(window));

        if (floats == u"window") {
            tracker->setWindowFloating(window, true);
        } else if (floats == u"screen") {
            tracker->setWindowFloatingForScreen(window, kScreenA, true);
        }
        if (engineFirst) {
            world.runtime->tilingService()->windowClosed(window);
        }
        tracker->windowClosed(window, kScreenA);
        QCoreApplication::processEvents();

        const QString next = world.pushWindow(QStringLiteral("next"), app, frame);
        world.showWindow(QStringLiteral("next"), app);
        world.openAutotileWindow(next, kScreenA);
        QCOMPARE(tracker->isWindowFloating(next), floats != u"no float");
    }

    // A window that closes on its tile after its engine let it go did not
    // close free, unless the user floated it. The older float of the user stays.
    void closeOnTheTileKeepsTheOlderFloat_data()
    {
        QTest::addColumn<QString>("state");
        QTest::newRow("record with no slot") << QString();
        QTest::newRow("released slot") << QString(PhosphorEngine::WindowPlacement::stateReleased());
    }

    void closeOnTheTileKeepsTheOlderFloat()
    {
        QFETCH(QString, state);
        World world(2, 2);
        QVERIFY(world.start());
        world.assignAutotile(kScreenA);
        auto* tracker = world.runtime->windowTracker();
        auto& store = tracker->service()->placementStore();
        const QString app = QStringLiteral("org.example.app");
        const QString autotile = QString(PhosphorEngine::WindowPlacement::autotileEngineId());
        const QRect frame(100, 100, 800, 600);

        const QString window = world.pushWindow(QStringLiteral("now"), app, frame);
        world.showWindow(QStringLiteral("now"), app);
        world.openAutotileWindow(window, kScreenA);
        const QRect tile = world.autotile()->lastManagedRect(window);
        QVERIFY(tile.isValid());
        tracker->setFrameGeometry(window, tile.x(), tile.y(), tile.width(), tile.height());
        world.autotile()->windowClosed(window);
        QCoreApplication::processEvents();

        const auto record = [&](const QString& windowId, const QString& slotState, bool userFloat) {
            store.removeIf([&](const PhosphorEngine::WindowPlacement& p) {
                return p.windowId == windowId;
            });
            PhosphorEngine::WindowPlacement p;
            p.windowId = windowId;
            p.appId = app;
            p.screenId = kScreenA;
            if (!slotState.isEmpty()) {
                PhosphorEngine::EngineSlot slot;
                slot.state = slotState;
                slot.userFloat = userFloat;
                p.engines.insert(autotile, slot);
            }
            p.freeGeometryByScreen.insert(kScreenA, frame);
            return store.record(p);
        };
        const QString old = app + QStringLiteral("|old");
        QVERIFY(record(old, QString(PhosphorEngine::WindowPlacement::stateFloating()), true));
        QVERIFY(record(window, state, false));

        tracker->windowClosed(window, kScreenA);
        QCoreApplication::processEvents();
        QVERIFY2(store.peekExact(old), "the older float of the user stays");
    }

    // The target of a pending move goes away after a tile of the source
    // closed. The window takes the free place and does not stay floating.
    void cancelledMoveTakesTheRoomThatOpened_data()
    {
        QTest::addColumn<bool>("toDesktop");
        QTest::newRow("screen goes away") << false;
        QTest::newRow("desktop goes away") << true;
    }

    void cancelledMoveTakesTheRoomThatOpened()
    {
        QFETCH(bool, toDesktop);
        World world(2, 2);
        QVERIFY(world.start());
        world.assignAutotile(kScreenA);
        world.assignAutotile(kScreenB);
        Settings* settings = world.runtime->settings();
        settings->setAutotileMaxWindows(2);
        settings->setAutotileOverflowBehavior(toDesktop ? AutotileOverflowBehavior::NextDesktop
                                                        : AutotileOverflowBehavior::NextScreen);
        QCoreApplication::processEvents();
        const QString app = QStringLiteral("org.example.app");
        QStringList windows;
        for (const QString& name : {QStringLiteral("w1"), QStringLiteral("w2"), QStringLiteral("w3")}) {
            windows.append(world.pushWindow(name, app, QRect(100, 100, 800, 600)));
            world.openAutotileWindow(windows.last(), kScreenA);
        }
        world.runtime->tilingService()->windowClosed(windows.first());
        QCoreApplication::processEvents();

        // A change of the settings lays out all screens a moment later. That
        // layout must be over, or it gives the window its place.
        QTest::qWait(300);

        if (toDesktop) {
            QVERIFY(world.desktops->removeDesktopNow(desktopId(2)));
        } else {
            world.screenSource->removeScreen(kScreenB);
        }
        QTRY_VERIFY(world.autotile()->isWindowTracked(windows.last()));
        QTRY_VERIFY(!world.isAutotileFloating(kScreenA, windows.last()));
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

    // The engines float the windows of an output that went away. Such a float
    // is not the word of the user, unless the user floated the window there.
    void floatOfAnEvacueeIsNotTheUsers_data()
    {
        QTest::addColumn<bool>("scrollingSource");
        QTest::addColumn<bool>("scrollingTarget");
        QTest::addColumn<bool>("userFloated");
        QTest::addColumn<bool>("isMinimized");
        QTest::addColumn<bool>("isFrameOnTarget");
        for (const bool from : {false, true}) {
            for (const bool to : {false, true}) {
                for (const bool user : {false, true}) {
                    for (const bool minimized : {false, true}) {
                        for (const bool frame : {false, true}) {
                            QTest::addRow("%s to %s, %s, %s, %s", from ? "scrolling" : "autotile",
                                          to ? "scrolling" : "autotile", user ? "user float" : "tile",
                                          minimized ? "minimized" : "visible", frame ? "new frame" : "old frame")
                                << from << to << user << minimized << frame;
                        }
                    }
                }
            }
        }
    }

    void floatOfAnEvacueeIsNotTheUsers()
    {
        QFETCH(bool, scrollingSource);
        QFETCH(bool, scrollingTarget);
        QFETCH(bool, userFloated);
        QFETCH(bool, isMinimized);
        QFETCH(bool, isFrameOnTarget);
        World world(2, 2);
        QVERIFY(world.start());
        world.assignTiling(kScreenA, scrollingSource);
        world.assignTiling(kScreenB, scrollingTarget);
        auto* tracker = world.runtime->windowTracker();
        auto& store = tracker->service()->placementStore();
        const QString app = QStringLiteral("org.example.app");
        const QString window = world.pushWindow(QStringLiteral("now"), app, QRect(100, 100, 800, 600));
        world.showWindow(QStringLiteral("now"), app);
        world.openAutotileWindow(window, kScreenA);
        if (userFloated) {
            tracker->setWindowFloatingForScreen(window, kScreenA, true);
            QCoreApplication::processEvents();
        }

        if (isMinimized) {
            // The record of the open window is written before, as the periodic save does it.
            tracker->refreshOpenWindowPlacements();
            world.showWindow(QStringLiteral("now"), app, /*isMinimized=*/true);
            tracker->setWindowFloatingForScreen(window, kScreenA, true);
            QCoreApplication::processEvents();
        }

        world.screenSource->removeScreen(kScreenA);
        QCoreApplication::processEvents();
        if (isFrameOnTarget) {
            tracker->setFrameGeometry(window, 2700, 100, 800, 600);
        }
        PhosphorProtocol::OutputSettleRow row;
        row.windowId = window;
        row.screenId = kScreenB;
        row.sourceScreenId = kScreenA;
        row.sourceConnected = false;
        row.placeableNow = !isMinimized;
        const auto verdicts = tracker->reportOutputSettle({row});
        QCOMPARE(verdicts.size(), 1);
        QCOMPARE(verdicts.first().verdict, PhosphorProtocol::OutputSettleVerdict::EvacueeFloat);
        if (isMinimized) {
            world.showWindow(QStringLiteral("now"), app);
            QVERIFY(tracker->adoptPendingEvacueeFloat(window, kScreenB));
        }
        QCoreApplication::processEvents();

        const QString engine = scrollingTarget ? QString(PhosphorEngine::WindowPlacement::scrollingEngineId())
                                               : QString(PhosphorEngine::WindowPlacement::autotileEngineId());
        const auto rec = store.peekExact(window);
        QCOMPARE(rec && rec->slotFor(engine).isUserFloat(), userFloated);
        // Without a frame on the new screen, a float of the engine can have nothing to record.
        if (isFrameOnTarget) {
            QVERIFY(rec);
            QCOMPARE(rec->slotFor(engine).state, QString(PhosphorEngine::WindowPlacement::stateFloating()));
            QCOMPARE(rec->slotFor(engine).engineDecided, !userFloated);
        }

        // The word of the user replaces the verdict of the engine.
        tracker->setWindowFloating(window, false);
        QCoreApplication::processEvents();
        tracker->setWindowFloatingForScreen(window, kScreenB, true);
        QCoreApplication::processEvents();
        const auto again = store.peekExact(window);
        QVERIFY(again);
        QVERIFY2(again->slotFor(engine).isUserFloat(), "a later float by the user is the user's");

        // The compositor can report the window again, for example when the first output is back without it.
        row.placeableNow = true;
        tracker->reportOutputSettle({row});
        QCoreApplication::processEvents();
        const auto settled = store.peekExact(window);
        QVERIFY(settled);
        QVERIFY2(settled->slotFor(engine).isUserFloat(), "a second report does not take the float from the user");
    }

    // The places on a monitor that goes away wait for it over restarts of the program.
    void placesWaitForAnAbsentMonitor_data()
    {
        QTest::addColumn<int>("mode");
        QTest::addColumn<bool>("goesInTheSession");
        QTest::addColumn<int>("restartsWithoutIt");
        const QList<std::pair<int, QByteArray>> modes{{Session::Snapping, "snapping"},
                                                      {Session::Autotile, "autotile"},
                                                      {Session::Scrolling, "scrolling"}};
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
        const auto orderOf = [&session](const QString& window) {
            const auto placement = session.tilingEngine()->capturePlacement(window);
            return placement ? placement->slotFor(session.tilingEngine()->engineId()).order : -1;
        };
        QList<int> orders;
        if (mode != Session::Snapping) {
            orders = {orderOf(windows.at(0)), orderOf(windows.at(1))};
            QVERIFY(orders.at(0) >= 0 && orders.at(1) >= 0 && orders.at(0) != orders.at(1));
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
            if (mode == Session::Snapping) {
                QCOMPARE(session.tracker()->service()->zonesForWindow(window), QStringList{session.zone(0, 1 - i)});
                QCOMPARE(session.tracker()->service()->screenForWindow(window), kScreenA);
            } else {
                const auto* const state = session.tilingEngine()->stateForContext(kScreenA, 1, QString());
                QVERIFY(state && state->containsWindow(window));
                QVERIFY(!state->isFloating(window));
                QCOMPARE(orderOf(window), orders.at(i));
            }
            QCOMPARE(session.waiting(window).size(), 0);
        }
    }

    // The strip of the monitor waits too, with a column of two windows and a width of the user. One of its windows can
    // be back before the restart.
    void stripWaitsForAnAbsentMonitor_data()
    {
        QTest::addColumn<bool>("goesInTheSession");
        QTest::addColumn<bool>("oneIsBack");
        QTest::newRow("goes away in the session") << true << false;
        QTest::newRow("goes away while the program does not run") << false << false;
        QTest::newRow("one window is back") << true << true;
    }

    void stripWaitsForAnAbsentMonitor()
    {
        QFETCH(bool, goesInTheSession);
        QFETCH(bool, oneIsBack);
        Session session;
        session.mode = Session::Scrolling;
        QVERIFY(session.start(false));
        const QStringList instances{QStringLiteral("one"), QStringLiteral("two"), QStringLiteral("three")};
        QStringList windows;
        for (const QString& instance : instances) {
            windows.append(session.announce(instance, kScreenA));
        }
        auto* const engine = dynamic_cast<PhosphorScrollEngine::ScrollEngine*>(session.world->runtime->scrollEngine());
        QVERIFY(engine);
        engine->windowFocused(windows.at(2), kScreenA);
        engine->consumeOrExpelWindow(-1, kScreenA);
        engine->adjustColumnWidth(13, kScreenA);
        QCoreApplication::processEvents();
        const auto columns = session.columns();
        QCOMPARE(columns.size(), 2);
        QCOMPARE(columns.at(1).first.size(), 2);
        QVERIFY(columns.at(0).second != columns.at(1).second);
        if (goesInTheSession) {
            session.removeScreenA(windows);
        }
        if (oneIsBack) {
            session.returnScreenA();
            QCOMPARE(session.settle(windows.at(0), true),
                     static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
        }
        QVERIFY(session.start(!oneIsBack));
        QStringList described;
        for (int i = 0; i < 3; ++i) {
            described.append(session.describe(instances.at(i), oneIsBack && i == 0 ? kScreenA : kScreenB));
        }
        session.tracker()->pruneStaleWindows(described);
        for (int i = 0; i < 3; ++i) {
            session.announce(instances.at(i), oneIsBack && i == 0 ? kScreenA : kScreenB);
        }
        if (!oneIsBack) {
            session.returnScreenA();
        }
        for (int i = oneIsBack ? 1 : 0; i < 3; ++i) {
            QCOMPARE(session.settle(windows.at(i), true),
                     static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
        }
        QCOMPARE(session.columns(), columns);
    }

    // The window is minimized when its monitor goes away, over the restart, and when the monitor comes back. It takes
    // no place before the end of the minimize.
    void minimizedWindowWaitsForAnAbsentMonitor_data()
    {
        QTest::addColumn<int>("mode");
        QTest::addColumn<bool>("restarts");
        for (const bool restarts : {false, true}) {
            QTest::addRow("autotile, %s", restarts ? "restarts" : "runs on") << int(Session::Autotile) << restarts;
            QTest::addRow("scrolling, %s", restarts ? "restarts" : "runs on") << int(Session::Scrolling) << restarts;
        }
    }

    void minimizedWindowWaitsForAnAbsentMonitor()
    {
        QFETCH(int, mode);
        QFETCH(bool, restarts);
        Session session;
        session.mode = static_cast<Session::Mode>(mode);
        QVERIFY(session.start(false));
        session.tracker()->setMinimizeFloatPolicy(true, 0, 0);
        const QString instance = QStringLiteral("one");
        const QString window = session.announce(instance, kScreenA);
        session.describe(instance, kScreenA, {1}, /*isMinimized=*/true);
        QCoreApplication::processEvents();
        const auto isFloating = [&session, &window] {
            const auto* const state = session.tilingEngine()->stateForContext(kScreenA, 1, QString());
            return state && state->containsWindow(window) ? std::optional(state->isFloating(window)) : std::nullopt;
        };
        QCOMPARE(isFloating(), std::optional(true));
        session.world->screenSource->removeScreen(kScreenA);
        QCoreApplication::processEvents();
        session.settle(window, false, /*isShown=*/false);
        if (restarts) {
            QVERIFY(session.start(true));
            session.tracker()->setMinimizeFloatPolicy(true, 0, 0);
            session.describeAll({instance}, kScreenB, /*isMinimized=*/true);
            session.announce(instance, kScreenB, {1}, /*isMinimized=*/true);
        }
        session.returnScreenA();
        QCOMPARE(session.settle(window, true, /*isShown=*/false),
                 static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
        QCOMPARE(isFloating(), std::optional(true));
        session.describe(instance, kScreenA);
        QCoreApplication::processEvents();
        QCOMPARE(isFloating(), std::optional(false));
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

    // The user floated the window on desktop 2 while the monitor tiled. The end of its zone on desktop 1 leaves that
    // float in the record, and the float does not count for the zone. The monitor also snaps while its mode is
    // scrolling and scrolling is switched off.
    void floatOfAnotherModeStaysInTheRecord_data()
    {
        QTest::addColumn<bool>("goesInTheSession");
        QTest::addColumn<bool>("isScrollingOff");
        QTest::newRow("goes away in the session") << true << false;
        QTest::newRow("goes away while the program does not run") << false << false;
        QTest::newRow("scrolling is switched off") << false << true;
    }

    void floatOfAnotherModeStaysInTheRecord()
    {
        QFETCH(bool, goesInTheSession);
        QFETCH(bool, isScrollingOff);
        Session session;
        QVERIFY(session.start(false));
        const QString instance = QStringLiteral("one");
        const QString window = session.announce(instance, kScreenA, {1, 2});
        session.world->runtime->snapService()->windowSnapped(window, session.zone(0, 1), kScreenA);
        QCoreApplication::processEvents();
        const QString tiling = isScrollingOff ? session.world->runtime->scrollEngine()->engineId()
                                              : session.world->runtime->autotileEngine()->engineId();
        const auto recordOf = [&session, &window] {
            return session.tracker()->service()->placementStore().peekExact(window).value_or(
                PhosphorEngine::WindowPlacement{});
        };
        auto record = recordOf();
        PhosphorEngine::EngineSlot memory;
        memory.state = PhosphorEngine::WindowPlacement::stateFloating();
        memory.userFloat = true;
        memory.placeByContext[{2, QString()}] = PhosphorEngine::DesktopPlace{true, {}, false};
        record.engines.insert(tiling, memory);
        session.tracker()->service()->recordPlacement(record);
        if (goesInTheSession) {
            session.removeScreenA({window});
        } else {
            QVERIFY(session.start(true));
            if (isScrollingOff) {
                session.world->runtime->settings()->setScrollingEnabled(false);
                session.world->assignScrolling(kScreenA);
            }
            session.describe(instance, kScreenB, {1, 2});
            session.tracker()->pruneStaleWindows({window});
        }
        QCOMPARE(recordOf().screenId, kScreenA);
        QCOMPARE(session.waiting(window).size(), 1);
        QVERIFY(!session.waiting(window).constFirst().isFloatOfUser);
        session.describe(instance, kScreenB, {2});
        QCoreApplication::processEvents();
        QVERIFY(!recordOf()
                     .slotFor(PhosphorEngine::WindowPlacement::snapEngineId())
                     .placeByContext.contains({1, QString()}));
        QVERIFY(recordOf().slotFor(tiling).placeByContext.contains({2, QString()}));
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
        const std::array<std::pair<const char*, Session::Mode>, 3> modes{
            {{"snapping", Session::Snapping}, {"autotile", Session::Autotile}, {"scrolling", Session::Scrolling}}};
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
        if (mode == Session::Snapping) {
            QCOMPARE(session.tracker()->service()->zonesForWindow(window), QStringList{session.zone(0, 0)});
        } else {
            QVERIFY(isIn(session.tilingEngine(), kScreenA, window, /*isFloating=*/false));
        }
    }

    // Only the first arrival after a restart is no touch of the user. A place without content parks nothing.
    void arrivalCountsOnce()
    {
        Session session;
        QVERIFY(session.start(false));
        const QString window = session.announce(QStringLiteral("one"), kScreenA);
        session.world->runtime->snapService()->windowSnapped(window, session.zone(0, 1), kScreenA);
        QCoreApplication::processEvents();
        session.removeScreenA({window});
        QVERIFY(session.start(true));
        session.announce(QStringLiteral("one"), kScreenB);
        QCOMPARE(session.waiting(window).size(), 1);
        QVERIFY(!session.tracker()->beginWaitingArrival(window, kScreenB));

        const QString other = QStringLiteral("org.example.app|other");
        const PhosphorEngine::WaitingPlace empty{.screenId = kScreenA,
                                                 .context = {1, QString()},
                                                 .place = {},
                                                 .order = -1};
        auto* const snapping = session.tracker()->snapEngine();
        snapping->restoreParked(other, kScreenA, {empty});
        QVERIFY(!snapping->hasParked(other, QString()));
        auto* const tiles = session.world->runtime->autotileEngine();
        tiles->restoreParked(other, kScreenA, {empty});
        QCOMPARE(tiles->parkedPlaces(other, kScreenA), QList{empty});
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

    // The first monitor goes away, and then the second one with the window on it. Each has its own place for the
    // window, also after a restart, and the window gets the place of the monitor that it comes back to.
    void placesWaitForTwoAbsentMonitors()
    {
        const QString third = QStringLiteral("Acme:DisplayC:3003");
        const PhysicalScreen screenC{.name = QStringLiteral("DP-3"),
                                     .identifier = third,
                                     .geometry = QRect(4480, 0, 1920, 1080),
                                     .qscreen = nullptr};
        for (const bool returnsToFirst : {true, false}) {
            Session session;
            session.mode = Session::Autotile;
            QVERIFY(session.start(false));
            const QString window = session.announce(QStringLiteral("one"), kScreenA);
            session.removeScreenA({window});
            QCOMPARE(session.waiting(window).size(), 1);
            session.world->screenSource->addScreen(screenC);
            QCoreApplication::processEvents();
            const auto move = [&session, &window](const QString& to, const QString& uuid, const QString& from,
                                                  bool isFromThere) {
                PhosphorProtocol::OutputSettleRow row;
                row.windowId = window;
                row.screenId = to;
                row.outputUuid = uuid;
                row.sourceScreenId = from;
                row.sourceConnected = isFromThere;
                const auto verdicts = session.tracker()->reportOutputSettle({row});
                QCoreApplication::processEvents();
                return verdicts.isEmpty() ? QString() : QString::number(int(verdicts.constFirst().verdict));
            };
            session.world->screenSource->removeScreen(kScreenB);
            QCoreApplication::processEvents();
            move(third, QStringLiteral("uuid-c"), kScreenB, false);
            QCOMPARE(session.waiting(window).size(), 2);

            session.world.reset();
            session.world = std::make_unique<World>(1, 2);
            World& world = *session.world;
            world.screenSource->removeScreen(kScreenA);
            world.screenSource->addScreen(screenC);
            QVERIFY(world.start());
            for (const QString& screenId : {QString(kScreenA), QString(kScreenB), third}) {
                world.assignAutotile(screenId);
            }
            session.announce(QStringLiteral("one"), third);
            QCOMPARE(session.waiting(window).size(), 2);
            const QString back = returnsToFirst ? kScreenA : kScreenB;
            PhysicalScreen screen = World::screenA();
            screen.identifier = back;
            world.screenSource->addScreen(screen);
            session.tracker()->seedScreenDesktop(back, 1);
            QCoreApplication::processEvents();
            QCOMPARE(move(back, returnsToFirst ? QStringLiteral("uuid-a") : QStringLiteral("uuid-b"), third, true),
                     QString::number(int(PhosphorProtocol::OutputSettleVerdict::Readopt)));
            const auto* const state = session.tilingEngine()->stateForContext(back, 1, QString());
            QVERIFY(state && state->containsWindow(window));
            // On the second monitor, the window was an evacuee, and an evacuee floats.
            QCOMPARE(state->isFloating(window), !returnsToFirst);
            const auto left = session.waiting(window);
            QCOMPARE(left.size(), 1);
            QCOMPARE(left.constFirst().physicalId, returnsToFirst ? kScreenB : kScreenA);
        }
    }

    // The first monitor comes back before the second one, and the user resizes the tile there. When the first one goes
    // away again, the newer place waits and the older one on the second monitor ends.
    // With the late source, the report names the monitor that the window is on as the one that it left.
    void aTouchEndsOnlyTheOlderPlace_data()
    {
        QTest::addColumn<bool>("isLateSource");
        QTest::addColumn<bool>("isReturnReported");
        QTest::newRow("the source is right") << false << true;
        QTest::newRow("late source") << true << true;
        // Snapping keeps the entry of a monitor until a report tells of the return.
        QTest::newRow("snapping, no report of the return") << false << false;
    }
    void aTouchEndsOnlyTheOlderPlace()
    {
        QFETCH(const bool, isLateSource);
        QFETCH(const bool, isReturnReported);
        const QString third = QStringLiteral("Acme:DisplayC:3003");
        Session session;
        session.mode = isReturnReported ? Session::Autotile : Session::Snapping;
        QVERIFY(session.start(false));
        const QString window = session.announce(QStringLiteral("one"), kScreenA);
        const auto snapOnA = [&](int zone) {
            session.world->runtime->snapService()->windowSnapped(window, session.zone(0, zone), kScreenA);
            QCoreApplication::processEvents();
        };
        if (session.mode == Session::Snapping) {
            snapOnA(1);
            // Only a tiling mode keeps a place for the window that comes to the second monitor.
            const auto autotile = static_cast<int>(PhosphorZones::AssignmentEntry::Mode::Autotile);
            QVERIFY(session.world->runtime->layoutService()
                        ->chooseMode(kScreenB, 1, QString(), autotile, QStringLiteral("bsp"))
                        .has_value());
            QCoreApplication::processEvents();
        }
        const auto move = [&](const QString& from, const QString& to, bool isFromThere, int count) {
            PhosphorProtocol::OutputSettleRow row;
            row.windowId = window;
            row.screenId = to;
            row.outputUuid = to;
            row.sourceScreenId = isLateSource ? to : from;
            row.sourceConnected = isLateSource || isFromThere;
            row.placeableNow = true;
            row.moveResizeCount = count;
            row.hasS0 = !isFromThere;
            row.s0ScreenId = from;
            row.s0Uuid = from;
            row.s0MoveResizeCount = count;
            const auto verdicts = session.tracker()->reportOutputSettle({row});
            QCoreApplication::processEvents();
            return verdicts.isEmpty() ? 0 : static_cast<quint32>(verdicts.constFirst().verdict);
        };
        const auto remove = [&](const QString& screenId) {
            session.world->screenSource->removeScreen(screenId);
            QCoreApplication::processEvents();
        };
        remove(kScreenA);
        move(kScreenA, kScreenB, false, 0);
        session.world->screenSource->addScreen(PhysicalScreen{.name = QStringLiteral("DP-3"),
                                                              .identifier = third,
                                                              .geometry = QRect(4480, 0, 1920, 1080),
                                                              .qscreen = nullptr});
        QCoreApplication::processEvents();
        remove(kScreenB);
        move(kScreenB, third, false, 0);
        QCOMPARE(session.waiting(window).size(), 2);
        session.returnScreenA();
        if (isReturnReported) {
            QCOMPARE(move(third, kScreenA, true, 0),
                     static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
            QCOMPARE(session.waiting(window).size(), 1);
        } else {
            session.announce(QStringLiteral("one"), kScreenA);
            snapOnA(0);
        }

        remove(kScreenA);
        QCOMPARE(move(kScreenA, third, false, 1),
                 static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::EvacueeFloat));
        const auto left = session.waiting(window);
        QCOMPARE(left.size(), 1);
        QCOMPARE(left.constFirst().physicalId, kScreenA);
        session.returnScreenA();
        QCOMPARE(move(third, kScreenA, true, 1), static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
        if (session.mode == Session::Snapping) {
            QCOMPARE(session.tracker()->service()->zonesForWindow(window), QStringList{session.zone(0, 0)});
        } else {
            QVERIFY(isIn(session.tilingEngine(), kScreenA, window, /*isFloating=*/false));
        }
    }
    // The user moves the window after its monitor went away and before the report.
    void aTouchBeforeTheReportIsAMoveOfTheUser()
    {
        Session session;
        session.mode = Session::Autotile;
        QVERIFY(session.start(false));
        const QString window = session.announce(QStringLiteral("one"), kScreenA);
        session.world->screenSource->removeScreen(kScreenA);
        QCoreApplication::processEvents();
        QCOMPARE(session.settle(window, false, true, 1, 0, /*isLateSource=*/true),
                 static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::UserMove));
        QCOMPARE(session.waiting(window).size(), 0);
    }
    // The host reported the first departure without a state. That place is not newer than the other one forever: a
    // later touch by the user ends both.
    void aTouchEndsAPlaceWithoutAState()
    {
        const QString third = QStringLiteral("Acme:DisplayC:3003");
        Session session;
        session.mode = Session::Autotile;
        QVERIFY(session.start(false));
        const QString window = session.announce(QStringLiteral("one"), kScreenA);
        const auto report = [&](const QString& from, const QString& to, bool hasState, int count) {
            PhosphorProtocol::OutputSettleRow row;
            row.windowId = window;
            row.screenId = to;
            row.outputUuid = to;
            row.sourceScreenId = from;
            row.sourceConnected = from == to;
            row.placeableNow = true;
            row.moveResizeCount = count;
            row.hasS0 = hasState;
            row.s0ScreenId = from;
            row.s0Uuid = from;
            session.tracker()->reportOutputSettle({row});
            QCoreApplication::processEvents();
        };
        const auto remove = [&](const QString& screenId) {
            session.world->screenSource->removeScreen(screenId);
            QCoreApplication::processEvents();
        };
        remove(kScreenA);
        report(kScreenA, kScreenB, /*hasState=*/false, 0);
        session.world->screenSource->addScreen(PhysicalScreen{.name = QStringLiteral("DP-3"),
                                                              .identifier = third,
                                                              .geometry = QRect(4480, 0, 1920, 1080),
                                                              .qscreen = nullptr});
        QCoreApplication::processEvents();
        remove(kScreenB);
        report(kScreenB, third, /*hasState=*/true, 0);
        QCOMPARE(session.waiting(window).size(), 2);
        report(third, third, /*hasState=*/false, 1);
        QCOMPARE(session.waiting(window).size(), 0);
    }

    // The window is on both desktops and floats on the monitor that is left. A switch of the desktop there and back is
    // no touch.
    void placeWaitsOverADesktopSwitch()
    {
        Session session;
        QVERIFY(session.start(false));
        const QString window = session.announce(QStringLiteral("one"), kScreenA, {1, 2});
        session.world->runtime->snapService()->windowSnapped(window, session.zone(0, 1), kScreenA);
        QCoreApplication::processEvents();
        session.removeScreenA({window});
        session.describe(QStringLiteral("one"), kScreenB, {1, 2});
        const auto choose = [&](PhosphorZones::AssignmentEntry::Mode mode, const QString& id) {
            const auto chosen =
                session.world->runtime->layoutService()->chooseMode(kScreenB, 1, QString(), static_cast<int>(mode), id);
            QCoreApplication::processEvents();
            return chosen.has_value();
        };
        session.tracker()->service()->recordFreeGeometry(window, kScreenB, QRect(2800, 200, 700, 500), true);
        QVERIFY(choose(PhosphorZones::AssignmentEntry::Scrolling, QString()));
        session.world->openAutotileWindow(window, kScreenB);
        QVERIFY(choose(PhosphorZones::AssignmentEntry::Snapping, session.layouts.at(1)));
        QCOMPARE(session.waiting(window).size(), 1);
        for (const int desktop : {2, 1}) {
            session.tracker()->screenDesktopChanged(kScreenB, desktop);
            QCoreApplication::processEvents();
            session.world->runtime->tilingService()->reconcileDesktopMemberships(kScreenB);
            QCoreApplication::processEvents();
            QCOMPARE(session.waiting(window).size(), 1);
        }
    }

    // A float waits too, and says who made it.
    void floatWaitsForAnAbsentMonitor_data()
    {
        QTest::addColumn<int>("mode");
        QTest::addColumn<bool>("isDrag");
        QTest::newRow("snapping") << int(Session::Snapping) << false;
        QTest::newRow("snapping, drag") << int(Session::Snapping) << true;
        QTest::newRow("autotile") << int(Session::Autotile) << false;
        QTest::newRow("scrolling") << int(Session::Scrolling) << false;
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
        if (mode == Session::Snapping) {
            QCOMPARE(record->slotFor(PhosphorEngine::WindowPlacement::snapEngineId()).isSnapFloatOfUser({1, QString()}),
                     !isDrag);
            session.tracker()->setWindowFloatingForScreen(window, kScreenA, false, QStringLiteral("test"));
            QCoreApplication::processEvents();
            QCOMPARE(session.tracker()->service()->zonesForWindow(window), QStringList{session.zone(0, 1)});
        } else {
            QVERIFY(record->slotFor(session.tilingEngine()->engineId()).isUserFloat());
        }
    }

    // The window is on a desktop that does not show when its monitor goes away. It floats when it arrives on the other
    // monitor, also after a restart, and gets its tile back when the monitor returns.
    void hiddenEvacueeFloatsAtItsArrival_data()
    {
        QTest::addColumn<int>("mode");
        QTest::addColumn<bool>("restarts");
        for (const bool restarts : {false, true}) {
            QTest::addRow("autotile, %s", restarts ? "restarts" : "runs on") << int(Session::Autotile) << restarts;
            QTest::addRow("scrolling, %s", restarts ? "restarts" : "runs on") << int(Session::Scrolling) << restarts;
        }
    }

    void hiddenEvacueeFloatsAtItsArrival()
    {
        QFETCH(int, mode);
        QFETCH(bool, restarts);
        Session session;
        session.mode = static_cast<Session::Mode>(mode);
        QVERIFY(session.start(false));
        const QString window = session.announce(QStringLiteral("one"), kScreenA);
        session.world->runtime->virtualDesktopManager()->updateScreenDesktop(kScreenB, 2);
        session.world->screenSource->removeScreen(kScreenA);
        QCoreApplication::processEvents();
        session.settle(window, false, /*isShown=*/false);
        if (restarts) {
            QVERIFY(session.start(true));
        } else {
            session.world->runtime->virtualDesktopManager()->updateScreenDesktop(kScreenB, 1);
            QCoreApplication::processEvents();
        }
        session.announce(QStringLiteral("one"), kScreenB);
        const auto* state = session.tilingEngine()->stateForContext(kScreenB, 1, QString());
        QVERIFY(state && state->isFloating(window));
        session.returnScreenA();
        QCOMPARE(session.settle(window, true), static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
        state = session.tilingEngine()->stateForContext(kScreenA, 1, QString());
        QVERIFY(state && state->containsWindow(window) && !state->isFloating(window));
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

    // Desktop 1 tiles the window, and its zone on desktop 2 waits for a layout. The monitor goes away while the tile
    // engine holds the window. The zone waits for the monitor too.
    void waitingZoneBesideATile_waitsForAnAbsentMonitor()
    {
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
        const auto assign = [&session](int desktop, const QString& layout) {
            session.world->runtime->layoutManager()->assignLayoutById(kScreenA, desktop, QString(), layout);
            QCoreApplication::processEvents();
        };
        QVERIFY(session.start(false));
        assign(2, session.layouts.at(1));
        session.announce(instance, kScreenA, {1, 2});
        assign(1, QStringLiteral("autotile:bsp"));
        const PhosphorEngine::IPlacementState* const tiles =
            session.world->runtime->autotileEngine()->stateForContext(kScreenA, 1, QString());
        QVERIFY(tiles && tiles->containsWindow(window));

        session.world->screenSource->removeScreen(kScreenA);
        QCoreApplication::processEvents();
        session.settle(window, false);
        const auto waiting = session.waiting(window);
        QCOMPARE(waiting.size(), 1);
        const auto places = waiting.constFirst().places.value(QStringLiteral("snap"));
        const auto second = std::ranges::find(places, 2, [](const PhosphorEngine::WaitingPlace& place) {
            return place.context.desktop;
        });
        QVERIFY(second != places.cend());
        QCOMPARE(second->place.zoneIds, QStringList{session.zone(0, 1)});

        session.returnScreenA();
        assign(2, session.layouts.at(0));
        session.world->runtime->virtualDesktopManager()->updateScreenDesktop(kScreenA, 2);
        QCoreApplication::processEvents();
        QCOMPARE(session.settle(window, true), static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
        QCOMPARE(session.tracker()->service()->zonesForWindow(window), QStringList{session.zone(0, 1)});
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
        QTest::newRow("tiling") << int(Session::Autotile);
        QTest::newRow("scrolling") << int(Session::Scrolling);
    }
    void floatWithoutAnActivity_waitsBesideAPlaceOfAnActivity()
    {
        QFETCH(int, mode);
        Session session;
        session.mode = static_cast<Session::Mode>(mode);
        QVERIFY(session.start(true));
        const QString window = QStringLiteral("org.example.app|one");
        const bool snaps = mode == Session::Snapping;
        const QString engine =
            snaps ? PhosphorEngine::WindowPlacement::snapEngineId() : session.tilingEngine()->engineId();
        PhosphorEngine::WindowPlacement record =
            floatRecord(window, QStringLiteral("org.example.app"), kScreenA, engine);
        record.engines[engine].placeByContext.insert({1, QString()}, {true, {}, false});
        record.engines[engine].placeByContext.insert({1, QStringLiteral("play")},
                                                     {false, snaps ? QStringList{session.zone(0, 0)} : QStringList{}});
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
        QTest::newRow("a zone on each desktop, tiling") << QVariantList{1, 2} << false << true;
        QTest::newRow("a zone on the hidden desktop only, tiling") << QVariantList{2} << false << true;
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
        for (const auto& [name, mode] :
             {std::pair("snapping", Session::Snapping), std::pair("autotile", Session::Autotile),
              std::pair("scrolling", Session::Scrolling)}) {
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

    // The window is a tile on desktop 1 and has a zone on desktop 2. It is minimized or not when snapping takes over on
    // desktop 1. The client gets at most one place for it.
    void tileBesideAZone_getsOnePlaceFromTheModeChange_data()
    {
        QTest::addColumn<bool>("isByKey");
        QTest::addColumn<bool>("isMinimized");
        QTest::addColumn<bool>("hasZoneHere");
        for (const bool isByKey : {false, true}) {
            for (const bool isMinimized : {false, true}) {
                for (const bool hasZoneHere : {false, true}) {
                    QTest::addRow("%s, %s, %s", isByKey ? "the key" : "a choice", isMinimized ? "minimized" : "shown",
                                  hasZoneHere ? "a zone on both desktops" : "a zone on the other desktop")
                        << isByKey << isMinimized << hasZoneHere;
                }
            }
        }
    }
    void tileBesideAZone_getsOnePlaceFromTheModeChange()
    {
        using Mode = PhosphorZones::AssignmentEntry::Mode;
        QFETCH(const bool, isByKey);
        QFETCH(const bool, isMinimized);
        QFETCH(const bool, hasZoneHere);
        World world(1, 2);
        QVERIFY(world.start());
        const auto* const layout = world.assignTwoZoneSnapping(kScreenA);
        const QStringList zones{layout->zones().at(0)->id().toString(), layout->zones().at(1)->id().toString()};
        auto* const tracker = world.runtime->windowTracker();
        const QString id = QStringLiteral("now");
        const QString app = QStringLiteral("org.example.app");
        const QString window = world.pushWindow(id, app, kOlderFree);
        world.showOnDesktops(id, app, {1, 2});
        tracker->service()->recordFreeGeometry(window, kScreenA, kOlderFree, true);
        world.openSnapWindow(window, kScreenA);
        for (const int desktop : {2, 1}) {
            world.runtime->virtualDesktopManager()->updateScreenDesktop(kScreenA, desktop);
            QCoreApplication::processEvents();
            if (desktop == 2 || hasZoneHere) {
                world.runtime->snapService()->windowSnapped(window, zones.at(desktop - 1), kScreenA);
                QCoreApplication::processEvents();
            }
        }
        const auto choose = [&](Mode mode, const QString& chosenId) {
            const auto chosen =
                world.runtime->layoutService()->chooseMode(kScreenA, 1, QString(), static_cast<int>(mode), chosenId);
            QCoreApplication::processEvents();
            return chosen.has_value();
        };
        QVERIFY(choose(Mode::Autotile, QStringLiteral("bsp")));
        world.openAutotileWindow(window, kScreenA);
        QVERIFY(isIn(world.autotile(), kScreenA, window, /*isFloating=*/false));
        if (isMinimized) {
            world.showOnDesktops(id, app, {1, 2}, /*isMinimized=*/true);
            tracker->setWindowFloatingForScreen(window, kScreenA, true);
            QCoreApplication::processEvents();
        }
        QSignalSpy moves(world.snap(), &PhosphorSnapEngine::SnapEngine::resnapToNewLayoutRequested);
        if (isByKey) {
            QVERIFY(world.runtime->controlService()->toggleAutotileForScreen(kScreenA).has_value());
            QCoreApplication::processEvents();
        } else {
            QVERIFY(choose(Mode::Snapping, layout->id().toString()));
        }
        const QList<QRect> targets = targetsOf(moves, window);
        QVERIFY2(targets.size() <= 1, qPrintable(QString::number(targets.size())));
        // The zone of the other desktop is no place on this one.
        if (!hasZoneHere) {
            QVERIFY(!targets.contains(tracker->service()->zoneGeometry(zones.at(1), kScreenA)));
        }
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

    // The window has a zone on desktop 1 and a tile on desktop 2 of the monitor that came back. The user gives it a new
    // zone on desktop 1. The tile is there when desktop 2 shows.
    void newZoneOnTheReturnedMonitor_givesTheTileOfTheOtherDesktopBack_data()
    {
        QTest::addColumn<bool>("scrolls");
        QTest::addColumn<bool>("isFloat");
        QTest::addColumn<QString>("then");
        for (const bool scrolls : {false, true}) {
            for (const bool isFloat : {false, true}) {
                for (const char* const then : {"desktop 2 shows", "a second absence", "a restart",
                                               "a second absence after an untouched return"}) {
                    QTest::addRow("%s, %s, %s", scrolls ? "scrolls" : "tiles", isFloat ? "a float" : "a tile", then)
                        << scrolls << isFloat << QString::fromLatin1(then);
                }
            }
        }
    }
    void newZoneOnTheReturnedMonitor_givesTheTileOfTheOtherDesktopBack()
    {
        QFETCH(const bool, scrolls);
        QFETCH(const bool, isFloat);
        QFETCH(const QString, then);
        Session session;
        QVERIFY(session.start(false));
        PhosphorZones::AssignmentEntry entry;
        entry.mode = scrolls ? PhosphorZones::AssignmentEntry::Scrolling : PhosphorZones::AssignmentEntry::Autotile;
        entry.tilingAlgorithm = QStringLiteral("bsp");
        const auto useMode = [&] {
            session.world->runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 2, QString(), entry);
            QCoreApplication::processEvents();
        };
        useMode();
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
        const auto isOnDesktop2 = [&] {
            const PhosphorEngine::PlacementEngineBase* const engine = scrolls
                ? static_cast<const PhosphorEngine::PlacementEngineBase*>(session.world->runtime->scrollEngine())
                : session.world->runtime->autotileEngine();
            const PhosphorEngine::IPlacementState* const state = engine->stateForContext(kScreenA, 2, QString());
            return state && state->containsWindow(window) && state->isFloating(window) == isFloat;
        };
        show(2);
        session.world->runtime->tilingService()->windowOpened(window, kScreenA, 0, 0);
        QCoreApplication::processEvents();
        session.tracker()->setWindowFloating(window, isFloat);
        QCoreApplication::processEvents();
        QVERIFY(isOnDesktop2());
        show(1);
        snapTo(0);
        session.removeScreenA({window});
        QVERIFY(!isOnDesktop2());
        session.returnScreenA();
        const bool isUntouched = then == QStringLiteral("a second absence after an untouched return");
        if (isUntouched) {
            session.settle(window, true);
            session.removeScreenA({window});
            session.returnScreenA();
            session.settle(window, true);
        } else {
            session.describe(instance, kScreenA, {1, 2});
            snapTo(1);
        }
        if (then == QStringLiteral("a second absence")) {
            session.world->screenSource->removeScreen(kScreenA);
            QCoreApplication::processEvents();
            session.settle(window, false, true, 1, 1);
            session.returnScreenA();
            session.settle(window, true, true, 1, 1);
        } else if (then == QStringLiteral("a restart")) {
            QVERIFY(session.start(false));
            useMode();
            session.announce(instance, kScreenA, {1, 2});
        }
        QCOMPARE(session.tracker()->service()->zonesForWindow(window),
                 QStringList{session.zone(0, isUntouched ? 0 : 1)});
        show(2);
        // The compositor announces the window to the mode that shows now.
        session.world->runtime->tilingService()->windowOpened(window, kScreenA, 0, 0);
        QCoreApplication::processEvents();
        QVERIFY(isOnDesktop2());
        show(1);
        QCOMPARE(session.tracker()->service()->zonesForWindow(window),
                 QStringList{session.zone(0, isUntouched ? 0 : 1)});
    }

    // Two windows are on the monitor that goes away. When it is back, only the second one goes back to it. The monitor
    // goes away again, and the place of the first window waits on.
    void secondAbsence_keepsThePlaceOfAWindowThatStayedAway_data()
    {
        QTest::addColumn<int>("mode");
        QTest::addColumn<bool>("isFloat");
        QTest::addColumn<bool>("isOtherBack");
        for (const auto& [name, mode] :
             {std::pair("snapping", Session::Snapping), std::pair("autotile", Session::Autotile),
              std::pair("scrolling", Session::Scrolling)}) {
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
            if (mode != Session::Snapping) {
                QVERIFY(isIn(session.tilingEngine(), kScreenA, window, floats));
            } else if (floats) {
                QVERIFY(session.tracker()->isWindowFloating(window));
            } else {
                QCOMPARE(session.tracker()->service()->zonesForWindow(window),
                         QStringList{session.zone(0, windows.indexOf(window))});
            }
        }
    }

    // The middle one of three windows stays on the other monitor. The monitor goes away a second time and comes back
    // with all three. Each window has its old position.
    void secondAbsence_keepsTheOrderOfTheWindows_data()
    {
        QTest::addColumn<int>("mode");
        QTest::newRow("autotile") << int(Session::Autotile);
        QTest::newRow("scrolling") << int(Session::Scrolling);
    }
    void secondAbsence_keepsTheOrderOfTheWindows()
    {
        QFETCH(const int, mode);
        Session session;
        session.mode = static_cast<Session::Mode>(mode);
        QVERIFY(session.start(false));
        QStringList windows;
        for (const QString& instance : {QStringLiteral("one"), QStringLiteral("two"), QStringLiteral("three")}) {
            windows.append(session.announce(instance, kScreenA));
        }
        const auto order = [&] {
            const auto* const state = session.tilingEngine()->stateForContext(kScreenA, 1, QString());
            return state ? state->managedWindows() : QStringList();
        };
        const QStringList before = order();
        QCOMPARE(before.size(), 3);
        const QString middle = before.at(1);
        const QStringList others{before.at(0), before.at(2)};
        session.removeScreenA(before);
        session.returnScreenA();
        for (const QString& window : others) {
            session.settle(window, true);
        }
        QCOMPARE(order(), others);
        session.removeScreenA(others);
        session.returnScreenA();
        for (const QString& window : {others.at(1), others.at(0), middle}) {
            session.settle(window, true);
        }
        QCOMPARE(order(), before);
    }

    // The user floats a window on desktop 2, which tiles or scrolls and does not show. The monitor goes off, one time
    // or more. The list of the open windows says that the window floats.
    void absences_keepTheFloatInTheListOfWindows_data()
    {
        QTest::addColumn<bool>("scrolls");
        QTest::addColumn<int>("absences");
        QTest::addColumn<bool>("isFloat");
        for (const bool scrolls : {false, true}) {
            for (const int absences : {1, 2, 3}) {
                for (const bool isFloat : {false, true}) {
                    QTest::addRow("%s, absences: %d, %s", scrolls ? "scrolling" : "autotile", absences,
                                  isFloat ? "a float" : "a tile")
                        << scrolls << absences << isFloat;
                }
            }
        }
    }
    void absences_keepTheFloatInTheListOfWindows()
    {
        QFETCH(const bool, scrolls);
        QFETCH(const int, absences);
        QFETCH(const bool, isFloat);
        Session session;
        QVERIFY(session.start(false));
        PhosphorZones::AssignmentEntry entry;
        entry.mode = scrolls ? PhosphorZones::AssignmentEntry::Scrolling : PhosphorZones::AssignmentEntry::Autotile;
        entry.tilingAlgorithm = QStringLiteral("bsp");
        session.world->runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 2, QString(), entry);
        QCoreApplication::processEvents();
        const auto show = [&session](int desktop) {
            session.world->runtime->virtualDesktopManager()->updateScreenDesktop(kScreenA, desktop);
            QCoreApplication::processEvents();
        };
        show(2);
        const QString window = session.describe(QStringLiteral("one"), kScreenA, {2});
        session.world->runtime->tilingService()->windowOpened(window, kScreenA, 0, 0);
        QCoreApplication::processEvents();
        if (isFloat) {
            session.tracker()->setWindowFloating(window, true);
            QCoreApplication::processEvents();
        }
        show(1);
        for (int i = 1; i <= absences; ++i) {
            if (i > 1) {
                session.returnScreenA();
                session.settle(window, true, false);
            }
            session.world->screenSource->removeScreen(kScreenA);
            QCoreApplication::processEvents();
            if (i < absences) {
                session.settle(window, false, false);
            }
        }
        session.tracker()->setWaitingScreenResolver([](const QString&) {
            return QString(kScreenA);
        });
        const auto windows = session.tracker()->openWindows(QString(), 0);
        QCOMPARE(windows.size(), 1);
        QVERIFY(windows.constFirst().isWaiting);
        QCOMPARE(windows.constFirst().state.isFloating, isFloat);
    }

    // Desktop 1 snaps and shows. Desktop 2 has three tiles or columns, and the second window can float. The monitor
    // goes away and comes back, one time or more, and nobody looks at desktop 2 in between. The windows have their old
    // places there, without the third one when it closed before or during the last absence.
    void absences_keepThePlacesOnAHiddenDesktop_data()
    {
        QTest::addColumn<bool>("scrolls");
        QTest::addColumn<int>("absences");
        QTest::addColumn<int>("otherMode");
        QTest::addColumn<bool>("isFloat");
        QTest::addColumn<QString>("closes");
        for (const bool scrolls : {false, true}) {
            const char* const name = scrolls ? "scrolls" : "tiles";
            for (const int absences : {1, 2, 3}) {
                const auto row = [&](const char* what, Session::Mode other, bool isFloat,
                                     const QString& closes = QString()) {
                    QTest::addRow("%s, %d absences, %s", name, absences, what)
                        << scrolls << absences << int(other) << isFloat << closes;
                };
                row("the other monitor snaps", Session::Snapping, false);
                row("the other monitor tiles", Session::Autotile, false);
                row("the other monitor scrolls", Session::Scrolling, false);
                row("a float", Session::Snapping, true);
                row("one closes on the other monitor", Session::Snapping, false, QStringLiteral("away"));
                row("one closes before the last absence", Session::Snapping, false, QStringLiteral("back"));
            }
        }
    }
    void absences_keepThePlacesOnAHiddenDesktop()
    {
        QFETCH(const bool, scrolls);
        QFETCH(const int, absences);
        QFETCH(const int, otherMode);
        QFETCH(const bool, isFloat);
        QFETCH(const QString, closes);
        Session session;
        QVERIFY(session.start(false));
        if (otherMode != Session::Snapping) {
            session.world->assignTiling(kScreenB, otherMode == Session::Scrolling);
        }
        PhosphorZones::AssignmentEntry entry;
        entry.mode = scrolls ? PhosphorZones::AssignmentEntry::Scrolling : PhosphorZones::AssignmentEntry::Autotile;
        entry.tilingAlgorithm = QStringLiteral("bsp");
        session.world->runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 2, QString(), entry);
        QCoreApplication::processEvents();
        const PhosphorEngine::PlacementEngineBase* const engine = scrolls
            ? static_cast<const PhosphorEngine::PlacementEngineBase*>(session.world->runtime->scrollEngine())
            : session.world->runtime->autotileEngine();
        const auto show = [&session](int desktop) {
            session.world->runtime->virtualDesktopManager()->updateScreenDesktop(kScreenA, desktop);
            QCoreApplication::processEvents();
        };
        const auto open = [&session](const QString& window) {
            session.world->runtime->tilingService()->windowOpened(window, kScreenA, 0, 0);
            QCoreApplication::processEvents();
        };
        // The tiles in their order, and then the floats.
        const auto places = [&] {
            QStringList tiles;
            QStringList floats;
            const auto* const state = engine->stateForContext(kScreenA, 2, QString());
            const QStringList windows = state ? state->managedWindows() : QStringList();
            for (const QString& window : windows) {
                (state->isFloating(window) ? floats : tiles).append(window);
            }
            return std::pair(tiles, floats);
        };
        show(2);
        QStringList windows;
        for (const QString& instance : {QStringLiteral("one"), QStringLiteral("two"), QStringLiteral("three")}) {
            windows.append(session.describe(instance, kScreenA, {2}));
            open(windows.constLast());
        }
        if (isFloat) {
            session.tracker()->setWindowFloating(windows.at(1), true);
            QCoreApplication::processEvents();
        }
        auto before = places();
        QCOMPARE(before.first.size(), isFloat ? 2 : 3);
        QCOMPARE(before.second.size(), isFloat ? 1 : 0);
        const QString third = windows.at(2);
        const auto closeThird = [&](const QString& screenId) {
            windows.removeAll(third);
            before.first.removeAll(third);
            session.world->runtime->tilingService()->windowClosed(third);
            session.tracker()->windowClosed(third, screenId);
            QCoreApplication::processEvents();
        };
        show(1);
        for (int i = 1; i <= absences; ++i) {
            if (closes == QStringLiteral("back") && i == absences) {
                closeThird(kScreenA);
            }
            session.world->screenSource->removeScreen(kScreenA);
            QCoreApplication::processEvents();
            for (const QString& window : std::as_const(windows)) {
                session.settle(window, false, false);
            }
            if (closes == QStringLiteral("away") && i == absences) {
                closeThird(kScreenB);
            }
            session.returnScreenA();
            for (const QString& window : std::as_const(windows)) {
                // The compositor tells a move that no verdict answers.
                using Verdict = PhosphorProtocol::OutputSettleVerdict;
                const quint32 verdict = session.settle(window, true, false);
                if (verdict != Verdict::Readopt && verdict != Verdict::EvacueeFloat && verdict != Verdict::Reassert) {
                    session.tracker()->windowScreenChanged(window, kScreenA);
                    QCoreApplication::processEvents();
                }
            }
        }
        show(2);
        for (const QString& window : windows | std::views::reverse) {
            open(window);
        }
        QCOMPARE(places(), before);
        QVERIFY(closes.isEmpty() || !engine->hasParked(third, QString()));
    }

    // The window has a zone on the left part of a split monitor, on desktop 1, and one on desktop 2 on one of the
    // parts. The monitor comes back, and the user gives the window a zone on the left part. The window stays in it.
    void newZoneOnAPartOfTheReturnedMonitor_keepsTheWindow_data()
    {
        QTest::addColumn<int>("partOfDesktop2");
        QTest::addColumn<bool>("tiles");
        QTest::newRow("the same part") << 0 << false;
        QTest::newRow("the other part") << 1 << false;
        QTest::newRow("the same part, desktop 2 tiles") << 0 << true;
    }
    void newZoneOnAPartOfTheReturnedMonitor_keepsTheWindow()
    {
        QFETCH(const int, partOfDesktop2);
        QFETCH(const bool, tiles);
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
        if (tiles) {
            PhosphorZones::AssignmentEntry entry;
            entry.mode = PhosphorZones::AssignmentEntry::Autotile;
            entry.tilingAlgorithm = QStringLiteral("bsp");
            session.world->runtime->layoutManager()->setAssignmentEntryDirect(parts.at(0), 2, QString(), entry);
        }
        QCoreApplication::processEvents();
        const auto openTile = [&](const QString& window) {
            session.world->runtime->tilingService()->windowOpened(window, parts.at(0), 0, 0);
            QCoreApplication::processEvents();
        };
        const auto isTileOnDesktop2 = [&](const QString& window) {
            const auto* const state =
                session.world->runtime->autotileEngine()->stateForContext(parts.at(0), 2, QString());
            return state && state->containsWindow(window) && !state->isFloating(window);
        };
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
        if (tiles) {
            openTile(window);
            QVERIFY(isTileOnDesktop2(window));
        } else {
            snapTo(0, partOfDesktop2);
            QCOMPARE(zones(), QStringList{session.zone(0, 0)});
        }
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
        if (tiles) {
            openTile(window);
            QVERIFY(isTileOnDesktop2(window));
        } else if (partOfDesktop2 == 0) {
            QCOMPARE(zones(), QStringList{session.zone(0, 0)});
        }
        show(1);
        QCOMPARE(zones(), QStringList{session.zone(0, 1)});
        QCOMPARE(session.world->snap()->screenForTrackedWindow(window), parts.at(0));
    }

    // The output of a minimized tile goes away and comes back with another id, as a dock with a new connector does it.
    void minimizedTile_getsItsPlaceBackOnTheReturnedOutput_data()
    {
        QTest::addColumn<bool>("isScrolling");
        QTest::addColumn<QString>("returnedId");
        for (const bool scrolls : {false, true}) {
            QTest::addRow("%s, the same id", scrolls ? "scrolls" : "tiles") << scrolls << kScreenA;
            QTest::addRow("%s, a new id", scrolls ? "scrolls" : "tiles")
                << scrolls << QString(kScreenA + QStringLiteral("/DP-3"));
        }
    }

    void minimizedTile_getsItsPlaceBackOnTheReturnedOutput()
    {
        QFETCH(bool, isScrolling);
        QFETCH(QString, returnedId);
        World world(2, 2);
        QVERIFY(world.start());
        for (const QString& screenId : {QString(kScreenA), returnedId, QString(kScreenB)}) {
            world.assignTiling(screenId, isScrolling);
        }
        auto* const tracker = world.runtime->windowTracker();
        tracker->setMinimizeFloatPolicy(true, 0, 0);
        const PhosphorEngine::PlacementEngineBase* const engine = isScrolling
            ? static_cast<const PhosphorEngine::PlacementEngineBase*>(world.runtime->scrollEngine())
            : world.runtime->autotileEngine();
        const QString app = QStringLiteral("org.example.app");
        const QString instance = QStringLiteral("now");
        const QString window = world.pushWindow(instance, app, QRect(100, 100, 800, 600));
        world.showWindow(instance, app);
        world.openAutotileWindow(window, kScreenA);
        world.showWindow(instance, app, /*isMinimized=*/true);
        QCoreApplication::processEvents();
        QVERIFY(engine->stateForContext(kScreenA, 1, QString())->isFloating(window));

        const PhysicalScreen first = world.screenSource->primaryScreen();
        QCOMPARE(first.identifier, kScreenA);
        world.screenSource->removeScreen(kScreenA);
        QCoreApplication::processEvents();
        PhosphorProtocol::OutputSettleRow row;
        row.windowId = window;
        row.outputUuid = QStringLiteral("uuid-b");
        row.screenId = kScreenB;
        row.sourceScreenId = kScreenA;
        row.sourceConnected = false;
        row.placeableNow = false;
        row.hasS0 = true;
        row.s0Uuid = QStringLiteral("uuid-a");
        row.s0ScreenId = kScreenA;
        QCOMPARE(tracker->reportOutputSettle({row}).constFirst().verdict,
                 PhosphorProtocol::OutputSettleVerdict::EvacueeFloat);

        PhysicalScreen returned = first;
        returned.identifier = returnedId;
        world.screenSource->addScreen(returned);
        tracker->seedScreenDesktop(returnedId, 1);
        QCoreApplication::processEvents();
        row.outputUuid = QStringLiteral("uuid-a");
        row.screenId = returnedId;
        row.sourceScreenId = kScreenB;
        row.sourceConnected = true;
        QCOMPARE(tracker->reportOutputSettle({row}).constFirst().verdict,
                 PhosphorProtocol::OutputSettleVerdict::Readopt);
        QCoreApplication::processEvents();

        world.showWindow(instance, app);
        QCoreApplication::processEvents();
        const PhosphorEngine::IPlacementState* const state = engine->stateForContext(returnedId, 1, QString());
        QVERIFY(state);
        QVERIFY(state->containsWindow(window));
        QVERIFY(!state->isFloating(window));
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

    // The window floats on its first desktop. Its float there is the answer also when a desktop is in view that does
    // not show the window.
    void floatOnAHiddenDesktop_leavesItsOldZone_data()
    {
        QTest::addColumn<QVariantList>("desktops");
        QTest::addColumn<int>("shown");
        QTest::newRow("on one desktop") << QVariantList{1} << 2;
        QTest::newRow("on two desktops, a third is in view") << QVariantList{1, 2} << 3;
    }
    void floatOnAHiddenDesktop_leavesItsOldZone()
    {
        QFETCH(QVariantList, desktops);
        QFETCH(int, shown);
        World world(1, 3);
        QVERIFY(world.start());
        const auto* const layout = world.assignTwoZoneSnapping(kScreenA);
        auto* const tracker = world.runtime->windowTracker();
        const QString app = QStringLiteral("org.example.app");
        const QString window = world.pushWindow(QStringLiteral("now"), app, QRect(100, 100, 800, 600));
        world.showOnDesktops(QStringLiteral("now"), app, desktops);
        const QUuid zone = layout->zones().first()->id();
        world.snap()->commitSnap(window, zone.toString(), kScreenA);
        QCoreApplication::processEvents();
        const auto isUsed = [&] {
            return tracker->service()->buildOccupiedZoneSet(kScreenA, 1).contains(zone);
        };
        QVERIFY(isUsed());
        world.assignAutotile(kScreenA);
        QCoreApplication::processEvents();
        world.openAutotileWindow(window, kScreenA);
        tracker->setWindowFloating(window, true);
        QCoreApplication::processEvents();
        QVERIFY(tracker->isWindowFloating(window));
        QVERIFY(!isUsed());

        tracker->screenDesktopChanged(kScreenA, shown);
        QCoreApplication::processEvents();
        QVERIFY(tracker->isWindowFloating(window));
        QVERIFY(!isUsed());
    }

    void minimizedColumnPastTheEdge_givesItsPlaceAway_data()
    {
        QTest::addColumn<QString>("screenId");
        QTest::addColumn<QRect>("frame");
        QTest::addColumn<bool>("isHidden");
        QTest::addColumn<bool>("nextScrolls");
        for (const bool isHidden : {false, true}) {
            for (const bool nextScrolls : {true, false}) {
                const char* const desktop = isHidden ? "a desktop out of view" : "the desktop in view";
                const char* const next = nextScrolls ? "scrolls" : "tiles";
                QTest::addRow("on the next output that %s, %s", next, desktop)
                    << QString(kScreenA) << kFrameOnB << isHidden << nextScrolls;
                QTest::addRow("below all outputs, the other one %s, %s", next, desktop)
                    << QString(kScreenB) << kFrameBelow << isHidden << nextScrolls;
            }
        }
    }

    void minimizedColumnPastTheEdge_givesItsPlaceAway()
    {
        QFETCH(QString, screenId);
        QFETCH(QRect, frame);
        QFETCH(bool, isHidden);
        QFETCH(bool, nextScrolls);
        Column column;
        QVERIFY(column.open(screenId, frame, nextScrolls));
        if (isHidden) {
            column.tracker()->screenDesktopChanged(screenId, 2);
            QCoreApplication::processEvents();
        }
        column.setMinimized(true);
        if (isHidden) {
            QVERIFY(isIn(column.engine(), screenId, column.window, false));
            column.tracker()->screenDesktopChanged(screenId, 1);
            QCoreApplication::processEvents();
        }
        QVERIFY(isIn(column.engine(), screenId, column.window, true));
        column.setMinimized(false);
        QVERIFY(isIn(column.engine(), screenId, column.window, false));
    }

    // The border of a window can change when it leaves its column. That is no move.
    void minimizedColumnPastTheEdge_keepsItsOutputWithANewBorder()
    {
        Column column;
        QVERIFY(column.open(kScreenA, kFrameOnB, /*nextScrolls=*/false));
        column.setMinimized(true);
        const QRect grown = kFrameOnB.adjusted(-2, -2, 2, 2);
        column.tracker()->restateFrameGeometry(column.window, grown.x(), grown.y(), grown.width(), grown.height());
        column.setMinimized(false);
        QVERIFY(isIn(column.engine(), kScreenA, column.window, false));
    }

    void minimizedColumnPastTheEdge_staysWhenItsOutputBeginsToTile()
    {
        Column column;
        QVERIFY(column.open(kScreenA, kFrameOnB, /*nextScrolls=*/false));
        column.setMinimized(true);
        column.world.assignAutotile(kScreenA);
        QCoreApplication::processEvents();
        QCOMPARE(column.tracker()->liveScreenForWindow(column.window), kScreenA);
        column.setMinimized(false);
        // The new mode has no place for the window. The host announces it on the output that it has there.
        column.world.openAutotileWindow(column.window, kScreenA);
        const auto* const tiling = column.world.runtime->autotileEngine();
        QVERIFY(isIn(tiling, kScreenA, column.window, false));
        QVERIFY(!isIn(tiling, kScreenB, column.window, false));
    }

    void columnPastTheEdge_floatsOnItsOwnOutput_data()
    {
        QTest::addColumn<bool>("isMinimized");
        QTest::newRow("shown") << false;
        QTest::newRow("minimized") << true;
    }

    void columnPastTheEdge_floatsOnItsOwnOutput()
    {
        QFETCH(bool, isMinimized);
        Column column;
        QVERIFY(column.open(kScreenA, kFrameOnB, /*nextScrolls=*/false));
        column.setMinimized(isMinimized);
        column.setFloating(true);
        QCOMPARE(column.tracker()->liveScreenForWindow(column.window), kScreenA);
        QVERIFY(isIn(column.engine(), kScreenA, column.window, true));
        column.setMinimized(false);
        column.setFloating(false);
        QVERIFY(isIn(column.engine(), kScreenA, column.window, false));
    }

    // The output gets a new id while the window is minimized and its output tiles.
    void minimizedColumn_followsTheNewIdOfItsOutput()
    {
        Column column;
        QVERIFY(column.open(kScreenA, QRect(100, 100, 800, 600), /*nextScrolls=*/false));
        column.setMinimized(true);
        column.world.assignAutotile(kScreenA);
        QCoreApplication::processEvents();
        QCOMPARE(column.tracker()->screenOfStripPlace(column.window), kScreenA);
        column.tracker()->renameSuspendedPlaces(kScreenA, kScreenB);
        QCOMPARE(column.tracker()->screenOfStripPlace(column.window), kScreenB);
    }

    // The other output stops tiling. The column has its frame there, but its place is on its own output.
    void columnPastTheEdge_staysWhenTheNextOutputStopsTiling()
    {
        Column column;
        QVERIFY(column.open(kScreenA, kFrameOnB, /*nextScrolls=*/false));
        auto* const tiling = column.world.runtime->tilingService();
        const QString restored = QStringLiteral("restoredWindowIds");
        QCOMPARE(tiling->applyDesktopSwitch({kScreenB}).value(restored).toStringList(), QStringList());
    }

    // The output of the column itself stops to scroll. The strip is gone, and the frame is still on the other output.
    void columnPastTheEdge_getsItsFreePlaceWhenItsOutputSnaps()
    {
        Column column;
        QVERIFY(column.open(kScreenA, kFrameOnB, /*nextScrolls=*/false));
        column.world.assignTwoZoneSnapping(kScreenA);
        QCoreApplication::processEvents();
        auto* const tiling = column.world.runtime->tilingService();
        const QString restored = QStringLiteral("restoredWindowIds");
        QCOMPARE(tiling->applyDesktopSwitch({kScreenB}).value(restored).toStringList(), QStringList());
        QCOMPARE(tiling->applyDesktopSwitch({kScreenA}).value(restored).toStringList(), QStringList{column.window});
    }

    // The user snaps the only column of an output on the next output. The first output then stops to scroll.
    void columnSnappedOnTheNextOutput_staysWhenItsOldOutputSnaps_data()
    {
        QTest::addColumn<bool>("isMinimized");
        QTest::addColumn<bool>("isFloating");
        QTest::addColumn<bool>("isHidden");
        for (const bool isHidden : {false, true}) {
            const char* const change = isHidden ? "shows another desktop" : "snaps";
            QTest::addRow("in its zone, the old output %s", change) << false << false << isHidden;
            QTest::addRow("minimized in its zone, the old output %s", change) << true << false << isHidden;
            QTest::addRow("out of its zone again, the old output %s", change) << false << true << isHidden;
        }
    }
    void columnSnappedOnTheNextOutput_staysWhenItsOldOutputSnaps()
    {
        QFETCH(bool, isMinimized);
        QFETCH(bool, isFloating);
        QFETCH(bool, isHidden);
        Column column;
        QVERIFY(column.open(kScreenA, QRect(100, 100, 800, 600), /*nextScrolls=*/false));
        const auto* const layout = column.world.assignTwoZoneSnapping(kScreenB);
        column.world.snap()->commitSnap(column.window, layout->zones().first()->id().toString(), kScreenB);
        QCoreApplication::processEvents();
        column.setFrame(kFrameOnB);
        QVERIFY(!isIn(column.engine(), kScreenA, column.window, false));
        column.setMinimized(isMinimized);
        if (isFloating) {
            column.world.snap()->uncommitSnap(column.window);
            QCoreApplication::processEvents();
        }
        if (isHidden) {
            column.tracker()->screenDesktopChanged(kScreenA, 2);
        } else {
            column.world.assignTwoZoneSnapping(kScreenA);
        }
        QCoreApplication::processEvents();
        QSignalSpy moved(column.tracker(), &PhosphorEngineRuntime::WindowTracker::applyGeometryRequested);
        const QVariantMap result = column.world.runtime->tilingService()->applyDesktopSwitch({kScreenA});
        for (const QString& list : {QStringLiteral("restoredWindowIds"), QStringLiteral("demotedWindowIds")}) {
            QVERIFY2(result.contains(list), qPrintable(list));
            QCOMPARE(result.value(list).toStringList(), QStringList());
        }
        QCOMPARE(moved.count(), 0);
    }

    // The old output has a tile of the window that waits, and one that a client can ask for again.
    void columnSnappedOnTheNextOutput_leavesNoTileBehind()
    {
        Column column;
        QVERIFY(column.open(kScreenA, QRect(100, 100, 800, 600), /*nextScrolls=*/false));
        const auto* const layout = column.world.assignTwoZoneSnapping(kScreenB);
        auto* const tiling = column.world.runtime->tilingService();
        const QString tile =
            QStringLiteral(R"([{"windowId":"%1","x":100,"y":100,"width":800,"height":600,"screenId":"%2"}])")
                .arg(column.window, kScreenA);
        tiling->relayTileRequestsJson(tile);
        QVERIFY(tiling->currentTilesJson(kScreenA).contains(column.window));
        tiling->notifyEngineScreensChanged(false);
        tiling->relayTileRequestsJson(tile);
        QCOMPARE(tiling->pendingHeldTileBatchCount(), 1);

        QSignalSpy tiles(tiling, &PhosphorEngineRuntime::TilingService::windowsTileRequested);
        column.world.snap()->commitSnap(column.window, layout->zones().first()->id().toString(), kScreenB);
        QVERIFY(!tiling->currentTilesJson(kScreenA).contains(column.window));
        QCoreApplication::processEvents();
        for (const auto& batch : std::as_const(tiles)) {
            for (const auto& entry : batch.first().value<PhosphorProtocol::TileRequestList>()) {
                QVERIFY(entry.windowId != column.window);
            }
        }
        QVERIFY(!tiling->currentTilesJson(kScreenA).contains(column.window));
        column.setFrame(kFrameOnB);
        column.tracker()->screenDesktopChanged(kScreenA, 2);
        QCoreApplication::processEvents();
        const QVariantMap result = tiling->applyDesktopSwitch({kScreenA});
        QCOMPARE(result.value(QStringLiteral("demotedWindowIds")).toStringList(), QStringList());
    }

    // Snapping takes the window on the other output without a zone. The window keeps its frame there.
    void columnFreeOnTheNextOutput_staysWhenItsOldOutputSnaps()
    {
        Column column;
        QVERIFY(column.open(kScreenA, kFrameOnB, /*nextScrolls=*/false));
        column.world.assignTwoZoneSnapping(kScreenB);
        column.world.runtime->scrollEngine()->handoffRelease(column.window);
        PhosphorEngine::IPlacementEngine::HandoffContext arrival;
        arrival.windowId = column.window;
        arrival.toScreenId = kScreenB;
        column.world.snap()->handoffReceive(arrival);
        QCoreApplication::processEvents();
        column.world.assignTwoZoneSnapping(kScreenA);
        QCoreApplication::processEvents();
        const QVariantMap result = column.world.runtime->tilingService()->applyDesktopSwitch({kScreenA});
        QCOMPARE(result.value(QStringLiteral("restoredWindowIds")).toStringList(), QStringList());
    }

    // A second monitor of the same model comes while the minimize waits. The output has a new id then.
    void minimizeThatWaits_followsTheNewIdOfItsOutput()
    {
        Column column;
        QVERIFY(column.open(kScreenA, QRect(100, 100, 800, 600), /*nextScrolls=*/false));
        column.tracker()->setMinimizeFloatPolicy(true, 2000, 0);
        column.setMinimized(true);
        QVERIFY(isIn(column.engine(), kScreenA, column.window, false));
        const QString newId = kScreenA + QStringLiteral("/DP-1");
        column.world.screenSource->setIdentifier(QStringLiteral("DP-1"), newId);
        column.world.screenSource->addScreen(PhysicalScreen{
            .name = QStringLiteral("DP-3"),
            .identifier = kScreenA + QStringLiteral("/DP-3"),
            .geometry = QRect(4480, 0, 2560, 1440),
            .qscreen = nullptr,
        });
        QCoreApplication::processEvents();
        QVERIFY(isIn(column.engine(), newId, column.window, false));
        QTRY_VERIFY(isIn(column.engine(), newId, column.window, true));
        column.setMinimized(false);
        QVERIFY(isIn(column.engine(), newId, column.window, false));
    }

    // The output of a minimized column goes away. It comes back with another id, and it tiles now. The
    // frame of the column is still on the next output.
    void minimizedColumn_followsTheReturnedOutputThatTiles()
    {
        Column column;
        QVERIFY(column.open(kScreenA, kFrameOnB, /*nextScrolls=*/false));
        const QString returnedId = kScreenA + QStringLiteral("/DP-3");
        column.world.assignAutotile(returnedId);
        column.setMinimized(true);
        PhysicalScreen returned = column.world.screenSource->primaryScreen();
        column.world.screenSource->removeScreen(kScreenA);
        QCoreApplication::processEvents();
        PhosphorProtocol::OutputSettleRow row;
        row.windowId = column.window;
        row.outputUuid = QStringLiteral("uuid-b");
        row.screenId = kScreenB;
        row.sourceScreenId = kScreenA;
        row.sourceConnected = false;
        row.placeableNow = false;
        row.hasS0 = true;
        row.s0Uuid = QStringLiteral("uuid-a");
        row.s0ScreenId = kScreenA;
        QCOMPARE(column.tracker()->reportOutputSettle({row}).constFirst().verdict,
                 PhosphorProtocol::OutputSettleVerdict::EvacueeFloat);

        returned.identifier = returnedId;
        column.world.screenSource->addScreen(returned);
        column.tracker()->seedScreenDesktop(returnedId, 1);
        QCoreApplication::processEvents();
        row.outputUuid = QStringLiteral("uuid-a");
        row.screenId = returnedId;
        row.sourceScreenId = kScreenB;
        row.sourceConnected = true;
        column.tracker()->reportOutputSettle({row});
        QCoreApplication::processEvents();
        QCOMPARE(column.tracker()->liveScreenForWindow(column.window), returnedId);
    }

    void columnDroppedOnTheNextOutput_floatsThere_data()
    {
        QTest::addColumn<int>("border");
        QTest::newRow("the same frame") << 0;
        QTest::newRow("a new border") << 2;
    }

    // The mark of the drag is gone before the float, and the strip still holds the window.
    void columnDroppedOnTheNextOutput_floatsThere()
    {
        QFETCH(int, border);
        Column column;
        QVERIFY(column.open(kScreenA, QRect(100, 100, 800, 600), /*nextScrolls=*/false));
        column.tracker()->setInteractiveDragWindow(column.window);
        column.setFrame(kFrameOnB);
        column.tracker()->setInteractiveDragWindow(QString());
        // A new title or a new border reports the frame once more, before the drop counts.
        const QRect again = kFrameOnB.adjusted(-border, -border, border, border);
        column.tracker()->restateFrameGeometry(column.window, again.x(), again.y(), again.width(), again.height());
        QCOMPARE(column.tracker()->liveScreenForWindow(column.window), kScreenB);
        column.setFloating(true);
        QVERIFY(isIn(column.world.runtime->autotileEngine(), kScreenB, column.window, true));
    }

    // The host moves a minimized column to the output that tiles. The window has its place there when it shows again.
    void minimizedColumn_keepsTheTileOfAnotherOutput()
    {
        Column column;
        QVERIFY(column.open(kScreenA, kFrameOnB, /*nextScrolls=*/false));
        column.setMinimized(true);
        column.tracker()->setWindowFloatingForScreen(column.window, kScreenB, true);
        QCoreApplication::processEvents();
        QCOMPARE(column.tracker()->liveScreenForWindow(column.window), kScreenB);
        column.setMinimized(false);
        QVERIFY(isIn(column.world.runtime->autotileEngine(), kScreenB, column.window, false));
        QVERIFY(!column.engine()->heldKeyForWindow(column.window));
    }

    // A command gives a minimized window a zone on the other output. It has this zone when it shows again.
    void minimizedColumn_keepsTheZoneOfAnotherOutput()
    {
        Column column;
        QVERIFY(column.open(kScreenA, QRect(100, 100, 800, 600)));
        const auto* const layout = column.world.assignTwoZoneSnapping(kScreenB);
        column.setMinimized(true);
        column.world.snap()->commitSnap(column.window, layout->zones().first()->id().toString(), kScreenB);
        QCoreApplication::processEvents();
        column.setFrame(QRect(2560, 0, 960, 1080));
        QCOMPARE(column.tracker()->liveScreenForWindow(column.window), kScreenB);
        column.setMinimized(false);
        const auto held = column.world.snap()->heldKeyForWindow(column.window);
        QVERIFY(held);
        QCOMPARE(held->screenId, kScreenB);
        QVERIFY(!column.engine()->heldKeyForWindow(column.window));
    }

    // A caller names a split monitor. The column belongs to the part of its strip, also with its frame on the other
    // part.
    void columnPastTheEdge_belongsToItsPartOfASplitMonitor()
    {
        World world(1, 1);
        QVERIFY(world.start());
        const QString left = QStringLiteral("%1/vs:0").arg(kScreenA);
        const QString right = QStringLiteral("%1/vs:1").arg(kScreenA);
        PhosphorScreens::VirtualScreenConfig split;
        split.physicalScreenId = kScreenA;
        for (const int index : {0, 1}) {
            split.screens.append(PhosphorScreens::VirtualScreenDef{
                .id = index == 0 ? left : right,
                .physicalScreenId = kScreenA,
                .displayName = QString::number(index),
                .region = QRectF(index * 0.5, 0.0, 0.5, 1.0),
                .index = index,
            });
        }
        world.runtime->settings()->setVirtualScreenConfig(kScreenA, split);
        QCoreApplication::processEvents();
        QVERIFY(world.runtime->screenManager()->hasVirtualScreens(kScreenA));
        world.assignScrolling(left);
        world.assignScrolling(right);
        auto* const tracker = world.runtime->windowTracker();
        const QString app = QStringLiteral("org.example.app");
        const QString window = world.pushWindow(QStringLiteral("now"), app, QRect(100, 100, 800, 600));
        world.showWindow(QStringLiteral("now"), app);
        world.openAutotileWindow(window, left);
        QVERIFY(isIn(world.runtime->scrollEngine(), left, window, false));

        tracker->setFrameGeometry(window, 1100, 100, 800, 600);
        QCOMPARE(tracker->resolveBusScreen(kScreenA, window), left);
        // The user moves it to the other part.
        tracker->setInteractiveDragWindow(window);
        tracker->setFrameGeometry(window, 1500, 100, 800, 600);
        tracker->setInteractiveDragWindow(QString());
        QCOMPARE(tracker->resolveBusScreen(kScreenA, window), right);
    }

    // Snapping keeps the float of a window while its screen tiles. That float says nothing about the tile.
    void frozenSnapFloatOfATileIsNotTheUsers()
    {
        World world(2, 2);
        QVERIFY(world.start());
        world.assignTwoZoneSnapping(kScreenA);
        world.assignTiling(kScreenB, false);
        auto* tracker = world.runtime->windowTracker();
        const QString app = QStringLiteral("org.example.app");
        const QString window = world.pushWindow(QStringLiteral("now"), app, QRect(100, 100, 800, 600));
        world.showWindow(QStringLiteral("now"), app);
        tracker->setWindowFloatingForScreen(window, kScreenA, true);
        QCoreApplication::processEvents();
        world.assignTiling(kScreenA, false);
        world.openAutotileWindow(window, kScreenA);
        auto* tiles = world.autotile();
        if (tiles->isWindowFloatingInAutotile(window)) {
            tiles->setWindowFloat(window, false, kScreenA);
            QCoreApplication::processEvents();
        }
        QVERIFY(tiles->isWindowTracked(window) && !tiles->isWindowFloatingInAutotile(window));
        QVERIFY2(world.snap()->isFloating(window), "snapping keeps its float");

        world.screenSource->removeScreen(kScreenA);
        QCoreApplication::processEvents();
        tracker->setFrameGeometry(window, 2700, 100, 800, 600);
        PhosphorProtocol::OutputSettleRow row;
        row.windowId = window;
        row.screenId = kScreenB;
        row.sourceScreenId = kScreenA;
        row.sourceConnected = false;
        row.placeableNow = true;
        QCOMPARE(tracker->reportOutputSettle({row}).size(), 1);
        QCoreApplication::processEvents();
        const auto rec = tracker->service()->placementStore().peekExact(window);
        QVERIFY(rec);
        const auto slot = rec->slotFor(QString(PhosphorEngine::WindowPlacement::autotileEngineId()));
        QCOMPARE(slot.state, QString(PhosphorEngine::WindowPlacement::stateFloating()));
        QVERIFY(!slot.isUserFloat());
    }

    // The output of a window that floats in snapping goes away. On the output where the window lands, it still counts
    // who made the float.
    void floatOfSnappingOnALostOutput_whenTilingStarts_data()
    {
        QTest::addColumn<bool>("isScrolling");
        QTest::addColumn<bool>("isUserFloat");
        QTest::newRow("tiling, a float of the user") << false << true;
        QTest::newRow("tiling, a free window") << false << false;
        QTest::newRow("scrolling, a float of the user") << true << true;
        QTest::newRow("scrolling, a free window") << true << false;
    }
    void floatOfSnappingOnALostOutput_whenTilingStarts()
    {
        QFETCH(bool, isScrolling);
        QFETCH(bool, isUserFloat);
        World world(2, 2);
        QVERIFY(world.start());
        world.assignTwoZoneSnapping(kScreenA);
        world.assignTwoZoneSnapping(kScreenB);
        auto* tracker = world.runtime->windowTracker();
        const QString app = QStringLiteral("org.example.app");
        const QString window = world.pushWindow(QStringLiteral("now"), app, QRect(100, 100, 800, 600));
        world.showWindow(QStringLiteral("now"), app);
        if (isUserFloat) {
            tracker->setWindowFloating(window, true);
        } else {
            tracker->setWindowFloatingForScreen(window, kScreenA, true);
        }
        QCoreApplication::processEvents();
        QVERIFY(world.snap()->isFloating(window));
        QCOMPARE(world.snap()->isUserFloat(window), isUserFloat);

        world.screenSource->removeScreen(kScreenA);
        QCoreApplication::processEvents();
        tracker->setFrameGeometry(window, 2700, 100, 800, 600);
        PhosphorProtocol::OutputSettleRow row;
        row.windowId = window;
        row.screenId = kScreenB;
        row.sourceScreenId = kScreenA;
        row.sourceConnected = false;
        row.placeableNow = true;
        QCOMPARE(tracker->reportOutputSettle({row}).size(), 1);
        QCoreApplication::processEvents();
        QVERIFY(world.snap()->isFloating(window));
        QCOMPARE(world.snap()->isUserFloat(window), isUserFloat);

        world.assignTiling(kScreenB, isScrolling);
        world.openAutotileWindow(window, kScreenB);
        QCOMPARE(tracker->isWindowFloating(window), isUserFloat);
    }

    // A float that an engine made stays one when the window crosses to a
    // screen of the other tiling engine, or to another screen of the same one.
    void engineFloatCrossesAsAnEngineFloat_data()
    {
        QTest::addColumn<bool>("scrollingSource");
        QTest::addColumn<bool>("scrollingTarget");
        QTest::addColumn<bool>("isReleasedFirst");
        for (const bool from : {false, true}) {
            for (const bool to : {false, true}) {
                for (const bool released : {false, true}) {
                    if (from == to && !released) {
                        continue; // An engine that holds the window does not take it again.
                    }
                    QTest::addRow("%s to %s, %s", from ? "scrolling" : "autotile", to ? "scrolling" : "autotile",
                                  released ? "released first" : "still held")
                        << from << to << released;
                }
            }
        }
    }

    void engineFloatCrossesAsAnEngineFloat()
    {
        QFETCH(bool, scrollingSource);
        QFETCH(bool, scrollingTarget);
        QFETCH(bool, isReleasedFirst);
        World world(2, 2);
        QVERIFY(world.start());
        world.runtime->settings()->setAutotileMaxWindows(1);
        world.assignTiling(kScreenA, scrollingSource);
        world.assignTiling(kScreenB, scrollingTarget);
        auto* tracker = world.runtime->windowTracker();
        const QString app = QStringLiteral("org.example.app");
        const QString first = world.pushWindow(QStringLiteral("first"), app, QRect(100, 100, 800, 600));
        world.showWindow(QStringLiteral("first"), app);
        world.openAutotileWindow(first, kScreenA);
        const QString window = world.pushWindow(QStringLiteral("now"), app, QRect(100, 100, 800, 600));
        world.showWindow(QStringLiteral("now"), app);
        // Scrolling floats a window that no column can hold. Autotile floats the one past the limit.
        world.runtime->tilingService()->windowOpened(window, kScreenA, scrollingSource ? 4000 : 0, 0);
        QCoreApplication::processEvents();
        QVERIFY(tracker->service()->isWindowFloating(window));

        tracker->setFrameGeometry(window, 2700, 100, 800, 600);
        if (isReleasedFirst) {
            world.runtime->tilingService()->releaseWindowTracking(window);
        }
        tracker->setWindowFloatingForScreen(window, kScreenB, true);
        QCoreApplication::processEvents();

        const QString engine = scrollingTarget ? QString(PhosphorEngine::WindowPlacement::scrollingEngineId())
                                               : QString(PhosphorEngine::WindowPlacement::autotileEngineId());
        const auto rec = tracker->service()->placementStore().peekExact(window);
        QVERIFY(rec);
        QCOMPARE(rec->screenId, kScreenB);
        QCOMPARE(rec->slotFor(engine).state, QString(PhosphorEngine::WindowPlacement::stateFloating()));
        QVERIFY(!rec->slotFor(engine).isUserFloat());
        QVERIFY(rec->slotFor(engine).engineDecided);
    }

    // Autotile moves a window past the limit to its other screen by itself. The float there is still the engine's.
    void overflowFloatThatAutotileMovesIsTheEngines_data()
    {
        QTest::addColumn<bool>("isFocus");
        QTest::newRow("open") << false;
        QTest::newRow("focus") << true;
    }
    void overflowFloatThatAutotileMovesIsTheEngines()
    {
        QFETCH(bool, isFocus);
        World world(2, 2);
        QVERIFY(world.start());
        world.runtime->settings()->setAutotileMaxWindows(1);
        world.assignTiling(kScreenA, false);
        world.assignTiling(kScreenB, false);
        const QString app = QStringLiteral("org.example.app");
        QString window;
        for (const QString& name : {QStringLiteral("first"), QStringLiteral("now")}) {
            window = world.pushWindow(name, app, QRect(100, 100, 800, 600));
            world.showWindow(name, app);
            world.openAutotileWindow(window, kScreenA);
        }
        auto* tiles = world.autotile();
        QVERIFY(tiles->isWindowFloatingInAutotile(window));
        QVERIFY(!tiles->tilingStateForScreen(kScreenA)->isEngineFloat(window));

        world.runtime->windowTracker()->setFrameGeometry(window, 2700, 100, 800, 600);
        if (isFocus) {
            world.runtime->tilingService()->notifyWindowFocused(window, kScreenB);
        } else {
            // The service passes an open of a held window on only when a rule sends it there.
            tiles->windowOpened(window, kScreenB, 0, 0);
        }
        QCoreApplication::processEvents();
        const auto* state = tiles->tilingStateForScreen(kScreenB);
        QVERIFY(state && state->containsWindow(window));
        QVERIFY(!state->isFloating(window) || state->isEngineFloat(window));
        QVERIFY(state->isFloating(window));
    }

    // A window over the limit of one desktop gets a tile on another desktop that has room. Its float on the first
    // desktop is still the engine's.
    void overflowFloatStaysTheEnginesWithATileElsewhere()
    {
        World world(1, 2);
        QVERIFY(world.start());
        world.runtime->settings()->setAutotileMaxWindows(1);
        world.assignTiling(kScreenA, false);
        auto* tracker = world.runtime->windowTracker();
        auto* tiles = world.autotile();
        const QString app = QStringLiteral("org.example.app");
        const QString first = world.pushWindow(QStringLiteral("first"), app, QRect(100, 100, 800, 600));
        world.showWindow(QStringLiteral("first"), app);
        world.openAutotileWindow(first, kScreenA);
        const QString window = world.pushWindow(QStringLiteral("now"), app, QRect(100, 100, 800, 600));
        world.showOnDesktops(QStringLiteral("now"), app, {1, 2});
        world.openAutotileWindow(window, kScreenA);
        QVERIFY(tiles->isWindowFloatingInAutotile(window));

        tracker->screenDesktopChanged(kScreenA, 2);
        QCoreApplication::processEvents();
        world.runtime->tilingService()->reconcileDesktopMemberships(kScreenA);
        QCoreApplication::processEvents();
        QVERIFY(tiles->isWindowTiled(window));

        tracker->screenDesktopChanged(kScreenA, 1);
        QCoreApplication::processEvents();
        QVERIFY(tiles->isWindowFloatingInAutotile(window));
        const auto placement = tiles->capturePlacement(window);
        QVERIFY(placement);
        QVERIFY(!placement->slotFor(tiles->engineId()).isUserFloat());
    }

    // The record of a window says that the engine floated it, and the mark comes back with the float.
    void restoredEngineFloatIsTheEngines_data()
    {
        QTest::addColumn<bool>("isSeeded");
        QTest::addColumn<bool>("engineDecided");
        for (const bool seeded : {false, true}) {
            for (const bool engine : {false, true}) {
                QTest::addRow("%s, %s float", seeded ? "in the first order" : "opens", engine ? "engine" : "user")
                    << seeded << engine;
            }
        }
    }
    void restoredEngineFloatIsTheEngines()
    {
        QFETCH(bool, isSeeded);
        QFETCH(bool, engineDecided);
        World world(2, 2);
        QVERIFY(world.start());
        const QString app = QStringLiteral("org.example.app");
        const QString window = world.pushWindow(QStringLiteral("now"), app, QRect(100, 100, 800, 600));
        world.showWindow(QStringLiteral("now"), app);
        PhosphorEngine::WindowPlacement placement;
        placement.windowId = window;
        placement.appId = app;
        placement.screenId = kScreenA;
        PhosphorEngine::EngineSlot slot;
        slot.state = PhosphorEngine::WindowPlacement::stateFloating();
        slot.engineDecided = engineDecided;
        slot.userFloat = !engineDecided;
        placement.engines.insert(QString(PhosphorEngine::WindowPlacement::autotileEngineId()), slot);
        placement.freeGeometryByScreen.insert(kScreenA, QRect(100, 100, 800, 600));
        QVERIFY(world.runtime->windowTracker()->service()->placementStore().record(placement));
        auto* tiles = world.autotile();
        if (isSeeded) {
            tiles->setInitialWindowOrder(kScreenA, {window});
        }
        world.assignTiling(kScreenA, false);
        if (!isSeeded) {
            world.openAutotileWindow(window, kScreenA);
        }
        const auto* state = tiles->tilingStateForScreen(kScreenA);
        QVERIFY(state && state->isFloating(window));
        QCOMPARE(state->isEngineFloat(window), engineDecided);
    }

    // Scrolling floats the window on the second desktop. The float by the user on the first one is still the user's.
    void userFloatWithAnEngineFloatOnAnotherDesktop()
    {
        World world(1, 2);
        QVERIFY(world.start());
        world.assignTiling(kScreenA, false);
        PhosphorZones::AssignmentEntry entry;
        entry.mode = PhosphorZones::AssignmentEntry::Scrolling;
        world.runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 2, QString(), entry);
        auto* tracker = world.runtime->windowTracker();
        const QString app = QStringLiteral("org.example.app");
        const QString window = world.pushWindow(QStringLiteral("now"), app, QRect(100, 100, 800, 600));
        world.showOnDesktops(QStringLiteral("now"), app, {1, 2});
        world.openAutotileWindow(window, kScreenA);
        QVERIFY(world.autotile()->isWindowTiled(window));
        auto* scrolling = world.runtime->scrollEngine();
        tracker->screenDesktopChanged(kScreenA, 2);
        QCoreApplication::processEvents();
        QVERIFY(scrolling->isWindowTracked(window));
        // No column can hold the window now.
        scrolling->windowMinSizeUpdated(window, 4000, 0);
        QCoreApplication::processEvents();
        QVERIFY(!scrolling->isWindowTiled(window));
        const auto elsewhere = scrolling->capturePlacement(window);
        QVERIFY(elsewhere);
        QVERIFY(elsewhere->slotFor(scrolling->engineId()).engineDecided);
        tracker->screenDesktopChanged(kScreenA, 1);
        QCoreApplication::processEvents();
        QVERIFY(scrolling->isWindowTracked(window));
        QVERIFY(world.autotile()->isWindowTiled(window));

        tracker->setWindowFloatingForScreen(window, kScreenA, true);
        QCoreApplication::processEvents();
        QVERIFY(world.autotile()->isWindowFloatingInAutotile(window));
        // The next save writes the record.
        tracker->refreshOpenWindowPlacements();
        const auto rec = tracker->service()->placementStore().peekExact(window);
        QVERIFY(rec);
        QVERIFY(rec->slotFor(QString(PhosphorEngine::WindowPlacement::autotileEngineId())).isUserFloat());
    }

    // The tile engine floats the window on desktop 1, which is out of view. The user floats it on desktop 2, which
    // scrolls, and takes it to the other screen. The float there is the user's.
    void userFloatCrossesPastAHiddenEngineFloat_data()
    {
        QTest::addColumn<bool>("isReleasedFirst");
        QTest::newRow("released first") << true;
        QTest::newRow("still held") << false;
    }
    void userFloatCrossesPastAHiddenEngineFloat()
    {
        QFETCH(bool, isReleasedFirst);
        World world(2, 2);
        QVERIFY(world.start());
        world.assignTiling(kScreenA, false);
        world.assignTiling(kScreenB, false);
        PhosphorZones::AssignmentEntry entry;
        entry.mode = PhosphorZones::AssignmentEntry::Scrolling;
        world.runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 2, QString(), entry);
        auto* tracker = world.runtime->windowTracker();
        auto* tiles = world.autotile();
        auto* scrolling = world.runtime->scrollEngine();
        const QString app = QStringLiteral("org.example.app");
        const QString window = world.pushWindow(QStringLiteral("now"), app, QRect(100, 100, 800, 600));
        world.showOnDesktops(QStringLiteral("now"), app, {1, 2});
        world.openAutotileWindow(window, kScreenA);
        tracker->setWindowFloatingForScreen(window, kScreenA, true);
        tiles->markEngineFloat(window);
        tracker->screenDesktopChanged(kScreenA, 2);
        QCoreApplication::processEvents();
        world.runtime->tilingService()->reconcileDesktopMemberships(kScreenA);
        QCoreApplication::processEvents();
        QVERIFY(scrolling->isWindowTiled(window));
        tracker->setWindowFloatingForScreen(window, kScreenA, true);
        QCoreApplication::processEvents();
        QVERIFY(scrolling->isWindowTracked(window) && !scrolling->isWindowTiled(window));
        QVERIFY(tiles->isWindowFloatingInAutotile(window));

        if (isReleasedFirst) {
            world.runtime->tilingService()->releaseWindowTracking(window);
        }
        tracker->setWindowFloatingForScreen(window, kScreenB, true);
        QCoreApplication::processEvents();
        const auto* const state = tiles->tilingStateForScreen(kScreenB);
        QVERIFY(state && state->isFloating(window));
        QVERIFY(!state->isEngineFloat(window));
    }

    // No engine has the window yet, for example because it is minimized when the daemon starts.
    void minimizeFloatOfANewWindowIsTheEngines_data()
    {
        QTest::addColumn<bool>("isScrolling");
        QTest::newRow("tiling") << false;
        QTest::newRow("scrolling") << true;
    }
    void minimizeFloatOfANewWindowIsTheEngines()
    {
        QFETCH(bool, isScrolling);
        World world(1, 1);
        QVERIFY(world.start());
        world.assignTiling(kScreenA, isScrolling);
        const QString app = QStringLiteral("org.example.app");
        const QString window = world.pushWindow(QStringLiteral("now"), app, QRect(100, 100, 800, 600));
        world.showWindow(QStringLiteral("now"), app, /*isMinimized=*/true);
        PhosphorEngine::PlacementEngineBase* engine = world.autotile();
        if (isScrolling) {
            engine = world.runtime->scrollEngine();
        }
        QVERIFY(!engine->isWindowTracked(window));
        world.runtime->windowTracker()->setWindowFloatingForScreen(window, kScreenA, true);
        QCoreApplication::processEvents();
        const auto placement = engine->capturePlacement(window);
        QVERIFY(placement);
        // The float ends with the minimize, so the record says that the window is a tile.
        const PhosphorEngine::EngineSlot slot = placement->slotFor(engine->engineId());
        QCOMPARE(slot.state, PhosphorEngine::WindowPlacement::stateTiled());
        QVERIFY(!slot.isUserFloat());
    }

    // The daemon remembers for each window that an engine floated it. A window that becomes a tile on one desktop and
    // still floats on another keeps that note, because a change of the other desktop to snapping reads it.
    void floatMarkerLastsWhileAnotherDesktopFloatsTheWindow_data()
    {
        QTest::addColumn<bool>("isScrolling");
        QTest::newRow("tiling") << false;
        QTest::newRow("scrolling") << true;
    }
    void floatMarkerLastsWhileAnotherDesktopFloatsTheWindow()
    {
        QFETCH(bool, isScrolling);
        World world(1, 3);
        QVERIFY(world.start());
        world.assignTiling(kScreenA, isScrolling);
        // Desktop 3 has the other engine.
        PhosphorZones::AssignmentEntry other;
        other.mode = isScrolling ? PhosphorZones::AssignmentEntry::Autotile : PhosphorZones::AssignmentEntry::Scrolling;
        other.tilingAlgorithm = isScrolling ? QStringLiteral("bsp") : QString();
        world.runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 3, QString(), other);
        QCoreApplication::processEvents();
        auto* tracker = world.runtime->windowTracker();
        const QString app = QStringLiteral("org.example.app");
        const QString window = world.pushWindow(QStringLiteral("now"), app, QRect(100, 100, 800, 600));
        world.showOnDesktops(QStringLiteral("now"), app, {1, 2, 3});
        world.runtime->tilingService()->windowOpened(window, kScreenA, 0, 0);
        QCoreApplication::processEvents();
        PhosphorEngine::PlacementEngineBase* engine = world.autotile();
        if (isScrolling) {
            engine = world.runtime->scrollEngine();
        }
        QVERIFY(engine->isWindowTiled(window));
        // A tile on each desktop first. The float on desktop 1 then leaves the tile on desktop 2.
        tracker->screenDesktopChanged(kScreenA, 2);
        QCoreApplication::processEvents();
        world.runtime->tilingService()->reconcileDesktopMemberships(kScreenA);
        QCoreApplication::processEvents();
        QVERIFY(engine->isWindowTiled(window));
        tracker->screenDesktopChanged(kScreenA, 1);
        QCoreApplication::processEvents();
        tracker->setWindowFloatingForScreen(window, kScreenA, true);
        QCoreApplication::processEvents();
        QVERIFY(!engine->isWindowTiled(window));
        QVERIFY(engine->isModeSpecificFloated(window));

        tracker->screenDesktopChanged(kScreenA, 2);
        QCoreApplication::processEvents();
        world.runtime->tilingService()->reconcileDesktopMemberships(kScreenA);
        QCoreApplication::processEvents();
        QVERIFY(engine->isWindowTiled(window));
        QVERIFY(engine->isModeSpecificFloated(window));

        // The other engine has the window in view, and this one reports the tile on desktop 2 again.
        tracker->screenDesktopChanged(kScreenA, 3);
        QCoreApplication::processEvents();
        world.runtime->tilingService()->reconcileDesktopMemberships(kScreenA);
        QCoreApplication::processEvents();
        QVERIFY(!engine->isActiveOnScreen(kScreenA));
        QVERIFY(engine->isWindowTracked(window));
        QVERIFY(world.runtime->tilingService()->isHeldInViewByOtherEngine(window, engine));
        QVERIFY(engine->isModeSpecificFloated(window));
        Q_EMIT engine->windowFloatingStateSynced(window, false, kScreenA);
        QVERIFY(engine->isModeSpecificFloated(window));

        // An unfloat of the user ends the last float, and the note with it.
        tracker->screenDesktopChanged(kScreenA, 1);
        QCoreApplication::processEvents();
        QVERIFY(!engine->isWindowTiled(window));
        tracker->setWindowFloating(window, false);
        QCoreApplication::processEvents();
        QVERIFY(engine->isWindowTiled(window));
        QVERIFY(!engine->isModeSpecificFloated(window));
    }

    // The float of a minimize is the engine's. It stays the engine's when the output goes away and comes back.
    void minimizedTileComesBackAsTheEnginesFloat_data()
    {
        QTest::addColumn<bool>("isScrolling");
        QTest::addColumn<bool>("isSaved");
        for (const bool scrolling : {false, true}) {
            for (const bool saved : {false, true}) {
                QTest::addRow("%s, %s", scrolling ? "scrolling" : "tiling", saved ? "saved before" : "not saved")
                    << scrolling << saved;
            }
        }
    }
    void minimizedTileComesBackAsTheEnginesFloat()
    {
        QFETCH(bool, isScrolling);
        QFETCH(bool, isSaved);
        World world(2, 2);
        QVERIFY(world.start());
        world.assignTiling(kScreenA, isScrolling);
        world.assignTiling(kScreenB, isScrolling);
        auto* tracker = world.runtime->windowTracker();
        const QString app = QStringLiteral("org.example.app");
        const QString window = world.pushWindow(QStringLiteral("now"), app, QRect(100, 100, 800, 600));
        world.showWindow(QStringLiteral("now"), app);
        world.openAutotileWindow(window, kScreenA);
        PhosphorEngine::PlacementEngineBase* engine = world.autotile();
        if (isScrolling) {
            engine = world.runtime->scrollEngine();
        }
        QVERIFY(engine->isWindowTiled(window));
        if (isSaved) {
            tracker->refreshOpenWindowPlacements();
        }
        const auto isUsers = [&] {
            const auto placement = engine->capturePlacement(window);
            return placement && placement->slotFor(engine->engineId()).isUserFloat();
        };
        const auto isSavedAsUsers = [&] {
            const auto rec = tracker->service()->placementStore().peekExact(window);
            return rec && rec->slotFor(engine->engineId()).isUserFloat();
        };
        world.showWindow(QStringLiteral("now"), app, /*isMinimized=*/true);
        tracker->setWindowFloatingForScreen(window, kScreenA, true);
        QCoreApplication::processEvents();
        QVERIFY(!engine->isWindowTiled(window));
        QVERIFY(!isUsers());

        const PhysicalScreen screen = world.screenSource->primaryScreen();
        QCOMPARE(screen.identifier, kScreenA);
        world.screenSource->removeScreen(kScreenA);
        QCoreApplication::processEvents();
        PhosphorProtocol::OutputSettleRow row;
        row.windowId = window;
        row.screenId = kScreenB;
        row.sourceScreenId = kScreenA;
        row.sourceConnected = false;
        row.placeableNow = false;
        QCOMPARE(tracker->reportOutputSettle({row}).size(), 1);
        world.screenSource->addScreen(screen);
        QCoreApplication::processEvents();
        row.screenId = kScreenA;
        row.sourceScreenId = kScreenB;
        row.sourceConnected = true;
        const auto verdicts = tracker->reportOutputSettle({row});
        QCOMPARE(verdicts.size(), 1);
        QCOMPARE(verdicts.first().verdict, PhosphorProtocol::OutputSettleVerdict::Readopt);
        QCoreApplication::processEvents();
        QVERIFY(engine->isWindowTracked(window));
        QVERIFY(!isUsers());
        QVERIFY(!isSavedAsUsers());
        tracker->refreshOpenWindowPlacements();
        QVERIFY(!isSavedAsUsers());
    }

    // The bridge releases a window that the user floated and that is minimized. The float on the other screen is still
    // the user's.
    void minimizedUserFloatCrossesAsTheUsers_data()
    {
        QTest::addColumn<bool>("isReleasedFirst");
        QTest::newRow("released first") << true;
        QTest::newRow("still held") << false;
    }
    void minimizedUserFloatCrossesAsTheUsers()
    {
        QFETCH(bool, isReleasedFirst);
        World world(2, 1);
        QVERIFY(world.start());
        world.assignTiling(kScreenA, /*isScrolling=*/true);
        world.assignTiling(kScreenB, /*isScrolling=*/false);
        auto* tracker = world.runtime->windowTracker();
        const QString app = QStringLiteral("org.example.app");
        const QString window = world.pushWindow(QStringLiteral("now"), app, QRect(100, 100, 800, 600));
        world.showWindow(QStringLiteral("now"), app);
        world.openAutotileWindow(window, kScreenA);
        tracker->setWindowFloatingForScreen(window, kScreenA, true);
        QCoreApplication::processEvents();
        world.showWindow(QStringLiteral("now"), app, /*isMinimized=*/true);
        if (isReleasedFirst) {
            world.runtime->tilingService()->releaseWindowTracking(window);
        }
        tracker->setWindowFloatingForScreen(window, kScreenB, true);
        QCoreApplication::processEvents();
        const auto* const state = world.autotile()->tilingStateForScreen(kScreenB);
        QVERIFY(state && state->isFloating(window));
        QVERIFY(!state->isEngineFloat(window));
    }

    // An engine has a place for the window on a hidden desktop of the screen that the window left. The float on the
    // next screen keeps the minimum size, which some windows report only once.
    void floatOnAnotherScreenKeepsTheMinimumSize_data()
    {
        QTest::addColumn<bool>("isScrolling");
        QTest::newRow("tiling") << false;
        QTest::newRow("scrolling") << true;
    }
    void floatOnAnotherScreenKeepsTheMinimumSize()
    {
        QFETCH(bool, isScrolling);
        World world(2, 2);
        QVERIFY(world.start());
        world.assignTiling(kScreenA, isScrolling);
        world.assignTiling(kScreenB, isScrolling);
        auto* tracker = world.runtime->windowTracker();
        const PhosphorEngine::PlacementEngineBase* const engine = isScrolling
            ? static_cast<PhosphorEngine::PlacementEngineBase*>(world.runtime->scrollEngine())
            : world.autotile();
        const QString app = QStringLiteral("org.example.app");
        const QString window = world.pushWindow(QStringLiteral("now"), app, QRect(100, 100, 800, 600));
        world.showOnDesktops(QStringLiteral("now"), app, {1});
        world.runtime->tilingService()->windowOpened(window, kScreenA, 500, 400);
        QCoreApplication::processEvents();
        QCOMPARE(engine->windowMinimumSize(window), QSize(500, 400));
        tracker->screenDesktopChanged(kScreenA, 2);
        QCoreApplication::processEvents();
        QCOMPARE(engine->screenForTrackedWindow(window), kScreenA);

        tracker->setWindowFloatingForScreen(window, kScreenB, true);
        QCoreApplication::processEvents();
        QCOMPARE(engine->heldScreenForWindow(window), kScreenB);
        QCOMPARE(engine->windowMinimumSize(window), QSize(500, 400));
    }

    // Desktop 1 has a float of the engine, and desktop 2 one of the user. The record of the window is that of the last
    // capture, so the engine answers from the state of the desktop in view.
    void userFloatOutlastsTheRecordOfAnotherDesktop()
    {
        World world(1, 2);
        QVERIFY(world.start());
        world.assignTiling(kScreenA, false);
        auto* tracker = world.runtime->windowTracker();
        auto* tiles = world.autotile();
        const QString app = QStringLiteral("org.example.app");
        const QString window = world.pushWindow(QStringLiteral("now"), app, QRect(100, 100, 800, 600));
        world.showOnDesktops(QStringLiteral("now"), app, {1, 2});
        world.openAutotileWindow(window, kScreenA);
        const auto show = [&](int desktop) {
            tracker->screenDesktopChanged(kScreenA, desktop);
            QCoreApplication::processEvents();
            world.runtime->tilingService()->reconcileDesktopMemberships(kScreenA);
            QCoreApplication::processEvents();
        };
        tracker->setWindowFloatingForScreen(window, kScreenA, true);
        tiles->markEngineFloat(window);
        show(2);
        tracker->setWindowFloating(window, false);
        tracker->setWindowFloatingForScreen(window, kScreenA, true);
        QCoreApplication::processEvents();
        QVERIFY(tiles->tilingStateForScreen(kScreenA)->isFloating(window));
        QVERIFY(!tiles->tilingStateForScreen(kScreenA)->isEngineFloat(window));
        show(1);
        tracker->captureWindowPlacement(window, QString(), /*fromStateChange=*/true);
        const auto record = tracker->service()->placementStore().peekExact(window);
        QVERIFY(record && record->slotFor(tiles->engineId()).engineDecided);
        show(2);
        const auto placement = tiles->capturePlacement(window);
        QVERIFY(placement && placement->slotFor(tiles->engineId()).isUserFloat());
    }

    // A desktop or an activity goes away. Its window past the limit is saved as a tile, and not as a float of the user.
    void overflowFloatOfARemovedContextIsNotTheUsers_data()
    {
        QTest::addColumn<bool>("isActivity");
        QTest::newRow("desktop") << false;
        QTest::newRow("activity") << true;
    }
    void overflowFloatOfARemovedContextIsNotTheUsers()
    {
        QFETCH(bool, isActivity);
        World world(1, 2);
        QVERIFY(world.start());
        world.runtime->settings()->setAutotileMaxWindows(1);
        world.assignTiling(kScreenA, false);
        auto* tiles = world.autotile();
        if (isActivity) {
            tiles->setCurrentActivity(QStringLiteral("gone"));
        }
        const QString app = QStringLiteral("org.example.app");
        const QString first = world.pushWindow(QStringLiteral("first"), app, QRect(100, 100, 800, 600));
        world.showOnDesktops(QStringLiteral("first"), app, {1});
        world.openAutotileWindow(first, kScreenA);
        const QString window = world.pushWindow(QStringLiteral("now"), app, QRect(100, 100, 800, 600));
        world.showOnDesktops(QStringLiteral("now"), app, {1});
        world.openAutotileWindow(window, kScreenA);
        QVERIFY(tiles->isWindowFloatingInAutotile(window));
        if (isActivity) {
            tiles->setCurrentActivity(QStringLiteral("kept"));
            tiles->pruneStatesForActivities({QStringLiteral("kept")});
        } else {
            tiles->setCurrentDesktop(2);
            tiles->setCurrentDesktopForScreen(kScreenA, 2);
            tiles->pruneStatesForDesktop(1);
        }
        QVERIFY(!tiles->isWindowTracked(window));
        const auto record = world.runtime->windowTracker()->service()->placementStore().peekExact(window);
        QVERIFY(record && !record->slotFor(tiles->engineId()).isUserFloat());
    }

    // A window past the limit is minimized before it has a record. It is no float of the user.
    void minimizedOverflowFloatIsNotTheUsers()
    {
        World world(1, 1);
        QVERIFY(world.start());
        world.runtime->settings()->setAutotileMaxWindows(1);
        world.assignTiling(kScreenA, false);
        auto* tiles = world.autotile();
        const QString app = QStringLiteral("org.example.app");
        const QString first = world.pushWindow(QStringLiteral("first"), app, QRect(100, 100, 800, 600));
        world.showWindow(QStringLiteral("first"), app);
        world.openAutotileWindow(first, kScreenA);
        const QString window = world.pushWindow(QStringLiteral("now"), app, QRect(100, 100, 800, 600));
        world.showWindow(QStringLiteral("now"), app);
        world.openAutotileWindow(window, kScreenA);
        QVERIFY(tiles->isWindowFloatingInAutotile(window));
        world.showWindow(QStringLiteral("now"), app, /*isMinimized=*/true);
        world.runtime->windowTracker()->service()->placementStore().removeIf(
            [&window](const PhosphorEngine::WindowPlacement& placement) {
                return placement.windowId == window;
            });
        const auto placement = tiles->capturePlacement(window);
        QVERIFY(placement);
        QCOMPARE(placement->slotFor(tiles->engineId()).state, PhosphorEngine::WindowPlacement::stateTiled());
    }

    // A rule floats a window at its open. The float stays the one of the engine when the rule stops to match.
    void ruleFloatOutlastsItsRule()
    {
        World world(1, 1);
        QVERIFY(world.start());
        world.assignTiling(kScreenA, false);
        auto* tiles = world.autotile();
        const QString app = QStringLiteral("org.example.app");
        const QString window = world.pushWindow(QStringLiteral("now"), app, QRect(100, 100, 800, 600));
        world.showWindow(QStringLiteral("now"), app);
        tiles->setFloatPredicate([](const QString&, const QString&) {
            return true;
        });
        world.openAutotileWindow(window, kScreenA);
        QVERIFY(tiles->isWindowFloatingInAutotile(window));
        tiles->setFloatPredicate({});
        const auto placement = tiles->capturePlacement(window);
        QVERIFY(placement && !placement->slotFor(tiles->engineId()).isUserFloat());
        QVERIFY(placement->slotFor(tiles->engineId()).engineDecided);
    }

    // A window floats past the limit on desktop 1. Desktop 2 snaps, so the screen leaves tiling. The float stays the
    // one of the engine.
    void overflowFloatStaysTheEnginesWhileItsDesktopIsHidden_data()
    {
        QTest::addColumn<bool>("tilesFirst");
        QTest::newRow("desktop 2 snaps") << false;
        QTest::newRow("desktop 2 tiles, then snaps") << true;
    }
    void overflowFloatStaysTheEnginesWhileItsDesktopIsHidden()
    {
        QFETCH(bool, tilesFirst);
        World world(1, 2);
        QVERIFY(world.start());
        world.runtime->settings()->setAutotileMaxWindows(1);
        world.assignTiling(kScreenA, false);
        const auto snapOnDesktop2 = [&world] {
            PhosphorZones::AssignmentEntry entry;
            entry.mode = PhosphorZones::AssignmentEntry::Snapping;
            world.runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 2, QString(), entry);
            QCoreApplication::processEvents();
        };
        if (!tilesFirst) {
            snapOnDesktop2();
        }
        auto* tracker = world.runtime->windowTracker();
        auto* tiles = world.autotile();
        const QString app = QStringLiteral("org.example.app");
        const QString first = world.pushWindow(QStringLiteral("first"), app, QRect(100, 100, 800, 600));
        world.showOnDesktops(QStringLiteral("first"), app, {1});
        world.openAutotileWindow(first, kScreenA);
        const QString window = world.pushWindow(QStringLiteral("now"), app, QRect(100, 100, 800, 600));
        world.showOnDesktops(QStringLiteral("now"), app, {1});
        world.openAutotileWindow(window, kScreenA);
        QVERIFY(tiles->isWindowFloatingInAutotile(window));
        tracker->screenDesktopChanged(kScreenA, 2);
        QCoreApplication::processEvents();
        if (tilesFirst) {
            QVERIFY(tiles->isActiveOnScreen(kScreenA));
            const QString other = world.pushWindow(QStringLiteral("other"), app, QRect(100, 100, 800, 600));
            world.showOnDesktops(QStringLiteral("other"), app, {2});
            world.openAutotileWindow(other, kScreenA);
            snapOnDesktop2();
        }
        QVERIFY(!tiles->isActiveOnScreen(kScreenA));
        QVERIFY(tiles->isWindowFloatingInAutotile(window));
        const auto placement = tiles->capturePlacement(window);
        QVERIFY(placement && !placement->slotFor(tiles->engineId()).isUserFloat());
    }

    // The user floats a window that two desktops show, and minimizes it. A visit to the other desktop does not make the
    // float one of the minimize, which would end when the window shows again.
    void minimizedUserFloatIsNoSuspension_data()
    {
        QTest::addColumn<bool>("isScrolling");
        QTest::newRow("tiling") << false;
        QTest::newRow("scrolling") << true;
    }
    void minimizedUserFloatIsNoSuspension()
    {
        QFETCH(bool, isScrolling);
        World world(1, 2);
        QVERIFY(world.start());
        world.assignTiling(kScreenA, isScrolling);
        auto* tracker = world.runtime->windowTracker();
        const QString app = QStringLiteral("org.example.app");
        const QString window = world.pushWindow(QStringLiteral("now"), app, QRect(100, 100, 800, 600));
        world.showOnDesktops(QStringLiteral("now"), app, {1, 2});
        world.openAutotileWindow(window, kScreenA);
        tracker->setWindowFloatingForScreen(window, kScreenA, true);
        const auto show = [&](int desktop) {
            tracker->screenDesktopChanged(kScreenA, desktop);
            QCoreApplication::processEvents();
            world.runtime->tilingService()->reconcileDesktopMemberships(kScreenA);
            QCoreApplication::processEvents();
        };
        show(2);
        show(1);
        world.showOnDesktops(QStringLiteral("now"), app, {1, 2}, /*isMinimized=*/true);
        QVERIFY(!tracker->service()->isSuspensionFloat(window));
        show(2);
        QVERIFY(tracker->service()->isWindowFloating(window));
        QVERIFY(!tracker->service()->isSuspensionFloat(window));
    }

    // A window on all desktops is alone on the screen, so desktop 1 holds the places of each desktop. It is minimized
    // while desktop 2 shows. When it shows again, it has its tile back on both desktops.
    void minimizedStickyWindow_getsItsTileBackOnEachDesktop_data()
    {
        QTest::addColumn<bool>("isScrolling");
        QTest::newRow("tiling") << false;
        QTest::newRow("scrolling") << true;
    }
    void minimizedStickyWindow_getsItsTileBackOnEachDesktop()
    {
        QFETCH(bool, isScrolling);
        World world(1, 2);
        QVERIFY(world.start());
        world.assignTiling(kScreenA, isScrolling);
        auto* const tracker = world.runtime->windowTracker();
        tracker->setMinimizeFloatPolicy(true, 0, 0);
        const PhosphorEngine::PlacementEngineBase* const engine = isScrolling
            ? static_cast<const PhosphorEngine::PlacementEngineBase*>(world.runtime->scrollEngine())
            : world.runtime->autotileEngine();
        const auto show = [&](int desktop) {
            tracker->screenDesktopChanged(kScreenA, desktop);
            QCoreApplication::processEvents();
        };
        const QString app = QStringLiteral("org.example.app");
        const QString both = QStringLiteral("both");
        const QString sticky = world.pushWindow(both, app, QRect(100, 100, 800, 600), 1, /*sticky=*/true);
        world.showWindow(both, app);
        world.openAutotileWindow(sticky, kScreenA);
        show(2);
        const QString second = world.pushWindow(QStringLiteral("second"), app, QRect(100, 100, 800, 600), 2);
        world.openAutotileWindow(second, kScreenA);
        world.showWindow(both, app, /*isMinimized=*/true);
        QCoreApplication::processEvents();
        show(1);
        const PhosphorEngine::IPlacementState* const own = engine->stateForContext(kScreenA, 2, QString());
        const PhosphorEngine::IPlacementState* const inView = engine->stateForContext(kScreenA, 1, QString());
        QVERIFY(own && inView && own != inView);
        QVERIFY(own->containsWindow(second) && !own->isFloating(second));
        QVERIFY(!inView->containsWindow(second));
        QVERIFY(own->isFloating(sticky) && inView->isFloating(sticky));

        world.showWindow(both, app);
        QCoreApplication::processEvents();
        QVERIFY(inView->containsWindow(sticky) && !inView->isFloating(sticky));
        QVERIFY(own->containsWindow(sticky) && !own->isFloating(sticky));
    }

    // A window on all desktops is alone on the screen. The user floats another window on desktop 2. After the return to
    // desktop 1, the record tells of the float on desktop 2 only.
    void floatOfTheUser_staysInTheRecordOfItsDesktop_data()
    {
        QTest::addColumn<bool>("isScrolling");
        QTest::newRow("tiling") << false;
        QTest::newRow("scrolling") << true;
    }
    void floatOfTheUser_staysInTheRecordOfItsDesktop()
    {
        QFETCH(bool, isScrolling);
        World world(1, 2);
        QVERIFY(world.start());
        world.assignTiling(kScreenA, isScrolling);
        auto* const tracker = world.runtime->windowTracker();
        const QString app = QStringLiteral("org.example.app");
        const QString both = QStringLiteral("both");
        const QString sticky = world.pushWindow(both, app, QRect(100, 100, 800, 600), 1, /*sticky=*/true);
        world.showWindow(both, app);
        world.openAutotileWindow(sticky, kScreenA);
        tracker->screenDesktopChanged(kScreenA, 2);
        QCoreApplication::processEvents();
        const QString second = world.pushWindow(QStringLiteral("second"), app, QRect(100, 100, 800, 600), 2);
        world.openAutotileWindow(second, kScreenA);
        tracker->setWindowFloatingForScreen(second, kScreenA, true);
        QCoreApplication::processEvents();
        tracker->screenDesktopChanged(kScreenA, 1);
        QCoreApplication::processEvents();
        const auto record = tracker->service()->placementStore().peekExact(second);
        QVERIFY(record);
        const PhosphorEngine::EngineSlot slot = record->slotFor(
            isScrolling ? world.runtime->scrollEngine()->engineId() : world.runtime->autotileEngine()->engineId());
        const auto own = slot.placeIn({2, QString()});
        QVERIFY(own && own->isFloatOfUser());
        QVERIFY(!slot.placeIn({1, QString()}));
    }

    // The user floats a window on desktop 2. On desktop 1 it is a tile that goes over the limit. So it is a tile on
    // desktop 3 too, over the limit again, and the float on desktop 2 stays that of the user.
    void overflowLeavesTheUserFloatOfAnotherDesktop()
    {
        World world(1, 3);
        QVERIFY(world.start());
        world.runtime->settings()->setAutotileMaxWindows(2);
        world.assignTiling(kScreenA, false);
        auto* tracker = world.runtime->windowTracker();
        auto* tiles = world.autotile();
        const QString app = QStringLiteral("org.example.app");
        const QString first = world.pushWindow(QStringLiteral("first"), app, QRect(100, 100, 800, 600));
        world.showWindow(QStringLiteral("first"), app);
        world.openAutotileWindow(first, kScreenA);
        const QString window = world.pushWindow(QStringLiteral("now"), app, QRect(100, 100, 800, 600));
        world.showOnDesktops(QStringLiteral("now"), app, {1, 2});
        world.openAutotileWindow(window, kScreenA);
        const auto show = [&](int desktop) {
            tracker->screenDesktopChanged(kScreenA, desktop);
            QCoreApplication::processEvents();
            world.runtime->tilingService()->reconcileDesktopMemberships(kScreenA);
            QCoreApplication::processEvents();
        };
        show(2);
        tracker->setWindowFloatingForScreen(window, kScreenA, true);
        show(1);
        QVERIFY(tiles->isWindowTiled(window));
        world.runtime->settings()->setAutotileMaxWindows(1);
        QCoreApplication::processEvents();
        QTRY_VERIFY(tiles->isWindowFloatingInAutotile(window));
        // Desktop 3 has no room, so the overflow does not end there.
        show(3);
        const QString third = world.pushWindow(QStringLiteral("third"), app, QRect(100, 100, 800, 600), 3);
        world.openAutotileWindow(third, kScreenA);
        QVERIFY(tiles->isWindowTiled(third));
        world.showOnDesktops(QStringLiteral("now"), app, {1, 2, 3});
        QCoreApplication::processEvents();
        QVERIFY(tiles->isWindowFloatingInAutotile(window));
        const auto placement = tiles->capturePlacement(window);
        QVERIFY(placement);
        const PhosphorEngine::EngineSlot slot = placement->slotFor(tiles->engineId());
        QCOMPARE(slot.state, QString(PhosphorEngine::WindowPlacement::stateTiled()));
        const QHash<PhosphorEngine::DesktopContext, PhosphorEngine::DesktopPlace> floats{{{1, QString()}, false},
                                                                                         {{2, QString()}, true},
                                                                                         {{3, QString()}, false}};
        QCOMPARE(slot.placeByContext, floats);
    }

    // A visit to a screen that snaps ends the verdict of the engine that the window left.
    void engineFloatEndsOnASnappingScreen()
    {
        World world(2, 2);
        QVERIFY(world.start());
        world.assignTiling(kScreenA, true);
        world.assignTwoZoneSnapping(kScreenB);
        auto* tracker = world.runtime->windowTracker();
        const QString app = QStringLiteral("org.example.app");
        const QString window = world.pushWindow(QStringLiteral("now"), app, QRect(100, 100, 800, 600));
        world.showWindow(QStringLiteral("now"), app);
        world.runtime->tilingService()->windowOpened(window, kScreenA, 4000, 0);
        QCoreApplication::processEvents();
        QVERIFY(tracker->service()->isWindowFloating(window));

        world.runtime->tilingService()->releaseWindowTracking(window);
        tracker->windowCrossedScreens(window, kScreenA, kScreenB);
        QCoreApplication::processEvents();
        tracker->setFrameGeometry(window, 100, 100, 800, 600);
        // The host floats the window on the tiling screen without an open there.
        world.assignTiling(kScreenA, false);
        tracker->setWindowFloatingForScreen(window, kScreenA, true);
        QCoreApplication::processEvents();
        const auto rec = tracker->service()->placementStore().peekExact(window);
        QVERIFY(rec);
        QVERIFY(rec->slotFor(QString(PhosphorEngine::WindowPlacement::autotileEngineId())).isUserFloat());
    }

    /// A window that comes from tiling or scrolling and was never in a zone of snapping counts as a new one there. It
    /// gets the first free zone where new windows do, whichever way it comes.
    void aWindowNewToSnappingGetsAFreeZone_data()
    {
        QTest::addColumn<bool>("isScrolling");
        QTest::addColumn<QString>("how");
        QTest::addColumn<QString>("what");
        QTest::addColumn<int>("zoneNumber"); // 0 is no zone.
        const QList<std::pair<const char*, int>> cases{
            {"new", 1},
            {"new, a sticky window", 1},
            {"option off", 0},
            {"zone rule", 2},
            {"float rule", 0},
            {"user float", 0},
            {"a zone before", 2},
            {"zone 1 is kept", 2},
            {"no free zone", 0},
            {"a float in tiling", 0},
            {"the option of the layout", 1},
            {"a sticky window that is ignored", 0},
            {"an automatic float before", 1},
            {"no free zone, last zone on", 2},
        };
        for (const bool isScrolling : {false, true}) {
            for (const char* const how : {"key", "choice", "open again"}) {
                for (const auto& [what, zoneNumber] : cases) {
                    QTest::addRow("%s, %s, %s", isScrolling ? "scrolling" : "autotile", how, what)
                        << isScrolling << QString::fromLatin1(how) << QString::fromLatin1(what) << zoneNumber;
                }
            }
        }
    }
    void aWindowNewToSnappingGetsAFreeZone()
    {
        using Mode = PhosphorZones::AssignmentEntry::Mode;
        using PhosphorEngine::WindowPlacement;
        QFETCH(const bool, isScrolling);
        QFETCH(const QString, how);
        QFETCH(const QString, what);
        QFETCH(int, zoneNumber);
        World world(1, 1);
        QVERIFY(world.start());
        const bool isLayoutOption = what == QStringLiteral("the option of the layout");
        PhosphorZones::Layout* const layout = world.assignTwoZoneSnapping(kScreenA);
        const auto zone = [&](int number) {
            return layout->zoneByNumber(number)->id().toString();
        };
        auto* const tracker = world.runtime->windowTracker();
        auto* const snapping = world.runtime->snapService();
        const Mode tilingMode = isScrolling ? Mode::Scrolling : Mode::Autotile;
        const auto choose = [&](Mode mode) {
            QVERIFY(
                world.runtime->layoutService()->chooseMode(kScreenA, 1, QString(), static_cast<int>(mode),
                                                           mode == Mode::Autotile ? QStringLiteral("bsp") : QString()));
            QCoreApplication::processEvents();
        };
        const QString app = QStringLiteral("org.example.routed");
        const bool isIgnored = what == QStringLiteral("a sticky window that is ignored");
        const bool isSticky = isIgnored || what == QStringLiteral("new, a sticky window");
        const auto push = [&](const QString& id, const QString& appId) {
            const QString window = world.pushWindow(id, appId, QRect(100, 100, 800, 600), 1, isSticky);
            world.showWindow(id, appId);
            return window;
        };
        if (what == QStringLiteral("zone rule")) {
            QVERIFY(world.addRule(QString(PhosphorEngineRules::ActionType::SnapToZone),
                                  {{QString(PhosphorEngineRules::ActionParam::Zones), QJsonArray{2}}}));
        } else if (what == QStringLiteral("float rule")) {
            QVERIFY(world.addRule(QString(PhosphorEngineRules::ActionType::Float), {}));
        }

        // What was in snapping before the screen tiled.
        const bool wasThere = what == QStringLiteral("user float") || what == QStringLiteral("a zone before");
        QString window = push(QStringLiteral("now"), app);
        if (wasThere) {
            world.openSnapWindow(window, kScreenA);
            snapping->windowSnapped(window, zone(2), kScreenA);
            if (what == QStringLiteral("user float")) {
                tracker->setWindowFloatingForScreen(window, kScreenA, true);
            }
        }
        // Snapping floated it by itself. That is no place at a change of the mode, but it is one for the next open.
        if (what == QStringLiteral("an automatic float before")) {
            world.openSnapWindow(window, kScreenA);
            QVERIFY(tracker->isWindowFloating(window));
            zoneNumber = how == QStringLiteral("open again") ? 0 : zoneNumber;
        }
        const bool usesLastZone = what == QStringLiteral("no free zone, last zone on");
        if (usesLastZone) {
            // The user snapped another window of the app, so the last used zone counts for it.
            const QString older = push(QStringLiteral("older"), app);
            world.openSnapWindow(older, kScreenA);
            snapping->windowSnapped(older, zone(2), kScreenA);
            snapping->recordSnapIntent(older, /*wasUserInitiated=*/true);
        }
        QStringList others;
        const int otherCount = what == QStringLiteral("zone 1 is kept") ? 1
            : what.startsWith(QStringLiteral("no free zone"))           ? 2
                                                                        : 0;
        for (int i = 1; i <= otherCount; ++i) {
            others.append(push(QStringLiteral("other%1").arg(i), QStringLiteral("org.example.other%1").arg(i)));
            world.openSnapWindow(others.last(), kScreenA);
            snapping->windowSnapped(others.last(), zone(i), kScreenA);
        }
        choose(tilingMode);
        world.openAutotileWindow(window, kScreenA);
        for (const QString& other : std::as_const(others)) {
            world.openAutotileWindow(other, kScreenA);
        }
        if (what == QStringLiteral("a float in tiling")) {
            tracker->setWindowFloatingForScreen(window, kScreenA, true);
        }
        world.runtime->settings()->setAutoAssignAllLayouts(what != QStringLiteral("option off") && !isLayoutOption);
        layout->setAutoAssign(isLayoutOption);
        world.runtime->settings()->setMoveNewWindowsToLastZone(usesLastZone);
        if (isIgnored) {
            world.runtime->settings()->setSnappingStickyWindowHandling(PhosphorEngine::StickyWindowHandling::IgnoreAll);
        }
        QCoreApplication::processEvents();
        const bool floatsInTiling = what == QStringLiteral("a float in tiling") || what == QStringLiteral("float rule");
        const PhosphorEngine::PlacementEngineBase* const tiling =
            isScrolling ? world.runtime->scrollEngine() : world.runtime->autotileEngine();
        QVERIFY(isIn(tiling, kScreenA, window, floatsInTiling));
        QCOMPARE(tracker->service()->zoneForWindow(window).isEmpty(), what != QStringLiteral("a zone before"));

        if (how == QStringLiteral("key")) {
            if (isScrolling) {
                tracker->cursorScreenChanged(kScreenA);
                Q_EMIT world.runtime->shortcutManager()->toggleAutotileRequested();
            } else {
                QVERIFY(world.runtime->controlService()->toggleAutotileForScreen(kScreenA).has_value());
            }
            QCoreApplication::processEvents();
        } else if (how == QStringLiteral("choice")) {
            choose(Mode::Snapping);
        } else {
            tracker->captureWindowPlacement(window, kScreenA, /*fromStateChange=*/true);
            QVERIFY(tracker->service()->placementStore().peekExact(window));
            world.runtime->tilingService()->windowClosed(window);
            tracker->windowClosed(window, kScreenA);
            QVERIFY(tracker->service()->placementStore().peekExact(window));
            choose(Mode::Snapping);
            window = push(QStringLiteral("again"), app);
            world.openSnapWindow(window, kScreenA, isSticky);
        }
        QCOMPARE(world.runtime->layoutManager()->modeForScreen(kScreenA, 1, QString()), Mode::Snapping);
        QCOMPARE(tracker->service()->zoneForWindow(window), zoneNumber > 0 ? zone(zoneNumber) : QString());
        for (int i = 1; i <= otherCount; ++i) {
            QCOMPARE(tracker->service()->zoneForWindow(others.at(i - 1)), zone(i));
        }
    }

    /// Three new ones take the two zones in their order, and the last one floats. That holds for each way
    /// to snapping, also for a desktop out of view.
    void theWindowsNewToSnappingShareTheFreeZones_data()
    {
        QTest::addColumn<bool>("isScrolling");
        QTest::addColumn<QString>("how");
        for (const bool isScrolling : {false, true}) {
            for (const char* const how : {"key", "choice", "a layout", "mode off", "a desktop out of view"}) {
                QTest::addRow("%s, %s", isScrolling ? "scrolling" : "autotile", how)
                    << isScrolling << QString::fromLatin1(how);
            }
        }
    }
    void theWindowsNewToSnappingShareTheFreeZones()
    {
        using Mode = PhosphorZones::AssignmentEntry::Mode;
        QFETCH(const bool, isScrolling);
        QFETCH(const QString, how);
        World world(1, 2);
        QVERIFY(world.start());
        const PhosphorZones::Layout* const layout = world.assignTwoZoneSnapping(kScreenA);
        auto* const tracker = world.runtime->windowTracker();
        auto* const settings = world.runtime->settings();
        const Mode tilingMode = isScrolling ? Mode::Scrolling : Mode::Autotile;
        const bool isHidden = how == QStringLiteral("a desktop out of view");
        const auto choose = [&](Mode mode, const QString& layoutId = {}) {
            QVERIFY(
                world.runtime->layoutService()->chooseMode(kScreenA, 1, QString(), static_cast<int>(mode), layoutId));
            QCoreApplication::processEvents();
        };
        choose(tilingMode, isScrolling ? QString() : QStringLiteral("bsp"));
        settings->setAutoAssignAllLayouts(true);
        const auto freeOf = [](int number) {
            return QRect(100 * number, 100, 800, 600);
        };
        QStringList windows;
        for (int i = 1; i <= 3; ++i) {
            const QString id = QStringLiteral("window%1").arg(i);
            const QString app = QStringLiteral("org.example.") + id;
            windows.append(world.pushWindow(id, app, freeOf(i)));
            world.showWindow(id, app);
            tracker->service()->recordFreeGeometry(windows.last(), kScreenA, freeOf(i), true);
            world.openAutotileWindow(windows.last(), kScreenA);
        }
        const QStringList order = (isScrolling ? world.runtime->scrollEngine() : world.runtime->autotileEngine())
                                      ->managedWindowOrder({kScreenA, 1, QString()});
        QCOMPARE(order.size(), 3);
        if (isHidden) {
            tracker->screenDesktopChanged(kScreenA, 2);
            QCoreApplication::processEvents();
        }
        if (how == QStringLiteral("key") && isScrolling) {
            tracker->cursorScreenChanged(kScreenA);
            Q_EMIT world.runtime->shortcutManager()->toggleAutotileRequested();
        } else if (how == QStringLiteral("key")) {
            QVERIFY(world.runtime->controlService()->toggleAutotileForScreen(kScreenA).has_value());
        } else if (how == QStringLiteral("a layout")) {
            choose(Mode::Snapping, layout->id().toString());
        } else if (how == QStringLiteral("mode off") && isScrolling) {
            settings->setScrollingEnabled(false);
        } else if (how == QStringLiteral("mode off")) {
            settings->setAutotileEnabled(false);
        } else {
            choose(Mode::Snapping);
        }
        QCoreApplication::processEvents();
        for (int i = 0; i < 2; ++i) {
            const QString zone = layout->zoneByNumber(i + 1)->id().toString();
            QTRY_COMPARE(tracker->service()->zoneForWindow(order.at(i)), zone);
        }
        QVERIFY(tracker->service()->zoneForWindow(order.at(2)).isEmpty());
        QTRY_VERIFY(tracker->isWindowFloating(order.at(2)));
        // The windows in the zones keep their free place for a float later.
        for (const QString& window : order.first(2)) {
            const auto record = tracker->service()->placementStore().peekExact(window);
            QVERIFY(record);
            QCOMPARE(record->freeGeometryFor(kScreenA), freeOf(int(windows.indexOf(window)) + 1));
        }
    }

    /// One save gives two monitors their snapping back. The second one does not take the zone of the first one away.
    void eachMonitorOfOneSaveGivesItsNewWindowAZone_data()
    {
        QTest::addColumn<bool>("isScrolling");
        QTest::newRow("autotile") << false;
        QTest::newRow("scrolling") << true;
    }
    void eachMonitorOfOneSaveGivesItsNewWindowAZone()
    {
        QFETCH(const bool, isScrolling);
        World world(2, 1);
        QVERIFY(world.start());
        QList<PhosphorZones::LayoutRegistry::AssignmentUpdate> updates;
        QStringList windows;
        QStringList zones;
        for (const QString& screen : {kScreenA, kScreenB}) {
            const PhosphorZones::Layout* const layout = world.assignTwoZoneSnapping(screen);
            zones.append(layout->zoneByNumber(1)->id().toString());
            PhosphorZones::LayoutRegistry::AssignmentUpdate update;
            update.screenId = screen;
            update.entry.mode = PhosphorZones::AssignmentEntry::Snapping;
            update.entry.snappingLayout = layout->id().toString();
            updates.append(update);
        }
        world.runtime->settings()->setAutoAssignAllLayouts(true);
        for (const QString& screen : {kScreenA, kScreenB}) {
            world.assignTiling(screen, isScrolling);
            const QString id = QStringLiteral("window%1").arg(windows.size());
            const QString app = QStringLiteral("org.example.") + id;
            windows.append(world.pushWindow(id, app, QRect(screen == kScreenA ? 100 : 2700, 100, 800, 600)));
            world.showWindow(id, app);
            world.openAutotileWindow(windows.last(), screen);
        }
        QVERIFY(world.runtime->layoutService()->applyAssignmentUpdates(updates, /*sessionOnly=*/false));
        QCoreApplication::processEvents();
        for (int i = 0; i < windows.size(); ++i) {
            QCOMPARE(world.runtime->windowTracker()->service()->zoneForWindow(windows.at(i)), zones.at(i));
        }
    }

    /// Two windows had a zone, and the screen gets another layout while it tiles. The key of
    /// autotile gives them the zones in their order, so a new window gets none that they need.
    void aNewWindowWaitsForTheWindowsOfAnotherLayout_data()
    {
        QTest::addColumn<int>("secondZone");
        QTest::addColumn<bool>("isScrolling");
        QTest::addColumn<QString>("how");
        for (const bool isScrolling : {false, true}) {
            for (const char* const how : {"key", "choice", "a layout", "mode off"}) {
                for (const int secondZone : {3, 1}) {
                    QTest::addRow("%s, %s, %s", isScrolling ? "scrolling" : "autotile", how,
                                  secondZone == 3 ? "a zone that the new layout does not have" : "both in one zone")
                        << secondZone << isScrolling << QString::fromLatin1(how);
                }
            }
        }
    }
    void aNewWindowWaitsForTheWindowsOfAnotherLayout()
    {
        using Mode = PhosphorZones::AssignmentEntry::Mode;
        QFETCH(const int, secondZone);
        QFETCH(const bool, isScrolling);
        QFETCH(const QString, how);
        const bool isInTileOrder = !isScrolling && how == QStringLiteral("key");
        World world(1, 1);
        QVERIFY(world.start());
        const PhosphorZones::Layout* const now = world.assignTwoZoneSnapping(kScreenA);
        PhosphorZones::Layout* const older = world.assignTwoZoneSnapping(kScreenA);
        auto* const third = new PhosphorZones::Zone(older);
        third->setZoneNumber(3);
        third->setRelativeGeometry(QRectF(0.25, 0.25, 0.5, 0.5));
        older->addZone(third);
        QStringList windows;
        for (const int number : {1, secondZone, 0}) {
            const QString id = QStringLiteral("window%1").arg(windows.size());
            const QString app = QStringLiteral("org.example.") + id;
            windows.append(world.pushWindow(id, app, QRect(100, 100, 800, 600)));
            world.showWindow(id, app);
            world.runtime->windowTracker()->service()->recordFreeGeometry(windows.last(), kScreenA,
                                                                          QRect(100, 100, 800, 600), true);
            if (number > 0) {
                world.openSnapWindow(windows.last(), kScreenA);
                world.runtime->snapService()->windowSnapped(windows.last(),
                                                            older->zoneByNumber(number)->id().toString(), kScreenA);
            }
        }
        const auto tileOver = [&](const PhosphorZones::Layout* layout) {
            PhosphorZones::AssignmentEntry entry;
            entry.mode = isScrolling ? Mode::Scrolling : Mode::Autotile;
            entry.snappingLayout = layout->id().toString();
            entry.tilingAlgorithm = QStringLiteral("bsp");
            const bool isSaved =
                world.runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 0, QString(), entry);
            QCoreApplication::processEvents();
            return isSaved;
        };
        QVERIFY(tileOver(older));
        for (const QString& window : std::as_const(windows)) {
            world.openAutotileWindow(window, kScreenA);
        }
        QVERIFY(tileOver(now));
        // Turning scrolling off keeps the Scrolling rule, so layoutForScreen() falls back to defaultLayout().
        // Set the default layout to now so the layout directory watcher cannot reorder the fallback to older.
        world.runtime->settings()->setDefaultLayoutId(now->id().toString());
        world.runtime->settings()->setAutoAssignAllLayouts(true);
        QCoreApplication::processEvents();
        if (how == QStringLiteral("key") && isScrolling) {
            world.runtime->windowTracker()->cursorScreenChanged(kScreenA);
            Q_EMIT world.runtime->shortcutManager()->toggleAutotileRequested();
        } else if (how == QStringLiteral("key")) {
            QVERIFY(world.runtime->controlService()->toggleAutotileForScreen(kScreenA).has_value());
        } else if (how == QStringLiteral("mode off") && isScrolling) {
            world.runtime->settings()->setScrollingEnabled(false);
        } else if (how == QStringLiteral("mode off")) {
            world.runtime->settings()->setAutotileEnabled(false);
        } else {
            const QString layoutId = how == QStringLiteral("a layout") ? now->id().toString() : QString();
            QVERIFY(world.runtime->layoutService()
                        ->chooseMode(kScreenA, 1, QString(), static_cast<int>(Mode::Snapping), layoutId)
                        .has_value());
        }
        QCoreApplication::processEvents();
        QVERIFY(world.snap()->isActiveOnScreen(kScreenA));
        const auto* const service = world.runtime->windowTracker()->service();
        const QString first = service->zoneForWindow(windows.at(0));
        const QString second = service->zoneForWindow(windows.at(1));
        QVERIFY(PhosphorZones::LayoutUtils::layoutHoldsZones(now, {first}));
        if (!isInTileOrder) {
            // These ways go by the number of the zone only, so zone 2 is free.
            QCOMPARE(first, now->zoneByNumber(1)->id().toString());
            QVERIFY2(second != third->id().toString(), "The window keeps its zone of the older layout.");
            QCOMPARE(second, secondZone == 1 ? first : QString());
            QCOMPARE(service->zoneForWindow(windows.at(2)), now->zoneByNumber(2)->id().toString());
            return;
        }
        QVERIFY(PhosphorZones::LayoutUtils::layoutHoldsZones(now, {second}));
        QVERIFY(first != second);
        QCOMPARE(service->zoneForWindow(windows.at(2)), QString());
    }

    /// A free window becomes a tile, and then its monitor goes back to snapping by the mode key or by a choice of the
    /// layout. It gets its free position back, one time.
    void aFreeTileGetsItsPositionBack_data()
    {
        QTest::addColumn<bool>("isScrolling");
        QTest::addColumn<bool>("isByKey");
        QTest::addColumn<bool>("isNew");
        QTest::addColumn<bool>("isMinimized");
        QTest::addColumn<QRect>("recorded");
        QTest::addColumn<QList<QRect>>("expected");
        const QList places{kOlderFree};
        for (const bool isNew : {false, true}) {
            const char* const what = isNew ? "a new window" : "a window that snapping had";
            QTest::addRow("autotile, a choice, %s", what) << false << false << isNew << false << kOlderFree << places;
            QTest::addRow("autotile, the key, %s", what) << false << true << isNew << false << kOlderFree << places;
            QTest::addRow("scrolling, a choice, %s", what) << true << false << isNew << false << kOlderFree << places;
        }
        for (const bool isByKey : {false, true}) {
            QTest::addRow("minimized, %s", isByKey ? "the key" : "a choice")
                << false << isByKey << true << true << kOlderFree << places;
            // An older record can have a position of the other monitor. The window does not go there.
            for (const bool isScrolling : {false, true}) {
                if (!isByKey || !isScrolling) {
                    QTest::addRow("a position elsewhere, %s, %s", isScrolling ? "scrolling" : "autotile",
                                  isByKey ? "the key" : "a choice")
                        << isScrolling << isByKey << true << false << QRect(2700, 200, 700, 500) << QList<QRect>{};
                }
            }
        }
    }
    void aFreeTileGetsItsPositionBack()
    {
        using Mode = PhosphorZones::AssignmentEntry::Mode;
        QFETCH(const bool, isScrolling);
        QFETCH(const bool, isByKey);
        QFETCH(const bool, isNew);
        QFETCH(const bool, isMinimized);
        QFETCH(const QRect, recorded);
        QFETCH(const QList<QRect>, expected);
        World world(2, 1);
        QVERIFY(world.start());
        const QString layout = world.assignTwoZoneSnapping(kScreenA)->id().toString();
        const QString app = QStringLiteral("org.example.free");
        const QString window = world.pushWindow(QStringLiteral("now"), app, kOlderFree);
        world.showWindow(QStringLiteral("now"), app);
        if (!isNew) {
            world.openSnapWindow(window, kScreenA);
            QCOMPARE(world.runtime->windowTracker()->service()->zoneForWindow(window), QString());
        }
        world.runtime->windowTracker()->service()->recordFreeGeometry(window, kScreenA, kOlderFree, true);
        const auto choose = [&](Mode mode, const QString& id) {
            const auto chosen =
                world.runtime->layoutService()->chooseMode(kScreenA, 1, QString(), static_cast<int>(mode), id);
            QCoreApplication::processEvents();
            return chosen.has_value();
        };
        QVERIFY(
            choose(isScrolling ? Mode::Scrolling : Mode::Autotile, isScrolling ? QString() : QStringLiteral("bsp")));
        world.openAutotileWindow(window, kScreenA);
        const PhosphorEngine::PlacementEngineBase* const engine = isScrolling
            ? static_cast<const PhosphorEngine::PlacementEngineBase*>(world.runtime->scrollEngine())
            : world.runtime->autotileEngine();
        QVERIFY(isIn(engine, kScreenA, window, /*isFloating=*/false));
        // The service refuses a position of another monitor now, so it goes into the store itself.
        auto& store = world.runtime->windowTracker()->service()->placementStore();
        auto record = store.peekExact(window);
        QVERIFY(record.has_value());
        record->freeGeometryByScreen.insert(kScreenA, recorded);
        store.record(*record);
        QCOMPARE(store.peekExact(window)->freeGeometryFor(kScreenA), recorded);
        if (isMinimized) {
            // The minimize floats the tile. That is no float of the user.
            world.runtime->windowTracker()->setMinimizeFloatPolicy(true, 0, 0);
            world.showWindow(QStringLiteral("now"), app, true);
            QCoreApplication::processEvents();
        }
        QSignalSpy moves(world.snap(), &PhosphorSnapEngine::SnapEngine::resnapToNewLayoutRequested);
        if (isByKey) {
            QVERIFY(world.runtime->controlService()->toggleAutotileForScreen(kScreenA).has_value());
            QCoreApplication::processEvents();
        } else {
            QVERIFY(choose(Mode::Snapping, layout));
        }
        QCOMPARE(targetsOf(moves, window), expected);
    }

    /// The user splits a tiling monitor, or ends the split. The new screens tile, so nothing gives the window a
    /// position or a zone of snapping. When they snap, a column goes to its free position.
    void aSplitGivesTheWindowToTheNewScreens_data()
    {
        using Mode = PhosphorZones::AssignmentEntry::Mode;
        QTest::addColumn<Mode>("tiling");
        QTest::addColumn<QString>("what");
        QTest::addColumn<bool>("isEnd");
        QTest::addColumn<QList<Mode>>("modesAfter");
        QTest::addColumn<bool>("goesFree");
        for (const Mode tiling : {Mode::Autotile, Mode::Scrolling}) {
            const bool isScrolling = tiling == Mode::Scrolling;
            const char* const name = isScrolling ? "scrolling" : "autotile";
            for (const bool isEnd : {false, true}) {
                const char* const change = isEnd ? "the end of a split" : "a split";
                for (const char* const what : {"a new window", "it was free in snapping", "automatic zones"}) {
                    QTest::addRow("%s, %s, %s", name, change, what)
                        << tiling << QString::fromLatin1(what) << isEnd << QList<Mode>{tiling, tiling} << false;
                }
                const Mode other = isScrolling ? Mode::Autotile : Mode::Scrolling;
                QTest::addRow("%s, %s, a float, the new screens tile in the other way", name, change)
                    << tiling << QStringLiteral("a float") << isEnd << QList<Mode>{other, other} << false;
            }
        }
        const Mode scrolling = Mode::Scrolling;
        const Mode snapping = Mode::Snapping;
        const QString isNew = QStringLiteral("a new window");
        QTest::newRow("scrolling, the new screens snap")
            << scrolling << isNew << false << QList<Mode>{snapping, snapping} << true;
        QTest::newRow("scrolling, the end of a split, the monitor snaps")
            << scrolling << isNew << true << QList<Mode>{snapping} << true;
        QTest::newRow("scrolling, only the part of the window tiles")
            << scrolling << isNew << false << QList<Mode>{scrolling, snapping} << false;
        QTest::newRow("scrolling, only the other part tiles")
            << scrolling << isNew << false << QList<Mode>{snapping, scrolling} << true;
        QTest::newRow("scrolling, out of view, only one part tiles")
            << scrolling << QStringLiteral("out of view") << false << QList<Mode>{snapping, scrolling} << false;
    }
    void aSplitGivesTheWindowToTheNewScreens()
    {
        using Mode = PhosphorZones::AssignmentEntry::Mode;
        QFETCH(const Mode, tiling);
        QFETCH(const QString, what);
        QFETCH(const bool, isEnd);
        QFETCH(const QList<Mode>, modesAfter);
        QFETCH(const bool, goesFree);
        World world(1, 1);
        QVERIFY(world.start());
        const QString layout = world.assignTwoZoneSnapping(kScreenA)->id().toString();
        const auto choose = [&](const QString& screenId, Mode mode) {
            PhosphorZones::AssignmentEntry entry;
            entry.mode = mode;
            entry.snappingLayout = layout;
            entry.tilingAlgorithm = QStringLiteral("bsp");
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
        PhosphorScreens::VirtualScreenConfig whole;
        whole.physicalScreenId = kScreenA;
        const auto showSplit = [&](bool isSplit) {
            QVERIFY(world.runtime->settings()->setVirtualScreenConfig(kScreenA, isSplit ? split : whole));
            QTRY_COMPARE(world.runtime->screenManager()->effectiveScreenIds(), isSplit ? parts : QStringList{kScreenA});
            QCoreApplication::processEvents();
        };
        showSplit(isEnd);
        const QString before = isEnd ? parts.constFirst() : kScreenA;
        const QStringList after = isEnd ? QStringList{kScreenA} : parts;
        for (qsizetype i = 0; i < after.size(); ++i) {
            choose(after.at(i), modesAfter.at(i));
        }
        const QString app = QStringLiteral("org.example.free");
        const QString window = world.pushWindow(QStringLiteral("now"), app, kOlderFree);
        world.showWindow(QStringLiteral("now"), app);
        auto* const service = world.runtime->windowTracker()->service();
        // The service refuses the position of a window that is a tile in view.
        choose(before, Mode::Snapping);
        service->recordFreeGeometry(window, before, kOlderFree, true);
        if (what == QStringLiteral("it was free in snapping")) {
            choose(before, tiling);
            world.openAutotileWindow(window, before);
            choose(before, Mode::Snapping);
            QVERIFY(world.snap()->isFloating(window));
        }
        service->recordFreeGeometry(window, before, kOlderFree, true);
        choose(before, tiling);
        world.openAutotileWindow(window, before);
        QCOMPARE(service->placementStore().peekExact(window)->freeGeometryFor(before), kOlderFree);
        const PhosphorEngine::PlacementEngineBase* const engine = tiling == Mode::Scrolling
            ? static_cast<const PhosphorEngine::PlacementEngineBase*>(world.runtime->scrollEngine())
            : world.runtime->autotileEngine();
        QVERIFY(isIn(engine, before, window, /*isFloating=*/false));
        if (what == QStringLiteral("automatic zones")) {
            world.runtime->settings()->setAutoAssignAllLayouts(true);
        }
        auto* const tracker = world.runtime->windowTracker();
        if (what == QStringLiteral("out of view")) {
            tracker->setFrameGeometry(window, kFrameBelow.x(), kFrameBelow.y(), kFrameBelow.width(),
                                      kFrameBelow.height());
        }
        const bool isFloat = what == QStringLiteral("a float");
        if (isFloat) {
            tracker->setWindowFloating(window, true);
            QVERIFY(isIn(engine, before, window, /*isFloating=*/true));
        }

        QSignalSpy moves(world.snap(), &PhosphorSnapEngine::SnapEngine::resnapToNewLayoutRequested);
        QSignalSpy told(tracker, &PhosphorEngineRuntime::WindowTracker::windowFloatingChanged);
        showSplit(!isEnd);
        QCOMPARE(targetsOf(moves, window), goesFree ? QList{kOlderFree} : QList<QRect>{});
        QCOMPARE(service->zonesForWindow(window), QStringList());
        // Snapping keeps its own float of a window that was free there.
        QCOMPARE(world.snap()->isFloating(window), goesFree || what == QStringLiteral("it was free in snapping"));
        // The clients hear of no float that the new screens do not have, and of the end of one.
        QList<bool> states;
        for (const QList<QVariant>& message : std::as_const(told)) {
            if (message.at(0).toString() == window) {
                states.append(message.at(1).toBool());
            }
        }
        if (!goesFree) {
            QCOMPARE(states, isFloat ? QList<bool>{false} : QList<bool>{});
        }
    }

    /// A tile that snapping never had is on a monitor with automatic zones. The user splits the monitor, or ends the
    /// split, and the new screens snap. The window gets a zone of the new screen where it is, and nothing names the
    /// screen that is gone.
    void aSplitGivesANewWindowAFreeZone_data()
    {
        QTest::addColumn<bool>("isScrolling");
        QTest::addColumn<bool>("isEnd");
        for (const bool isScrolling : {false, true}) {
            for (const bool isEnd : {false, true}) {
                QTest::addRow("%s, %s", isScrolling ? "scrolling" : "autotile",
                              isEnd ? "the end of a split" : "a split")
                    << isScrolling << isEnd;
            }
        }
    }
    void aSplitGivesANewWindowAFreeZone()
    {
        using Mode = PhosphorZones::AssignmentEntry::Mode;
        QFETCH(const bool, isScrolling);
        QFETCH(const bool, isEnd);
        World world(1, 1);
        QVERIFY(world.start());
        const QString layout = world.assignTwoZoneSnapping(kScreenA)->id().toString();
        world.runtime->settings()->setAutoAssignAllLayouts(true);
        const auto choose = [&](const QString& screenId, Mode mode) {
            PhosphorZones::AssignmentEntry entry;
            entry.mode = mode;
            entry.snappingLayout = layout;
            entry.tilingAlgorithm = QStringLiteral("bsp");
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
        PhosphorScreens::VirtualScreenConfig whole;
        whole.physicalScreenId = kScreenA;
        const auto showSplit = [&](bool isSplit) {
            QVERIFY(world.runtime->settings()->setVirtualScreenConfig(kScreenA, isSplit ? split : whole));
            QTRY_COMPARE(world.runtime->screenManager()->effectiveScreenIds(), isSplit ? parts : QStringList{kScreenA});
            QCoreApplication::processEvents();
        };
        showSplit(isEnd);
        const QString before = isEnd ? parts.constFirst() : kScreenA;
        const QStringList after = isEnd ? QStringList{kScreenA} : parts;
        for (const QString& screenId : after) {
            choose(screenId, Mode::Snapping);
        }
        choose(before, isScrolling ? Mode::Scrolling : Mode::Autotile);
        const QString app = QStringLiteral("org.example.free");
        const QString window = world.pushWindow(QStringLiteral("now"), app, kOlderFree);
        world.showWindow(QStringLiteral("now"), app);
        world.openAutotileWindow(window, before);
        auto* const service = world.runtime->windowTracker()->service();
        QSignalSpy moves(world.snap(), &PhosphorSnapEngine::SnapEngine::resnapToNewLayoutRequested);
        showSplit(!isEnd);
        QStringList named;
        for (const auto& move : std::as_const(moves)) {
            for (const PhosphorEngine::ZoneAssignmentEntry& entry :
                 PhosphorEngine::GeometryUtils::deserializeZoneAssignments(move.first().toString())) {
                named.append(entry.targetScreenId);
            }
        }
        QVERIFY2(!named.contains(before), qPrintable(named.join(QLatin1Char(' '))));
        // The client tells of its windows again on the new screens.
        world.openSnapWindow(window, after.constFirst());
        QCOMPARE(service->screenForWindow(window), after.constFirst());
        QCOMPARE(service->zonesForWindow(window).size(), 1);
    }

    /// The user floats the window on desktop 2. On desktop 1 it is a tile, and gets its free position when snapping
    /// takes over there. When it is past the tile limit there, it floats and stays where it is.
    void aTileBesideAFloatGetsItsPositionBack_data()
    {
        QTest::addColumn<bool>("isByKey");
        QTest::addColumn<bool>("isPastLimit");
        for (const bool isByKey : {false, true}) {
            for (const bool isPastLimit : {false, true}) {
                QTest::addRow("%s, %s", isByKey ? "the key" : "a choice", isPastLimit ? "past the limit" : "a tile")
                    << isByKey << isPastLimit;
            }
        }
    }
    void aTileBesideAFloatGetsItsPositionBack()
    {
        using Mode = PhosphorZones::AssignmentEntry::Mode;
        QFETCH(const bool, isByKey);
        QFETCH(const bool, isPastLimit);
        World world(1, 2);
        QVERIFY(world.start());
        const QString layout = world.assignTwoZoneSnapping(kScreenA)->id().toString();
        world.runtime->settings()->setAutotileMaxWindows(isPastLimit ? 1 : 4);
        world.runtime->settings()->setAutotileOverflowBehavior(AutotileOverflowBehavior::Float);
        auto* const tracker = world.runtime->windowTracker();
        QStringList windows;
        for (const QString& id : {QStringLiteral("first"), QStringLiteral("now")}) {
            const QString app = QStringLiteral("org.example.") + id;
            windows.append(world.pushWindow(id, app, kOlderFree));
            world.showOnDesktops(id, app, id == QStringLiteral("now") ? QVariantList{1, 2} : QVariantList{1});
            tracker->service()->recordFreeGeometry(windows.last(), kScreenA, kOlderFree, true);
        }
        const QString window = windows.last();
        const auto choose = [&](int desktop, Mode mode, const QString& id) {
            const auto chosen =
                world.runtime->layoutService()->chooseMode(kScreenA, desktop, QString(), static_cast<int>(mode), id);
            QCoreApplication::processEvents();
            return chosen.has_value();
        };
        QVERIFY(choose(1, Mode::Autotile, QStringLiteral("bsp")));
        QVERIFY(choose(2, Mode::Autotile, QStringLiteral("bsp")));
        world.openAutotileWindow(windows.first(), kScreenA);
        world.openAutotileWindow(window, kScreenA);
        const auto show = [&](int desktop) {
            tracker->screenDesktopChanged(kScreenA, desktop);
            QCoreApplication::processEvents();
            world.runtime->tilingService()->reconcileDesktopMemberships(kScreenA);
            QCoreApplication::processEvents();
        };
        show(2);
        tracker->setWindowFloatingForScreen(window, kScreenA, true);
        QCoreApplication::processEvents();
        QVERIFY(world.isAutotileFloating(kScreenA, window));
        show(1);
        QVERIFY(isIn(world.autotile(), kScreenA, window, /*isFloating=*/isPastLimit));
        tracker->setFrameGeometry(window, 900, 200, 700, 500);
        QSignalSpy moves(world.snap(), &PhosphorSnapEngine::SnapEngine::resnapToNewLayoutRequested);
        if (isByKey) {
            QVERIFY(world.runtime->controlService()->toggleAutotileForScreen(kScreenA).has_value());
            QCoreApplication::processEvents();
        } else {
            QVERIFY(choose(1, Mode::Snapping, layout));
        }
        QCOMPARE(targetsOf(moves, window), isPastLimit ? QList<QRect>{} : QList{kOlderFree});
        const auto* const beside = world.autotile()->stateForContext(kScreenA, 2, QString());
        QVERIFY(beside && beside->isFloating(window));
    }

    /// The user holds the window past the tile limit over the tiles, and that floats the last tile for the time. When
    /// snapping takes over then, the tile gets its free position and the held window stays with the user.
    void aTileThatADragFloatsGetsItsPositionBack_data()
    {
        QTest::addColumn<bool>("isByKey");
        QTest::newRow("a choice") << false;
        QTest::newRow("the key") << true;
    }
    void aTileThatADragFloatsGetsItsPositionBack()
    {
        using Mode = PhosphorZones::AssignmentEntry::Mode;
        QFETCH(const bool, isByKey);
        World world(1, 1);
        QVERIFY(world.start());
        const QString layout = world.assignTwoZoneSnapping(kScreenA)->id().toString();
        world.runtime->settings()->setAutotileMaxWindows(1);
        world.runtime->settings()->setAutotileOverflowBehavior(AutotileOverflowBehavior::Float);
        auto* const tracker = world.runtime->windowTracker();
        const auto choose = [&](Mode mode, const QString& id) {
            const auto chosen =
                world.runtime->layoutService()->chooseMode(kScreenA, 1, QString(), static_cast<int>(mode), id);
            QCoreApplication::processEvents();
            return chosen.has_value();
        };
        QStringList windows;
        for (const QString& id : {QStringLiteral("first"), QStringLiteral("now")}) {
            const QString app = QStringLiteral("org.example.") + id;
            windows.append(world.pushWindow(id, app, kOlderFree));
            world.showWindow(id, app);
            tracker->service()->recordFreeGeometry(windows.last(), kScreenA, kOlderFree, true);
        }
        QVERIFY(choose(Mode::Autotile, QStringLiteral("bsp")));
        for (const QString& window : std::as_const(windows)) {
            world.openAutotileWindow(window, kScreenA);
            tracker->setFrameGeometry(window, 900, 200, 700, 500);
        }
        const QString tile = windows.first();
        const QString held = windows.last();
        QVERIFY(isIn(world.autotile(), kScreenA, tile, /*isFloating=*/false));
        QVERIFY(isIn(world.autotile(), kScreenA, held, /*isFloating=*/true));
        world.autotile()->setInteractiveDragWindow(held);
        QVERIFY(world.autotile()->beginDragInsertPreview(held, kScreenA));
        QVERIFY(isIn(world.autotile(), kScreenA, tile, /*isFloating=*/true));

        QSignalSpy moves(world.snap(), &PhosphorSnapEngine::SnapEngine::resnapToNewLayoutRequested);
        if (isByKey) {
            QVERIFY(world.runtime->controlService()->toggleAutotileForScreen(kScreenA).has_value());
            QCoreApplication::processEvents();
        } else {
            QVERIFY(choose(Mode::Snapping, layout));
        }
        world.autotile()->setInteractiveDragWindow(QString());
        QCOMPARE(targetsOf(moves, tile), QList{kOlderFree});
        QCOMPARE(targetsOf(moves, held), QList<QRect>());
    }

    /// The window has a zone, and floats in one tiling mode. The user splits the monitor, or ends the split, and the
    /// new screens tile in the other mode or snap. The clients hear that the window floats no more, and a later move in
    /// snapping is kept.
    void aSplitEndsTheFloatOfAWindowWithAZone_data()
    {
        QTest::addColumn<bool>("isScrolling");
        QTest::addColumn<bool>("isEnd");
        QTest::addColumn<bool>("snapsAfter");
        for (const bool isScrolling : {false, true}) {
            for (const bool isEnd : {false, true}) {
                for (const bool snapsAfter : {false, true}) {
                    QTest::addRow("%s, %s, the new screens %s", isScrolling ? "scrolling" : "autotile",
                                  isEnd ? "the end of a split" : "a split", snapsAfter ? "snap" : "tile")
                        << isScrolling << isEnd << snapsAfter;
                }
            }
        }
    }
    void aSplitEndsTheFloatOfAWindowWithAZone()
    {
        using Mode = PhosphorZones::AssignmentEntry::Mode;
        QFETCH(const bool, isScrolling);
        QFETCH(const bool, isEnd);
        QFETCH(const bool, snapsAfter);
        World world(1, 1);
        QVERIFY(world.start());
        PhosphorZones::Layout* const zones = world.assignTwoZoneSnapping(kScreenA);
        const auto choose = [&](const QString& screenId, Mode mode) {
            PhosphorZones::AssignmentEntry entry;
            entry.mode = mode;
            entry.snappingLayout = zones->id().toString();
            entry.tilingAlgorithm = QStringLiteral("bsp");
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
        PhosphorScreens::VirtualScreenConfig whole;
        whole.physicalScreenId = kScreenA;
        const auto showSplit = [&](bool isSplit) {
            QVERIFY(world.runtime->settings()->setVirtualScreenConfig(kScreenA, isSplit ? split : whole));
            QTRY_COMPARE(world.runtime->screenManager()->effectiveScreenIds(), isSplit ? parts : QStringList{kScreenA});
            QCoreApplication::processEvents();
        };
        showSplit(isEnd);
        const QString before = isEnd ? parts.constFirst() : kScreenA;
        const QStringList after = isEnd ? QStringList{kScreenA} : parts;
        for (const QString& screenId : after) {
            choose(screenId, snapsAfter ? Mode::Snapping : isScrolling ? Mode::Autotile : Mode::Scrolling);
        }
        choose(before, Mode::Snapping);
        const QString app = QStringLiteral("org.example.zone");
        const QString window = world.pushWindow(QStringLiteral("now"), app, kOlderFree);
        world.showWindow(QStringLiteral("now"), app);
        const QString zone = zones->zones().constFirst()->id().toString();
        world.snap()->commitSnap(window, zone, before);
        QCOMPARE(world.runtime->windowTracker()->service()->zonesForWindow(window), QStringList{zone});

        PhosphorEngine::PlacementEngineBase* const scrolling = world.runtime->scrollEngine();
        PhosphorEngine::PlacementEngineBase* const autotile = world.runtime->autotileEngine();
        PhosphorEngine::PlacementEngineBase* const from = isScrolling ? scrolling : autotile;
        PhosphorEngine::PlacementEngineBase* const to = isScrolling ? autotile : scrolling;
        choose(before, isScrolling ? Mode::Scrolling : Mode::Autotile);
        world.openAutotileWindow(window, before);
        auto* const tracker = world.runtime->windowTracker();
        tracker->setWindowFloating(window, true);
        QVERIFY(isIn(from, before, window, /*isFloating=*/true));

        QSignalSpy told(tracker, &PhosphorEngineRuntime::WindowTracker::windowFloatingChanged);
        showSplit(!isEnd);
        // The client tells of its windows again on the new screens.
        if (snapsAfter) {
            world.openSnapWindow(window, after.constFirst());
            QCOMPARE(tracker->service()->zonesForWindow(window), QStringList{zone});
        } else {
            world.openAutotileWindow(window, after.constFirst());
            QVERIFY(isIn(to, after.constFirst(), window, /*isFloating=*/false));
        }
        QList<bool> states;
        for (const QList<QVariant>& message : std::as_const(told)) {
            if (message.at(0).toString() == window) {
                states.append(message.at(1).toBool());
            }
        }
        QCOMPARE(states, QList<bool>{false});

        // In snapping the user floats the window and moves it. After a visit to tiling it goes back there.
        choose(after.constFirst(), Mode::Snapping);
        tracker->setWindowFloating(window, true);
        const QRect moved(200, 250, 650, 450);
        tracker->setFrameGeometry(window, moved.x(), moved.y(), moved.width(), moved.height());
        QCoreApplication::processEvents();
        choose(after.constFirst(), isScrolling ? Mode::Autotile : Mode::Scrolling);
        world.openAutotileWindow(window, after.constFirst());
        QSignalSpy moves(world.snap(), &PhosphorSnapEngine::SnapEngine::resnapToNewLayoutRequested);
        choose(after.constFirst(), Mode::Snapping);
        QCOMPARE(targetsOf(moves, window), QList{moved});
    }

    /// A client can wait a moment after the restore of a minimized window before it ends the float of the minimize.
    /// When snapping takes over in that time, a tile gets its free position. So does a minimized tile. A window past
    /// the tile limit stays where it is.
    void aTileThatWasJustRestoredGetsItsPositionBack_data()
    {
        QTest::addColumn<bool>("isMinimized");
        QTest::addColumn<bool>("isPastLimit");
        for (const bool isMinimized : {false, true}) {
            for (const bool isPastLimit : {false, true}) {
                QTest::addRow("%s, %s", isMinimized ? "minimized" : "just restored",
                              isPastLimit ? "past the limit" : "a tile")
                    << isMinimized << isPastLimit;
            }
        }
    }
    void aTileThatWasJustRestoredGetsItsPositionBack()
    {
        using Mode = PhosphorZones::AssignmentEntry::Mode;
        QFETCH(const bool, isMinimized);
        QFETCH(const bool, isPastLimit);
        World world(1, 1);
        QVERIFY(world.start());
        const QString layout = world.assignTwoZoneSnapping(kScreenA)->id().toString();
        world.runtime->settings()->setAutotileMaxWindows(isPastLimit ? 1 : 4);
        world.runtime->settings()->setAutotileOverflowBehavior(AutotileOverflowBehavior::Float);
        auto* const tracker = world.runtime->windowTracker();
        tracker->setMinimizeFloatPolicy(true, 0, 60000);
        const auto choose = [&](Mode mode, const QString& id) {
            const auto chosen =
                world.runtime->layoutService()->chooseMode(kScreenA, 1, QString(), static_cast<int>(mode), id);
            QCoreApplication::processEvents();
            return chosen.has_value();
        };
        const QString id = QStringLiteral("now");
        const QString app = QStringLiteral("org.example.now");
        const QString first = world.pushWindow(QStringLiteral("first"), app, kOlderFree);
        world.showWindow(QStringLiteral("first"), app);
        const QString window = world.pushWindow(id, app, kOlderFree);
        world.showWindow(id, app);
        tracker->service()->recordFreeGeometry(window, kScreenA, kOlderFree, true);
        QVERIFY(choose(Mode::Autotile, QStringLiteral("bsp")));
        world.openAutotileWindow(first, kScreenA);
        world.openAutotileWindow(window, kScreenA);
        tracker->setFrameGeometry(window, 900, 200, 700, 500);
        QVERIFY(isIn(world.autotile(), kScreenA, window, /*isFloating=*/isPastLimit));
        world.showWindow(id, app, /*isMinimized=*/true);
        QCoreApplication::processEvents();
        QTRY_VERIFY(isIn(world.autotile(), kScreenA, window, /*isFloating=*/true));
        if (!isMinimized) {
            world.showWindow(id, app);
            QCoreApplication::processEvents();
            QVERIFY(isIn(world.autotile(), kScreenA, window, /*isFloating=*/true));
        }

        QSignalSpy moves(world.snap(), &PhosphorSnapEngine::SnapEngine::resnapToNewLayoutRequested);
        QVERIFY(choose(Mode::Snapping, layout));
        QCOMPARE(targetsOf(moves, window), isPastLimit ? QList<QRect>{} : QList{kOlderFree});
    }

    /// The compositor ends the float of a minimize a moment after the restore. When the user chose snapping in that
    /// time, the window is free there already. It gets no zone from that, neither by a rule nor by the setting for one.
    void aLateEndOfAMinimizeGivesNoZone_data()
    {
        QTest::addColumn<bool>("isByRule");
        QTest::addColumn<bool>("isNew");
        QTest::addColumn<bool>("hasZone");
        QTest::addColumn<bool>("isUserFloat");
        QTest::newRow("the setting, it was free") << false << false << false << false;
        QTest::newRow("the setting, it is new to snapping") << false << true << false << false;
        QTest::newRow("the setting, it has a zone") << false << false << true << false;
        QTest::newRow("the setting, the user floats it") << false << false << false << true;
        QTest::newRow("a rule, it was free") << true << false << false << false;
    }
    void aLateEndOfAMinimizeGivesNoZone()
    {
        using Mode = PhosphorZones::AssignmentEntry::Mode;
        QFETCH(const bool, isByRule);
        QFETCH(const bool, isNew);
        QFETCH(const bool, hasZone);
        QFETCH(const bool, isUserFloat);
        World world(1, 1);
        QVERIFY(world.start());
        PhosphorZones::Layout* const zones = world.assignTwoZoneSnapping(kScreenA);
        const auto choose = [&](Mode mode, const QString& id) {
            const auto chosen =
                world.runtime->layoutService()->chooseMode(kScreenA, 1, QString(), static_cast<int>(mode), id);
            QCoreApplication::processEvents();
            return chosen.has_value();
        };
        const QString id = QStringLiteral("now");
        const QString app = QStringLiteral("org.example.routed");
        auto* const tracker = world.runtime->windowTracker();
        if (isNew) {
            QVERIFY(choose(Mode::Autotile, QStringLiteral("bsp")));
        }
        const QString window = world.pushWindow(id, app, kOlderFree);
        world.showWindow(id, app);
        if (!isNew) {
            world.openSnapWindow(window, kScreenA);
            QCOMPARE(tracker->service()->zonesForWindow(window), QStringList());
            if (hasZone) {
                world.snap()->commitSnap(window, zones->zones().constFirst()->id().toString(), kScreenA);
            }
            if (isUserFloat) {
                tracker->setWindowFloating(window, true);
            }
            QVERIFY(choose(Mode::Autotile, QStringLiteral("bsp")));
        }
        world.openAutotileWindow(window, kScreenA);
        if (isUserFloat) {
            // The user tiles it here. In snapping it stays a float of the user.
            tracker->setWindowFloating(window, false);
        }
        QVERIFY(isIn(world.autotile(), kScreenA, window, /*isFloating=*/false));
        if (isByRule) {
            QVERIFY(world.addRule(QString(PhosphorEngineRules::ActionType::SnapToZone),
                                  {{QString(PhosphorEngineRules::ActionParam::Zones), QJsonArray{2}}}));
        } else {
            world.runtime->settings()->setSnapUnfloatFallbackToZone(true);
        }
        world.showWindow(id, app, /*isMinimized=*/true);
        tracker->setWindowFloatingForScreen(window, kScreenA, true);
        QVERIFY(isIn(world.autotile(), kScreenA, window, /*isFloating=*/true));
        QVERIFY(tracker->isSuspendedPlace(window, world.autotile()->engineId(), {kScreenA, 1, QString()}));
        world.showWindow(id, app);

        QVERIFY(choose(Mode::Snapping, zones->id().toString()));
        const QStringList expected =
            hasZone ? QStringList{zones->zones().constFirst()->id().toString()} : QStringList();
        QCOMPARE(tracker->service()->zonesForWindow(window), expected);
        tracker->setWindowFloatingForScreen(window, kScreenA, false);
        QCoreApplication::processEvents();
        QCOMPARE(tracker->service()->zonesForWindow(window), expected);
        QCOMPARE(world.snap()->isUserFloat(window), isUserFloat);
        // A later float of the window in autotile is not that of this minimize.
        QVERIFY(!tracker->isSuspendedPlace(window, world.autotile()->engineId(), {kScreenA, 1, QString()}));
    }

    /// The user floated a window with a zone in snapping, and it is a tile at a restart. The first change to snapping
    /// keeps the float as one of the user, with its zone. The window can be minimized then, or restored a moment ago,
    /// or on a desktop out of view.
    void aFloatKeepsItsZoneOverARestart_data()
    {
        QTest::addColumn<bool>("isOlder");
        QTest::addColumn<bool>("isMinimized");
        QTest::addColumn<bool>("isRestored");
        QTest::addColumn<bool>("isOutOfView");
        QTest::addColumn<bool>("hasPosition");
        for (const bool isOlder : {false, true}) {
            const char* const file = isOlder ? "the file of an older program" : "a file of now";
            QTest::addRow("%s, a tile", file) << isOlder << false << false << false << true;
            QTest::addRow("%s, minimized", file) << isOlder << true << false << false << true;
            QTest::addRow("%s, minimized, without a free position", file) << isOlder << true << false << false << false;
            QTest::addRow("%s, just restored", file) << isOlder << true << true << false << true;
            QTest::addRow("%s, out of view", file) << isOlder << false << false << true << true;
        }
    }
    void aFloatKeepsItsZoneOverARestart()
    {
        QFETCH(const bool, isOlder);
        QFETCH(const bool, isMinimized);
        QFETCH(const bool, isRestored);
        QFETCH(const bool, isOutOfView);
        QFETCH(const bool, hasPosition);
        using Mode = PhosphorZones::AssignmentEntry::Mode;
        Session session;
        QVERIFY(session.start(false));
        const auto choose = [&session](Mode mode, const QString& id) {
            const auto chosen =
                session.world->runtime->layoutService()->chooseMode(kScreenA, 1, QString(), static_cast<int>(mode), id);
            QCoreApplication::processEvents();
            return chosen.has_value();
        };
        const QString name = QStringLiteral("one");
        const QString window = session.announce(name, kScreenA);
        session.world->runtime->snapService()->windowSnapped(window, session.zone(0, 1), kScreenA);
        session.tracker()->setWindowFloating(window, true);
        QCoreApplication::processEvents();
        QVERIFY(session.world->snap()->isUserFloat(window));
        QVERIFY(choose(Mode::Autotile, QStringLiteral("bsp")));
        session.mode = Session::Autotile;
        session.announce(name, kScreenA);
        session.tracker()->setWindowFloating(window, false);
        QCoreApplication::processEvents();
        QVERIFY(isIn(session.world->autotile(), kScreenA, window, /*isFloating=*/false));

        session.world.reset();
        QVERIFY(!isOlder || makeSessionFileOlder());
        QVERIFY(session.start(false));
        session.announce(name, kScreenA);
        QVERIFY(isIn(session.world->autotile(), kScreenA, window, /*isFloating=*/false));
        if (isMinimized) {
            session.describe(name, kScreenA, {1}, /*isMinimized=*/true);
            session.tracker()->setWindowFloatingForScreen(window, kScreenA, true);
            QVERIFY(isIn(session.world->autotile(), kScreenA, window, /*isFloating=*/true));
        }
        if (isRestored) {
            session.describe(name, kScreenA);
        }
        if (!hasPosition) {
            session.tracker()->service()->placementStore().clearFreeGeometry(window);
        }
        const auto show = [&session](int desktop) {
            session.tracker()->screenDesktopChanged(kScreenA, desktop);
            QCoreApplication::processEvents();
        };
        if (isOutOfView) {
            show(2);
        }
        QVERIFY(choose(Mode::Snapping, session.layouts.constFirst()));
        if (isOutOfView) {
            show(1);
        }
        if (isMinimized) {
            QCoreApplication::processEvents();
            session.describe(name, kScreenA);
            session.tracker()->setWindowFloatingForScreen(window, kScreenA, false);
        }
        QCoreApplication::processEvents();
        QCOMPARE(session.tracker()->service()->zonesForWindow(window), QStringList());
        QVERIFY(session.world->snap()->isUserFloat(window));
        session.tracker()->setWindowFloating(window, false);
        QCoreApplication::processEvents();
        QCOMPARE(session.tracker()->service()->zonesForWindow(window), QStringList{session.zone(0, 1)});
    }

    /// A rule floats the window in autotile, and the user moves it. A change to snapping leaves it there.
    void aWindowThatARuleFloatsStaysWhereItIs_data()
    {
        QTest::addColumn<bool>("isByKey");
        QTest::newRow("the key") << true;
        QTest::newRow("a choice") << false;
    }
    void aWindowThatARuleFloatsStaysWhereItIs()
    {
        QFETCH(const bool, isByKey);
        World world(1, 1);
        QVERIFY(world.start());
        const QString layout = world.assignTwoZoneSnapping(kScreenA)->id().toString();
        QVERIFY(world.addRule(QString(PhosphorEngineRules::ActionType::Float), {}));
        world.runtime->settings()->setAutoAssignAllLayouts(true);
        world.assignAutotile(kScreenA);
        auto* const tracker = world.runtime->windowTracker();
        const QString app = QStringLiteral("org.example.routed");
        const QString window = world.pushWindow(QStringLiteral("now"), app, kOlderFree);
        world.showWindow(QStringLiteral("now"), app);
        tracker->service()->recordFreeGeometry(window, kScreenA, kOlderFree, true);
        world.openAutotileWindow(window, kScreenA);
        QVERIFY(world.isAutotileFloating(kScreenA, window));
        tracker->setFrameGeometry(window, 900, 200, 700, 500);
        QSignalSpy moves(world.snap(), &PhosphorSnapEngine::SnapEngine::resnapToNewLayoutRequested);
        if (isByKey) {
            QVERIFY(world.runtime->controlService()->toggleAutotileForScreen(kScreenA).has_value());
        } else {
            QVERIFY(world.runtime->layoutService()
                        ->chooseMode(kScreenA, 1, QString(),
                                     static_cast<int>(PhosphorZones::AssignmentEntry::Mode::Snapping), layout)
                        .has_value());
        }
        QCoreApplication::processEvents();
        for (const auto& move : std::as_const(moves)) {
            QVERIFY(!move.first().toString().contains(window));
        }
        QVERIFY(tracker->service()->zoneForWindow(window).isEmpty());
    }

    /// The new window floats past the tile limit, so the order of the tiles does not have it. The tile that lost its
    /// zone does not get the one of the new window.
    void aNewWindowPastTheTileLimitHasItsZoneAlone()
    {
        using Mode = PhosphorZones::AssignmentEntry::Mode;
        World world(1, 1);
        QVERIFY(world.start());
        const auto addThird = [](PhosphorZones::Layout* layout) {
            auto* const zone = new PhosphorZones::Zone(layout);
            zone->setZoneNumber(3);
            zone->setRelativeGeometry(QRectF(0.25, 0.25, 0.5, 0.5));
            layout->addZone(zone);
        };
        PhosphorZones::Layout* const now = world.assignTwoZoneSnapping(kScreenA);
        addThird(now);
        PhosphorZones::Layout* const older = world.assignTwoZoneSnapping(kScreenA);
        addThird(older);
        auto* const settings = world.runtime->settings();
        settings->setAutotileMaxWindows(2);
        settings->setAutotileOverflowBehavior(AutotileOverflowBehavior::Float);
        QStringList windows;
        for (const int number : {1, 3, 0}) {
            const QString id = QStringLiteral("window%1").arg(windows.size());
            const QString app = QStringLiteral("org.example.") + id;
            windows.append(world.pushWindow(id, app, QRect(100, 100, 800, 600)));
            world.showWindow(id, app);
            if (number > 0) {
                world.openSnapWindow(windows.last(), kScreenA);
                world.runtime->snapService()->windowSnapped(windows.last(),
                                                            older->zoneByNumber(number)->id().toString(), kScreenA);
            }
        }
        const auto tileOver = [&](const PhosphorZones::Layout* layout) {
            PhosphorZones::AssignmentEntry entry;
            entry.mode = Mode::Autotile;
            entry.snappingLayout = layout->id().toString();
            entry.tilingAlgorithm = QStringLiteral("bsp");
            QVERIFY(world.runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 0, QString(), entry));
            QCoreApplication::processEvents();
        };
        tileOver(older);
        for (const QString& window : std::as_const(windows)) {
            world.openAutotileWindow(window, kScreenA);
        }
        QVERIFY(world.isAutotileFloating(kScreenA, windows.at(2)));
        tileOver(now);
        settings->setAutoAssignAllLayouts(true);
        QCoreApplication::processEvents();
        QVERIFY(world.runtime->controlService()->toggleAutotileForScreen(kScreenA).has_value());
        QCoreApplication::processEvents();
        const auto* const service = world.runtime->windowTracker()->service();
        QCOMPARE(service->zoneForWindow(windows.at(2)), now->zoneByNumber(2)->id().toString());
        QCOMPARE(service->zoneForWindow(windows.at(0)), now->zoneByNumber(1)->id().toString());
        QCOMPARE(service->zoneForWindow(windows.at(1)), now->zoneByNumber(3)->id().toString());
    }

    /// The window floats past the tile limit, the user moves it, and no zone is free. It stays where it is.
    void aNewWindowPastTheTileLimitStaysWhereItIs_data()
    {
        QTest::addColumn<bool>("isOnTwo");
        QTest::newRow("on one desktop") << false;
        QTest::newRow("on two desktops") << true;
    }
    void aNewWindowPastTheTileLimitStaysWhereItIs()
    {
        QFETCH(const bool, isOnTwo);
        World world(1, 2);
        QVERIFY(world.start());
        const PhosphorZones::Layout* const layout = world.assignTwoZoneSnapping(kScreenA);
        auto* const settings = world.runtime->settings();
        settings->setAutotileMaxWindows(2);
        settings->setAutotileOverflowBehavior(AutotileOverflowBehavior::Float);
        auto* const tracker = world.runtime->windowTracker();
        QStringList windows;
        const auto push = [&] {
            const QString id = QStringLiteral("window%1").arg(windows.size());
            const QString app = QStringLiteral("org.example.") + id;
            windows.append(world.pushWindow(id, app, kOlderFree));
            if (isOnTwo) {
                world.showOnDesktops(id, app, {1, 2});
            } else {
                world.showWindow(id, app);
            }
            tracker->service()->recordFreeGeometry(windows.last(), kScreenA, kOlderFree, true);
        };
        const auto show = [&](int desktop) {
            tracker->screenDesktopChanged(kScreenA, desktop);
            QCoreApplication::processEvents();
            for (const QString& window : std::as_const(windows)) {
                world.openAutotileWindow(window, kScreenA);
            }
        };
        for (const int number : {1, 2}) {
            push();
            world.openSnapWindow(windows.last(), kScreenA);
            world.runtime->snapService()->windowSnapped(windows.last(), layout->zoneByNumber(number)->id().toString(),
                                                        kScreenA);
        }
        PhosphorZones::AssignmentEntry entry;
        entry.mode = PhosphorZones::AssignmentEntry::Autotile;
        entry.snappingLayout = layout->id().toString();
        entry.tilingAlgorithm = QStringLiteral("bsp");
        QVERIFY(world.runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 0, QString(), entry));
        // The two tiles are on each desktop before the new window comes, so it is the one past the limit on both.
        show(1);
        if (isOnTwo) {
            show(2);
            show(1);
        }
        push();
        world.openAutotileWindow(windows.at(2), kScreenA);
        QVERIFY(world.isAutotileFloating(kScreenA, windows.at(2)));
        if (isOnTwo) {
            show(2);
            QVERIFY(world.isAutotileFloating(kScreenA, windows.at(2)));
            show(1);
            QVERIFY(world.isAutotileFloating(kScreenA, windows.at(2)));
        }
        settings->setAutoAssignAllLayouts(true);
        QCoreApplication::processEvents();
        tracker->setFrameGeometry(windows.at(2), 900, 200, 700, 500);
        QSignalSpy moves(world.snap(), &PhosphorSnapEngine::SnapEngine::resnapToNewLayoutRequested);
        QVERIFY(world.runtime->controlService()->toggleAutotileForScreen(kScreenA).has_value());
        QCoreApplication::processEvents();
        QVERIFY(!moves.isEmpty());
        for (const auto& move : std::as_const(moves)) {
            QVERIFY(!move.first().toString().contains(windows.at(2)));
        }
        QVERIFY(tracker->service()->zoneForWindow(windows.at(2)).isEmpty());
    }

    /// The window has a place on a monitor that is away, and the monitor that is left goes from tiling to snapping. The
    /// window gets no zone there, and it goes back to its own zone with that monitor. A window that is new gets one.
    void aWindowThatWaitsForItsMonitorIsNotNew_data()
    {
        QTest::addColumn<bool>("isScrolling");
        QTest::addColumn<bool>("restarts");
        QTest::addColumn<bool>("isTileThere");
        for (const bool isScrolling : {false, true}) {
            for (const bool restarts : {false, true}) {
                for (const bool isTileThere : {false, true}) {
                    QTest::addRow("%s, %s, %s", isScrolling ? "scrolling" : "autotile",
                                  restarts ? "after a restart" : "live", isTileThere ? "a tile there" : "a zone there")
                        << isScrolling << restarts << isTileThere;
                }
            }
        }
    }
    void aWindowThatWaitsForItsMonitorIsNotNew()
    {
        using Mode = PhosphorZones::AssignmentEntry::Mode;
        QFETCH(const bool, isScrolling);
        QFETCH(const bool, restarts);
        QFETCH(const bool, isTileThere);
        Session session;
        QVERIFY(session.start(false));
        const QString away = QStringLiteral("away");
        const QString fresh = QStringLiteral("fresh");
        QString window;
        if (isTileThere) {
            // The other tiling mode, because the release skips a window that its own engine parked.
            session.world->assignTiling(kScreenA, !isScrolling);
            window = session.describe(away, kScreenA);
            session.world->openAutotileWindow(window, kScreenA);
        } else {
            window = session.announce(away, kScreenA);
            session.world->runtime->snapService()->windowSnapped(window, session.zone(0, 1), kScreenA);
            QCoreApplication::processEvents();
        }
        const auto choose = [&](Mode mode, const QString& id) {
            const auto chosen =
                session.world->runtime->layoutService()->chooseMode(kScreenB, 1, QString(), static_cast<int>(mode), id);
            QCoreApplication::processEvents();
            return chosen.has_value();
        };
        QVERIFY(
            choose(isScrolling ? Mode::Scrolling : Mode::Autotile, isScrolling ? QString() : QStringLiteral("bsp")));
        session.removeScreenA({window});
        session.world->openAutotileWindow(window, kScreenB);
        const QString newWindow = session.describe(fresh, kScreenB);
        session.world->openAutotileWindow(newWindow, kScreenB);
        QCOMPARE(session.waiting(window).size(), 1);
        if (restarts) {
            // The start gives both monitors their snapping layout.
            QVERIFY(session.start(true));
            session.world->runtime->settings()->setAutoAssignAllLayouts(true);
            session.describeAll({away, fresh}, kScreenB);
            session.announce(away, kScreenB);
            session.announce(fresh, kScreenB);
        } else {
            session.world->runtime->settings()->setAutoAssignAllLayouts(true);
            QVERIFY(choose(Mode::Snapping, session.layouts.at(1)));
        }
        const auto* const service = session.tracker()->service();
        QCOMPARE(service->zonesForWindow(window), QStringList());
        QCOMPARE(service->zonesForWindow(newWindow), QStringList{session.zone(1, 0)});
        QCOMPARE(session.waiting(window).size(), 1);
        if (isTileThere) {
            return;
        }
        session.returnScreenA();
        QCOMPARE(session.settle(window, true), static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
        QCOMPARE(service->zonesForWindow(window), QStringList{session.zone(0, 1)});
        QCOMPARE(service->screenForWindow(window), kScreenA);
    }

    /// The window has a zone on a monitor that is away, and it becomes a column on the monitor that is left. When that
    /// monitor goes back to snapping, the window goes to its free position and does not stay in the strip.
    void aColumnThatWaitsForItsMonitorLeavesTheStrip_data()
    {
        QTest::addColumn<bool>("isScrolling");
        QTest::newRow("autotile") << false;
        QTest::newRow("scrolling") << true;
    }
    void aColumnThatWaitsForItsMonitorLeavesTheStrip()
    {
        QFETCH(const bool, isScrolling);
        using Mode = PhosphorZones::AssignmentEntry::Mode;
        Session session;
        QVERIFY(session.start(false));
        const QString window = session.announce(QStringLiteral("away"), kScreenA);
        session.world->runtime->snapService()->windowSnapped(window, session.zone(0, 1), kScreenA);
        QCoreApplication::processEvents();
        session.removeScreenA({window});
        QCOMPARE(session.waiting(window).size(), 1);
        const QRect free(2800, 200, 700, 500);
        session.tracker()->service()->recordFreeGeometry(window, kScreenB, free, true);
        session.world->runtime->settings()->setAutoAssignAllLayouts(true);
        const auto choose = [&](Mode mode, const QString& id) {
            const auto chosen =
                session.world->runtime->layoutService()->chooseMode(kScreenB, 1, QString(), static_cast<int>(mode), id);
            QCoreApplication::processEvents();
            return chosen.has_value();
        };
        QVERIFY(
            choose(isScrolling ? Mode::Scrolling : Mode::Autotile, isScrolling ? QString() : QStringLiteral("bsp")));
        session.world->openAutotileWindow(window, kScreenB);
        const PhosphorEngine::PlacementEngineBase* const engine = isScrolling
            ? static_cast<const PhosphorEngine::PlacementEngineBase*>(session.world->runtime->scrollEngine())
            : session.world->runtime->autotileEngine();
        QVERIFY(isIn(engine, kScreenB, window, /*isFloating=*/false));
        QCOMPARE(session.waiting(window).size(), 1);
        QSignalSpy moves(session.world->snap(), &PhosphorSnapEngine::SnapEngine::resnapToNewLayoutRequested);
        QVERIFY(choose(Mode::Snapping, session.layouts.at(1)));
        QCOMPARE(targetsOf(moves, window), QList{free});
        QCOMPARE(session.tracker()->service()->zonesForWindow(window), QStringList());
        QCOMPARE(session.waiting(window).size(), 1);
        session.returnScreenA();
        QCOMPARE(session.settle(window, true), static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
        QCOMPARE(session.tracker()->service()->zonesForWindow(window), QStringList{session.zone(0, 1)});
        QCOMPARE(session.tracker()->service()->screenForWindow(window), kScreenA);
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

    // A window has a place on desktop 1. The user then puts it on all desktops, and the setting gives such a window no
    // place on desktop 2. There the user drags it. Only its place on desktop 2 changes.
    void dragOnADesktopWithoutAPlace_data()
    {
        QTest::addColumn<int>("firstMode");
        QTest::addColumn<int>("secondMode");
        QTest::addColumn<bool>("isFloatOnFirst");
        QTest::addColumn<QString>("drag");
        QTest::addColumn<QString>("before");
        QTest::addColumn<QString>("onSecond");
        const std::array names{"snapping", "tiling", "scrolling"};
        // The rows of one mode are the ones where an engine holds the place of the other desktop. The rows of two
        // modes guard that one engine leaves the other alone.
        for (const int first : {Session::Snapping, Session::Autotile, Session::Scrolling}) {
            for (const int second : {Session::Autotile, Session::Scrolling}) {
                // Scrolling floats such a window when tiling had it on desktop 1.
                const QString before = first == Session::Autotile && second == Session::Scrolling
                    ? QStringLiteral("float")
                    : QStringLiteral("none");
                for (const bool isFloat : {false, true}) {
                    for (const auto& [drag, result] : {std::pair{"insert", QStringLiteral("tile")},
                                                       {"cancel", before},
                                                       {"drop", QStringLiteral("float")}}) {
                        if (result == before && qstrcmp(drag, "drop") == 0) {
                            continue; // The drop changes nothing there.
                        }
                        QTest::addRow("%s, then %s, %s, %s", names.at(first), names.at(second),
                                      isFloat ? "float" : "place", drag)
                            << first << second << isFloat << QString::fromLatin1(drag) << before << result;
                    }
                }
            }
        }
    }
    void dragOnADesktopWithoutAPlace()
    {
        QFETCH(int, firstMode);
        QFETCH(int, secondMode);
        QFETCH(bool, isFloatOnFirst);
        QFETCH(QString, drag);
        QFETCH(QString, before);
        QFETCH(QString, onSecond);
        World world(1, 2);
        QVERIFY(world.start());
        auto* const settings = world.runtime->settings();
        settings->setAutotileStickyWindowHandling(PhosphorEngine::StickyWindowHandling::IgnoreAll);
        settings->setScrollingStickyWindowHandling(static_cast<int>(PhosphorEngine::StickyWindowHandling::IgnoreAll));
        const auto* const layout = world.assignTwoZoneSnapping(kScreenA);
        const auto engineOf = [&](int mode) -> PhosphorEngine::PlacementEngineBase* {
            return mode == Session::Snapping ? static_cast<PhosphorEngine::PlacementEngineBase*>(world.snap())
                : mode == Session::Autotile  ? world.runtime->autotileEngine()
                                             : world.runtime->scrollEngine();
        };
        for (const auto& [desktop, mode] : {std::pair{1, firstMode}, {2, secondMode}}) {
            if (mode != Session::Snapping) {
                PhosphorZones::AssignmentEntry entry;
                entry.mode = mode == Session::Autotile ? PhosphorZones::AssignmentEntry::Autotile
                                                       : PhosphorZones::AssignmentEntry::Scrolling;
                entry.tilingAlgorithm = QStringLiteral("bsp");
                world.runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, desktop, QString(), entry);
            }
        }
        QCoreApplication::processEvents();
        auto* const tracker = world.runtime->windowTracker();
        const QString app = QStringLiteral("org.example.app");
        const QString instance = QStringLiteral("one");
        const QString window = world.pushWindow(instance, app, QRect(100, 100, 800, 600));
        world.showWindow(instance, app);
        if (firstMode == Session::Snapping) {
            world.runtime->snapService()->windowSnapped(window, layout->zones().first()->id().toString(), kScreenA);
        } else {
            world.openAutotileWindow(window, kScreenA);
        }
        if (isFloatOnFirst) {
            tracker->setWindowFloating(window, true);
        }
        QCoreApplication::processEvents();
        const auto placeOn = [&](int desktop) {
            const auto* const engine = engineOf(desktop == 1 ? firstMode : secondMode);
            const auto* const state = engine->stateForContext(kScreenA, desktop, QString());
            return !state || !state->containsWindow(window) ? QStringLiteral("none")
                : state->isFloating(window)                 ? QStringLiteral("float")
                                                            : QStringLiteral("tile");
        };
        const QString first = isFloatOnFirst ? QStringLiteral("float") : QStringLiteral("tile");
        QCOMPARE(placeOn(1), first);
        // With a window of desktop 1 only, the desktops do not share their places.
        const QString other = world.pushWindow(QStringLiteral("other"), app, QRect(100, 100, 800, 600));
        world.showWindow(QStringLiteral("other"), app);
        if (firstMode == Session::Snapping) {
            world.runtime->snapService()->windowSnapped(other, layout->zones().at(1)->id().toString(), kScreenA);
        } else {
            world.openAutotileWindow(other, kScreenA);
        }

        tracker->setWindowSticky(window, true);
        world.showOnDesktops(instance, app, {1, 2});
        tracker->screenDesktopChanged(kScreenA, 2);
        QCoreApplication::processEvents();
        QCOMPARE(placeOn(1), first);
        QCOMPARE(placeOn(2), before);

        auto* const engine = engineOf(secondMode);
        if (drag == QLatin1String("drop")) {
            tracker->setWindowFloatingForScreen(window, kScreenA, true);
        } else {
            QVERIFY(engine->beginDragInsertPreview(window, kScreenA));
            QCoreApplication::processEvents();
            if (drag == QLatin1String("insert")) {
                engine->commitDragInsertPreview();
            } else {
                engine->cancelDragInsertPreview(false);
            }
        }
        QCoreApplication::processEvents();
        QCOMPARE(placeOn(1), first);
        QCOMPARE(placeOn(2), onSecond);
        tracker->screenDesktopChanged(kScreenA, 1);
        QCoreApplication::processEvents();
        QCOMPARE(placeOn(1), first);
        QCOMPARE(tracker->service()->isWindowFloating(window), isFloatOnFirst);
        tracker->screenDesktopChanged(kScreenA, 2);
        QCoreApplication::processEvents();
        QCOMPARE(placeOn(2), onSecond);
    }

    // Desktop 1 snaps. The window gets the focus there and keeps it when desktop 2 shows, where it has no place. A drop
    // floats it on desktop 2. The switch between floats and tiles then goes to the tile.
    void dropAfterAFocusInAnotherMode_data()
    {
        QTest::addColumn<bool>("isScrolling");
        QTest::addRow("tiling") << false;
        QTest::addRow("scrolling") << true;
    }
    void dropAfterAFocusInAnotherMode()
    {
        QFETCH(bool, isScrolling);
        World world(1, 3);
        QVERIFY(world.start());
        auto* const settings = world.runtime->settings();
        settings->setAutotileStickyWindowHandling(PhosphorEngine::StickyWindowHandling::IgnoreAll);
        settings->setScrollingStickyWindowHandling(static_cast<int>(PhosphorEngine::StickyWindowHandling::IgnoreAll));
        world.assignTwoZoneSnapping(kScreenA);
        for (const int desktop : {2, 3}) {
            PhosphorZones::AssignmentEntry entry;
            entry.mode =
                isScrolling ? PhosphorZones::AssignmentEntry::Scrolling : PhosphorZones::AssignmentEntry::Autotile;
            entry.tilingAlgorithm = QStringLiteral("bsp");
            world.runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, desktop, QString(), entry);
        }
        PhosphorEngine::PlacementEngineBase* engine = world.runtime->autotileEngine();
        if (isScrolling) {
            engine = world.runtime->scrollEngine();
        }
        auto* const tracker = world.runtime->windowTracker();
        const QString app = QStringLiteral("org.example.app");
        const auto show = [&](int desktop) {
            tracker->screenDesktopChanged(kScreenA, desktop);
            QCoreApplication::processEvents();
        };
        const auto open = [&](const QString& instance, int desktop) {
            show(desktop);
            const QString id = world.pushWindow(instance, app, QRect(100, 100, 800, 600), desktop);
            world.showOnDesktops(instance, app, {desktop});
            world.openAutotileWindow(id, kScreenA);
            return id;
        };
        const auto placeOn = [&](int desktop, const QString& id) {
            const auto* const state = engine->stateForContext(kScreenA, desktop, QString());
            return !state || !state->containsWindow(id) ? QStringLiteral("none")
                : state->isFloating(id)                 ? QStringLiteral("float")
                                                        : QStringLiteral("tile");
        };
        const QString tile = open(QStringLiteral("tile"), 2);
        const QString window = open(QStringLiteral("one"), 3);
        open(QStringLiteral("other"), 3);
        QCOMPARE(placeOn(3, window), QStringLiteral("tile"));
        tracker->setWindowSticky(window, true);
        world.showOnDesktops(QStringLiteral("one"), app, {3, 1, 2});
        show(1);
        QCOMPARE(placeOn(3, window), QStringLiteral("tile"));
        world.runtime->tilingService()->notifyWindowFocused(window, kScreenA);
        show(2);
        QCOMPARE(placeOn(3, window), QStringLiteral("tile"));
        QCOMPARE(placeOn(2, window), QStringLiteral("none"));
        QCOMPARE(placeOn(2, tile), QStringLiteral("tile"));

        tracker->setWindowFloatingForScreen(window, kScreenA, true);
        QCoreApplication::processEvents();
        QCOMPARE(placeOn(2, window), QStringLiteral("float"));
        QCOMPARE(placeOn(3, window), QStringLiteral("tile"));
        QSignalSpy activated(engine, &PhosphorEngine::PlacementEngineBase::activateWindowRequested);
        engine->switchFocusBetweenFloatingAndTiling(kScreenA);
        QCOMPARE(activated.size(), 1);
        QCOMPARE(activated.constFirst().constFirst().toString(), tile);
    }

    // Desktop 1 snaps, desktop 2 has three tiles in autotile or scrolling, desktop 1 shows.
    // The monitor goes away 1, 2 or 3 times and returns with desktop 2 in view on the last return.
    // All three windows must be back in the layout in their original order.
    void hiddenTilingDesktop_survivesMultipleAbsences_data()
    {
        QTest::addColumn<bool>("isScrolling");
        QTest::addColumn<int>("absences");
        for (const bool isScrolling : {false, true}) {
            for (const int absences : {1, 2, 3}) {
                QTest::addRow("%s, %d absence(s)", isScrolling ? "scrolling" : "autotile", absences)
                    << isScrolling << absences;
            }
        }
    }
    void hiddenTilingDesktop_survivesMultipleAbsences()
    {
        QFETCH(bool, isScrolling);
        QFETCH(int, absences);
        Session session;
        session.mode = Session::Snapping;
        QVERIFY(session.start(false));
        PhosphorZones::AssignmentEntry entry;
        entry.mode = isScrolling ? PhosphorZones::AssignmentEntry::Scrolling : PhosphorZones::AssignmentEntry::Autotile;
        entry.tilingAlgorithm = QStringLiteral("bsp");
        session.world->runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 2, QString(), entry);
        session.world->assignTiling(kScreenB, isScrolling);
        QCoreApplication::processEvents();

        auto* const tracker = session.tracker();
        auto* const vdm = session.world->runtime->virtualDesktopManager();
        vdm->updateScreenDesktop(kScreenA, 2);
        QCoreApplication::processEvents();

        QStringList windows;
        for (const QString& inst : {QStringLiteral("one"), QStringLiteral("two"), QStringLiteral("three")}) {
            const QString id = session.describe(inst, kScreenA, {2});
            session.world->openAutotileWindow(id, kScreenA);
            windows.append(id);
        }
        const PhosphorEngine::PlacementEngineBase* const engine = isScrolling
            ? static_cast<const PhosphorEngine::PlacementEngineBase*>(session.world->runtime->scrollEngine())
            : session.world->runtime->autotileEngine();
        const auto* const before = engine->stateForContext(kScreenA, 2, QString());
        QVERIFY(before);
        QCOMPARE(before->windowCount(), 3);

        // Switch to snapping desktop 1 before disconnecting.
        vdm->updateScreenDesktop(kScreenA, 1);
        QCoreApplication::processEvents();

        for (int i = 0; i < absences; ++i) {
            session.removeScreenA(windows);
            session.world->screenSource->addScreen(World::screenA());
            const int returnDesktop = (i + 1 == absences) ? 2 : 1;
            tracker->seedScreenDesktop(kScreenA, returnDesktop);
            QCoreApplication::processEvents();
            for (const QString& w : std::as_const(windows)) {
                QCOMPARE(session.settle(w, true, /*isShown=*/returnDesktop == 2),
                         static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
            }
        }

        const auto* const after = engine->stateForContext(kScreenA, 2, QString());
        QVERIFY(after);
        QCOMPARE(after->windowCount(), 3);
        for (const QString& w : std::as_const(windows)) {
            QVERIFY(after->containsWindow(w));
            QVERIFY(!after->isFloating(w));
        }
        if (!isScrolling) {
            QCOMPARE(session.world->autotile()->managedWindowOrder(kScreenA), windows);
        }
    }

    // Window on desktop 1 (snapping) and desktop 2 (autotile or scrolling):
    // verifies float ownership on kScreenB across 1, 2 and 3 absences.
    void twoDesktopFloatClassification_acrossAbsences_data()
    {
        QTest::addColumn<bool>("isScrolling");
        QTest::addColumn<int>("absences");
        QTest::addColumn<QString>("kind");
        QTest::addColumn<bool>("expectedUserFloat");
        for (const bool isScrolling : {false, true}) {
            for (const int absences : {1, 2, 3}) {
                const char* const eng = isScrolling ? "scrolling" : "autotile";
                QTest::addRow("%s, %d absence(s), snap user float + tile", eng, absences)
                    << isScrolling << absences << QStringLiteral("snapUserFloat") << true;
                QTest::addRow("%s, %d absence(s), snap zone + tiling user float", eng, absences)
                    << isScrolling << absences << QStringLiteral("tilingUserFloat") << true;
                QTest::addRow("%s, %d absence(s), snap compositor float + tile", eng, absences)
                    << isScrolling << absences << QStringLiteral("snapCompositorFloat") << false;
            }
        }
    }
    void twoDesktopFloatClassification_acrossAbsences()
    {
        QFETCH(bool, isScrolling);
        QFETCH(int, absences);
        QFETCH(QString, kind);
        QFETCH(bool, expectedUserFloat);

        Session session;
        session.mode = Session::Snapping;
        QVERIFY(session.start(false));
        PhosphorZones::AssignmentEntry entry;
        entry.mode = isScrolling ? PhosphorZones::AssignmentEntry::Scrolling : PhosphorZones::AssignmentEntry::Autotile;
        entry.tilingAlgorithm = QStringLiteral("bsp");
        session.world->runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 2, QString(), entry);
        session.world->assignTiling(kScreenB, isScrolling);
        QCoreApplication::processEvents();

        auto* const tracker = session.tracker();
        auto* const vdm = session.world->runtime->virtualDesktopManager();
        const QString window = session.announce(QStringLiteral("one"), kScreenA, {1, 2});

        // Set up desktop 1 (snapping).
        if (kind == QLatin1String("snapUserFloat")) {
            session.world->runtime->snapService()->windowSnapped(window, session.zone(0, 0), kScreenA);
            QCoreApplication::processEvents();
            tracker->setWindowFloating(window, true);
        } else if (kind == QLatin1String("tilingUserFloat")) {
            session.world->runtime->snapService()->windowSnapped(window, session.zone(0, 0), kScreenA);
        } else {
            tracker->setWindowFloatingForScreen(window, kScreenA, true);
        }
        QCoreApplication::processEvents();

        // Set up desktop 2 (autotile/scrolling).
        vdm->updateScreenDesktop(kScreenA, 2);
        QCoreApplication::processEvents();
        session.world->openAutotileWindow(window, kScreenA);
        if (kind == QLatin1String("tilingUserFloat")) {
            tracker->setWindowFloating(window, true);
            QCoreApplication::processEvents();
        } else if (tracker->isWindowFloating(window)) {
            tracker->setWindowFloating(window, false);
            QCoreApplication::processEvents();
        }

        // Return to desktop 1 before disconnecting.
        vdm->updateScreenDesktop(kScreenA, 1);
        QCoreApplication::processEvents();

        const QString targetEngine = isScrolling ? QString(PhosphorEngine::WindowPlacement::scrollingEngineId())
                                                 : QString(PhosphorEngine::WindowPlacement::autotileEngineId());
        for (int i = 0; i < absences; ++i) {
            session.removeScreenA({window});
            const auto rec = tracker->service()->placementStore().peekExact(window);
            QVERIFY(rec);
            QCOMPARE(rec->slotFor(targetEngine).state, QString(PhosphorEngine::WindowPlacement::stateFloating()));
            QCOMPARE(rec->slotFor(targetEngine).isUserFloat(), expectedUserFloat);
            if (i + 1 < absences) {
                session.returnScreenA();
                QCOMPARE(session.settle(window, true),
                         static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
            }
        }
    }

    // Start without monitor A: a window on desktop 1 (snapping user float) and desktop 2
    // (tiling tile, last in view) counts as a user float. A frozen snap float on a desktop
    // that now tiles counts as an engine float.
    void startWithoutMonitor_twoDesktopSnapUserFloat_data()
    {
        QTest::addColumn<bool>("isScrolling");
        QTest::addColumn<bool>("isFrozenOnSameDesktop");
        for (const bool isScrolling : {false, true}) {
            const char* const eng = isScrolling ? "scrolling" : "autotile";
            QTest::addRow("%s, snap user float on D1 + tile on D2", eng) << isScrolling << false;
            QTest::addRow("%s, frozen snap float on tiled D1", eng) << isScrolling << true;
        }
    }
    void startWithoutMonitor_twoDesktopSnapUserFloat()
    {
        QFETCH(bool, isScrolling);
        QFETCH(bool, isFrozenOnSameDesktop);

        Session session;
        session.mode = Session::Snapping;
        QVERIFY(session.start(false));
        const QString layoutA = session.layouts.at(0);
        const auto assignModes = [&](World& w) {
            w.runtime->layoutManager()->assignLayoutById(kScreenA, 0, QString(), layoutA);
            PhosphorZones::AssignmentEntry entry;
            entry.mode =
                isScrolling ? PhosphorZones::AssignmentEntry::Scrolling : PhosphorZones::AssignmentEntry::Autotile;
            entry.tilingAlgorithm = QStringLiteral("bsp");
            w.runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, isFrozenOnSameDesktop ? 1 : 2, QString(),
                                                                 entry);
            w.assignTiling(kScreenB, isScrolling);
            QCoreApplication::processEvents();
        };

        auto* const tracker = session.tracker();
        auto* const vdm = session.world->runtime->virtualDesktopManager();
        const QString window = session.announce(QStringLiteral("one"), kScreenA, {1, 2});
        session.world->runtime->snapService()->windowSnapped(window, session.zone(0, 0), kScreenA);
        QCoreApplication::processEvents();
        tracker->setWindowFloating(window, true);
        QCoreApplication::processEvents();

        assignModes(*session.world);
        if (!isFrozenOnSameDesktop) {
            vdm->updateScreenDesktop(kScreenA, 2);
            QCoreApplication::processEvents();
        }
        session.world->openAutotileWindow(window, kScreenA);
        if (tracker->isWindowFloating(window)) {
            tracker->setWindowFloating(window, false);
            QCoreApplication::processEvents();
        }
        tracker->refreshOpenWindowPlacements();
        QCoreApplication::processEvents();

        // Restart without monitor A.
        session.world.reset();
        session.world = std::make_unique<World>(2, 2, /*isScreenAAway=*/true);
        QVERIFY(session.world->start());
        assignModes(*session.world);

        const QString restarted = session.describe(QStringLiteral("one"), kScreenB, {1, 2});
        QCOMPARE(restarted, window);
        QCOMPARE(session.settle(window, false),
                 static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::EvacueeFloat));
        const QString targetEngine = isScrolling ? QString(PhosphorEngine::WindowPlacement::scrollingEngineId())
                                                 : QString(PhosphorEngine::WindowPlacement::autotileEngineId());
        const auto rec = session.tracker()->service()->placementStore().peekExact(window);
        QVERIFY(rec);
        QCOMPARE(rec->slotFor(targetEngine).state, QString(PhosphorEngine::WindowPlacement::stateFloating()));
        QCOMPARE(rec->slotFor(targetEngine).isUserFloat(), !isFrozenOnSameDesktop);
    }

    // Two tiling (or two scrolling) desktops: window is a tile on desktop 1 in view and
    // a user float on hidden desktop 2. When monitor A leaves, it must count as a user float.
    void twoTilingDesktops_hiddenUserFloatCountsAsUser_data()
    {
        QTest::addColumn<bool>("isScrolling");
        QTest::addRow("autotile") << false;
        QTest::addRow("scrolling") << true;
    }
    void twoTilingDesktops_hiddenUserFloatCountsAsUser()
    {
        QFETCH(bool, isScrolling);
        Session session;
        session.mode = isScrolling ? Session::Scrolling : Session::Autotile;
        QVERIFY(session.start(false));
        auto* const tracker = session.tracker();
        auto* const vdm = session.world->runtime->virtualDesktopManager();

        const QString window = session.announce(QStringLiteral("one"), kScreenA, {1, 2});
        vdm->updateScreenDesktop(kScreenA, 2);
        QCoreApplication::processEvents();
        tracker->setWindowFloating(window, true);
        QCoreApplication::processEvents();

        // Switch back to desktop 1 where the window is a tile.
        vdm->updateScreenDesktop(kScreenA, 1);
        QCoreApplication::processEvents();
        QVERIFY(!tracker->isWindowFloating(window));

        session.removeScreenA({window});
        const QString targetEngine = isScrolling ? QString(PhosphorEngine::WindowPlacement::scrollingEngineId())
                                                 : QString(PhosphorEngine::WindowPlacement::autotileEngineId());
        const auto rec = tracker->service()->placementStore().peekExact(window);
        QVERIFY(rec);
        QCOMPARE(rec->slotFor(targetEngine).state, QString(PhosphorEngine::WindowPlacement::stateFloating()));
        QVERIFY2(rec->slotFor(targetEngine).isUserFloat(), "hidden tiling desktop user float must count as user float");
    }

    // Granted place after a desktop changes to snapping before being viewed must not survive
    // and corrupt float ownership on the next absence.
    void grantedPlaceAfterChangeToSnapping_doesNotCorruptSnapFloat_data()
    {
        QTest::addColumn<bool>("isScrolling");
        QTest::addColumn<bool>("wasFloatingGrant");
        for (const bool isScrolling : {false, true}) {
            const char* const eng = isScrolling ? "scrolling" : "autotile";
            QTest::addRow("%s, tile grant then viewed and user-floated in snapping", eng) << isScrolling << false;
            QTest::addRow("%s, float grant then hidden change to snapping", eng) << isScrolling << true;
        }
    }
    void grantedPlaceAfterChangeToSnapping_doesNotCorruptSnapFloat()
    {
        QFETCH(bool, isScrolling);
        QFETCH(bool, wasFloatingGrant);

        Session session;
        session.mode = Session::Snapping;
        QVERIFY(session.start(false));
        PhosphorZones::AssignmentEntry tilingEntry;
        tilingEntry.mode =
            isScrolling ? PhosphorZones::AssignmentEntry::Scrolling : PhosphorZones::AssignmentEntry::Autotile;
        tilingEntry.tilingAlgorithm = QStringLiteral("bsp");
        session.world->runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 2, QString(), tilingEntry);
        session.world->assignTiling(kScreenB, isScrolling);
        QCoreApplication::processEvents();

        auto* const tracker = session.tracker();
        auto* const vdm = session.world->runtime->virtualDesktopManager();
        const QString window = session.announce(QStringLiteral("one"), kScreenA, {1, 2});
        session.world->runtime->snapService()->windowSnapped(window, session.zone(0, 0), kScreenA);
        QCoreApplication::processEvents();

        vdm->updateScreenDesktop(kScreenA, 2);
        QCoreApplication::processEvents();
        session.world->openAutotileWindow(window, kScreenA);
        if (wasFloatingGrant) {
            tracker->setWindowFloating(window, true);
            QCoreApplication::processEvents();
        }
        vdm->updateScreenDesktop(kScreenA, 1);
        QCoreApplication::processEvents();

        // Absence 1 -> Return 1 (desktop 1 in view: desktop 2 has a granted place).
        session.removeScreenA({window});
        session.returnScreenA();
        QCOMPARE(session.settle(window, true), static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));

        // Change desktop 2 to snapping before viewing it.
        session.world->runtime->layoutManager()->assignLayoutById(kScreenA, 2, QString(), session.layouts.at(0));
        QCoreApplication::processEvents();

        if (!wasFloatingGrant) {
            // Switch to desktop 2 (now snapping) and float the window as the user.
            vdm->updateScreenDesktop(kScreenA, 2);
            QCoreApplication::processEvents();
            tracker->setWindowFloating(window, true);
            QCoreApplication::processEvents();
        }

        // Absence 2: check classification on kScreenB.
        session.removeScreenA({window});
        const QString targetEngine = isScrolling ? QString(PhosphorEngine::WindowPlacement::scrollingEngineId())
                                                 : QString(PhosphorEngine::WindowPlacement::autotileEngineId());
        const auto rec = tracker->service()->placementStore().peekExact(window);
        QVERIFY(rec);
        QCOMPARE(rec->slotFor(targetEngine).state, QString(PhosphorEngine::WindowPlacement::stateFloating()));
        QCOMPARE(rec->slotFor(targetEngine).isUserFloat(), !wasFloatingGrant);
    }

    // Floating a window in snapping before the activity is known and then giving it a zone
    // after the activity becomes known must not leave a stale activity-less user float behind.
    void floatBeforeActivityThenZone_doesNotCountAsUserFloat_data()
    {
        QTest::addColumn<bool>("isSticky");
        QTest::addRow("regular window") << false;
        QTest::addRow("sticky window") << true;
    }
    void floatBeforeActivityThenZone_doesNotCountAsUserFloat()
    {
        QFETCH(bool, isSticky);
        World world(2, 2, /*isScreenAAway=*/false, /*withActivities=*/true);
        QVERIFY(world.start());
        const auto* const layout = world.assignTwoZoneSnapping(kScreenA);
        world.assignTiling(kScreenB, false);
        QCoreApplication::processEvents();

        auto* const tracker = world.runtime->windowTracker();
        const QString app = QStringLiteral("org.example.app");
        const QString instance = QStringLiteral("one");
        const QString window = world.pushWindow(instance, app, QRect(100, 100, 800, 600));
        if (isSticky) {
            tracker->setWindowSticky(window, true);
            world.showOnDesktops(instance, app, {1, 2});
        } else {
            world.showWindow(instance, app);
        }
        world.runtime->snapService()->windowSnapped(window, layout->zones().at(0)->id().toString(), kScreenA);
        QCoreApplication::processEvents();
        tracker->setWindowFloating(window, true);
        QCoreApplication::processEvents();
        QVERIFY(world.snap()->isFloating(window));
        QVERIFY(world.snap()->isUserFloat(window));

        // Activity becomes known late, then the user snaps the window to a zone.
        world.activities->enter(QStringLiteral("home"));
        QCoreApplication::processEvents();
        world.runtime->snapService()->windowSnapped(window, layout->zones().at(1)->id().toString(), kScreenA);
        QCoreApplication::processEvents();
        QVERIFY(!world.snap()->isFloating(window));

        world.screenSource->removeScreen(kScreenA);
        QCoreApplication::processEvents();
        tracker->setFrameGeometry(window, 2700, 100, 800, 600);
        PhosphorProtocol::OutputSettleRow row;
        row.windowId = window;
        row.screenId = kScreenB;
        row.sourceScreenId = kScreenA;
        row.sourceConnected = false;
        row.placeableNow = true;
        QCOMPARE(tracker->reportOutputSettle({row}).size(), 1);
        QCoreApplication::processEvents();

        const auto rec = tracker->service()->placementStore().peekExact(window);
        QVERIFY(rec);
        const auto slot = rec->slotFor(QString(PhosphorEngine::WindowPlacement::autotileEngineId()));
        QCOMPARE(slot.state, QString(PhosphorEngine::WindowPlacement::stateFloating()));
        QVERIFY2(!slot.isUserFloat(), "stale activity-less snap float must not count as user float after zoning");
    }

    // A mode rule that depends on the monitor (ScreenOrientation == "landscape") turns kScreenA to autotile
    // after the user floated a window in snapping on desktop 1. The window is tiled on desktop 2
    // and desktop 1 is never viewed again. When kScreenA disconnects (ending the rule), the old
    // snap float on desktop 1 must not count as a user float.
    void monitorRuleEndingWithMonitor_doesNotCountOldSnapFloat()
    {
        World world(2, 2);
        QVERIFY(world.start());
        const auto* const layout = world.assignTwoZoneSnapping(kScreenA);
        world.assignTiling(kScreenB, false);
        QCoreApplication::processEvents();

        auto* const tracker = world.runtime->windowTracker();
        auto* const vdm = world.runtime->virtualDesktopManager();
        const QString app = QStringLiteral("org.example.app");
        const QString instance = QStringLiteral("one");
        const QString window = world.pushWindow(instance, app, QRect(100, 100, 800, 600));
        world.showOnDesktops(instance, app, {1, 2});
        world.runtime->snapService()->windowSnapped(window, layout->zones().at(0)->id().toString(), kScreenA);
        QCoreApplication::processEvents();
        tracker->setWindowFloating(window, true);
        QCoreApplication::processEvents();

        // Switch to desktop 2, then activate a ScreenOrientation rule that turns all desktops of kScreenA to autotile
        // only while kScreenA is connected (once kScreenA disconnects, its orientation is unknown and the rule stops).
        vdm->updateScreenDesktop(kScreenA, 2);
        QCoreApplication::processEvents();
        PhosphorRules::Rule modeRule;
        modeRule.id = QUuid::createUuid();
        modeRule.name = QStringLiteral("Landscape monitor autotile");
        modeRule.enabled = true;
        modeRule.priority = 1000000;
        modeRule.match = PhosphorRules::MatchExpression::makeAll({
            PhosphorRules::MatchExpression::makeLeaf(PhosphorRules::Field::ScreenId, PhosphorRules::Operator::Equals,
                                                     kScreenA),
            PhosphorRules::MatchExpression::makeLeaf(PhosphorRules::Field::ScreenOrientation,
                                                     PhosphorRules::Operator::Equals, QStringLiteral("landscape")),
        });
        PhosphorRules::RuleAction modeAction;
        modeAction.type = QString(PhosphorEngineRules::ActionType::SetEngineMode);
        modeAction.params = QJsonObject{{QString(PhosphorEngineRules::ActionParam::Mode), QStringLiteral("autotile")}};
        modeRule.actions.append(modeAction);
        PhosphorRules::RuleAction algoAction;
        algoAction.type = QString(PhosphorEngineRules::ActionType::SetTilingAlgorithm);
        algoAction.params = QJsonObject{{QString(PhosphorEngineRules::ActionParam::Algorithm), QStringLiteral("bsp")}};
        modeRule.actions.append(algoAction);
        QVERIFY(world.runtime->ruleService()->addRule(
            QString::fromUtf8(QJsonDocument(modeRule.toJson()).toJson(QJsonDocument::Compact))));
        QTRY_COMPARE(world.runtime->layoutManager()->assignmentEntryForScreen(kScreenA, 1, QString()).mode,
                     PhosphorZones::AssignmentEntry::Autotile);
        QCOMPARE(world.runtime->layoutManager()->assignmentEntryForScreen(kScreenA, 2, QString()).mode,
                 PhosphorZones::AssignmentEntry::Autotile);
        QTRY_VERIFY(world.autotile()->isActiveOnScreen(kScreenA));

        // Window gets a tile on desktop 2. Desktop 1 is never viewed again.
        world.openAutotileWindow(window, kScreenA);
        if (tracker->isWindowFloating(window)) {
            tracker->setWindowFloating(window, false);
            QCoreApplication::processEvents();
        }
        QVERIFY(world.autotile()->isWindowTracked(window));
        QVERIFY(!world.autotile()->isWindowFloatingInAutotile(window));

        // Monitor A disconnects, so the ScreenOrientation rule stops matching for kScreenA.
        world.screenSource->removeScreen(kScreenA);
        QCoreApplication::processEvents();
        QCOMPARE(world.runtime->layoutManager()->assignmentEntryForScreen(kScreenA, 1, QString()).mode,
                 PhosphorZones::AssignmentEntry::Snapping);
        tracker->setFrameGeometry(window, 2700, 100, 800, 600);
        PhosphorProtocol::OutputSettleRow row;
        row.windowId = window;
        row.screenId = kScreenB;
        row.sourceScreenId = kScreenA;
        row.sourceConnected = false;
        row.placeableNow = true;
        QCOMPARE(tracker->reportOutputSettle({row}).size(), 1);
        QCoreApplication::processEvents();

        const auto rec = tracker->service()->placementStore().peekExact(window);
        QVERIFY(rec);
        const auto slot = rec->slotFor(QString(PhosphorEngine::WindowPlacement::autotileEngineId()));
        QCOMPARE(slot.state, QString(PhosphorEngine::WindowPlacement::stateFloating()));
        QVERIFY2(!slot.isUserFloat(), "frozen snap float under a rule ending with the monitor must not count as user");
    }

    // Desktop 2 changes from autotile to snapping between two absences and back to autotile
    // after the second return: the window order must be preserved.
    void autotileChangedToSnappingBetweenAbsences_preservesOrder()
    {
        Session session;
        session.mode = Session::Snapping;
        QVERIFY(session.start(false));
        PhosphorZones::AssignmentEntry autotileEntry;
        autotileEntry.mode = PhosphorZones::AssignmentEntry::Autotile;
        autotileEntry.tilingAlgorithm = QStringLiteral("bsp");
        session.world->runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 2, QString(), autotileEntry);
        session.world->assignTiling(kScreenB, false);
        QCoreApplication::processEvents();

        auto* const vdm = session.world->runtime->virtualDesktopManager();
        vdm->updateScreenDesktop(kScreenA, 2);
        QCoreApplication::processEvents();

        QStringList windows;
        for (const QString& inst : {QStringLiteral("first"), QStringLiteral("second"), QStringLiteral("third")}) {
            const QString id = session.describe(inst, kScreenA, {2});
            session.world->openAutotileWindow(id, kScreenA);
            windows.append(id);
        }
        QCOMPARE(session.world->autotile()->managedWindowOrder(kScreenA), windows);

        // Switch to snapping desktop 1, absence 1 -> return 1 (desktop 1 in view).
        vdm->updateScreenDesktop(kScreenA, 1);
        QCoreApplication::processEvents();
        session.removeScreenA(windows);
        session.returnScreenA();
        for (const QString& w : std::as_const(windows)) {
            QCOMPARE(session.settle(w, true, /*isShown=*/false),
                     static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
        }

        // Switch hidden desktop 2 to snapping between absences.
        session.world->runtime->layoutManager()->assignLayoutById(kScreenA, 2, QString(), session.layouts.at(0));
        QCoreApplication::processEvents();

        // Absence 2 -> return 2 (desktop 1 in view, desktop 2 still snapping).
        session.removeScreenA(windows);
        session.returnScreenA();
        for (const QString& w : std::as_const(windows)) {
            session.settle(w, true, /*isShown=*/false);
        }

        // Switch desktop 2 back to autotile and open windows in reverse order: original order must hold.
        session.world->runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 2, QString(), autotileEntry);
        QCoreApplication::processEvents();
        vdm->updateScreenDesktop(kScreenA, 2);
        QCoreApplication::processEvents();
        for (qsizetype i = windows.size() - 1; i >= 0; --i) {
            session.world->openAutotileWindow(windows.at(i), kScreenA);
        }
        QCOMPARE(session.world->autotile()->managedWindowOrder(kScreenA), windows);
    }

    // A snapping zone that a window also held on an autotile desktop must survive two absences
    // and return when the desktop switches back to snapping.
    void zoneOnTilingDesktop_survivesTwoAbsences()
    {
        Session session;
        session.mode = Session::Snapping;
        QVERIFY(session.start(false));
        auto* const tracker = session.tracker();
        auto* const vdm = session.world->runtime->virtualDesktopManager();
        session.world->assignTiling(kScreenB, false);
        QCoreApplication::processEvents();

        vdm->updateScreenDesktop(kScreenA, 2);
        QCoreApplication::processEvents();
        const QString window = session.announce(QStringLiteral("one"), kScreenA, {2});
        const QString zoneId = session.zone(0, 1);
        session.world->runtime->snapService()->windowSnapped(window, zoneId, kScreenA);
        QCoreApplication::processEvents();
        QCOMPARE(tracker->service()->zonesForWindow(window), QStringList{zoneId});

        // Switch desktop 2 to autotile: zone stays as frozen memory.
        PhosphorZones::AssignmentEntry autotileEntry;
        autotileEntry.mode = PhosphorZones::AssignmentEntry::Autotile;
        autotileEntry.tilingAlgorithm = QStringLiteral("bsp");
        session.world->runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 2, QString(), autotileEntry);
        QCoreApplication::processEvents();
        session.world->openAutotileWindow(window, kScreenA);

        // Switch to desktop 1, go through two absences, and return with desktop 2 in view (autotile).
        vdm->updateScreenDesktop(kScreenA, 1);
        QCoreApplication::processEvents();
        session.removeScreenA({window});
        session.returnScreenA();
        QCOMPARE(session.settle(window, true, /*isShown=*/false),
                 static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));

        session.removeScreenA({window});
        session.world->screenSource->addScreen(World::screenA());
        tracker->seedScreenDesktop(kScreenA, 2);
        QCoreApplication::processEvents();
        QCOMPARE(session.settle(window, true, /*isShown=*/true),
                 static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
        QVERIFY(session.world->autotile()->isWindowTracked(window));

        // Switch desktop 2 back to snapping: the preserved zone must return.
        session.world->runtime->layoutManager()->assignLayoutById(kScreenA, 2, QString(), session.layouts.at(0));
        QCoreApplication::processEvents();
        QCOMPARE(tracker->service()->zonesForWindow(window), QStringList{zoneId});
    }

    // A frozen snap float on a monitor that switched to autotile must not be promoted
    // into a live m_globals float when that monitor disconnects, nor leak onto a second
    // snapping monitor.
    void frozenSnapFloatNotPromotedToGlobalOnMonitorRemoval()
    {
        World world(2, 2);
        QVERIFY(world.start());
        const auto* const layout = world.assignTwoZoneSnapping(kScreenA);
        world.assignTwoZoneSnapping(kScreenB);
        QCoreApplication::processEvents();

        auto* const tracker = world.runtime->windowTracker();
        const QString app = QStringLiteral("org.example.app");
        const QString instance = QStringLiteral("frozen");
        const QString window = world.pushWindow(instance, app, QRect(100, 100, 800, 600));
        world.showWindow(instance, app);
        world.runtime->snapService()->windowSnapped(window, layout->zones().at(0)->id().toString(), kScreenA);
        QCoreApplication::processEvents();
        tracker->setWindowFloating(window, true);
        QCoreApplication::processEvents();
        QVERIFY(world.snap()->isFloating(window));
        QVERIFY(!world.snap()->isFrozenFloat(window));

        // Switch kScreenA to autotile so the snap float becomes frozen memory.
        world.assignTiling(kScreenA, false);
        QCoreApplication::processEvents();
        world.openAutotileWindow(window, kScreenA);
        if (tracker->isWindowFloating(window)) {
            tracker->setWindowFloating(window, false);
            QCoreApplication::processEvents();
        }
        QVERIFY(world.autotile()->isWindowTracked(window));
        QVERIFY(!world.autotile()->isWindowFloatingInAutotile(window));
        QVERIFY(world.snap()->isFrozenFloat(window));

        // Disconnect kScreenA: the frozen snap float must NOT be promoted into m_globals.
        world.screenSource->removeScreen(kScreenA);
        QCoreApplication::processEvents();
        QVERIFY(!world.snap()->isFloating(window));

        // Settle onto snapping kScreenB: window must not leak as a snapping user float.
        tracker->setFrameGeometry(window, 2700, 100, 800, 600);
        PhosphorProtocol::OutputSettleRow row;
        row.windowId = window;
        row.screenId = kScreenB;
        row.sourceScreenId = kScreenA;
        row.sourceConnected = false;
        row.placeableNow = true;
        QCOMPARE(tracker->reportOutputSettle({row}).size(), 1);
        QCoreApplication::processEvents();
        QVERIFY(!world.snap()->isFloating(window));
        QVERIFY(!world.snap()->isUserFloat(window));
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

    // In placesOnMonitor, when no waiting place matches the active engine (classifiedFromPlaces
    // is false) and heldBy != snapId, the fallback must NOT read the frozen snapSlot.
    void startWithoutMonitor_tilingOwnerDoesNotFallBackToFrozenSnapSlot_data()
    {
        QTest::addColumn<bool>("isScrolling");
        QTest::addColumn<bool>("targetSnapping");
        for (const bool isScrolling : {false, true}) {
            const char* const eng = isScrolling ? "scrolling" : "autotile";
            QTest::addRow("%s on missing A, snapping on B", eng) << isScrolling << true;
            QTest::addRow("%s on missing A, %s on B", eng, eng) << isScrolling << false;
        }
    }
    void startWithoutMonitor_tilingOwnerDoesNotFallBackToFrozenSnapSlot()
    {
        QFETCH(bool, isScrolling);
        QFETCH(bool, targetSnapping);
        World world(2, 2, /*isScreenAAway=*/true);
        QVERIFY(world.start());
        world.assignTiling(kScreenA, isScrolling);
        if (targetSnapping) {
            world.assignTwoZoneSnapping(kScreenB);
        } else {
            world.assignTiling(kScreenB, isScrolling);
        }
        QCoreApplication::processEvents();

        auto* const tracker = world.runtime->windowTracker();
        const QString app = QStringLiteral("org.example.app");
        const QString instance = QStringLiteral("stale-snap");
        const QString window = QStringLiteral("%1|%2").arg(app, instance);
        const QString targetEngine = isScrolling ? QString(PhosphorEngine::WindowPlacement::scrollingEngineId())
                                                 : QString(PhosphorEngine::WindowPlacement::autotileEngineId());

        // Persist a placement on missing kScreenA with only a frozen snap user-float slot
        // and a released tiling slot so classifiedFromPlaces is false while heldBy != snapId.
        PhosphorEngine::WindowPlacement stored;
        stored.windowId = window;
        stored.appId = app;
        stored.screenId = kScreenA;
        stored.virtualDesktop = 1;
        PhosphorEngine::EngineSlot snapSlot;
        snapSlot.state = PhosphorEngine::WindowPlacement::stateFloating();
        snapSlot.engineDecided = false;
        snapSlot.placeByContext.insert({1, QString()}, {true, {}, false});
        stored.engines.insert(QString(PhosphorEngine::WindowPlacement::snapEngineId()), snapSlot);
        PhosphorEngine::EngineSlot tilingSlot;
        tilingSlot.state = PhosphorEngine::WindowPlacement::stateReleased();
        stored.engines.insert(targetEngine, tilingSlot);
        tracker->service()->recordPlacement(stored);

        // Announce the window on kScreenB and settle it (reportOutputSettle triggers takeWaitingPlaces).
        const QString pushed = world.pushWindow(instance, app, QRect(2700, 100, 800, 600));
        QCOMPARE(pushed, window);
        world.showWindow(instance, app);
        PhosphorProtocol::OutputSettleRow row;
        row.windowId = window;
        row.screenId = kScreenB;
        row.sourceScreenId = kScreenA;
        row.sourceConnected = false;
        row.placeableNow = true;
        QCOMPARE(tracker->reportOutputSettle({row}).size(), 1);
        QCoreApplication::processEvents();

        // Neither floatsInSnapping nor isFloatOfUser may have been inherited from snapSlot.
        if (targetSnapping) {
            QVERIFY(!world.snap()->isFloating(window));
            QVERIFY(!world.snap()->isUserFloat(window));
        } else {
            const auto rec = tracker->service()->placementStore().peekExact(window);
            QVERIFY(rec);
            QCOMPARE(rec->slotFor(targetEngine).state, QString(PhosphorEngine::WindowPlacement::stateFloating()));
            QVERIFY2(!rec->slotFor(targetEngine).isUserFloat(),
                     "tiling owner must not fall back to frozen snapSlot user float");
        }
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
        QTest::addRow("snapping back from autotile") << QStringLiteral("from_autotile");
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

    // Issue #296, Sequence 1: Three tiles in "Dwindle (Memory)" with first split 0.7.
    // The monitor goes away, a subset of windows comes back, the monitor goes away again,
    // and then all three return. The first split must remain 0.7 regardless of which subset
    // returned first or the return arrival order.
    void dwindleMemory_partialReturnAcrossTwoAbsences_preservesSplitRatio_data()
    {
        QTest::addColumn<QList<int>>("firstReturn");
        QTest::addColumn<QList<int>>("secondReturn");
        QTest::addRow("first two return, then in order") << QList<int>{0, 1} << QList<int>{0, 1, 2};
        QTest::addRow("last two return, then in order") << QList<int>{1, 2} << QList<int>{0, 1, 2};
        QTest::addRow("last two return, then reverse order") << QList<int>{1, 2} << QList<int>{2, 1, 0};
        QTest::addRow("first and third return, then in order") << QList<int>{0, 2} << QList<int>{0, 1, 2};
        QTest::addRow("only first returns, then in order") << QList<int>{0} << QList<int>{0, 1, 2};
    }
    void dwindleMemory_partialReturnAcrossTwoAbsences_preservesSplitRatio()
    {
        QFETCH(QList<int>, firstReturn);
        QFETCH(QList<int>, secondReturn);

        Session session;
        session.mode = Session::Autotile;
        QVERIFY(session.start(false));
        session.world->assignAutotile(kScreenA, QStringLiteral("dwindle-memory"));
        QCoreApplication::processEvents();

        QStringList windows;
        for (const QString& inst : {QStringLiteral("w0"), QStringLiteral("w1"), QStringLiteral("w2")}) {
            windows.append(session.announce(inst, kScreenA));
        }
        auto* const autotile = session.world->autotile();
        auto* initialState = autotile->tilingStateForScreen(kScreenA);
        QVERIFY(initialState && initialState->splitTree());
        const auto initialRoot = initialState->splitTree()->rootHandle();
        const auto initialInner = initialState->splitTree()->secondChild(initialRoot);
        QVERIFY(initialState->splitTree()->resizeSplitHandle(initialRoot, 0.7));
        QVERIFY(initialState->splitTree()->resizeSplitHandle(initialInner, 0.3));
        autotile->retile(kScreenA);
        QCoreApplication::processEvents();
        QCOMPARE(initialState->splitTree()->splitRatio(initialRoot), 0.7);
        QCOMPARE(initialState->splitTree()->splitRatio(initialInner), 0.3);

        // Absence 1 -> Return 1 (partial subset returns).
        session.removeScreenA(windows);
        session.returnScreenA();
        for (const int idx : firstReturn) {
            QCOMPARE(session.settle(windows.at(idx), true),
                     static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
        }

        // Absence 2 (while remaining window(s) are still away) -> Return 2 (all three return).
        QStringList liveOnA;
        for (const int idx : firstReturn) {
            liveOnA.append(windows.at(idx));
        }
        session.removeScreenA(liveOnA);
        session.returnScreenA();
        for (const int idx : secondReturn) {
            QCOMPARE(session.settle(windows.at(idx), true),
                     static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
        }
        autotile->retile(kScreenA);
        QCoreApplication::processEvents();

        const auto* const finalState = autotile->tilingStateForScreen(kScreenA);
        QVERIFY(finalState && finalState->splitTree());
        QCOMPARE(finalState->tiledWindows(), windows);
        QCOMPARE(finalState->splitTree()->leafOrder(), windows);
        const auto finalRoot = finalState->splitTree()->rootHandle();
        const auto finalInner = finalState->splitTree()->secondChild(finalRoot);
        QCOMPARE(finalState->splitTree()->splitRatio(finalRoot), 0.7);
        QCOMPARE(finalState->splitTree()->splitRatio(finalInner), 0.3);
        QCOMPARE(finalState->calculatedZones().size(), 3);
        QVERIFY(finalState->calculatedZones().at(0).width() > finalState->calculatedZones().at(1).width() * 2);
    }

    // Issue #296, Sequence 2: The monitor comes back and gets a new window. It goes away again
    // before an old window is back, and the new window closes. Then all old windows come back.
    void dwindleMemory_newWindowOpensAndClosesAcrossSecondAbsence_preservesSplitRatio_data()
    {
        QTest::addColumn<QList<int>>("firstReturn");
        QTest::addRow("two old windows plus new window") << QList<int>{0, 1};
        QTest::addRow("no old windows before new window") << QList<int>{};
        QTest::addRow("only first old window plus new window") << QList<int>{0};
    }
    void dwindleMemory_newWindowOpensAndClosesAcrossSecondAbsence_preservesSplitRatio()
    {
        QFETCH(QList<int>, firstReturn);

        Session session;
        session.mode = Session::Autotile;
        QVERIFY(session.start(false));
        session.world->assignAutotile(kScreenA, QStringLiteral("dwindle-memory"));
        QCoreApplication::processEvents();

        QStringList windows;
        for (const QString& inst : {QStringLiteral("w0"), QStringLiteral("w1"), QStringLiteral("w2")}) {
            windows.append(session.announce(inst, kScreenA));
        }
        auto* const autotile = session.world->autotile();
        auto* initialState = autotile->tilingStateForScreen(kScreenA);
        QVERIFY(initialState && initialState->splitTree());
        QVERIFY(initialState->splitTree()->resizeSplitHandle(initialState->splitTree()->rootHandle(), 0.7));
        autotile->retile(kScreenA);
        QCoreApplication::processEvents();

        // Absence 1 -> Return 1 -> subset returns + new window opens.
        session.removeScreenA(windows);
        session.returnScreenA();
        QStringList liveOnA;
        for (const int idx : firstReturn) {
            QCOMPARE(session.settle(windows.at(idx), true),
                     static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
            liveOnA.append(windows.at(idx));
        }
        const QString extra = session.announce(QStringLiteral("new"), kScreenA);
        liveOnA.append(extra);

        // Absence 2 before all old windows returned, then the new window closes.
        session.removeScreenA(liveOnA);
        session.world->runtime->tilingService()->windowClosed(extra);
        session.tracker()->windowClosed(extra, kScreenB);
        QCoreApplication::processEvents();

        // Return 2: all three old windows return.
        session.returnScreenA();
        for (const QString& w : std::as_const(windows)) {
            QCOMPARE(session.settle(w, true), static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
        }
        autotile->retile(kScreenA);
        QCoreApplication::processEvents();

        const auto* const finalState = autotile->tilingStateForScreen(kScreenA);
        QVERIFY(finalState && finalState->splitTree());
        QCOMPARE(finalState->tiledWindows(), windows);
        QCOMPARE(finalState->splitTree()->leafOrder(), windows);
        QCOMPARE(finalState->splitTree()->splitRatio(finalState->splitTree()->rootHandle()), 0.7);
    }

    // Issue #296, Sequence 3: Sequence 1 when the returning monitor has a different ID.
    void dwindleMemory_partialReturnWithChangedMonitorId_preservesSplitRatio()
    {
        const QString screenAAlt = QStringLiteral("Acme:DisplayAAlt:3003");
        Session session;
        session.mode = Session::Autotile;
        QVERIFY(session.start(false));
        session.world->assignAutotile(kScreenA, QStringLiteral("dwindle-memory"));
        session.world->assignAutotile(screenAAlt, QStringLiteral("dwindle-memory"));
        QCoreApplication::processEvents();

        QStringList windows;
        for (const QString& inst : {QStringLiteral("w0"), QStringLiteral("w1"), QStringLiteral("w2")}) {
            windows.append(session.announce(inst, kScreenA));
        }
        auto* const autotile = session.world->autotile();
        auto* initialState = autotile->tilingStateForScreen(kScreenA);
        QVERIFY(initialState && initialState->splitTree());
        QVERIFY(initialState->splitTree()->resizeSplitHandle(initialState->splitTree()->rootHandle(), 0.7));
        autotile->retile(kScreenA);
        QCoreApplication::processEvents();

        const auto settleBetween = [&](const QString& w, const QString& fromScreen, const QString& toScreen,
                                       const QString& s0Screen, bool sourceConnected) {
            PhosphorProtocol::OutputSettleRow row;
            row.windowId = w;
            row.outputUuid = toScreen == kScreenB ? QStringLiteral("uuid-b") : QStringLiteral("uuid-a");
            row.screenId = toScreen;
            row.sourceScreenId = fromScreen;
            row.sourceConnected = sourceConnected;
            row.placeableNow = true;
            row.hasS0 = true;
            row.s0Uuid = QStringLiteral("uuid-a");
            row.s0ScreenId = s0Screen;
            const QRect frame(toScreen == kScreenB ? 2700 : 100, 100, 800, 600);
            session.tracker()->setFrameGeometry(w, frame.x(), frame.y(), frame.width(), frame.height());
            const auto verdicts = session.tracker()->reportOutputSettle({row});
            QCoreApplication::processEvents();
            return verdicts.isEmpty() ? 0U : static_cast<quint32>(verdicts.constFirst().verdict);
        };

        // Absence 1: kScreenA disconnects.
        session.removeScreenA(windows);

        // Return 1 under another monitor ID (screenAAlt): two windows return (w1, w2), w0 stays parked on kScreenA.
        PhysicalScreen altScreen = World::screenA();
        altScreen.identifier = screenAAlt;
        session.world->screenSource->addScreen(altScreen);
        session.tracker()->seedScreenDesktop(screenAAlt, 1);
        QCoreApplication::processEvents();
        QCOMPARE(settleBetween(windows.at(1), kScreenB, screenAAlt, kScreenA, true),
                 static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
        QCOMPARE(settleBetween(windows.at(2), kScreenB, screenAAlt, kScreenA, true),
                 static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));

        // Absence 2: screenAAlt disconnects. w1 and w2 park under screenAAlt while w0 stays parked under kScreenA.
        session.world->screenSource->removeScreen(screenAAlt);
        QCoreApplication::processEvents();
        settleBetween(windows.at(1), screenAAlt, kScreenB, screenAAlt, false);
        settleBetween(windows.at(2), screenAAlt, kScreenB, screenAAlt, false);

        // Return 2 under screenAAlt: all three windows return (w1, w2 from screenAAlt, w0 from kScreenA).
        session.world->screenSource->addScreen(altScreen);
        session.tracker()->seedScreenDesktop(screenAAlt, 1);
        QCoreApplication::processEvents();
        QCOMPARE(settleBetween(windows.at(1), kScreenB, screenAAlt, screenAAlt, true),
                 static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
        QCOMPARE(settleBetween(windows.at(2), kScreenB, screenAAlt, screenAAlt, true),
                 static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
        QCOMPARE(settleBetween(windows.at(0), kScreenB, screenAAlt, kScreenA, true),
                 static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
        autotile->retile(screenAAlt);
        QCoreApplication::processEvents();

        const auto* const finalState = autotile->tilingStateForScreen(screenAAlt);
        QVERIFY(finalState && finalState->splitTree());
        QCOMPARE(finalState->tiledWindows(), windows);
        QCOMPARE(finalState->splitTree()->leafOrder(), windows);
        QCOMPARE(finalState->splitTree()->splitRatio(finalState->splitTree()->rootHandle()), 0.7);
    }

    // Issue #296, Sequence 4: Three tiles on a desktop that does not show.
    // The monitor goes away and comes back twice, with all windows, while desktop 1 stays shown.
    void dwindleMemory_hiddenDesktopTwoAbsences_preservesSplitRatio_data()
    {
        QTest::addColumn<bool>("shownDesktopSnapping");
        QTest::addRow("shown desktop is autotile (outOfView path)") << false;
        QTest::addRow("shown desktop is snapping (grants path)") << true;
    }
    void dwindleMemory_hiddenDesktopTwoAbsences_preservesSplitRatio()
    {
        QFETCH(bool, shownDesktopSnapping);

        Session session;
        session.mode = shownDesktopSnapping ? Session::Snapping : Session::Autotile;
        QVERIFY(session.start(false));
        PhosphorZones::AssignmentEntry memEntry;
        memEntry.mode = PhosphorZones::AssignmentEntry::Autotile;
        memEntry.tilingAlgorithm = QStringLiteral("dwindle-memory");
        if (!shownDesktopSnapping) {
            session.world->assignAutotile(kScreenA, QStringLiteral("dwindle-memory"));
        } else {
            session.world->runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 2, QString(), memEntry);
        }
        QCoreApplication::processEvents();

        auto* const vdm = session.world->runtime->virtualDesktopManager();
        auto* const autotile = session.world->autotile();
        vdm->updateScreenDesktop(kScreenA, 2);
        QCoreApplication::processEvents();

        QStringList windows;
        for (const QString& inst : {QStringLiteral("w0"), QStringLiteral("w1"), QStringLiteral("w2")}) {
            const QString id = session.describe(inst, kScreenA, {2});
            session.world->openAutotileWindow(id, kScreenA);
            windows.append(id);
        }
        auto* initialState = autotile->tilingStateForScreen(kScreenA);
        QVERIFY(initialState && initialState->splitTree());
        QVERIFY(initialState->splitTree()->resizeSplitHandle(initialState->splitTree()->rootHandle(), 0.7));
        autotile->retile(kScreenA);
        QCoreApplication::processEvents();

        // Hide desktop 2 by switching to desktop 1.
        vdm->updateScreenDesktop(kScreenA, 1);
        QCoreApplication::processEvents();

        // Two full absences and returns while desktop 1 stays shown.
        for (int cycle = 0; cycle < 2; ++cycle) {
            session.removeScreenA(windows);
            session.returnScreenA();
            for (const QString& w : std::as_const(windows)) {
                QCOMPARE(session.settle(w, true, /*isShown=*/false),
                         static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
            }
        }

        // Finally show desktop 2.
        vdm->updateScreenDesktop(kScreenA, 2);
        QCoreApplication::processEvents();
        if (shownDesktopSnapping) {
            for (const QString& w : std::as_const(windows)) {
                session.world->openAutotileWindow(w, kScreenA);
            }
        }
        autotile->retile(kScreenA);
        QCoreApplication::processEvents();

        const auto* const finalState = autotile->tilingStateForScreen(kScreenA);
        QVERIFY(finalState && finalState->splitTree());
        QCOMPARE(finalState->tiledWindows(), windows);
        QCOMPARE(finalState->splitTree()->leafOrder(), windows);
        QCOMPARE(finalState->splitTree()->splitRatio(finalState->splitTree()->rootHandle()), 0.7);
    }

    // Issue #296, Anti-regression 1: Switching to an algorithm without memory and back
    // while a window still waits must end old memory.
    void dwindleMemory_switchToNonMemoryAndBackWhileWaiting_clearsOldMemory_data()
    {
        QTest::addColumn<bool>("globalSwitch");
        QTest::addColumn<bool>("changedMonitorId");
        QTest::addRow("per-screen algorithm switch") << false << false;
        QTest::addRow("global algorithm switch") << true << false;
        QTest::addRow("changed monitor ID, per-screen switch") << false << true;
    }
    void dwindleMemory_switchToNonMemoryAndBackWhileWaiting_clearsOldMemory()
    {
        QFETCH(bool, globalSwitch);
        QFETCH(bool, changedMonitorId);

        const QString returnedId = changedMonitorId ? QStringLiteral("Acme:DisplayAAlt:3003") : kScreenA;
        Session session;
        session.mode = Session::Autotile;
        QVERIFY(session.start(false));
        auto* const autotile = session.world->autotile();
        if (globalSwitch) {
            session.world->assignAutotile(kScreenA, QString());
            autotile->setAlgorithm(QStringLiteral("dwindle-memory"));
        } else {
            session.world->assignAutotile(kScreenA, QStringLiteral("dwindle-memory"));
            if (changedMonitorId) {
                session.world->assignAutotile(returnedId, QStringLiteral("dwindle-memory"));
            }
        }
        QCoreApplication::processEvents();

        QStringList windows;
        for (const QString& inst : {QStringLiteral("w0"), QStringLiteral("w1"), QStringLiteral("w2")}) {
            windows.append(session.announce(inst, kScreenA));
        }
        auto* initialState = autotile->tilingStateForScreen(kScreenA);
        QVERIFY(initialState && initialState->splitTree());
        QVERIFY(initialState->splitTree()->resizeSplitHandle(initialState->splitTree()->rootHandle(), 0.7));
        autotile->retile(kScreenA);
        QCoreApplication::processEvents();

        const auto settleOnReturned = [&](const QString& w) {
            PhosphorProtocol::OutputSettleRow row;
            row.windowId = w;
            row.outputUuid = QStringLiteral("uuid-a");
            row.screenId = returnedId;
            row.sourceScreenId = kScreenB;
            row.sourceConnected = true;
            row.placeableNow = true;
            row.hasS0 = true;
            row.s0Uuid = QStringLiteral("uuid-a");
            row.s0ScreenId = kScreenA;
            session.tracker()->setFrameGeometry(w, 100, 100, 800, 600);
            const auto verdicts = session.tracker()->reportOutputSettle({row});
            QCoreApplication::processEvents();
            return verdicts.isEmpty() ? 0U : static_cast<quint32>(verdicts.constFirst().verdict);
        };

        // Absence 1: w1 and w2 return. w0 (which held the 0.7 root split) stays parked.
        session.removeScreenA(windows);
        if (changedMonitorId) {
            PhysicalScreen altScreen = World::screenA();
            altScreen.identifier = returnedId;
            session.world->screenSource->addScreen(altScreen);
            session.tracker()->seedScreenDesktop(returnedId, 1);
            QCoreApplication::processEvents();
        } else {
            session.returnScreenA();
        }
        QCOMPARE(settleOnReturned(windows.at(1)), static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
        QCOMPARE(settleOnReturned(windows.at(2)), static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));

        // Switch to a non-memory algorithm ("bsp") and back to "dwindle-memory" while w0 still waits.
        if (globalSwitch) {
            autotile->setAlgorithm(QStringLiteral("bsp"));
            QCoreApplication::processEvents();
            autotile->setAlgorithm(QStringLiteral("dwindle-memory"));
        } else {
            session.world->assignAutotile(returnedId, QStringLiteral("bsp"));
            session.world->assignAutotile(returnedId, QStringLiteral("dwindle-memory"));
        }
        QCoreApplication::processEvents();

        // Now w0 returns: old 0.7 memory must NOT come back.
        QCOMPARE(settleOnReturned(windows.at(0)), static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
        autotile->retile(returnedId);
        QCoreApplication::processEvents();

        const auto* const finalState = autotile->tilingStateForScreen(returnedId);
        QVERIFY(finalState && finalState->splitTree());
        QCOMPARE(finalState->tiledWindows(), windows);
        QCOMPARE(finalState->splitTree()->leafOrder(), windows);
        QCOMPARE(finalState->splitTree()->splitRatio(finalState->splitTree()->rootHandle()), 0.5);
    }

    // Issue #296, Anti-regression 2: When the last window returns but does not fit
    // (window limit -> floats), old memory must NOT replace newer split sizes.
    void dwindleMemory_returningWindowOverflowsCap_keepsNewerSplitRatio()
    {
        Session session;
        session.mode = Session::Autotile;
        QVERIFY(session.start(false));
        session.world->assignAutotile(kScreenA, QStringLiteral("dwindle-memory"));
        QCoreApplication::processEvents();

        QStringList windows;
        for (const QString& inst : {QStringLiteral("w0"), QStringLiteral("w1"), QStringLiteral("w2")}) {
            windows.append(session.announce(inst, kScreenA));
        }
        auto* const autotile = session.world->autotile();
        auto* initialState = autotile->tilingStateForScreen(kScreenA);
        QVERIFY(initialState && initialState->splitTree());
        QVERIFY(initialState->splitTree()->resizeSplitHandle(initialState->splitTree()->rootHandle(), 0.7));
        autotile->retile(kScreenA);
        QCoreApplication::processEvents();

        // Absence 1 -> w0 and w1 return.
        session.removeScreenA(windows);
        session.returnScreenA();
        QCOMPARE(session.settle(windows.at(0), true),
                 static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
        QCOMPARE(session.settle(windows.at(1), true),
                 static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));

        // User resizes (w0, w1) to a newer ratio 0.3 and lowers the window limit to 2.
        auto* liveState = autotile->tilingStateForScreen(kScreenA);
        QVERIFY(liveState && liveState->splitTree());
        QVERIFY(liveState->splitTree()->resizeSplitHandle(liveState->splitTree()->rootHandle(), 0.3));
        autotile->config()->maxWindows = 2;
        autotile->retile(kScreenA);
        QCoreApplication::processEvents();
        QCOMPARE(liveState->splitTree()->splitRatio(liveState->splitTree()->rootHandle()), 0.3);

        // w2 returns, exceeds maxWindows=2, and floats. The (w0, w1) split keeps 0.3.
        QCOMPARE(session.settle(windows.at(2), true),
                 static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
        autotile->retile(kScreenA);
        QCoreApplication::processEvents();

        QVERIFY(liveState->isFloating(windows.at(2)));
        QCOMPARE(liveState->tiledWindows(), QStringList({windows.at(0), windows.at(1)}));
        QCOMPARE(liveState->splitTree()->leafOrder(), QStringList({windows.at(0), windows.at(1)}));
        QCOMPARE(liveState->splitTree()->splitRatio(liveState->splitTree()->rootHandle()), 0.3);
    }

    // Issue #296, Anti-regression 3: On a hidden desktop, if the last window returns and
    // then closes, old memory must NOT have replaced newer split sizes.
    void dwindleMemory_hiddenDesktopReturnThenClose_keepsNewerSplitRatio()
    {
        Session session;
        session.mode = Session::Autotile;
        QVERIFY(session.start(false));
        session.world->assignAutotile(kScreenA, QStringLiteral("dwindle-memory"));
        QCoreApplication::processEvents();

        auto* const vdm = session.world->runtime->virtualDesktopManager();
        auto* const autotile = session.world->autotile();
        vdm->updateScreenDesktop(kScreenA, 2);
        QCoreApplication::processEvents();

        QStringList windows;
        for (const QString& inst : {QStringLiteral("w0"), QStringLiteral("w1"), QStringLiteral("w2")}) {
            const QString id = session.describe(inst, kScreenA, {2});
            session.world->openAutotileWindow(id, kScreenA);
            windows.append(id);
        }
        auto* initialState = autotile->tilingStateForScreen(kScreenA);
        QVERIFY(initialState && initialState->splitTree());
        QVERIFY(initialState->splitTree()->resizeSplitHandle(initialState->splitTree()->rootHandle(), 0.7));
        autotile->retile(kScreenA);
        QCoreApplication::processEvents();

        // Hide desktop 2, absence 1 -> return 1 (only w0 and w1 return).
        vdm->updateScreenDesktop(kScreenA, 1);
        QCoreApplication::processEvents();
        session.removeScreenA(windows);
        session.returnScreenA();
        QCOMPARE(session.settle(windows.at(0), true, /*isShown=*/false),
                 static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
        QCOMPARE(session.settle(windows.at(1), true, /*isShown=*/false),
                 static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));

        // View desktop 2, give (w0, w1) a newer split ratio 0.3, then hide desktop 2 again.
        vdm->updateScreenDesktop(kScreenA, 2);
        QCoreApplication::processEvents();
        auto* state2 = autotile->tilingStateForScreen(kScreenA);
        QVERIFY(state2 && state2->splitTree());
        QVERIFY(state2->splitTree()->resizeSplitHandle(state2->splitTree()->rootHandle(), 0.3));
        autotile->retile(kScreenA);
        QCoreApplication::processEvents();
        vdm->updateScreenDesktop(kScreenA, 1);
        QCoreApplication::processEvents();

        // w2 returns to hidden desktop 2 and then closes before desktop 2 is shown again.
        QCOMPARE(session.settle(windows.at(2), true, /*isShown=*/false),
                 static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
        session.world->runtime->tilingService()->windowClosed(windows.at(2));
        session.tracker()->windowClosed(windows.at(2), kScreenA);
        QCoreApplication::processEvents();

        // Show desktop 2 again: (w0, w1) must keep the newer 0.3 ratio.
        vdm->updateScreenDesktop(kScreenA, 2);
        QCoreApplication::processEvents();
        autotile->retile(kScreenA);
        QCoreApplication::processEvents();

        const auto* const finalState = autotile->tilingStateForScreen(kScreenA);
        QVERIFY(finalState && finalState->splitTree());
        QCOMPARE(finalState->tiledWindows(), QStringList({windows.at(0), windows.at(1)}));
        QCOMPARE(finalState->splitTree()->leafOrder(), QStringList({windows.at(0), windows.at(1)}));
        QCOMPARE(finalState->splitTree()->splitRatio(finalState->splitTree()->rootHandle()), 0.3);
    }

    // Issue #296, Adjacent fault + Anti-regression 4:
    // 1) Swapping two windows before the last one returns keeps tree leafOrder aligned with tiledWindows.
    // 2) Swapping tiles on a hidden desktop between two absences preserves the swapped order and split ratio.
    // 3) Toggling autotile off and back on with swapped window order does not restore a mismatched tree.
    void dwindleMemory_swapBeforeReturnAndToggle_keepsAlignedOrderAndSplit()
    {
        Session session;
        session.mode = Session::Autotile;
        QVERIFY(session.start(false));
        session.world->assignAutotile(kScreenA, QStringLiteral("dwindle-memory"));
        QCoreApplication::processEvents();

        auto* const autotile = session.world->autotile();
        auto* const vdm = session.world->runtime->virtualDesktopManager();

        // Part 1: One absence, user swaps w0 and w1 before w2 returns.
        QStringList windows;
        for (const QString& inst : {QStringLiteral("w0"), QStringLiteral("w1"), QStringLiteral("w2")}) {
            windows.append(session.announce(inst, kScreenA));
        }
        auto* state1 = autotile->tilingStateForScreen(kScreenA);
        QVERIFY(state1 && state1->splitTree());
        QVERIFY(state1->splitTree()->resizeSplitHandle(state1->splitTree()->rootHandle(), 0.7));
        autotile->retile(kScreenA);
        QCoreApplication::processEvents();

        session.removeScreenA(windows);
        session.returnScreenA();
        QCOMPARE(session.settle(windows.at(0), true),
                 static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
        QCOMPARE(session.settle(windows.at(1), true),
                 static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));

        autotile->swapWindows(windows.at(0), windows.at(1));
        QCoreApplication::processEvents();

        QCOMPARE(session.settle(windows.at(2), true),
                 static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
        autotile->retile(kScreenA);
        QCoreApplication::processEvents();

        const QStringList swappedOrder{windows.at(1), windows.at(0), windows.at(2)};
        const auto* const afterSwap = autotile->tilingStateForScreen(kScreenA);
        QVERIFY(afterSwap && afterSwap->splitTree());
        QCOMPARE(afterSwap->tiledWindows(), swappedOrder);
        QCOMPARE(afterSwap->splitTree()->leafOrder(), swappedOrder);
        QCOMPARE(afterSwap->splitTree()->splitRatio(afterSwap->splitTree()->rootHandle()), 0.7);

        // Part 2: Hidden desktop 2 swap between two absences preserves swapped order and 0.7 split.
        vdm->updateScreenDesktop(kScreenA, 2);
        QCoreApplication::processEvents();
        QStringList d2Windows;
        for (const QString& inst : {QStringLiteral("h0"), QStringLiteral("h1"), QStringLiteral("h2")}) {
            const QString id = session.describe(inst, kScreenA, {2});
            session.world->openAutotileWindow(id, kScreenA);
            d2Windows.append(id);
        }
        auto* state2 = autotile->tilingStateForScreen(kScreenA);
        QVERIFY(state2 && state2->splitTree());
        QVERIFY(state2->splitTree()->resizeSplitHandle(state2->splitTree()->rootHandle(), 0.7));
        autotile->retile(kScreenA);
        QCoreApplication::processEvents();

        vdm->updateScreenDesktop(kScreenA, 1);
        QCoreApplication::processEvents();
        session.removeScreenA(windows + d2Windows);
        session.returnScreenA();
        for (const QString& w : std::as_const(windows)) {
            QCOMPARE(session.settle(w, true), static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
        }
        for (const QString& w : std::as_const(d2Windows)) {
            QCOMPARE(session.settle(w, true, /*isShown=*/false),
                     static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
        }

        // Program swaps h0 and h1 on hidden desktop 2 before the second absence.
        autotile->swapWindows(d2Windows.at(0), d2Windows.at(1));
        QCoreApplication::processEvents();

        session.removeScreenA(windows + d2Windows);
        session.returnScreenA();
        for (const QString& w : std::as_const(d2Windows)) {
            QCOMPARE(session.settle(w, true, /*isShown=*/false),
                     static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
        }
        vdm->updateScreenDesktop(kScreenA, 2);
        QCoreApplication::processEvents();
        autotile->retile(kScreenA);
        QCoreApplication::processEvents();

        const QStringList d2Swapped{d2Windows.at(1), d2Windows.at(0), d2Windows.at(2)};
        const auto* const finalD2 = autotile->tilingStateForScreen(kScreenA);
        QVERIFY(finalD2 && finalD2->splitTree());
        QCOMPARE(finalD2->tiledWindows(), d2Swapped);
        QCOMPARE(finalD2->splitTree()->leafOrder(), d2Swapped);
        QCOMPARE(finalD2->splitTree()->splitRatio(finalD2->splitTree()->rootHandle()), 0.7);

        // Part 3: Stashed split tree (toggle off/on) must not restore when window order changed.
        autotile->setAutotileScreens(QSet<QString>{kScreenB});
        QCoreApplication::processEvents();
        autotile->setAutotileScreens(QSet<QString>{kScreenA, kScreenB});
        QCoreApplication::processEvents();
        // Re-open in a different order than d2Swapped (h0, h1, h2).
        for (const QString& w : std::as_const(d2Windows)) {
            session.world->openAutotileWindow(w, kScreenA);
        }
        autotile->retile(kScreenA);
        QCoreApplication::processEvents();

        const auto* const afterToggle = autotile->tilingStateForScreen(kScreenA);
        QVERIFY(afterToggle && afterToggle->splitTree());
        QCOMPARE(afterToggle->tiledWindows(), d2Windows);
        QCOMPARE(afterToggle->splitTree()->leafOrder(), d2Windows);
        QCOMPARE(afterToggle->splitTree()->splitRatio(afterToggle->splitTree()->rootHandle()), 0.5);
    }

    // Issue #296 regression: Two-absence partial return {w0, w2} followed by {w1, w2, w0}
    // preserves both the 0.7 root split and the 0.3 inner split.
    void dwindleMemory_twoAbsencePartialReturn_preservesBothSplits()
    {
        Session session;
        session.mode = Session::Autotile;
        QVERIFY(session.start(false));
        session.world->assignAutotile(kScreenA, QStringLiteral("dwindle-memory"));
        QCoreApplication::processEvents();

        QStringList windows;
        for (const QString& inst : {QStringLiteral("w0"), QStringLiteral("w1"), QStringLiteral("w2")}) {
            windows.append(session.announce(inst, kScreenA));
        }
        auto* const autotile = session.world->autotile();
        auto* initialState = autotile->tilingStateForScreen(kScreenA);
        QVERIFY(initialState && initialState->splitTree());
        const auto root0 = initialState->splitTree()->rootHandle();
        const auto inner0 = initialState->splitTree()->secondChild(root0);
        QVERIFY(initialState->splitTree()->resizeSplitHandle(root0, 0.7));
        QVERIFY(initialState->splitTree()->resizeSplitHandle(inner0, 0.3));
        autotile->retile(kScreenA);
        QCoreApplication::processEvents();

        // Absence 1: all three park. Return 1: w0 and w2 return while w1 stays parked.
        session.removeScreenA(windows);
        session.returnScreenA();
        QCOMPARE(session.settle(windows.at(0), true),
                 static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
        QCOMPARE(session.settle(windows.at(2), true),
                 static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));

        // Absence 2: w0 and w2 park while w1 is still waiting.
        session.removeScreenA({windows.at(0), windows.at(2)});
        session.returnScreenA();

        // Return 2: w1, w2, w0 return in that order.
        QCOMPARE(session.settle(windows.at(1), true),
                 static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
        QCOMPARE(session.settle(windows.at(2), true),
                 static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
        QCOMPARE(session.settle(windows.at(0), true),
                 static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
        autotile->retile(kScreenA);
        QCoreApplication::processEvents();

        const auto* const finalState = autotile->tilingStateForScreen(kScreenA);
        QVERIFY(finalState && finalState->splitTree());
        QCOMPARE(finalState->tiledWindows(), windows);
        QCOMPARE(finalState->splitTree()->leafOrder(), windows);
        const auto root = finalState->splitTree()->rootHandle();
        const auto inner = finalState->splitTree()->secondChild(root);
        QCOMPARE(finalState->splitTree()->splitRatio(root), 0.7);
        QCOMPARE(finalState->splitTree()->splitRatio(inner), 0.3);
        QVERIFY(!finalState->splitTree()->splitHorizontal(root));
        QVERIFY(finalState->splitTree()->splitHorizontal(inner));
    }

    // Issue #296 regression: 4-window tree root(0.7, w0, n1(0.3, w1, n2(0.6, w2, w3)))
    // preserves exact topology, alternating axes, and all three ratios across reverse return
    // and two-absence partial return.
    void dwindleMemory_fourWindowReverseAndTwoAbsence_preservesTopologyAndRatios_data()
    {
        QTest::addColumn<bool>("twoAbsences");
        QTest::addRow("single absence reverse return {w3, w2, w1, w0}") << false;
        QTest::addRow("two absences {w1, w2, w3} then {w0, w1, w2, w3}") << true;
    }
    void dwindleMemory_fourWindowReverseAndTwoAbsence_preservesTopologyAndRatios()
    {
        QFETCH(bool, twoAbsences);

        Session session;
        session.mode = Session::Autotile;
        QVERIFY(session.start(false));
        session.world->assignAutotile(kScreenA, QStringLiteral("dwindle-memory"));
        QCoreApplication::processEvents();

        QStringList windows;
        for (const QString& inst :
             {QStringLiteral("w0"), QStringLiteral("w1"), QStringLiteral("w2"), QStringLiteral("w3")}) {
            windows.append(session.announce(inst, kScreenA));
        }
        auto* const autotile = session.world->autotile();
        auto* initialState = autotile->tilingStateForScreen(kScreenA);
        QVERIFY(initialState && initialState->splitTree());
        auto* const initTree = initialState->splitTree();
        const auto r0 = initTree->rootHandle();
        const auto n1Init = initTree->secondChild(r0);
        const auto n2Init = initTree->secondChild(n1Init);
        QVERIFY(initTree->resizeSplitHandle(r0, 0.7));
        QVERIFY(initTree->resizeSplitHandle(n1Init, 0.3));
        QVERIFY(initTree->resizeSplitHandle(n2Init, 0.6));
        autotile->retile(kScreenA);
        QCoreApplication::processEvents();

        if (!twoAbsences) {
            session.removeScreenA(windows);
            session.returnScreenA();
            for (int i = 3; i >= 0; --i) {
                QCOMPARE(session.settle(windows.at(i), true),
                         static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
            }
        } else {
            // Absence 1 -> Return 1: {w1, w2, w3} return while w0 stays parked.
            session.removeScreenA(windows);
            session.returnScreenA();
            for (int i = 1; i <= 3; ++i) {
                QCOMPARE(session.settle(windows.at(i), true),
                         static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
            }
            // Absence 2 -> Return 2: all four windows return.
            session.removeScreenA({windows.at(1), windows.at(2), windows.at(3)});
            session.returnScreenA();
            for (int i = 0; i <= 3; ++i) {
                QCOMPARE(session.settle(windows.at(i), true),
                         static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
            }
        }
        autotile->retile(kScreenA);
        QCoreApplication::processEvents();

        const auto* const finalState = autotile->tilingStateForScreen(kScreenA);
        QVERIFY(finalState && finalState->splitTree());
        const auto* const tree = finalState->splitTree();
        QCOMPARE(finalState->tiledWindows(), windows);
        QCOMPARE(tree->leafOrder(), windows);

        const auto root = tree->rootHandle();
        const auto n1 = tree->secondChild(root);
        const auto n2 = tree->secondChild(n1);
        QCOMPARE(tree->windowId(tree->firstChild(root)), windows.at(0));
        QCOMPARE(tree->windowId(tree->firstChild(n1)), windows.at(1));
        QCOMPARE(tree->windowId(tree->firstChild(n2)), windows.at(2));
        QCOMPARE(tree->windowId(tree->secondChild(n2)), windows.at(3));
        QCOMPARE(tree->splitRatio(root), 0.7);
        QCOMPARE(tree->splitRatio(n1), 0.3);
        QCOMPARE(tree->splitRatio(n2), 0.6);
        QVERIFY(!tree->splitHorizontal(root));
        QVERIFY(tree->splitHorizontal(n1));
        QVERIFY(!tree->splitHorizontal(n2));
    }

    // Issue #296 regression. A global algorithm reset clears prior split memory even when
    // the waiting window comes from a per-screen algorithm output.
    void dwindleMemory_globalResetWithOwnAlgoParkToGlobalMonitor_clearsOldMemory()
    {
        const QString returnedId = QStringLiteral("Acme:DisplayAAlt:3003");
        Session session;
        session.mode = Session::Autotile;
        QVERIFY(session.start(false));
        auto* const autotile = session.world->autotile();
        autotile->setAlgorithm(QStringLiteral("dwindle-memory"));
        // kScreenA uses its own per-screen algorithm (ownAlgorithm = true).
        session.world->assignAutotile(kScreenA, QStringLiteral("dwindle-memory"));
        // returnedId follows the global algorithm (ownAlgorithm = false).
        session.world->assignAutotile(returnedId, QString());
        QCoreApplication::processEvents();

        QStringList windows;
        for (const QString& inst : {QStringLiteral("w0"), QStringLiteral("w1"), QStringLiteral("w2")}) {
            windows.append(session.announce(inst, kScreenA));
        }
        auto* initialState = autotile->tilingStateForScreen(kScreenA);
        QVERIFY(initialState && initialState->splitTree());
        QVERIFY(initialState->splitTree()->resizeSplitHandle(initialState->splitTree()->rootHandle(), 0.7));
        autotile->retile(kScreenA);
        QCoreApplication::processEvents();

        const auto settleOnReturned = [&](const QString& w) {
            PhosphorProtocol::OutputSettleRow row;
            row.windowId = w;
            row.outputUuid = QStringLiteral("uuid-a");
            row.screenId = returnedId;
            row.sourceScreenId = kScreenB;
            row.sourceConnected = true;
            row.placeableNow = true;
            row.hasS0 = true;
            row.s0Uuid = QStringLiteral("uuid-a");
            row.s0ScreenId = kScreenA;
            session.tracker()->setFrameGeometry(w, 100, 100, 800, 600);
            const auto verdicts = session.tracker()->reportOutputSettle({row});
            QCoreApplication::processEvents();
            return verdicts.isEmpty() ? 0U : static_cast<quint32>(verdicts.constFirst().verdict);
        };

        // Disconnect kScreenA and return w1 and w2 on returnedId while w0 stays parked under kScreenA.
        session.removeScreenA(windows);
        PhysicalScreen altScreen = World::screenA();
        altScreen.identifier = returnedId;
        session.world->screenSource->addScreen(altScreen);
        session.tracker()->seedScreenDesktop(returnedId, 1);
        QCoreApplication::processEvents();
        QCOMPARE(settleOnReturned(windows.at(1)), static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
        QCOMPARE(settleOnReturned(windows.at(2)), static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));

        // Switch global algorithm to non-memory ("bsp") and back while w0 waits under kScreenA.
        autotile->setAlgorithm(QStringLiteral("bsp"));
        QCoreApplication::processEvents();
        autotile->setAlgorithm(QStringLiteral("dwindle-memory"));
        QCoreApplication::processEvents();

        // w0 returns to global-following returnedId: old 0.7 memory must not return.
        QCOMPARE(settleOnReturned(windows.at(0)), static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
        autotile->retile(returnedId);
        QCoreApplication::processEvents();

        const auto* const finalState = autotile->tilingStateForScreen(returnedId);
        QVERIFY(finalState && finalState->splitTree());
        QCOMPARE(finalState->tiledWindows(), windows);
        QCOMPARE(finalState->splitTree()->splitRatio(finalState->splitTree()->rootHandle()), 0.5);
    }

    // Issue #296 regression: Toggling to snapping during a partial return stashes only the
    // returning window's share so remaining parked windows keep theirs after toggling back.
    void dwindleMemory_toggleToSnappingDuringPartialReturn_keepsRemainingParkedShares()
    {
        Session session;
        session.mode = Session::Autotile;
        QVERIFY(session.start(false));
        session.world->assignAutotile(kScreenA, QStringLiteral("dwindle-memory"));
        QCoreApplication::processEvents();

        QStringList windows;
        for (const QString& inst : {QStringLiteral("w0"), QStringLiteral("w1"), QStringLiteral("w2")}) {
            windows.append(session.announce(inst, kScreenA));
        }
        auto* const autotile = session.world->autotile();
        auto* initialState = autotile->tilingStateForScreen(kScreenA);
        QVERIFY(initialState && initialState->splitTree());
        const auto root0 = initialState->splitTree()->rootHandle();
        const auto inner0 = initialState->splitTree()->secondChild(root0);
        QVERIFY(initialState->splitTree()->resizeSplitHandle(root0, 0.7));
        QVERIFY(initialState->splitTree()->resizeSplitHandle(inner0, 0.3));
        autotile->retile(kScreenA);
        QCoreApplication::processEvents();

        // Absence 1: kScreenA disconnects.
        session.removeScreenA(windows);

        // Switch kScreenA to snapping before w0 returns.
        session.world->assignTwoZoneSnapping(kScreenA);
        QCoreApplication::processEvents();
        session.returnScreenA();

        // w0 settles while kScreenA is snapping (only w0 is stashed, w1 and w2 stay in park).
        session.settle(windows.at(0), true);

        // Switch kScreenA back to dwindle-memory before w1 and w2 return.
        session.world->assignAutotile(kScreenA, QStringLiteral("dwindle-memory"));
        QCoreApplication::processEvents();
        session.world->openAutotileWindow(windows.at(0), kScreenA);
        QCOMPARE(session.settle(windows.at(1), true),
                 static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
        QCOMPARE(session.settle(windows.at(2), true),
                 static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
        autotile->retile(kScreenA);
        QCoreApplication::processEvents();

        const auto* const finalState = autotile->tilingStateForScreen(kScreenA);
        QVERIFY(finalState && finalState->splitTree());
        QCOMPARE(finalState->tiledWindows(), windows);
        QCOMPARE(finalState->splitTree()->leafOrder(), windows);
        const auto root = finalState->splitTree()->rootHandle();
        const auto inner = finalState->splitTree()->secondChild(root);
        QCOMPARE(finalState->splitTree()->splitRatio(root), 0.7);
        QCOMPARE(finalState->splitTree()->splitRatio(inner), 0.3);
    }

    // Issue #296 regression: User split resizes, keyboard reorders, and floats clear
    // waiting split shares so stale shares never override manual edits.
    void dwindleMemory_userMutationsClearWaitingShares_data()
    {
        QTest::addColumn<int>("mutationKind");
        QTest::addRow("user resize clears waiting shares") << 0;
        QTest::addRow("keyboard rotate clears waiting shares") << 1;
        QTest::addRow("user float clears waiting shares") << 2;
    }
    void dwindleMemory_userMutationsClearWaitingShares()
    {
        QFETCH(int, mutationKind);

        Session session;
        session.mode = Session::Autotile;
        QVERIFY(session.start(false));
        session.world->assignAutotile(kScreenA, QStringLiteral("dwindle-memory"));
        QCoreApplication::processEvents();

        QStringList windows;
        for (const QString& inst : {QStringLiteral("w0"), QStringLiteral("w1"), QStringLiteral("w2")}) {
            windows.append(session.announce(inst, kScreenA));
        }
        auto* const autotile = session.world->autotile();
        auto* initialState = autotile->tilingStateForScreen(kScreenA);
        QVERIFY(initialState && initialState->splitTree());
        const auto root0 = initialState->splitTree()->rootHandle();
        const auto inner0 = initialState->splitTree()->secondChild(root0);
        QVERIFY(initialState->splitTree()->resizeSplitHandle(root0, 0.7));
        QVERIFY(initialState->splitTree()->resizeSplitHandle(inner0, 0.3));
        autotile->retile(kScreenA);
        QCoreApplication::processEvents();

        // Absence 1 -> Return 1: {w0, w1} return while w2 stays parked.
        // w1 now holds a waiting share {0.3, depth=1, first=true}.
        session.removeScreenA(windows);
        session.returnScreenA();
        QCOMPARE(session.settle(windows.at(0), true),
                 static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
        QCOMPARE(session.settle(windows.at(1), true),
                 static_cast<quint32>(PhosphorProtocol::OutputSettleVerdict::Readopt));
        autotile->retile(kScreenA);
        QCoreApplication::processEvents();

        auto* liveState = autotile->tilingStateForScreen(kScreenA);
        QVERIFY(liveState && liveState->splitTree());

        if (mutationKind == 0) {
            // User manually resizes the (w0, w1) split via onWindowResized.
            const QVector<QRect> zones = liveState->calculatedZones();
            QCOMPARE(zones.size(), 2);
            const QRect oldRect = zones.at(0);
            const QRect newRect(oldRect.x(), oldRect.y(), oldRect.width() - 300, oldRect.height());
            autotile->onWindowResized(windows.at(0), oldRect, newRect, kScreenA);
            QCoreApplication::processEvents();
            const qreal userRatio = liveState->splitTree()->splitRatio(liveState->splitTree()->rootHandle());
            QVERIFY(std::abs(userRatio - 0.7) > 0.05);

            // Opening a fresh window splits w1. The new split must use 0.5, not w1's cleared 0.3 share.
            const QString fresh = session.announce(QStringLiteral("wFresh"), kScreenA);
            autotile->retile(kScreenA);
            QCoreApplication::processEvents();
            const auto* const tree = liveState->splitTree();
            QCOMPARE(tree->splitRatio(tree->rootHandle()), userRatio);
            const auto freshParent = tree->parent(tree->leafHandleForWindow(fresh));
            QCOMPARE(tree->splitRatio(freshParent), 0.5);
        } else if (mutationKind == 1) {
            // Keyboard rotation twice restores {w0, w1} order while clearing waiting shares.
            autotile->rotateWindows(true, kScreenA);
            autotile->rotateWindows(true, kScreenA);
            QCoreApplication::processEvents();
            const QString fresh = session.announce(QStringLiteral("wFresh"), kScreenA);
            autotile->retile(kScreenA);
            QCoreApplication::processEvents();
            const auto* const tree = liveState->splitTree();
            const auto freshParent = tree->parent(tree->leafHandleForWindow(fresh));
            QCOMPARE(tree->splitRatio(freshParent), 0.5);
        } else {
            // User floats and unfloats w1, then a fresh window splits w1.
            autotile->toggleWindowFloat(windows.at(1), kScreenA);
            autotile->toggleWindowFloat(windows.at(1), kScreenA);
            QCoreApplication::processEvents();
            const QString fresh = session.announce(QStringLiteral("wFresh"), kScreenA);
            autotile->retile(kScreenA);
            QCoreApplication::processEvents();
            const auto* const tree = liveState->splitTree();
            const auto freshParent = tree->parent(tree->leafHandleForWindow(fresh));
            QCOMPARE(tree->splitRatio(freshParent), 0.5);
        }
    }
};

PARTED_TEST_MAIN(TestOverflowMove)
#include "test_overflow_move.moc"
