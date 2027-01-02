// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// A desktop move that the daemon decides and the compositor applies later
// must name the desktop by its stable id. Dynamic workspaces remove an empty
// desktop, and the compositor then renumbers every desktop after it. A move
// sent by number, or a number latched for later, then names the desktop that
// took the number. These cases run a headless runtime over a desktop backend
// that can remove a desktop as the compositor does.

#include "parted_test_main.h"

#include <PhosphorEngine/PlacementEngineBase.h>
#include <PhosphorEngine/WindowRegistry.h>
#include <PhosphorEngineRules/ActionParams.h>
#include <PhosphorEngineRules/ActionTypes.h>
#include <PhosphorEngineRules/ContextRuleBridge.h>
#include <PhosphorEngineRules/MatchFields.h>
#include <PhosphorEngineRules/Registration.h>
#include <PhosphorEngineRuntime/ControlService.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/DesktopRuleRemap.h>
#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/IWorkspaceHost.h>
#include <PhosphorEngineRuntime/LayoutService.h>
#include <PhosphorEngineRuntime/RuleService.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/SnapService.h>
#include <PhosphorEngineRuntime/TilingService.h>
#include <PhosphorEngineRuntime/WindowTracker.h>
#include <PhosphorLayer/ILayerShellTransport.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorPlacement/WindowTrackingService.h>
#include <PhosphorProtocol/ServiceConstants.h>
#include <PhosphorProtocol/WindowMarshalling.h>
#include <PhosphorProtocol/WindowTypeEnum.h>
#include <PhosphorRules/FieldRegistry.h>
#include <PhosphorRules/MatchExpression.h>
#include <PhosphorRules/Rule.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorRules/RuleSet.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorScreens/IPhysicalScreenSource.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorScreens/ScreenIdentity.h>
#include <PhosphorScreens/VirtualScreen.h>
#include <PhosphorSnapEngine/PlacementDirective.h>
#include <PhosphorSnapEngine/SnapEngine.h>
#include <PhosphorSnapEngine/SnapState.h>
#include <PhosphorWorkspaces/IActivityBackend.h>
#include <PhosphorWorkspaces/IVirtualDesktopBackend.h>
#include <PhosphorWorkspaces/VirtualDesktopManager.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/ScrollingTemplateStore.h>
#include <PhosphorZones/Zone.h>

#include <QAbstractEventDispatcher>
#include <QThread>
#include <QDeadlineTimer>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QRandomGenerator>
#include <QRect>
#include <QScopeGuard>
#include <QScreen>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QUuid>

#include <algorithm>
#include <array>
#include <cstdio>
#include <functional>
#include <memory>
#include <optional>

namespace DesktopIdMovesTest {

using PhosphorEngineRuntime::EngineRuntime;
using PhosphorEngineRuntime::LayoutService;
using PhosphorEngineRuntime::WindowTracker;
using PhosphorScreens::PhysicalScreen;
namespace MetaKey = PhosphorProtocol::Service::WindowMetadataKey;

const QString kScreen = QStringLiteral("Acme:DisplayA:1001");
const QString kAppId = QStringLiteral("org.example.mover");
const QString kInstance = QStringLiteral("mover-1");
const QString kWindowId = kAppId + QLatin1Char('|') + kInstance;

QString desktopId(int n)
{
    return QStringLiteral("desktop-%1").arg(n);
}

class FakeScreenSource final : public PhosphorScreens::IPhysicalScreenSource
{
public:
    explicit FakeScreenSource(const QString& screenId)
        : m_screenId(screenId)
    {
    }
    QVector<PhysicalScreen> screens() const override
    {
        return m_second.isValid() ? QVector<PhysicalScreen>{primaryScreen(), m_second}
                                  : QVector<PhysicalScreen>{primaryScreen()};
    }

    /// Connect a second monitor of the same model. The first one gets a new id, with its connector.
    /// Returns that id.
    QString connectSameModel()
    {
        m_second = primaryScreen();
        m_second.name = QStringLiteral("DP-2");
        m_second.identifier = m_screenId + QStringLiteral("/DP-2");
        m_second.geometry.translate(m_second.geometry.width(), 0);
        m_screenId += QStringLiteral("/DP-1");
        Q_EMIT screenAdded(m_second);
        return m_screenId;
    }

    PhysicalScreen primaryScreen() const override
    {
        return PhysicalScreen{
            .name = QStringLiteral("DP-1"),
            .identifier = m_screenId,
            .geometry = QRect(0, 0, 2560, 1440),
            .qscreen = nullptr,
        };
    }

private:
    QString m_screenId;
    PhysicalScreen m_second;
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

/// The compositor's desktops, desktop-1 to desktop-N, with a removal that
/// sends the change signals in the compositor's order.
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

    /// Remove the desktop with @p id: each desktop after it at its new
    /// position, the removal, then the count that closes the change. False
    /// for an id the backend does not have.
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
        // The first signal below starts a read, and its answer would end the change.
        const bool failedReads = std::exchange(failReads, failReads || duringRemoval);
        if (m_snapshot.currentId == id) {
            m_snapshot.currentId = m_snapshot.desktops.value(qMin(removedAt, m_snapshot.desktops.size() - 1)).id;
        }
        for (qsizetype i = removedAt; i < m_snapshot.desktops.size(); ++i) {
            m_snapshot.desktops[i].position = int(i);
            Q_EMIT desktopDataChanged(m_snapshot.desktops.at(i).id, int(i), m_snapshot.desktops.at(i).name);
        }
        Q_EMIT desktopRemoved(id);
        if (duringRemoval) {
            duringRemoval();
            failReads = failedReads;
        }
        Q_EMIT countChanged(int(m_snapshot.desktops.size()));
        return true;
    }

    /// Start with the desktops that have the numbers @p ids in their ids.
    void startWith(const QList<int>& ids)
    {
        for (qsizetype i = 0; i < ids.size(); ++i) {
            m_snapshot.desktops[i].id = desktopId(ids.at(i));
        }
        m_snapshot.currentId = m_snapshot.desktops.first().id;
    }

    /// Add a desktop at the end. Its id has the number @p id, or that of its position.
    void appendDesktopNow(int id = 0)
    {
        const int position = int(m_snapshot.desktops.size());
        const PhosphorWorkspaces::DesktopEntry entry{.position = position,
                                                     .id = desktopId(id > 0 ? id : position + 1),
                                                     .name = QStringLiteral("Desktop %1").arg(position + 1)};
        m_snapshot.desktops.append(entry);
        Q_EMIT desktopCreated(entry.id, entry.position, entry.name);
        Q_EMIT countChanged(position + 1);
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
        return failReads ? std::nullopt : std::optional<Snapshot>(m_snapshot);
    }
    void readSnapshotAsync(SnapshotCallback done) override
    {
        ++reads;
        if (holdReads) {
            m_heldReads.append(std::move(done)); // a read that the compositor has not answered yet
            return;
        }
        if (done) {
            done(failReads ? std::nullopt : std::optional<Snapshot>(m_snapshot));
        }
    }

    /// Runs inside a removal, while the change of the list is not complete. The reads fail until then.
    std::function<void()> duringRemoval;

    /// Answers the reads that holdReads left.
    void answerHeldReads()
    {
        holdReads = false;
        for (const SnapshotCallback& done : std::exchange(m_heldReads, {})) {
            readSnapshotAsync(done);
        }
    }

    /// Leaves every read unanswered, so a change that a signal began stays
    /// pending.
    bool holdReads = false;
    /// Answers every read with nothing usable, so the manager retries and
    /// then gives the change up.
    bool failReads = false;
    /// The reads asked for so far.
    int reads = 0;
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
    QList<SnapshotCallback> m_heldReads;
};

/// A host that runs dynamic workspaces, with per-output desktops already on.
class WorkspaceHost : public PhosphorEngineRuntime::IWorkspaceHost
{
public:
    bool supportsDynamicWorkspaces() const override
    {
        return !ownDynamicWorkspaces;
    }
    bool runsOwnDynamicWorkspaces() const override
    {
        return ownDynamicWorkspaces;
    }
    bool perOutputDesktopsConfigured() const override
    {
        return true;
    }
    bool perOutputDesktopsConsented() const override
    {
        return true;
    }
    bool enablePerOutputDesktops() override
    {
        return true;
    }
    void perOutputDesktopsConsentUsed() override
    {
    }
    bool stockDesktopShortcutsTakeoverWanted() const override
    {
        return false;
    }
    void takeOverStockDesktopShortcuts() override
    {
    }
    void restoreStockDesktopShortcuts() override
    {
    }

    bool ownDynamicWorkspaces = false;
};

/// The monitor @p screenId in two parts of the same size.
PhosphorScreens::VirtualScreenConfig twoParts(const QString& screenId)
{
    PhosphorScreens::VirtualScreenConfig split;
    split.physicalScreenId = screenId;
    for (int i = 0; i < 2; ++i) {
        split.screens.append(PhosphorScreens::VirtualScreenDef{
            .id = screenId + QStringLiteral("/vs:%1").arg(i),
            .physicalScreenId = screenId,
            .displayName = QStringLiteral("Part %1").arg(i),
            .region = QRectF(i * 0.5, 0.0, 0.5, 1.0),
            .index = i,
        });
    }
    return split;
}

/// The runtimes that run now, for settle().
QList<const EngineRuntime*>& liveRuntimes()
{
    static QList<const EngineRuntime*> runtimes;
    return runtimes;
}

/// Runs the event loop until no work is left: no event, no timer that is due, and no zone geometry that a thread
/// computes. A timer with a time of its own does not count. A test that needs one waits for its effect.
void settle()
{
    const QDeadlineTimer limit(5000);
    for (int quietTurns = 0; quietTurns < 3 && !limit.hasExpired();) {
        const bool hadWork = QCoreApplication::eventDispatcher()->processEvents(QEventLoop::AllEvents);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        const bool isIdle = std::ranges::all_of(liveRuntimes(), &EngineRuntime::isLayoutComputeIdle);
        if (!isIdle) {
            QThread::yieldCurrentThread();
        }
        quietTurns = hadWork || !isIdle ? 0 : quietTurns + 1;
    }
    QVERIFY(!limit.hasExpired());
}

/// The delays that a test gives to the minimize policy.
constexpr int kPolicyDelayMs = 20;

void waitForPolicy()
{
    QTest::qWait(2 * kPolicyDelayMs);
    settle();
}

/// An activity service that starts with the first activity that a test enters.
class ActivityService final : public PhosphorWorkspaces::IActivityBackend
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
    void setActivities(const QStringList& activities)
    {
        const QStringList before = std::exchange(m_activities, activities);
        for (const QString& activity : before) {
            if (!activities.contains(activity)) {
                Q_EMIT activityRemoved(activity);
            }
        }
        for (const QString& activity : activities) {
            if (!before.contains(activity)) {
                Q_EMIT activityAdded(activity);
            }
        }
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

/// A started headless runtime over three desktops, and the backend it owns.
struct World
{
    RemovableDesktopBackend* desktops = nullptr;
    FakeScreenSource* screens = nullptr;
    ActivityService* activities = nullptr;
    std::unique_ptr<EngineRuntime> runtime;
    bool started = false;
    /// The frame that pushWindow() reports.
    QRect frame{100, 100, 800, 600};

    explicit World(const QString& screenId = kScreen, int desktopCount = 3)
    {
        EngineRuntime::Platform platform;
        platform.layerShell = std::make_unique<StubLayerShellTransport>();
        auto screenSource = std::make_unique<FakeScreenSource>(screenId);
        screens = screenSource.get();
        platform.physicalScreens = std::move(screenSource);
        auto backend = std::make_unique<RemovableDesktopBackend>(desktopCount);
        desktops = backend.get();
        platform.desktops = std::move(backend);
        auto activityService = std::make_unique<ActivityService>();
        activities = activityService.get();
        platform.activities = std::move(activityService);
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
        liveRuntimes().append(runtime.get());
    }

    ~World()
    {
        liveRuntimes().removeOne(runtime.get());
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
        runtime->windowTracker()->seedScreenDesktop(kScreen, 1);
        return runtime->ruleService()->setAllRules(QStringLiteral("{\"rules\":[]}"));
    }

    WindowTracker* tracker() const
    {
        return runtime->windowTracker();
    }

    /// A layout with @p count columns of the same width.
    PhosphorZones::Layout* addColumns(int count) const
    {
        PhosphorZones::LayoutRegistry* const layouts = runtime->layoutManager();
        auto* const layout = new PhosphorZones::Layout(QStringLiteral("Columns %1").arg(count), layouts);
        for (int i = 0; i < count; ++i) {
            auto* const zone = new PhosphorZones::Zone(layout);
            zone->setRelativeGeometry(QRectF(qreal(i) / count, 0, 1.0 / count, 1));
            zone->setZoneNumber(i + 1);
            layout->addZone(zone);
        }
        layouts->addLayout(layout);
        return layout;
    }

    /// Switch the three modes on, with @p layout as the default.
    PhosphorEngineRuntime::Settings* useAllModes(const PhosphorZones::Layout* layout) const
    {
        PhosphorEngineRuntime::Settings* const settings = runtime->settings();
        settings->setSnappingEnabled(true);
        settings->setAutotileEnabled(true);
        settings->setScrollingEnabled(true);
        settings->setDefaultLayoutId(layout->id().toString());
        return settings;
    }

    /// Every frame that the window gets in a batch while @p change runs.
    template<typename Change>
    QList<QRect> framesDuring(Change change) const
    {
        QList<QRect> frames;
        QObject receiver;
        QObject::connect(tracker(), &WindowTracker::applyGeometriesBatch, &receiver,
                         [&frames](const PhosphorProtocol::WindowGeometryList& windows) {
                             for (const auto& entry : windows) {
                                 if (entry.windowId == kWindowId) {
                                     frames.append(QRect(entry.x, entry.y, entry.width, entry.height));
                                 }
                             }
                         });
        change();
        settle();
        return frames;
    }

    void showDesktop(int desktop) const
    {
        runtime->virtualDesktopManager()->updateScreenDesktop(kScreen, desktop);
        settle();
    }

    void openWindow() const
    {
        runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        settle();
    }

    /// The window, on @p desktop of the screen. A @p span starts with that desktop.
    void pushWindow(int desktop = 1, bool minimized = false, const QList<int>& span = {}, bool sticky = false,
                    bool fullscreen = false, const QString& activity = {}, const QStringList& activities = {},
                    bool maximized = false) const
    {
        QVariantMap extended;
        if (sticky) {
            tracker()->setWindowSticky(kWindowId, true);
            extended.insert(QString(MetaKey::IsSticky), true);
        }
        if (span.size() > 1) {
            extended.insert(QString(MetaKey::VirtualDesktops), QVariantList(span.cbegin(), span.cend()));
        }
        if (activities.size() > 1) {
            extended.insert(QString(MetaKey::Activities), activities);
        }
        extended.insert(QString(MetaKey::IsMinimized), minimized);
        extended.insert(QString(MetaKey::IsFullscreen), fullscreen);
        if (maximized) {
            extended.insert(QString(MetaKey::IsMaximized), true);
        }
        extended.insert(QString(MetaKey::Width), frame.width());
        extended.insert(QString(MetaKey::Height), frame.height());
        extended.insert(QString(MetaKey::PositionX), frame.x());
        extended.insert(QString(MetaKey::PositionY), frame.y());
        tracker()->setWindowMetadata(kInstance, kAppId, kAppId, QStringLiteral("Mover"), QString(), 100, desktop,
                                     activity, static_cast<int>(PhosphorProtocol::WindowType::Normal), extended);
        tracker()->setFrameGeometry(kWindowId, frame.x(), frame.y(), frame.width(), frame.height());
    }

    /// Give the three desktops the mode or the layout @p id.
    void assignModes(const QString& id) const
    {
        for (const int desktop : {1, 2, 3}) {
            runtime->layoutManager()->assignLayoutById(kScreen, desktop, QString(), id);
        }
        settle();
    }

    /// What the record says of the window on each desktop in snapping: false for a zone, true for a float of the user.
    QHash<PhosphorEngine::DesktopContext, bool> snappingPlaces() const
    {
        QHash<PhosphorEngine::DesktopContext, bool> floats;
        if (const auto record = tracker()->service()->placementStore().peekExact(kWindowId)) {
            const auto places = record->slotFor(PhosphorEngine::WindowPlacement::snapEngineId()).placeByContext;
            for (auto it = places.cbegin(); it != places.cend(); ++it) {
                floats.insert(it.key(), it->isFloat);
            }
        }
        return floats;
    }

    /// The window opens again, or the host asks for another @p reason. It gets the place that the record names. The
    /// answer is whether that is a zone.
    bool restoreWindow(PhosphorEngine::RestoreReason reason = PhosphorEngine::RestoreReason::Open) const
    {
        int x = 0;
        int y = 0;
        int width = 0;
        int height = 0;
        bool isSnapped = false;
        runtime->snapService()->resolveWindowRestore(kWindowId, kScreen, false, static_cast<int>(reason), x, y, width,
                                                     height, isSnapped);
        settle();
        return isSnapped;
    }

    /// Show @p activity. No activity is known before the first call.
    void enterActivity(const QString& activity) const
    {
        activities->enter(activity);
        settle();
    }

    /// Give desktop 1 the mode or the layout @p id.
    void assignFirst(const QString& id) const
    {
        runtime->layoutManager()->assignLayoutById(kScreen, 1, QString(), id);
        settle();
    }

    /// Starts with a snapping layout of two zones on each desktop, and gives the window zone 1 on desktop 1
    /// and zone 2 on desktop 2, or a float from it. The answer is the layout.
    QString startWithTwoPlaces(bool floatsOnFirst, bool floatsOnSecond)
    {
        if (!start()) {
            return QString();
        }
        const PhosphorZones::Layout* const layout = addColumns(2);
        useAllModes(layout);
        assignModes(layout->id().toString());
        pushWindow(1, false, {1, 2});
        for (const auto& [desktop, floats] : {std::pair{1, floatsOnFirst}, std::pair{2, floatsOnSecond}}) {
            showDesktop(desktop);
            runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(desktop - 1)->id().toString(), kScreen);
            if (floats) {
                tracker()->setWindowFloating(kWindowId, true);
            }
            settle();
        }
        return layout->id().toString();
    }

    /// A rule that gives the desktops that match @p match the layout @p layout.
    bool addLayoutRule(const PhosphorRules::MatchExpression& match, const PhosphorZones::Layout* layout) const
    {
        PhosphorRules::Rule rule;
        rule.id = QUuid::createUuid();
        rule.name = QStringLiteral("Layout of a desktop");
        rule.enabled = true;
        rule.priority = 1000000;
        rule.match = match;
        PhosphorRules::RuleAction mode;
        mode.type = QString(PhosphorEngineRules::ActionType::SetEngineMode);
        mode.params = QJsonObject{{QString(PhosphorEngineRules::ActionParam::Mode), QStringLiteral("snapping")}};
        PhosphorRules::RuleAction snapping;
        snapping.type = QString(PhosphorEngineRules::ActionType::SetSnappingLayout);
        snapping.params = QJsonObject{{QString(PhosphorEngineRules::ActionParam::LayoutId), layout->id().toString()}};
        rule.actions = {mode, snapping};
        return runtime->ruleService()->addRule(
            QString::fromUtf8(QJsonDocument(rule.toJson()).toJson(QJsonDocument::Compact)));
    }

    /// A rule for the window with one action of @p type and @p params.
    bool addRule(QLatin1StringView type, const QJsonObject& params, const QUuid& id = QUuid::createUuid()) const
    {
        PhosphorRules::Rule rule;
        rule.id = id;
        rule.name = QStringLiteral("Route the mover");
        rule.enabled = true;
        rule.priority = 10;
        rule.match = PhosphorRules::MatchExpression::makeLeaf(PhosphorRules::Field::AppId,
                                                              PhosphorRules::Operator::Equals, kAppId);
        PhosphorRules::RuleAction action;
        action.type = QString(type);
        action.params = params;
        rule.actions.append(action);
        return runtime->ruleService()->addRule(
            QString::fromUtf8(QJsonDocument(rule.toJson()).toJson(QJsonDocument::Compact)));
    }

    /// Remove desktop @p n of the three. Removing desktop-1 renumbers
    /// desktop-2 to 1 and desktop-3 to 2.
    bool removeDesktop(int n = 1) const
    {
        const bool removed = desktops->removeDesktopNow(desktopId(n));
        QCoreApplication::processEvents();
        return removed;
    }
};

/// Drops what an older program does not write from each placement record below @p value. The maps get no zone of
/// @p minimizedOn, as for a window that is minimized there. The records are of @p lastDesktop, when it is not 0.
QJsonValue asOlderProgram(const QJsonValue& value, int minimizedOn, int lastDesktop)
{
    if (value.isArray()) {
        QJsonArray result;
        const QJsonArray all = value.toArray();
        for (const QJsonValue& each : all) {
            result.append(asOlderProgram(each, minimizedOn, lastDesktop));
        }
        return result;
    }
    if (!value.isObject()) {
        return value;
    }
    QJsonObject result;
    const QJsonObject all = value.toObject();
    for (auto it = all.begin(); it != all.end(); ++it) {
        if (it.key() != QLatin1String("placeByDesktop") && it.key() != QLatin1String("userFloat")
            && it.key() != QLatin1String("KnownActivity")) {
            result.insert(it.key(), asOlderProgram(it.value(), minimizedOn, lastDesktop));
        }
    }
    if (const auto map = result.find(QLatin1String("zonesByDesktop")); map != result.end()) {
        QJsonObject zones = map->toObject();
        zones.remove(QString::number(minimizedOn));
        *map = zones;
    }
    if (lastDesktop > 0 && result.contains(QLatin1String("engines"))) {
        result.insert(QStringLiteral("desktop"), lastDesktop);
    }
    return result;
}

/// Gives the saved session the form of an older program (see asOlderProgram).
bool makeSessionFileOlder(int minimizedOn = 0, int lastDesktop = 0)
{
    QFile file(PhosphorEngineRuntime::ConfigDefaults::sessionFilePath());
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    const QByteArray before = file.readAll();
    file.close();
    const QByteArray after =
        QJsonDocument(asOlderProgram(QJsonDocument::fromJson(before).object(), minimizedOn, lastDesktop).toObject())
            .toJson();
    return before.contains("placeByDesktop") && !after.contains("placeByDesktop")
        && file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(after) == after.size();
}

/// Random steps of a user, and a small model of what the user must find afterwards. The model has these rules:
/// - A window has one place for each desktop, activity and mode: a zone or none, and whether the user made it float.
/// - A snap sets the zone and ends the float. An unsnap clears the zone. The end of a float leaves the zone.
/// - A change of the mode of a desktop, a switch of the desktop or activity, and a restart change no place.
/// - Each mode keeps its own place. A float or its end in one mode changes no other mode.
/// - A float of the user in snapping stays one when its desktop gets a tiling mode that is new to the window. A window
/// that the
///   user only dragged out of a zone gets a tile there. A window without a zone tells nothing.
/// - Another tiling desktop that is new to a window has it as a float only when the user floats it wherever it has a
///   place, and in that mode at least once.
/// - A window that opened without a zone stays free on that desktop, and takes no zone of another desktop there.
/// - A float goes along without the zone that the window had before it.
/// - The place in an activity that a window leaves goes to the other activity on that desktop, if it has none there.
/// - The place on a desktop that a window leaves goes to its other desktops in the same activity, if it has none there.
/// - Only the place of the mode that runs goes along, and only to a desktop with that mode.
/// - A removed desktop or activity takes its places with it.
/// - The next window of an app that opens in tiling takes the zones of the closed one where it is itself, and no float.
/// - The saved file has each snapping place, and no zone that is not one of them.
class PlacementModel
{
public:
    enum Kind {
        Snap,
        Unsnap,
        Float,
        Drag,
        EndFloat,
        Move,
        Span,
        MoveActivity,
        Mode,
        Show,
        Enter,
        Add,
        Remove,
        AddActivity,
        RemoveActivity,
        Reopen,
        Restart,
        KindCount
    };
    struct Step
    {
        int kind = 0;
        int window = 0;
        int value = 0;
    };

    static QList<Step> stepsFor(quint32 seed)
    {
        QRandomGenerator random(seed);
        QList<Step> steps;
        const int count = 6 + random.bounded(12);
        for (int i = 0; i < count; ++i) {
            // Most steps are the choices of the user and the restart.
            static constexpr std::array kinds{
                Snap,  Snap,  Snap, Float,        Float,  EndFloat, Unsnap,  Drag,        Drag,          Move,
                Move,  Span,  Span, MoveActivity, Mode,   Mode,     Show,    Show,        Show,          Show,
                Enter, Enter, Add,  Remove,       Reopen, Restart,  Restart, AddActivity, RemoveActivity};
            steps.append({kinds.at(random.bounded(int(kinds.size()))), random.bounded(2), random.bounded(60)});
        }
        return steps;
    }

    static QString text(const QList<Step>& steps)
    {
        static constexpr std::array<const char*, KindCount> names{
            "snap",   "unsnap", "float",         "drag out",     "end float",
            "move",   "span",   "move activity", "mode",         "show",
            "enter",  "add",    "remove",        "add activity", "remove activity",
            "reopen", "restart"};
        QStringList lines;
        for (const Step& step : steps) {
            lines.append(QStringLiteral("{%1, %2, %3}")
                             .arg(QString::fromLatin1(names.at(step.kind)))
                             .arg(step.window)
                             .arg(step.value));
        }
        return lines.join(QLatin1String(", "));
    }

    /// Runs the steps. The answer is the first difference, or nothing.
    static QString run(const QList<Step>& steps)
    {
        PlacementModel model;
        QString problem = model.begin();
        for (qsizetype i = 0; problem.isEmpty() && i < steps.size(); ++i) {
            model.apply(steps.at(i));
            problem = model.compare();
            if (!problem.isEmpty()) {
                problem += QStringLiteral(" after step %1 (%2)").arg(i + 1).arg(model.m_did);
            }
        }
        if (problem.isEmpty()) {
            problem = model.walk(QStringLiteral("at the end"));
        }
        if (problem.isEmpty()) {
            model.restart();
            problem = model.walk(QStringLiteral("after the last restart"));
        }
        return problem;
    }

    /// The shortest part of @p steps that still fails.
    static QList<Step> shortest(QList<Step> steps)
    {
        for (bool shorter = true; shorter;) {
            shorter = false;
            for (qsizetype i = steps.size() - 1; i >= 0; --i) {
                QList<Step> fewer = steps;
                fewer.removeAt(i);
                if (!run(fewer).isEmpty()) {
                    steps = fewer;
                    shorter = true;
                }
            }
        }
        return steps;
    }

private:
    struct Place
    {
        int zone = -1;
        bool floats = false;
        bool isDragged = false; ///< With a float: the user dragged the window out of its zone.
    };
    /// The desktop by its id, the activity, and the mode, which is empty for snapping.
    struct Context
    {
        int desktop = 0;
        QString activity;
        QString mode;
        bool operator==(const Context& other) const = default;
        friend size_t qHash(const Context& context, size_t seed = 0)
        {
            return qHashMulti(seed, context.desktop, context.activity, context.mode);
        }
    };
    struct Window
    {
        QString instance;
        QList<int> desktops{1}; ///< by their ids
        QString activity{}; ///< empty for all
        QHash<Context, Place> places{};
        /// Where the window opened without a zone. No place of another desktop goes there.
        QSet<Context> openedAt{};
        /// The tiling modes where the window floated on the last desktop that it left. A tile that it left is gone.
        QSet<QString> floatedIn{};
    };

    struct Closed
    {
        QHash<Context, int> zones; ///< without those of a float
        QSet<QString> floatedIn; ///< the tiling modes with a float
        bool isFloatHere = false; ///< It closed in view, as a float of the tiling mode there.
    };

    QString begin()
    {
        for (const char* const sub : {"config", "data", "state", "cache"}) {
            QDir().mkpath(m_dir.filePath(QLatin1String(sub)));
            const QByteArray name = "XDG_" + QByteArray(sub).toUpper() + "_HOME";
            qputenv(name.constData(), m_dir.filePath(QLatin1String(sub)).toUtf8());
        }
        m_windows = {Window{QStringLiteral("model-a")}, Window{QStringLiteral("model-b")}};
        return start() ? QString() : QStringLiteral("the runtime does not start");
    }

    bool start()
    {
        m_world.reset();
        m_world = std::make_unique<World>(kScreen, int(m_desktops.size()));
        m_world->desktops->startWith(m_desktops);
        m_world->activities->setActivities(m_activities);
        if (!m_world->start()) {
            return false;
        }
        m_world->enterActivity(m_activity);
        PhosphorZones::LayoutRegistry* const layouts = m_world->runtime->layoutManager();
        const PhosphorZones::Layout* const layout =
            m_layout.isEmpty() ? m_world->addColumns(3) : layouts->layoutById(QUuid::fromString(m_layout));
        m_layout = layout->id().toString();
        m_zones.clear();
        for (const PhosphorZones::Zone* const zone : layout->zones()) {
            m_zones.append(zone->id().toString());
        }
        m_world->useAllModes(layout);
        assignModes();
        m_world->showDesktop(numberOf(m_shown));
        for (Window& window : m_windows) {
            push(window);
        }
        for (Window& window : m_windows) {
            open(window);
        }
        m_announced.clear();
        announce();
        return true;
    }

    void assignModes()
    {
        for (const int desktop : std::as_const(m_desktops)) {
            const QString mode = m_modes.value(desktop);
            m_world->runtime->layoutManager()->assignLayoutById(kScreen, numberOf(desktop), QString(),
                                                                mode.isEmpty() ? m_layout : mode);
        }
        settle();
    }

    int numberOf(int desktop) const
    {
        return int(m_desktops.indexOf(desktop)) + 1;
    }
    static QString idOf(const Window& window)
    {
        return kAppId + QLatin1Char('|') + window.instance;
    }
    Context inView() const
    {
        return {m_shown, m_activity, m_modes.value(m_shown)};
    }
    bool isInActivity(const Window& window) const
    {
        return window.activity.isEmpty() || window.activity == m_activity;
    }
    bool isShown(const Window& window) const
    {
        return window.desktops.contains(m_shown) && isInActivity(window);
    }
    bool snaps(int desktop) const
    {
        return m_modes.value(desktop).isEmpty();
    }

    /// Tell the runtime where the window is, as the compositor does.
    void push(const Window& window) const
    {
        QList<int> numbers;
        for (const int desktop : window.desktops) {
            numbers.append(numberOf(desktop));
        }
        std::ranges::sort(numbers);
        QVariantMap extended{{QString(MetaKey::IsMinimized), false}, {QString(MetaKey::IsFullscreen), false},
                             {QString(MetaKey::Width), 800},         {QString(MetaKey::Height), 600},
                             {QString(MetaKey::PositionX), 100},     {QString(MetaKey::PositionY), 100}};
        if (numbers.size() > 1) {
            extended.insert(QString(MetaKey::VirtualDesktops), QVariantList(numbers.cbegin(), numbers.cend()));
        }
        m_world->tracker()->setWindowMetadata(window.instance, kAppId, kAppId, QStringLiteral("Model"), QString(), 100,
                                              numbers.first(), window.activity,
                                              static_cast<int>(PhosphorProtocol::WindowType::Normal), extended);
        settle();
    }

    void open(Window& window) const
    {
        if (isShown(window) && snaps(m_shown) && !window.places.contains(inView())) {
            window.openedAt.insert(inView());
        }
        const QString id = idOf(window);
        m_world->tracker()->setFrameGeometry(id, 100, 100, 800, 600);
        int x = 0;
        int y = 0;
        int width = 0;
        int height = 0;
        bool isSnapped = false;
        m_world->runtime->snapService()->resolveWindowRestore(id, kScreen, false, 0, x, y, width, height, isSnapped);
        settle();
    }

    void restart()
    {
        m_world.reset();
        m_problem = compareWithFile();
        start();
    }

    /// The first snapping place that the saved file does not have, or that only the file has.
    QString compareWithFile() const
    {
        QFile file(PhosphorEngineRuntime::ConfigDefaults::sessionFilePath());
        if (!file.open(QIODevice::ReadOnly)) {
            return QStringLiteral("no saved file");
        }
        const QJsonValue root = QJsonDocument::fromJson(file.readAll()).object();
        for (const Window& window : m_windows) {
            QHash<Context, PhosphorEngine::DesktopPlace> saved;
            const auto placement = PhosphorEngine::WindowPlacement::fromJson(kAppId, recordIn(root, idOf(window)));
            const PhosphorEngine::EngineSlot slot = placement.slotFor(PhosphorEngine::WindowPlacement::snapEngineId());
            for (auto it = slot.placeByContext.cbegin(); it != slot.placeByContext.cend(); ++it) {
                saved.insert({m_desktops.value(it.key().desktop - 1), it.key().activity, QString()}, it.value());
            }
            QSet<Context> contexts(saved.keyBegin(), saved.keyEnd());
            contexts.unite(QSet<Context>(window.places.keyBegin(), window.places.keyEnd()));
            for (const Context& context : std::as_const(contexts)) {
                const Place expected = window.places.value(context);
                if (!context.mode.isEmpty()) {
                    continue;
                }
                const PhosphorEngine::DesktopPlace found = saved.value(context);
                const int zone = found.zoneIds.isEmpty() ? -1 : int(m_zones.indexOf(found.zoneIds.first()));
                // Without a zone, snapping can call a window floating. Nothing in sight differs.
                if (zone != expected.zone
                    || ((zone >= 0 || expected.floats)
                        && (found.isFloat != expected.floats || found.isUnchosen != expected.isDragged))) {
                    return QStringLiteral(
                               "%1 on desktop %2 in %3: expected zone %4 float %5, the file has zone %6 float %7")
                        .arg(window.instance)
                        .arg(context.desktop)
                        .arg(context.activity)
                        .arg(expected.zone)
                        .arg(expected.floats)
                        .arg(zone)
                        .arg(found.isFloat);
                }
            }
        }
        return {};
    }

    /// The placement record of the window @p id somewhere below @p value.
    static QJsonObject recordIn(const QJsonValue& value, const QString& id)
    {
        if (value.isObject() && value.toObject().contains(QLatin1String("engines"))
            && value.toObject().value(QLatin1String("windowId")).toString() == id) {
            return value.toObject();
        }
        const QVariant all = value.toVariant();
        const QVariantList children = value.isArray() ? all.toList() : all.toMap().values();
        for (const QVariant& child : children) {
            if (const QJsonObject record = recordIn(QJsonValue::fromVariant(child), id); !record.isEmpty()) {
                return record;
            }
        }
        return {};
    }

    /// The window goes to @p desktops and @p activity. One of the two changes.
    void relocate(Window& window, const QList<int>& desktops, const QString& activity)
    {
        const auto isIn = [&](const Context& context) {
            return desktops.contains(context.desktop) && (activity.isEmpty() || activity == context.activity);
        };
        const QHash<Context, Place> before = window.places;
        for (auto it = before.cbegin(); it != before.cend(); ++it) {
            const Context from = it.key();
            if (isIn(from)) {
                continue;
            }
            window.places.remove(from);
            if (it->floats && !from.mode.isEmpty()) {
                window.floatedIn.insert(from.mode);
            } else {
                window.floatedIn.remove(from.mode);
            }
            for (const int to : desktops) {
                Context target{to, from.activity, m_modes.value(to)};
                if (to == from.desktop) {
                    target.activity = activity;
                }
                if (isIn(target) && !window.places.contains(target) && !window.openedAt.contains(target)
                    && from.mode == m_modes.value(from.desktop) && from.mode == target.mode) {
                    Place place = *it;
                    if (place.floats) {
                        place.zone = -1;
                    }
                    window.places.insert(target, place);
                }
            }
        }
        window.desktops = desktops;
        window.activity = activity;
        window.openedAt.removeIf([&isIn](const Context& context) {
            return !isIn(context);
        });
        push(window);
    }

    /// Whether a window without a place in the context in view floats there. The places in the same mode tell first:
    /// the window floats when it floats in each of them. Only a mode without any starts from snapping on that desktop,
    /// where a float of the user stays a float.
    bool floatsOnArrival(const Window& window) const
    {
        const QString mode = m_modes.value(m_shown);
        QList<bool> floats;
        for (auto it = window.places.cbegin(); it != window.places.cend(); ++it) {
            if (it.key().mode == mode) {
                floats.append(it->floats);
            }
        }
        if (floats.isEmpty() && window.floatedIn.contains(mode)) {
            return true;
        }
        if (!floats.isEmpty()) {
            return !floats.contains(false);
        }
        const Place snapping = window.places.value({m_shown, m_activity, QString()});
        return snapping.floats && !snapping.isDragged;
    }

    /// The compositor tells a tiling engine of the windows that it shows first. They get a place there.
    void announce()
    {
        for (Window& window : m_windows) {
            if (snaps(m_shown)) {
                m_announced.remove(window.instance);
                continue;
            }
            if (!isShown(window)) {
                continue;
            }
            if (!window.places.contains(inView())) {
                window.places.insert(inView(), {-1, floatsOnArrival(window)});
            }
            if (!m_announced.contains(window.instance)) {
                m_announced.insert(window.instance);
                m_world->runtime->tilingService()->windowOpened(idOf(window), kScreen, 0, 0);
            }
        }
        settle();
    }

    void apply(const Step& step)
    {
        Window& window = m_windows[step.window];
        const QString id = idOf(window);
        const Context here = inView();
        Place place = window.places.value(here);
        const int other = m_desktops.at(step.value % m_desktops.size());
        m_did = QStringLiteral("nothing");
        const auto did = [this](const QString& what) {
            m_did = what;
        };
        PhosphorEngineRuntime::SnapService* const snap = m_world->runtime->snapService();
        switch (step.kind) {
        case Snap:
            if (isShown(window) && snaps(m_shown)) {
                place = {int(step.value % m_zones.size()), false, false};
                window.places.insert(here, place);
                window.openedAt.remove(here);
                snap->windowSnapped(id, m_zones.at(place.zone), kScreen);
                did(QStringLiteral("snap to %1").arg(place.zone));
            }
            break;
        case Unsnap:
            if (isShown(window) && snaps(m_shown) && place.zone >= 0 && !place.floats) {
                window.places.remove(here);
                snap->windowUnsnapped(id);
                did(QStringLiteral("unsnap"));
            }
            break;
        case Drag:
            if (isShown(window) && snaps(m_shown) && place.zone >= 0 && !place.floats) {
                place.floats = true;
                place.isDragged = true;
                window.places.insert(here, place);
                m_world->tracker()->notifyDragOutUnsnap(id);
                did(QStringLiteral("drag out of the zone"));
            }
            break;
        case Float:
            if (isShown(window) && place.isDragged) {
                // The command says that the float is one of the user.
                place.isDragged = false;
                window.places.insert(here, place);
                m_world->tracker()->setWindowFloating(id, true);
                did(QStringLiteral("float after the drag"));
                break;
            }
            [[fallthrough]];
        case EndFloat:
            // A float without a zone has no zone to go back to in snapping.
            if (isShown(window) && place.floats == (step.kind == EndFloat) && (!snaps(m_shown) || place.zone >= 0)) {
                place.floats = !place.floats;
                place.isDragged = false;
                window.places.insert(here, place);
                m_world->tracker()->setWindowFloating(id, place.floats);
                did(place.floats ? QStringLiteral("float") : QStringLiteral("end of the float"));
            }
            break;
        case Move:
            if (window.desktops.size() == 1 && other != window.desktops.first() && isInActivity(window)) {
                relocate(window, {other}, window.activity);
                did(QStringLiteral("move to desktop %1").arg(other));
            }
            break;
        case Span: {
            QList<int> desktops = window.desktops;
            if (!desktops.contains(other)) {
                desktops.append(other);
            } else if (desktops.size() > 1) {
                desktops.removeOne(other);
            }
            if (desktops != window.desktops && isInActivity(window)) {
                relocate(window, desktops, window.activity);
                did(QStringLiteral("span changes at desktop %1").arg(other));
            }
            break;
        }
        case MoveActivity: {
            const qsizetype index = step.value % (m_activities.size() + 1);
            const QString activity = index == 0 ? QString() : m_activities.at(index - 1);
            if (activity != window.activity && isInActivity(window)) {
                relocate(window, window.desktops, activity);
                did(QStringLiteral("window goes to the activity '%1'").arg(activity));
            }
            break;
        }
        case Mode:
            // The compositor tells the engine of the new mode of each window again.
            m_announced.clear();
            m_modes.insert(m_shown, QString());
            assignModes();
            announce();
            did(QStringLiteral("mode '%1'").arg(m_modes.value(m_shown)));
            break;
        case Show:
            show(other);
            did(QStringLiteral("show desktop %1").arg(other));
            break;
        case Enter:
            enter(m_activities.at(step.value % m_activities.size()));
            did(QStringLiteral("enter %1").arg(m_activity));
            break;
        case Add:
            if (m_desktops.size() < 4) {
                m_desktops.append(++m_lastDesktop);
                m_world->desktops->appendDesktopNow(m_lastDesktop);
                settle();
                assignModes();
                did(QStringLiteral("add desktop %1").arg(m_lastDesktop));
            }
            break;
        case Remove:
            // The compositor moves the windows before the desktop goes.
            if (m_desktops.size() > 1 && other != m_shown && std::ranges::all_of(m_windows, [&](const Window& each) {
                    return !each.desktops.contains(other) || isInActivity(each);
                })) {
                for (Window& each : m_windows) {
                    QList<int> desktops = each.desktops;
                    if (desktops.removeOne(other)) {
                        relocate(each, desktops.isEmpty() ? QList{m_shown} : desktops, each.activity);
                    }
                }
                m_desktops.removeOne(other);
                m_world->desktops->removeDesktopNow(desktopId(other));
                settle();
                for (const Window& each : std::as_const(m_windows)) {
                    push(each);
                }
                m_world->showDesktop(numberOf(m_shown));
                did(QStringLiteral("remove desktop %1").arg(other));
            }
            break;
        case AddActivity:
            if (m_activities.size() < 3) {
                m_activities.append(QStringLiteral("activity-%1").arg(++m_lastActivity));
                m_world->activities->setActivities(m_activities);
                did(QStringLiteral("add %1").arg(m_activities.last()));
            }
            break;
        case RemoveActivity:
            if (const QString gone = m_activities.at(step.value % m_activities.size()); gone != m_activity) {
                // The compositor gives a window of that activity to all of them first.
                for (Window& each : m_windows) {
                    if (each.activity == gone) {
                        relocate(each, each.desktops, QString());
                    }
                    each.places.removeIf([&gone](const auto& entry) {
                        return entry.key().activity == gone;
                    });
                    each.openedAt.removeIf([&gone](const Context& context) {
                        return context.activity == gone;
                    });
                }
                m_activities.removeOne(gone);
                m_world->activities->setActivities(m_activities);
                did(QStringLiteral("remove %1").arg(gone));
            }
            break;
        case Reopen:
            m_world->tracker()->windowClosed(id, kScreen);
            m_world->runtime->tilingService()->windowClosed(id);
            settle();
            m_closed.append(closedOf(window));
            window = Window{QStringLiteral("model-%1").arg(++m_lastWindow)};
            window.desktops = {m_shown};
            push(window);
            open(window);
            // What a new window gets has tests of its own. The user chooses its place here.
            if (snaps(m_shown)) {
                window.places.insert(here, {int(step.value % m_zones.size()), false, false});
                window.openedAt.remove(here);
                snap->windowSnapped(idOf(window), m_zones.at(step.value % m_zones.size()), kScreen);
            } else {
                announce();
                window.places.insert(here, found(window));
                takeZonesOfClosed(window);
            }
            did(QStringLiteral("reopen"));
            break;
        case Restart:
            restart();
            did(QStringLiteral("restart"));
            break;
        default:
            break;
        }
        settle();
        announce();
    }

    /// The zones that do not float in @p places, by context.
    static QHash<Context, int> zonesOf(const QHash<Context, Place>& places)
    {
        QHash<Context, int> zones;
        for (const auto& [context, place] : places.asKeyValueRange()) {
            if (context.mode.isEmpty() && !place.floats && place.zone >= 0) {
                zones.insert(context, place.zone);
            }
        }
        return zones;
    }

    Closed closedOf(const Window& window) const
    {
        Closed closed{zonesOf(window.places), window.floatedIn,
                      !snaps(m_shown) && isShown(window) && window.places.value(inView()).floats};
        for (const auto& [context, place] : window.places.asKeyValueRange()) {
            if (place.floats && !context.mode.isEmpty()) {
                closed.floatedIn.insert(context.mode);
            }
        }
        return closed;
    }

    /// The new window @p window opened where tiling runs. When it floats, it took the record of the last window that
    /// closed as a float of that mode: it has the zones of that window on its own desktops, and no float of snapping.
    void takeZonesOfClosed(Window& window)
    {
        const auto record = m_world->tracker()->service()->placementStore().peekExact(idOf(window));
        const auto slot =
            record ? record->slotFor(PhosphorEngine::WindowPlacement::snapEngineId()) : PhosphorEngine::EngineSlot{};
        QHash<Context, Place> taken;
        for (const auto& [context, place] : slot.placeByContext.asKeyValueRange()) {
            taken.insert({m_desktops.value(context.desktop - 1), context.activity, QString()},
                         {place.zoneIds.isEmpty() ? -1 : int(m_zones.indexOf(place.zoneIds.first())), place.isFloat});
        }
        const bool floats = window.places.value(inView()).floats;
        const bool isLast = m_closed.last().isFloatHere;
        const auto isOf = [&](const Closed& closed) {
            QHash<Context, int> zones = closed.zones;
            zones.removeIf([&](const auto& entry) {
                return !window.desktops.contains(entry.key().desktop) || !m_activities.contains(entry.key().activity);
            });
            return closed.floatedIn.contains(inView().mode) && zones == zonesOf(taken) && zones.size() == taken.size();
        };
        // The record of a window that closed before is only one of those that floated in this mode.
        const bool isRight = floats ? (isLast ? isOf(m_closed.last()) : std::ranges::any_of(m_closed, isOf))
                                    : !isLast && taken.isEmpty();
        if (!isRight) {
            m_problem = QStringLiteral("%1 does not open as a closed window did").arg(window.instance);
        }
        for (const auto& [context, place] : taken.asKeyValueRange()) {
            window.places.insert(context, place);
        }
    }

    void show(int desktop)
    {
        m_shown = desktop;
        m_world->showDesktop(numberOf(desktop));
        announce();
    }
    void enter(const QString& activity)
    {
        m_activity = activity;
        m_world->enterActivity(activity);
        announce();
    }

    /// What the engine says of the window in the context in view.
    Place found(const Window& window) const
    {
        const auto* const service = m_world->tracker()->service();
        const QStringList zones = snaps(m_shown) ? service->zonesForWindow(idOf(window)) : QStringList{};
        return {zones.isEmpty() ? -1 : int(m_zones.indexOf(zones.first())), service->isWindowFloating(idOf(window)),
                false};
    }

    /// The first window in view that is not as the user left it.
    QString compare() const
    {
        if (!m_problem.isEmpty()) {
            return m_problem;
        }
        for (const Window& window : m_windows) {
            if (!isShown(window)) {
                continue;
            }
            const Place expected = window.places.value(inView());
            const Place actual = found(window);
            // Without a zone, snapping can call a window floating. Nothing in sight differs.
            const bool isFree = snaps(m_shown) && expected.zone < 0 && !expected.floats;
            const int zone = snaps(m_shown) && !expected.floats ? expected.zone : -1;
            if ((!isFree && actual.floats != expected.floats) || actual.zone != zone) {
                return QStringLiteral(
                           "%1 on desktop %2 in %3, mode '%4': expected zone %5 float %6, got zone %7 float %8")
                    .arg(window.instance)
                    .arg(m_shown)
                    .arg(m_activity, m_modes.value(m_shown))
                    .arg(zone)
                    .arg(expected.floats)
                    .arg(actual.zone)
                    .arg(actual.floats);
            }
        }
        return {};
    }

    /// Shows each desktop in each activity.
    QString walk(const QString& when)
    {
        for (const QString& activity : std::as_const(m_activities)) {
            enter(activity);
            for (const int desktop : std::as_const(m_desktops)) {
                show(desktop);
                if (const QString problem = compare(); !problem.isEmpty()) {
                    return problem + QLatin1Char(' ') + when;
                }
            }
        }
        return {};
    }

    QTemporaryDir m_dir;
    std::unique_ptr<World> m_world;
    QList<Window> m_windows;
    QList<int> m_desktops{1, 2, 3}; ///< the ids, in the order of the desktops
    QHash<int, QString> m_modes; ///< empty for snapping
    int m_shown = 1;
    QStringList m_activities{QStringLiteral("home"), QStringLiteral("work")};
    QString m_activity = m_activities.first();
    int m_lastActivity = 0;
    QString m_problem; ///< how the file of the last save or the record of a new window differs
    QList<Closed> m_closed;
    QString m_layout;
    QStringList m_zones;
    QSet<QString> m_announced; ///< the windows that the tiling engines know
    QString m_did;
    int m_lastDesktop = 3;
    int m_lastWindow = 0;
};

/// The one move in @p spy, as (desktop id, number, output).
struct Move
{
    QString desktopId;
    int desktop = 0;
    QString screenId;
};

/// The one move in @p spy. Fails the test when there is not exactly one, or
/// when it names another window.
#define TAKE_ONLY_MOVE(spy, move)                                                                                      \
    QCOMPARE((spy).count(), 1);                                                                                        \
    QCOMPARE((spy).first().at(0).toString(), kWindowId);                                                               \
    (move) = Move                                                                                                      \
    {                                                                                                                  \
        (spy).first().at(1).toString(), (spy).first().at(2).toInt(), (spy).first().at(3).toString()                    \
    }

/// How a desktop out of view leaves its tiling mode.
enum class Leaves {
    Assignment,
    SessionSwitch,
    Rule,
    CountRule, ///< a rule on the count of tiles, which goes with the engine
};

} // namespace DesktopIdMovesTest

using namespace DesktopIdMovesTest;

class TestDesktopIdMoves : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_dataDir;
    std::unique_ptr<QTemporaryDir> m_xdgDir;

private Q_SLOTS:
    void initTestCase()
    {
        QVERIFY(m_dataDir.isValid());
        const QString algorithms = m_dataDir.path() + QStringLiteral("/phosphor-works/algorithms");
        QVERIFY(QDir().mkpath(algorithms));
        QVERIFY(QFile::copy(QStringLiteral(PHOSPHOR_ENGINE_DATA_DIR "/algorithms/bsp.luau"),
                            algorithms + QStringLiteral("/bsp.luau")));
        qputenv("XDG_DATA_DIRS", m_dataDir.path().toUtf8());
        PhosphorPaths::setAppDirectoryName(QStringLiteral("test-desktop-id-moves"));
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

    // The settings app asks the daemon whether a renumber holds the window
    // rules. Without dynamic workspaces it does not, and the source the daemon
    // sets is the answer.
    void ruleService_answersWhetherWindowRulesAreHeld()
    {
        World world;
        QVERIFY(world.start());
        QVERIFY(!world.runtime->ruleService()->windowRulesHeldOnRenumber());

        PhosphorEngineRuntime::RuleService service(nullptr);
        QVERIFY(!service.windowRulesHeldOnRenumber());
        service.setWindowRulesHeldSource([] {
            return true;
        });
        QVERIFY(service.windowRulesHeldOnRenumber());
    }

    // The answer is what the last renumber did, not what the daemon runs now:
    // the settings app asks after it hears the renumber, and the workspace
    // controller can start or stop between the two.
    void ruleService_answersForTheLastRenumber()
    {
        WorkspaceHost host;
        World world;
        world.runtime->setWorkspaceHost(&host);
        QVERIFY(world.start());
        world.runtime->settings()->setWorkspacesEnabled(true);
        PhosphorEngineRuntime::RuleService* const rules = world.runtime->ruleService();

        QVERIFY(world.removeDesktop(1));
        QVERIFY(rules->windowRulesHeldOnRenumber());

        world.runtime->settings()->setWorkspacesEnabled(false);
        QVERIFY(rules->windowRulesHeldOnRenumber());

        QVERIFY(world.removeDesktop(2));
        QVERIFY(!rules->windowRulesHeldOnRenumber());
    }

    // A host with its own dynamic workspaces removes desktops as windows close.
    // The window rules keep the desktop they name, and stay on.
    void hostWithOwnDynamicWorkspaces_holdsTheWindowRules()
    {
        WorkspaceHost host;
        host.ownDynamicWorkspaces = true;
        World world;
        world.runtime->setWorkspaceHost(&host);
        QVERIFY(world.start());

        QVERIFY(world.removeDesktop(1));
        QVERIFY(world.runtime->ruleService()->windowRulesHeldOnRenumber());

        host.ownDynamicWorkspaces = false;
        QVERIFY(world.removeDesktop(2));
        QVERIFY(!world.runtime->ruleService()->windowRulesHeldOnRenumber());
    }

    // Another program saves rules while the host holds the reload of the files.
    // Then a desktop goes, and the others get new numbers. The rules of the
    // runtime and the ones that wait in the file both move, and the runtime
    // reads the ones of the file only after the release.
    void renumber_movesTheRulesThatWaitInTheFile()
    {
        const auto ruleFor = [](const QString& layout, int desktop) {
            return PhosphorEngineRules::ContextRuleBridge::makeAssignmentRule(
                layout, kScreen, desktop, QString(), QStringLiteral("snapping"), layout, QString(), 10, QString());
        };
        const auto summary = [](const QList<PhosphorRules::Rule>& rules) {
            QStringList out;
            for (const PhosphorRules::Rule& rule : rules) {
                out.append(
                    QStringLiteral("%1 on %2").arg(rule.name).arg(PhosphorEngineRuntime::contextSettingDesktop(rule)));
            }
            out.sort();
            return out;
        };
        World world;
        QVERIFY(world.start());
        const QString path = PhosphorEngineRuntime::ConfigDefaults::rulesFilePath();
        const auto current = [&world, &summary] {
            const QJsonObject json =
                QJsonDocument::fromJson(world.runtime->ruleService()->getAllRules().toUtf8()).object();
            const auto set = PhosphorRules::RuleSet::fromJson(json);
            return set ? summary(set->rules()) : QStringList{QStringLiteral("broken")};
        };
        QVERIFY(PhosphorRules::RuleStore(path).setAllRules({ruleFor(QStringLiteral("own"), 2)}));
        world.runtime->reloadChangedFiles();
        QCOMPARE(current(), QStringList{QStringLiteral("own on 2")});
        world.runtime->setFileReloadEnabled(false);
        QVERIFY(PhosphorRules::RuleStore(path).setAllRules(
            {ruleFor(QStringLiteral("saved"), 2), ruleFor(QStringLiteral("saved"), 3)}));

        QVERIFY(world.removeDesktop(1));
        QCOMPARE(current(), QStringList{QStringLiteral("own on 1")});
        const QStringList saved{QStringLiteral("saved on 1"), QStringLiteral("saved on 2")};
        QCOMPARE(summary(PhosphorRules::RuleStore(path).ruleSet().rules()), saved);

        world.runtime->setFileReloadEnabled(true);
        QCOMPARE(current(), saved);
    }

    // The shell's move names the desktop by the id it has when the daemon
    // takes the request, in the numbering of that moment.
    void shellMove_namesTheDesktopById()
    {
        World world;
        QVERIFY(world.start());
        world.pushWindow();

        QSignalSpy moves(world.tracker(), &WindowTracker::windowWorkspaceMoveRequested);
        world.tracker()->moveWindowToDesktop(kWindowId, 3);
        Move move;
        TAKE_ONLY_MOVE(moves, move);
        QCOMPARE(move.desktopId, desktopId(3));
        QCOMPARE(move.desktop, 3);
        QVERIFY(move.screenId.isEmpty()); // the desktop leg only

        // After the renumber, number 2 is desktop-3.
        QVERIFY(world.removeDesktop());
        QCOMPARE(world.runtime->virtualDesktopManager()->desktopIds(), QStringList({desktopId(2), desktopId(3)}));
        moves.clear();
        world.tracker()->moveWindowToDesktop(kWindowId, 2);
        TAKE_ONLY_MOVE(moves, move);
        QCOMPARE(move.desktopId, desktopId(3));
        QCOMPARE(move.desktop, 2);
    }

    // An outside rule edit records the layout of the screen, and the shown
    // desktop goes before the reconcile. The screen shows the next desktop,
    // whose windows have their own layout already.
    void ruleEditThenRemovedDesktop_appliesNothing()
    {
        World world;
        QVERIFY(world.start());
        PhosphorZones::LayoutRegistry* const layouts = world.runtime->layoutManager();
        const QString first = QStringLiteral("autotile:bsp");
        const QString second = QStringLiteral("autotile:grid");
        layouts->assignLayoutById(kScreen, 1, QString(), first);
        layouts->assignLayoutById(kScreen, 2, QString(), second);
        settle();
        QCOMPARE(layouts->assignmentIdForScreen(kScreen, 1, QString()), first);

        QSignalSpy applied(world.runtime->layoutService(), &LayoutService::assignmentChangesApplied);
        QVERIFY(world.addRule(PhosphorEngineRules::ActionType::Float, {}));
        QVERIFY(world.desktops->removeDesktopNow(desktopId(1)));
        QCOMPARE(layouts->assignmentIdForScreen(kScreen, 1, QString()), second);
        settle();
        QCOMPARE(applied.count(), 0);
    }

    // A window without a zone is minimized, and the compositor floats it for the minimize. The user made no float.
    void minimizeOfAFreeWindow_isNoFloatOfTheUser()
    {
        World world;
        QVERIFY(world.start());
        const PhosphorZones::Layout* const columns = world.addColumns(2);
        world.useAllModes(columns);
        settle();
        world.pushWindow();
        world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, true);
        settle();
        QVERIFY(!world.tracker()->snapEngine()->isUserFloat(kWindowId));
        world.pushWindow(1, /*minimized=*/true);
        world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, true);
        settle();
        QVERIFY(world.tracker()->isWindowFloating(kWindowId));
        QVERIFY(!world.tracker()->snapEngine()->isUserFloat(kWindowId));
    }

    // The user floats a window on desktop 1. It is on all desktops, and its engine gives such a window no place on
    // another one. A program that ends the float while desktop 2 shows changes nothing on desktop 1.
    void endOfAFloat_staysOnTheDesktopThatShows()
    {
        World world;
        QVERIFY(world.start());
        const PhosphorZones::Layout* const layout = world.addColumns(2);
        PhosphorEngineRuntime::Settings* const settings = world.useAllModes(layout);
        world.assignModes(layout->id().toString());
        const auto floats = [&](int desktop) {
            return world.snappingPlaces().value({desktop, QString()});
        };
        world.pushWindow(1);
        world.runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(0)->id().toString(), kScreen);
        settle();
        world.tracker()->setWindowFloating(kWindowId, true);
        settle();
        QVERIFY(floats(1));
        const auto ignored = PhosphorEngine::StickyWindowHandling::IgnoreAll;
        settings->setAutotileStickyWindowHandling(ignored);
        settings->setScrollingStickyWindowHandling(static_cast<int>(ignored));
        settings->setSnappingStickyWindowHandling(ignored);
        world.pushWindow(1, false, {}, true);
        settle();
        world.showDesktop(2);
        QVERIFY(!floats(2));
        world.tracker()->setWindowFloating(kWindowId, false);
        settle();
        QVERIFY(floats(1));
        world.showDesktop(1);
        QVERIFY(floats(1));
        QVERIFY(world.tracker()->service()->isWindowFloating(kWindowId));
    }

    // Only the user ends a float of the user. The window floats on desktop 2, is minimized on desktop 1 and is
    // restored on desktop 2. It floats there again, and has its place on desktop 1 again.
    void minimize_endsNoFloatOfTheUser_data()
    {
        QTest::addColumn<QString>("minimizedOn");
        QTest::addColumn<QString>("floatsOn");
        QTest::addColumn<bool>("isPolicy");
        const QList<std::pair<const char*, QString>> modes{{"snaps", QString()}};
        for (const auto& [first, firstMode] : modes) {
            for (const auto& [second, secondMode] : modes) {
                QTest::addRow("%s, floats where it %s", first, second) << firstMode << secondMode << false;
                QTest::addRow("%s, floats where it %s, policy", first, second) << firstMode << secondMode << true;
            }
        }
    }

    void minimize_endsNoFloatOfTheUser()
    {
        QFETCH(QString, minimizedOn);
        QFETCH(QString, floatsOn);
        QFETCH(bool, isPolicy);
        World world;
        QVERIFY(world.start());
        const PhosphorZones::Layout* const layout = world.addColumns(2);
        world.useAllModes(layout);
        world.tracker()->setMinimizeFloatPolicy(isPolicy, 0, 0);
        const auto show = [&world](int desktop) {
            world.runtime->virtualDesktopManager()->updateScreenDesktop(kScreen, desktop);
            settle();
        };
        const auto modeOf = [&](int desktop) {
            return desktop == 1 ? minimizedOn : floatsOn;
        };
        const auto stateOn = [&](int desktop) -> const PhosphorEngine::IPlacementState* {
            const PhosphorEngine::PlacementEngineBase* engine = world.tracker()->snapEngine();
            if (modeOf(desktop) == QLatin1String("scrolling:")) {
                engine = world.runtime->scrollEngine();
            } else if (!modeOf(desktop).isEmpty()) {
                engine = world.runtime->autotileEngine();
            }
            return engine->stateForContext(kScreen, desktop, QString());
        };
        const auto isFloatingOn = [&](int desktop) {
            const PhosphorEngine::IPlacementState* const state = stateOn(desktop);
            return state && state->containsWindow(kWindowId) ? std::optional(state->isFloating(kWindowId))
                                                             : std::nullopt;
        };
        const auto place = [&](int desktop) {
            if (modeOf(desktop).isEmpty()) {
                world.runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(1)->id().toString(), kScreen);
            } else if (!isFloatingOn(desktop)) {
                // The compositor announces a window that no tiling engine has.
                world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
            }
            settle();
        };
        for (const int desktop : {1, 2}) {
            if (!modeOf(desktop).isEmpty()) {
                world.runtime->layoutManager()->assignLayoutById(kScreen, desktop, QString(), modeOf(desktop));
            }
        }
        settle();
        world.pushWindow(1, false, {1, 2});
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        settle();
        const bool hasNeighbor = !minimizedOn.isEmpty();
        if (hasNeighbor) {
            // It fills the space while the window is minimized.
            const QString neighbor = kAppId + QStringLiteral("|neighbor");
            world.tracker()->setWindowMetadata(QStringLiteral("neighbor"), kAppId, kAppId, QString(), QString(), 101, 1,
                                               QString(), static_cast<int>(PhosphorProtocol::WindowType::Normal), {});
            world.tracker()->setFrameGeometry(neighbor, 0, 0, 800, 600);
            world.runtime->tilingService()->windowOpened(neighbor, kScreen, 0, 0);
            settle();
            QCOMPARE(stateOn(1)->tiledWindowCount(), 2);
        }
        place(1);
        QCOMPARE(isFloatingOn(1), std::optional(false));
        show(2);
        place(2);
        QCOMPARE(isFloatingOn(2), std::optional(false));
        world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, true);
        settle();
        QCOMPARE(isFloatingOn(2), std::optional(true));
        show(1);
        QCOMPARE(isFloatingOn(1), std::optional(false));
        QCOMPARE(isFloatingOn(2), std::optional(true));

        world.pushWindow(1, true, {1, 2});
        if (!isPolicy) {
            world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, true);
        }
        settle();
        QCOMPARE(isFloatingOn(1), std::optional(true));
        QVERIFY(!hasNeighbor || stateOn(1)->tiledWindowCount() == 1);
        QCOMPARE(isFloatingOn(2), std::optional(true));
        show(2);
        QCOMPARE(isFloatingOn(2), std::optional(true));
        world.pushWindow(1, false, {1, 2});
        // The compositor asks again while the window floats.
        for (int i = 0; !isPolicy && i < 3; ++i) {
            world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, false);
            settle();
        }
        settle();
        QCOMPARE(isFloatingOn(2), std::optional(true));
        QVERIFY(world.tracker()->isWindowFloating(kWindowId));
        // It is no float of the minimize that a restart of the compositor would leave out.
        QVERIFY(world.tracker()->getFloatingWindows().contains(kWindowId));
        show(1);
        QCOMPARE(isFloatingOn(1), std::optional(false));
        QVERIFY(!hasNeighbor || stateOn(1)->tiledWindowCount() == 2);
        QVERIFY(!world.tracker()->isWindowFloating(kWindowId));
        show(2);
        QCOMPARE(isFloatingOn(2), std::optional(true));

        // The user ends the float.
        world.tracker()->setWindowFloating(kWindowId, false);
        settle();
        QCOMPARE(isFloatingOn(2), std::optional(false));
        QVERIFY(!world.tracker()->isWindowFloating(kWindowId));
    }

    // All desktops snap. The user floats the window on desktop 2 and minimizes it on desktop 1. That float stays also
    // when the minimize ends in an unusual way.
    void snapping_keepsTheFloatOfTheUser_data()
    {
        QTest::addColumn<QString>("what");
        for (const char* const what : {"late request", "minimized again", "left the desktop", "moved the desktop"}) {
            QTest::addRow("%s", what) << QString::fromLatin1(what);
        }
    }

    void snapping_keepsTheFloatOfTheUser()
    {
        QFETCH(QString, what);
        World world;
        QVERIFY(world.start());
        const PhosphorZones::Layout* const layout = world.addColumns(2);
        world.useAllModes(layout);
        world.tracker()->setMinimizeFloatPolicy(false, 0, 0);
        const auto show = [&world](int desktop) {
            world.runtime->virtualDesktopManager()->updateScreenDesktop(kScreen, desktop);
            settle();
        };
        const auto stateOn = [&](int desktop) {
            return static_cast<const PhosphorSnapEngine::SnapState*>(
                std::as_const(*world.tracker()->snapEngine()).stateForContext(kScreen, desktop, QString()));
        };
        const auto requestFloat = [&](bool floating) {
            world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, floating);
            settle();
        };
        const QString zoneId = layout->zones().at(1)->id().toString();
        world.pushWindow(1, false, {1, 2});
        world.runtime->snapService()->windowSnapped(kWindowId, zoneId, kScreen);
        settle();
        show(2);
        world.runtime->snapService()->windowSnapped(kWindowId, zoneId, kScreen);
        requestFloat(true);
        show(1);
        QVERIFY(stateOn(1)->isWindowSnapped(kWindowId));
        QVERIFY(stateOn(2)->isFloating(kWindowId));
        world.pushWindow(1, true, {1, 2});
        requestFloat(true);
        QVERIFY(stateOn(1)->isMinimizeFloat(kWindowId));
        QVERIFY(!stateOn(2)->isMinimizeFloat(kWindowId));

        QList<int> desktops{1, 2};
        if (what == QLatin1String("left the desktop")) {
            desktops = {2};
        } else if (what == QLatin1String("moved the desktop")) {
            desktops = {2, 3};
        }
        if (desktops != QList<int>{1, 2}) {
            world.pushWindow(desktops.first(), true, desktops);
            settle();
        }
        if (desktops.contains(3)) {
            QVERIFY(stateOn(3) && stateOn(3)->isMinimizeFloat(kWindowId));
        }
        show(2);
        world.pushWindow(desktops.first(), false, desktops);
        if (what == QLatin1String("minimized again")) {
            world.pushWindow(desktops.first(), true, desktops);
            requestFloat(true);
            world.pushWindow(desktops.first(), false, desktops);
        }
        requestFloat(false);
        QVERIFY(stateOn(2)->isFloating(kWindowId));
        QVERIFY(!stateOn(2)->isMinimizeFloat(kWindowId));
        QVERIFY(!world.tracker()->service()->isSuspensionFloat(kWindowId));
        const int other = desktops.last() == 3 ? 3 : 1;
        if (desktops.contains(other)) {
            show(other);
            QCOMPARE(stateOn(other)->zonesForWindow(kWindowId), QStringList{zoneId});
            const QSignalSpy moves(world.tracker(), &PhosphorEngineRuntime::WindowTracker::applyGeometryRequested);
            requestFloat(false);
            QCOMPARE(stateOn(other)->zonesForWindow(kWindowId), QStringList{zoneId});
            QCOMPARE(moves.count(), 0);
            show(2);
            QVERIFY(stateOn(2)->isFloating(kWindowId));
        }
    }

    // The compositor asks for the float of a minimize, or for its end, while the screen shows a desktop that the window
    // is not on.
    void minimize_ofAWindowOutOfView_data()
    {
        QTest::addColumn<QString>("windowMode");
        QTest::addColumn<QString>("shownMode");
        QTest::addColumn<bool>("isEndOutOfView");
        const QList<std::pair<const char*, QString>> modes{{"snaps", QString()}};
        for (const auto& [first, firstMode] : modes) {
            for (const auto& [second, secondMode] : modes) {
                QTest::addRow("%s, shown %s", first, second) << firstMode << secondMode << false;
                QTest::addRow("%s, shown %s, end out of view", first, second) << firstMode << secondMode << true;
            }
        }
    }

    void minimize_ofAWindowOutOfView()
    {
        QFETCH(QString, windowMode);
        QFETCH(QString, shownMode);
        QFETCH(bool, isEndOutOfView);
        World world;
        QVERIFY(world.start());
        const PhosphorZones::Layout* const layout = world.addColumns(2);
        world.useAllModes(layout);
        world.tracker()->setMinimizeFloatPolicy(false, 0, 0);
        const auto show = [&world](int desktop) {
            world.runtime->virtualDesktopManager()->updateScreenDesktop(kScreen, desktop);
            settle();
        };
        const PhosphorEngine::PlacementEngineBase* engine = world.tracker()->snapEngine();
        if (windowMode == QLatin1String("scrolling:")) {
            engine = world.runtime->scrollEngine();
        } else if (!windowMode.isEmpty()) {
            engine = world.runtime->autotileEngine();
        }
        const auto isFloatingOn = [&](int desktop) {
            const PhosphorEngine::IPlacementState* const state = engine->stateForContext(kScreen, desktop, QString());
            return state && state->containsWindow(kWindowId) ? std::optional(state->isFloating(kWindowId))
                                                             : std::nullopt;
        };
        const auto requestFloat = [&](bool floating) {
            world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, floating);
            settle();
        };
        // The window is on desktops 2 and 3, and it floats on 3.
        for (const int desktop : {2, 3}) {
            if (!windowMode.isEmpty()) {
                world.runtime->layoutManager()->assignLayoutById(kScreen, desktop, QString(), windowMode);
            }
        }
        if (!shownMode.isEmpty()) {
            world.runtime->layoutManager()->assignLayoutById(kScreen, 1, QString(), shownMode);
        }
        const auto place = [&] {
            if (windowMode.isEmpty()) {
                world.runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(1)->id().toString(), kScreen);
                settle();
            }
        };
        show(2);
        world.pushWindow(2, false, {2, 3});
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        settle();
        place();
        show(3);
        place();
        requestFloat(true);
        show(2);
        QCOMPARE(isFloatingOn(2), std::optional(false));
        QCOMPARE(isFloatingOn(3), std::optional(true));

        world.pushWindow(2, true, {2, 3});
        show(1);
        requestFloat(true);
        if (!isEndOutOfView) {
            show(2);
        }
        world.pushWindow(2, false, {2, 3});
        requestFloat(false);
        requestFloat(false);
        QCOMPARE(isFloatingOn(3), std::optional(true));
        show(2);
        requestFloat(false);
        QCOMPARE(isFloatingOn(2), std::optional(false));
        QVERIFY(!world.tracker()->isWindowFloating(kWindowId));
        QVERIFY(!world.tracker()->service()->isSuspensionFloat(kWindowId));
        show(3);
        requestFloat(false);
        QCOMPARE(isFloatingOn(3), std::optional(true));
        show(1);
        for (const PhosphorEngine::PlacementEngineBase* other :
             std::array<const PhosphorEngine::PlacementEngineBase*, 2>{world.tracker()->snapEngine(),
                                                                       world.runtime->autotileEngine()}) {
            if (!other) {
                continue;
            }
            const PhosphorEngine::IPlacementState* const state = other->stateForContext(kScreen, 1, QString());
            QVERIFY(!state || !state->containsWindow(kWindowId));
        }
    }

    // The user floats a window that is minimized. The end of the minimize does not end that float.
    void minimizedWindow_floatOfTheUserStays_data()
    {
        QTest::addColumn<QString>("mode");
        QTest::newRow("snaps") << QString();
    }

    void minimizedWindow_floatOfTheUserStays()
    {
        QFETCH(QString, mode);
        World world;
        QVERIFY(world.start());
        const PhosphorZones::Layout* const layout = world.addColumns(2);
        world.useAllModes(layout);
        world.tracker()->setMinimizeFloatPolicy(false, 0, 0);
        if (!mode.isEmpty()) {
            world.runtime->layoutManager()->assignLayoutById(kScreen, 1, QString(), mode);
        }
        settle();
        world.pushWindow(1);
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        settle();
        if (mode.isEmpty()) {
            world.runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(1)->id().toString(), kScreen);
        }
        QVERIFY(!world.tracker()->isWindowFloating(kWindowId));
        world.pushWindow(1, true);
        world.tracker()->setWindowFloating(kWindowId, true);
        settle();
        QVERIFY(world.tracker()->isWindowFloating(kWindowId));
        world.pushWindow(1, false);
        world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, false);
        settle();
        QVERIFY(world.tracker()->isWindowFloating(kWindowId));
        QVERIFY(world.tracker()->getFloatingWindows().contains(kWindowId));
        world.tracker()->setWindowFloating(kWindowId, false);
        settle();
        QVERIFY(!world.tracker()->isWindowFloating(kWindowId));
    }

    // The window is on two desktops with the same mode and is minimized on desktop 1. The user floats it, and it is
    // restored on desktop 2.
    void minimizedWindow_floatOfTheUserStaysOnItsDesktop_data()
    {
        minimizedWindow_floatOfTheUserStays_data();
    }

    void minimizedWindow_floatOfTheUserStaysOnItsDesktop()
    {
        QFETCH(QString, mode);
        World world;
        QVERIFY(world.start());
        const PhosphorZones::Layout* const layout = world.addColumns(2);
        world.useAllModes(layout);
        world.tracker()->setMinimizeFloatPolicy(false, 0, 0);
        const auto show = [&world](int desktop) {
            world.runtime->virtualDesktopManager()->updateScreenDesktop(kScreen, desktop);
            settle();
        };
        if (!mode.isEmpty()) {
            for (const int desktop : {1, 2}) {
                world.runtime->layoutManager()->assignLayoutById(kScreen, desktop, QString(), mode);
            }
        }
        settle();
        world.pushWindow(1, false, {1, 2});
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        settle();
        for (const int desktop : {2, 1}) {
            show(desktop);
            if (mode.isEmpty()) {
                world.runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(1)->id().toString(), kScreen);
            }
        }
        world.pushWindow(1, true, {1, 2});
        world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, true);
        world.tracker()->setWindowFloating(kWindowId, true);
        settle();
        show(2);
        world.pushWindow(1, false, {1, 2});
        world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, false);
        settle();
        QVERIFY(!world.tracker()->isWindowFloating(kWindowId));
        show(1);
        QVERIFY(world.tracker()->isWindowFloating(kWindowId));
    }

    // The window floats on desktop 2 at a place of the user, and has a tile or a zone on desktop 1. It has one frame
    // for all its desktops, so desktop 2 gives the place back when it comes into view. A window that floats on both
    // desktops stays where it is.
    void floatInView_getsItsPlaceBack_data()
    {
        QTest::addColumn<QString>("first");
        QTest::addColumn<QString>("second");
        QTest::addColumn<QString>("visit");
        const QString answered = QStringLiteral("answered");
        QTest::newRow("zone, then snapping") << QString() << QString() << answered;
        // The border of a float is thinner than that of a zone, so the same content has another frame.
        for (const char* const border : {"border", "border, plain report"}) {
            QTest::addRow("zone, then snapping, %s", border) << QString() << QString() << QString::fromLatin1(border);
        }
    }

    void floatInView_getsItsPlaceBack()
    {
        QFETCH(QString, first);
        QFETCH(QString, second);
        QFETCH(QString, visit);
        World world;
        QVERIFY(world.start());
        const PhosphorZones::Layout* const layout = world.addColumns(2);
        world.useAllModes(layout);
        const auto place = [&](int desktop, const QString& mode) {
            world.runtime->layoutManager()->assignLayoutById(kScreen, desktop, QString(),
                                                             mode.isEmpty() ? layout->id().toString() : mode);
            world.showDesktop(desktop);
            if (mode.isEmpty()) {
                world.runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(1)->id().toString(), kScreen);
                settle();
            } else {
                world.openWindow();
            }
        };
        const auto setFloating = [&world] {
            world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, true);
            settle();
        };
        world.pushWindow(1, false, {1, 2});
        place(1, first);
        if (visit == QLatin1String("floats")) {
            setFloating();
        }
        place(2, second);
        setFloating();
        QVERIFY(world.tracker()->service()->isWindowFloating(kWindowId));
        // The user moves it, and goes to desktop 1 before anything is saved.
        // In the center of a tile that fills the screen, a border looks like the answer of a client with its own size.
        const QRect own =
            visit.endsWith(QLatin1String("center")) ? QRect(610, 290, 700, 500) : QRect(300, 200, 700, 500);
        world.tracker()->setFrameGeometry(kWindowId, own.x(), own.y(), own.width(), own.height());
        QList<QRect> placed;
        bool isAnnounced = true;
        QObject receiver;
        QObject::connect(world.tracker(), &WindowTracker::applyGeometryRequested, &receiver,
                         [&](const QString& windowId, int x, int y, int width, int height) {
                             if (windowId == kWindowId) {
                                 QVERIFY(isAnnounced);
                                 placed.append(QRect(x, y, width, height));
                             }
                         });
        const bool startsThere = visit.endsWith(QLatin1String("there"));
        const auto setState = [&world](bool isMinimized, bool isMaximized) {
            world.tracker()->setWindowMetadata(kInstance, kAppId, kAppId, QStringLiteral("Mover"), QString(), 100, 1,
                                               QString(), static_cast<int>(PhosphorProtocol::WindowType::Normal),
                                               {{QString(MetaKey::VirtualDesktops), QVariantList{1, 2}},
                                                {QString(MetaKey::IsMinimized), isMinimized},
                                                {QString(MetaKey::IsMaximized), isMaximized}});
            settle();
        };
        if (startsThere) {
            const bool isMaximize = visit.startsWith(QLatin1String("maximized"));
            setState(!isMaximize, isMaximize);
            if (isMaximize) {
                world.tracker()->setFrameGeometry(kWindowId, 0, 0, 1920, 1080);
            }
        }
        const bool isByThird = visit == QLatin1String("third");
        if (isByThird) {
            // The window is not there, and its first desktop tiles.
            world.showDesktop(3);
        }
        world.showDesktop(1);
        if (startsThere) {
            setState(false, false);
        }
        QCOMPARE(world.tracker()->service()->isWindowFloating(kWindowId), visit == QLatin1String("floats"));
        const QRect managed =
            world.tracker()->service()->resolveZoneGeometry({layout->zones().at(1)->id().toString()}, kScreen);
        // A window that floats on both desktops has no tile.
        QVERIFY(managed.isValid() || visit == QLatin1String("floats"));
        const auto pushState = [&](bool isMinimized, bool isMaximized) {
            world.tracker()->setFrameGeometry(kWindowId, managed.x(), managed.y(), managed.width(), managed.height());
            setState(isMinimized, isMaximized);
        };
        const bool isSlowWithBorder = visit.startsWith(QLatin1String("slow, border"));
        const bool isMinimized = visit == QLatin1String("minimized");
        const bool isMaximized = visit == QLatin1String("maximized");
        if (isMinimized || isMaximized) {
            pushState(isMinimized, isMaximized);
        } else if (isSlowWithBorder) {
            world.tracker()->restateFrameGeometry(kWindowId, own.x() - 1, own.y() - 1, own.width() + 2,
                                                  own.height() + 2);
        } else if (visit != QLatin1String("floats") && visit != QLatin1String("slow")) {
            world.tracker()->setFrameGeometry(kWindowId, managed.x(), managed.y(), managed.width(), managed.height());
        }
        if (isByThird) {
            world.showDesktop(3);
            QVERIFY2(placed.isEmpty(), "the window is not on this desktop");
        }
        // The compositor judges a place by the screens that it knows as managed.
        QObject::connect(world.runtime->tilingService(), &PhosphorEngineRuntime::TilingService::managedScreensChanged,
                         &receiver, [&isAnnounced] {
                             isAnnounced = true;
                         });
        // From one snapping desktop to another, the managed screens stay the same and are not told again.
        const bool leavesSnapping = isByThird || first.isEmpty();
        isAnnounced = leavesSnapping && second.isEmpty();
        // The compositor gives the window the border of a float when it hears of the float, before the place comes. A
        // plain report tells of a move, and the place where the user moved a window is its own.
        const bool isPlainReport = visit == QLatin1String("border, plain report");
        int borders = 0;
        const bool changesBorder = visit.contains(QLatin1String("border"));
        if (changesBorder) {
            const auto changeBorder = [&] {
                if (borders > 0 || !world.tracker()->service()->isWindowFloating(kWindowId)) {
                    return;
                }
                ++borders;
                const QRect frame = isSlowWithBorder ? own : managed.adjusted(1, 1, -1, -1);
                const auto report =
                    isPlainReport ? &WindowTracker::setFrameGeometry : &WindowTracker::restateFrameGeometry;
                (world.tracker()->*report)(kWindowId, frame.x(), frame.y(), frame.width(), frame.height());
            };
            // From a zone to a tiling desktop, the managed screens tell of it.
            QObject::connect(world.tracker(), &WindowTracker::windowFloatingChanged, &receiver, changeBorder);
            QObject::connect(world.runtime->tilingService(),
                             &PhosphorEngineRuntime::TilingService::managedScreensChanged, &receiver, changeBorder);
        }
        world.showDesktop(2);
        QCOMPARE(borders, changesBorder ? 1 : 0);
        QVERIFY(world.tracker()->service()->isWindowFloating(kWindowId));
        const bool isOwed = isMinimized || isMaximized;
        const bool isLeft = isOwed || isPlainReport || visit == QLatin1String("floats");
        QCOMPARE(placed, isLeft ? QList<QRect>{} : QList<QRect>{own});
        if (isSlowWithBorder) {
            QVERIFY2(!world.tracker()->isSettledManagedFrame(kWindowId, own), "the place of the user is no tile");
            // The client draws the size of the tile only now.
            world.tracker()->setFrameGeometry(kWindowId, managed.x(), managed.y(), managed.width(), managed.height());
            QVERIFY2(world.tracker()->isSettledManagedFrame(kWindowId, managed), "the tile is no place of the user");
        }
        if (isOwed) {
            pushState(false, false);
            QCOMPARE(placed, QList<QRect>{own});
        }
    }

    // The window floats on both desktops. The user moves it, maximizes it, and ends that on the other desktop. No zone
    // moved it, so it goes back where the compositor puts it.
    void maximizedFloat_getsNoOldPlace()
    {
        World world;
        QVERIFY(world.start());
        const PhosphorZones::Layout* const layout = world.addColumns(2);
        world.useAllModes(layout);
        const QString layoutId = layout->id().toString();
        for (const int desktop : {1, 2}) {
            world.runtime->layoutManager()->assignLayoutById(kScreen, desktop, QString(), layoutId);
        }
        settle();
        world.pushWindow(1, false, {1, 2});
        for (const int desktop : {1, 2}) {
            world.showDesktop(desktop);
            world.runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(0)->id().toString(), kScreen);
            world.tracker()->setWindowFloatingForScreen(kWindowId, kScreen, true);
            settle();
        }
        world.tracker()->setFrameGeometry(kWindowId, 40, 50, 700, 500);
        world.showDesktop(1);
        world.tracker()->setFrameGeometry(kWindowId, 300, 200, 700, 500);
        const auto setMaximized = [&world](bool isMaximized) {
            world.tracker()->setWindowMetadata(kInstance, kAppId, kAppId, QStringLiteral("Mover"), QString(), 100, 1,
                                               QString(), static_cast<int>(PhosphorProtocol::WindowType::Normal),
                                               {{QString(MetaKey::VirtualDesktops), QVariantList{1, 2}},
                                                {QString(MetaKey::IsMinimized), false},
                                                {QString(MetaKey::IsMaximized), isMaximized}});
        };
        setMaximized(true);
        world.tracker()->setFrameGeometry(kWindowId, 0, 0, 1920, 1080);
        settle();
        QList<QRect> placed;
        QObject receiver;
        QObject::connect(world.tracker(), &WindowTracker::applyGeometryRequested, &receiver,
                         [&placed](const QString&, int x, int y, int width, int height) {
                             placed.append(QRect(x, y, width, height));
                         });
        world.showDesktop(2);
        QVERIFY(world.tracker()->service()->isWindowFloating(kWindowId));
        // The state comes before the frame.
        setMaximized(false);
        settle();
        QCOMPARE(placed, QList<QRect>{});
    }

    // Desktop 3 snaps, and the window has a zone or a float there. After a restart, the desktop shows for the first
    // time when the window has its place on desktop 1 already. It gives the window what it had there.
    void unshownDesktop_givesTheZoneOrTheFloatAfterARestart_data()
    {
        QTest::addColumn<bool>("floats");
        QTest::newRow("snapping, zone") << false;
        QTest::newRow("snapping, float") << true;
    }

    void unshownDesktop_givesTheZoneOrTheFloatAfterARestart()
    {
        QFETCH(bool, floats);
        auto world = std::make_unique<World>();
        const auto zone = [&world](int index) {
            return world->runtime->layoutManager()->layouts().first()->zones().at(index)->id().toString();
        };
        const auto begin = [&world] {
            QVERIFY(world->start());
            world->useAllModes(world->addColumns(2));
            world->assignModes(world->runtime->layoutManager()->layouts().first()->id().toString());
            world->pushWindow(1, false, {1, 2, 3});
        };
        begin();
        world->showDesktop(3);
        world->runtime->snapService()->windowSnapped(kWindowId, zone(1), kScreen);
        settle();
        if (floats) {
            world->runtime->snapService()->toggleFloatForWindow(kWindowId, kScreen);
            settle();
            QVERIFY(world->tracker()->service()->isWindowFloating(kWindowId));
        }
        world->showDesktop(1);
        world->runtime->snapService()->windowSnapped(kWindowId, zone(0), kScreen);
        settle();
        const QStringList there{zone(1)};
        world.reset();
        world = std::make_unique<World>();
        begin();
        int x = 0;
        int y = 0;
        int width = 0;
        int height = 0;
        bool isSnapped = false;
        world->runtime->snapService()->resolveWindowRestore(kWindowId, kScreen, false, 0, x, y, width, height,
                                                            isSnapped);
        settle();
        QVERIFY(isSnapped);
        QVERIFY(!world->tracker()->service()->isWindowFloating(kWindowId));
        QSignalSpy toldFloats(world->tracker(), &WindowTracker::windowFloatingChanged);
        const QList<QRect> frames = world->framesDuring([&world] {
            world->showDesktop(3);
        });
        QCOMPARE(world->tracker()->service()->isWindowFloating(kWindowId), floats);
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), floats ? QStringList{} : there);
        // The compositor hears of it.
        if (floats) {
            QVERIFY(!toldFloats.isEmpty());
            QCOMPARE(toldFloats.last().at(1).toBool(), true);
            // The float still knows the zone that it came from.
            world->runtime->snapService()->toggleFloatForWindow(kWindowId, kScreen);
            settle();
            QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), there);
        } else {
            QCOMPARE(frames, QList<QRect>{world->tracker()->service()->resolveZoneGeometry(there, kScreen)});
        }
    }

    // Desktop 1 tiles, the window has a zone on desktop 2 and floats on desktop 3. After a restart only desktop 2
    // shows. The window leaves it, and must not take its zone to desktop 3.
    void placeOfAnUnshownDesktop_staysWhenTheWindowLeavesAnother()
    {
        auto world = std::make_unique<World>();
        const auto begin = [&world] {
            QVERIFY(world->start());
            world->useAllModes(world->addColumns(2));
            world->assignModes(world->runtime->layoutManager()->layouts().first()->id().toString());
            world->runtime->layoutManager()->assignLayoutById(kScreen, 1, QString(), QStringLiteral("autotile:bsp"));
            settle();
            world->pushWindow(1, false, {1, 2, 3});
        };
        const auto snap = [&world] {
            const PhosphorZones::Layout* const layout = world->runtime->layoutManager()->layouts().first();
            world->runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(1)->id().toString(), kScreen);
            settle();
        };
        begin();
        world->showDesktop(3);
        snap();
        world->runtime->snapService()->toggleFloatForWindow(kWindowId, kScreen);
        settle();
        world->showDesktop(2);
        snap();
        world->showDesktop(1);
        world->openWindow();
        world.reset();
        world = std::make_unique<World>();
        begin();
        world->openWindow();
        world->showDesktop(2);
        QVERIFY(!world->tracker()->service()->zonesForWindow(kWindowId).isEmpty());
        world->pushWindow(1, false, {1, 3});
        settle();
        world->showDesktop(3);
        QVERIFY(world->tracker()->service()->isWindowFloating(kWindowId));
        QVERIFY(world->tracker()->service()->zonesForWindow(kWindowId).isEmpty());
    }

    // Desktop 3 runs another layout for one session, so its zone cannot be used. The record keeps it.
    void placeThatCannotBeUsed_staysInTheRecord_data()
    {
        QTest::addColumn<QString>("visit");
        for (const char* const visit : {"nothing else", "a zone before", "a zone after"}) {
            QTest::newRow(visit) << QString::fromLatin1(visit);
        }
    }

    void placeThatCannotBeUsed_staysInTheRecord()
    {
        QFETCH(QString, visit);
        auto world = std::make_unique<World>();
        QString first;
        QString second;
        const auto begin = [&](bool isOtherLayout) {
            QVERIFY(world->start());
            if (first.isEmpty()) {
                first = world->addColumns(2)->id().toString();
                second = world->addColumns(3)->id().toString();
            }
            PhosphorZones::Layout* const layout = world->runtime->layoutManager()->layoutById(QUuid::fromString(first));
            QVERIFY(layout);
            world->useAllModes(layout);
            world->assignModes(first);
            world->runtime->layoutManager()->assignLayoutById(kScreen, 1, QString(), QStringLiteral("autotile:bsp"));
            if (isOtherLayout) {
                world->runtime->layoutManager()->assignLayoutById(kScreen, 3, QString(), second);
            }
            settle();
            world->pushWindow(1, false, {1, 2, 3});
        };
        begin(false);
        world->showDesktop(3);
        const QString zone =
            world->runtime->layoutManager()->layoutById(QUuid::fromString(first))->zones().at(1)->id().toString();
        world->runtime->snapService()->windowSnapped(kWindowId, zone, kScreen);
        settle();
        world->showDesktop(1);
        world->openWindow();
        for (const bool isOtherLayout : {true, false}) {
            world.reset();
            world = std::make_unique<World>();
            begin(isOtherLayout);
            world->openWindow();
            // Another zone writes the record again while the place cannot be used.
            const auto snapOnSecond = [&] {
                world->showDesktop(2);
                world->runtime->snapService()->windowSnapped(kWindowId, zone, kScreen);
                settle();
            };
            if (isOtherLayout && visit == QLatin1String("a zone before")) {
                snapOnSecond();
            }
            world->showDesktop(3);
            QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId),
                     isOtherLayout ? QStringList{} : QStringList{zone});
            if (isOtherLayout && visit == QLatin1String("a zone before")) {
                world->showDesktop(2);
                world->tracker()->setWindowFloating(kWindowId, true);
                settle();
            } else if (isOtherLayout && visit == QLatin1String("a zone after")) {
                snapOnSecond();
            }
            world->showDesktop(1);
        }
    }

    // The user takes the window out of its zone on desktop 3. The zone must not come back after a restart.
    void zoneThatTheWindowLeft_doesNotComeBackAfterARestart_data()
    {
        QTest::addColumn<bool>("isOnAllDesktops");
        QTest::newRow("three desktops") << false;
        QTest::newRow("all desktops") << true;
    }

    void zoneThatTheWindowLeft_doesNotComeBackAfterARestart()
    {
        QFETCH(bool, isOnAllDesktops);
        auto world = std::make_unique<World>();
        const auto begin = [&world, isOnAllDesktops] {
            QVERIFY(world->start());
            world->useAllModes(world->addColumns(2));
            world->assignModes(world->runtime->layoutManager()->layouts().first()->id().toString());
            world->runtime->layoutManager()->assignLayoutById(kScreen, 1, QString(), QStringLiteral("autotile:bsp"));
            settle();
            world->pushWindow(1, false, isOnAllDesktops ? QList<int>{} : QList{1, 2, 3}, isOnAllDesktops);
        };
        begin();
        const PhosphorZones::Layout* const layout = world->runtime->layoutManager()->layouts().first();
        const QString zone = layout->zones().at(1)->id().toString();
        world->showDesktop(2);
        world->runtime->snapService()->windowSnapped(kWindowId, zone, kScreen);
        settle();
        world->showDesktop(3);
        world->runtime->snapService()->windowSnapped(kWindowId, zone, kScreen);
        settle();
        if (isOnAllDesktops) {
            // The store of desktop 3 can hold such a window for desktop 0.
            auto* const state =
                const_cast<PhosphorSnapEngine::SnapState*>(static_cast<const PhosphorSnapEngine::SnapState*>(
                    std::as_const(*world->tracker()->snapEngine()).stateForContext(kScreen, 3, QString())));
            QVERIFY(state);
            state->assignWindowToZones(kWindowId, {zone}, kScreen, 0);
        }
        world->runtime->snapService()->windowUnsnapped(kWindowId);
        settle();
        QVERIFY(world->tracker()->service()->zonesForWindow(kWindowId).isEmpty());
        world->showDesktop(1);
        world->openWindow();
        world.reset();
        world = std::make_unique<World>();
        begin();
        world->openWindow();
        world->showDesktop(3);
        QVERIFY(world->tracker()->service()->zonesForWindow(kWindowId).isEmpty());
        world->showDesktop(2);
        QVERIFY(!world->tracker()->service()->zonesForWindow(kWindowId).isEmpty());
    }

    // The window floats on desktop 2, and the user turns all modes off there. That ends the float, also after a
    // restart.
    void floatWhereNoModeRuns_doesNotComeBackAfterARestart()
    {
        auto world = std::make_unique<World>();
        const auto begin = [&world] {
            QVERIFY(world->start());
            world->useAllModes(world->addColumns(2));
            world->assignModes(world->runtime->layoutManager()->layouts().first()->id().toString());
            world->runtime->layoutManager()->assignLayoutById(kScreen, 1, QString(), QStringLiteral("autotile:bsp"));
            settle();
            world->pushWindow(1, false, {1, 2, 3});
        };
        begin();
        const PhosphorZones::Layout* const layout = world->runtime->layoutManager()->layouts().first();
        for (const int desktop : {3, 2}) {
            world->showDesktop(desktop);
            world->runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(1)->id().toString(), kScreen);
            settle();
        }
        world->tracker()->setWindowFloating(kWindowId, true);
        settle();
        QVERIFY(world->tracker()->service()->isWindowFloating(kWindowId));
        world->runtime->layoutManager()->assignLayoutById(kScreen, 2, QString(), QStringLiteral("autotile:none"));
        settle();
        QVERIFY(!world->tracker()->service()->isWindowFloating(kWindowId));
        world->showDesktop(1);
        world->openWindow();
        world.reset();
        world = std::make_unique<World>();
        begin();
        world->openWindow();
        world->showDesktop(3);
        QVERIFY(!world->tracker()->service()->zonesForWindow(kWindowId).isEmpty());
        world->showDesktop(2);
        QVERIFY(!world->tracker()->service()->isWindowFloating(kWindowId));
    }

    // The same after a restart. Snapping then holds the window on desktop 2 only, and the record tells the place on
    // desktop 1.
    void modeOffAfterARestart_changesNoOtherDesktop_data()
    {
        QTest::addColumn<QString>("mode");
        QTest::addColumn<bool>("floatsOnFirst");
        QTest::addColumn<bool>("floatsOnSecond");
        for (const auto& [name, mode] : {std::pair{"tiles", QStringLiteral("autotile:bsp")}}) {
            for (const bool floatsOnFirst : {false, true}) {
                for (const bool floatsOnSecond : {false, true}) {
                    QTest::addRow("%s, %s, %s on desktop 2", name, floatsOnFirst ? "float" : "zone",
                                  floatsOnSecond ? "float" : "zone")
                        << mode << floatsOnFirst << floatsOnSecond;
                }
            }
        }
    }

    void modeOffAfterARestart_changesNoOtherDesktop()
    {
        QFETCH(QString, mode);
        QFETCH(bool, floatsOnFirst);
        QFETCH(bool, floatsOnSecond);
        auto world = std::make_unique<World>();
        QString snapping;
        const auto begin = [&] {
            QVERIFY(world->start());
            if (snapping.isEmpty()) {
                snapping = world->addColumns(2)->id().toString();
            }
            world->useAllModes(world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping)));
            world->assignModes(snapping);
        };
        const auto assignFirst = [&world](const QString& id) {
            world->runtime->layoutManager()->assignLayoutById(kScreen, 1, QString(), id);
            settle();
        };
        const auto place = [&](int zone, bool isFloat) {
            const PhosphorZones::Layout* const layout =
                world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping));
            world->runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(zone)->id().toString(), kScreen);
            if (isFloat) {
                world->tracker()->setWindowFloating(kWindowId, true);
            }
            settle();
        };
        const auto placeOn = [&world](int desktop) {
            const auto* const state = static_cast<const PhosphorSnapEngine::SnapState*>(
                std::as_const(*world->tracker()->snapEngine()).stateForContext(kScreen, desktop, QString()));
            return state ? std::pair{state->isFloating(kWindowId), state->zonesForWindow(kWindowId)}
                         : std::pair{false, QStringList()};
        };
        begin();
        world->pushWindow(1, false, {1, 2});
        place(0, floatsOnFirst);
        const auto first = placeOn(1);
        QCOMPARE(first.first, floatsOnFirst);
        world->showDesktop(2);
        place(1, floatsOnSecond);
        const auto second = placeOn(2);
        QCOMPARE(second.first, floatsOnSecond);
        world->showDesktop(1);
        assignFirst(mode);
        world->openWindow();
        world.reset();
        world = std::make_unique<World>();
        begin();
        assignFirst(mode);
        world->pushWindow(1, false, {1, 2});
        world->openWindow();
        world->showDesktop(2);
        QCOMPARE(placeOn(2), second);
        world->showDesktop(1);
        bool told = world->tracker()->service()->isWindowFloating(kWindowId);
        QObject receiver;
        QObject::connect(world->tracker(), &WindowTracker::windowFloatingChanged, &receiver,
                         [&told](const QString& windowId, bool isFloating) {
                             if (windowId == kWindowId) {
                                 told = isFloating;
                             }
                         });
        assignFirst(snapping);
        QCOMPARE(placeOn(2), second);
        QCOMPARE(placeOn(1), first);
        QCOMPARE(told, floatsOnFirst);
        world->showDesktop(2);
        QCOMPARE(placeOn(2), second);
        QCOMPARE(world->tracker()->service()->isWindowFloating(kWindowId), floatsOnSecond);
    }

    // The window gets a place on desktop 1, and after a restart, while desktop 1 tiles, one on desktop 2. Desktop 1
    // gets snapping again while the host does not run. The window opens there with the place that it had on desktop 1.
    void openAfterARestart_takesThePlaceOfItsDesktop_data()
    {
        QTest::addColumn<bool>("floatsOnFirst");
        QTest::addColumn<bool>("floatsOnSecond");
        QTest::addColumn<bool>("tilesOnSecond");
        for (const bool tilesOnSecond : {false, true}) {
            const char* const second = tilesOnSecond ? ", desktop 2 tiles now" : "";
            QTest::addRow("float, zone%s", second) << true << false << tilesOnSecond;
            QTest::addRow("zone, float%s", second) << false << true << tilesOnSecond;
            QTest::addRow("zone, other zone%s", second) << false << false << tilesOnSecond;
        }
    }

    void openAfterARestart_takesThePlaceOfItsDesktop()
    {
        QFETCH(bool, floatsOnFirst);
        QFETCH(bool, floatsOnSecond);
        QFETCH(bool, tilesOnSecond);
        std::unique_ptr<World> world;
        QString snapping;
        const auto begin = [&](bool tilesOnFirst) {
            world.reset();
            world = std::make_unique<World>();
            QVERIFY(world->start());
            if (snapping.isEmpty()) {
                snapping = world->addColumns(2)->id().toString();
            }
            world->useAllModes(world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping)));
            world->assignModes(snapping);
            if (tilesOnFirst) {
                world->assignFirst(QStringLiteral("autotile:bsp"));
            }
            world->pushWindow(1, false, {1, 2});
        };
        const auto zone = [&](int desktop) {
            const PhosphorZones::Layout* const layout =
                world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping));
            return layout->zones().at(desktop - 1)->id().toString();
        };
        const auto place = [&](int desktop, bool isFloat) {
            world->runtime->snapService()->windowSnapped(kWindowId, zone(desktop), kScreen);
            if (isFloat) {
                world->tracker()->setWindowFloating(kWindowId, true);
            }
            settle();
        };
        begin(false);
        place(1, floatsOnFirst);
        begin(true);
        world->openWindow();
        world->showDesktop(2);
        place(2, floatsOnSecond);
        // An older program finds each zone in the map without activities.
        const auto record = world->tracker()->service()->placementStore().peekExact(kWindowId);
        QVERIFY(record);
        const auto byDesktop = record->slotFor(PhosphorEngine::WindowPlacement::snapEngineId()).zonesByDesktop;
        QCOMPARE(byDesktop.value(1), floatsOnFirst ? QStringList{} : QStringList{zone(1)});
        QCOMPARE(byDesktop.value(2), floatsOnSecond ? QStringList{} : QStringList{zone(2)});
        begin(false);
        if (tilesOnSecond) {
            world->runtime->layoutManager()->assignLayoutById(kScreen, 2, QString(), QStringLiteral("autotile:bsp"));
            settle();
        }
        QCOMPARE(world->restoreWindow(), !floatsOnFirst);
        for (const auto& [desktop, floats] : {std::pair{1, floatsOnFirst}, std::pair{2, floatsOnSecond}}) {
            if (desktop == 2 && tilesOnSecond) {
                continue;
            }
            world->showDesktop(desktop);
            QCOMPARE(world->tracker()->service()->isWindowFloating(kWindowId), floats);
            QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId),
                     floats ? QStringList{} : QStringList{zone(desktop)});
        }
    }

    // A file of an older program has only the zones by desktop. Desktop 2 tiles at the first start with it, and the
    // zone there must not go when the engine saves the window on desktop 1.
    void zoneFromAnOldFile_staysForADesktopThatTiles()
    {
        auto world = std::make_unique<World>();
        const QString snapping = world->startWithTwoPlaces(false, false);
        world.reset();
        world = std::make_unique<World>();
        QVERIFY(world->start());
        const int changed = world->tracker()->service()->placementStore().transform([](auto& record) {
            record.forgetUserFloats();
            return true;
        });
        QCOMPARE(changed, 1);
        const PhosphorZones::Layout* const layout =
            world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping));
        world->useAllModes(layout);
        world->assignModes(snapping);
        const auto assignSecond = [&world](const QString& id) {
            world->runtime->layoutManager()->assignLayoutById(kScreen, 2, QString(), id);
            settle();
        };
        assignSecond(QStringLiteral("autotile:bsp"));
        world->pushWindow(1, false, {1, 2});
        QVERIFY(world->restoreWindow());
        world->runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(0)->id().toString(), kScreen);
        settle();
        QVERIFY(world->snappingPlaces().contains(PhosphorEngine::DesktopContext{2, QString()}));
        assignSecond(snapping);
        world->showDesktop(2);
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId),
                 QStringList{layout->zones().at(1)->id().toString()});
    }

    // The host restarts while the window is out of view. Its zone waits for the desktop or the activity, and the window
    // gets nothing on the desktop in view.
    void windowOutOfView_keepsItsZoneOverARestart_data()
    {
        QTest::addColumn<QList<int>>("desktops");
        QTest::addColumn<int>("placedOn");
        QTest::addColumn<int>("tilesOn");
        QTest::addColumn<QString>("activity");
        QTest::newRow("another activity") << QList{1} << 1 << 0 << QStringLiteral("work");
    }

    void windowOutOfView_keepsItsZoneOverARestart()
    {
        QFETCH(QList<int>, desktops);
        QFETCH(int, placedOn);
        QFETCH(int, tilesOn);
        QFETCH(QString, activity);
        std::unique_ptr<World> world;
        QString snapping;
        const auto begin = [&](const QString& current, bool tiles) {
            world.reset();
            world = std::make_unique<World>();
            QVERIFY(world->start());
            world->enterActivity(current);
            if (snapping.isEmpty()) {
                snapping = world->addColumns(2)->id().toString();
            }
            world->useAllModes(world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping)));
            world->assignModes(snapping);
            if (tiles) {
                world->runtime->layoutManager()->assignLayoutById(kScreen, tilesOn, QString(),
                                                                  QStringLiteral("autotile:bsp"));
                settle();
            }
            world->pushWindow(desktops.first(), false, desktops, false, false, activity);
        };
        const auto zone = [&] {
            return world->runtime->layoutManager()
                ->layoutById(QUuid::fromString(snapping))
                ->zones()
                .at(1)
                ->id()
                .toString();
        };
        begin(activity, false);
        if (placedOn != 1) {
            world->showDesktop(placedOn);
        }
        world->runtime->snapService()->windowSnapped(kWindowId, zone(), kScreen);
        settle();

        const QHash<PhosphorEngine::DesktopContext, bool> place{{{placedOn, activity}, false}};
        begin(activity.isEmpty() ? QString() : QStringLiteral("home"), tilesOn > 0);
        QVERIFY(!world->restoreWindow());
        QVERIFY(!world->tracker()->service()->isWindowFloating(kWindowId));
        QCOMPARE(world->snappingPlaces(), place);
        if (!activity.isEmpty()) {
            const QList<QRect> frames = world->framesDuring([&] {
                world->enterActivity(activity);
            });
            QCOMPARE(frames.size(), 1);
        }

        begin(activity, false);
        QCOMPARE(world->snappingPlaces(), place);
        if (placedOn == 1) {
            QVERIFY(world->restoreWindow());
        } else {
            // The host gets the frame again when the desktop shows.
            // A window on that desktop only gets it at once.
            QCOMPARE(world->restoreWindow(), desktops.size() == 1);
            const QList<QRect> frames = world->framesDuring([&] {
                world->showDesktop(placedOn);
            });
            QCOMPARE(frames.size(), desktops.size() == 1 ? 0 : 1);
        }
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), QStringList{zone()});
    }

    // A window that is out of view at the restart does what it does without a restart.
    void windowOutOfView_isTheSameAfterARestart_data()
    {
        QTest::addColumn<QString>("step");
        QTest::addColumn<bool>("isRestarted");
        for (const char* const step :
             {"move into view", "move out of view", "other activity", "layout switch", "float where it is free",
              "remove a desktop", "move from a desktop that tiles"}) {
            QTest::addRow("%s", step) << QString::fromLatin1(step) << false;
            QTest::addRow("%s after a restart", step) << QString::fromLatin1(step) << true;
        }
    }

    void windowOutOfView_isTheSameAfterARestart()
    {
        QFETCH(QString, step);
        QFETCH(bool, isRestarted);
        const bool changesActivity = step == QLatin1String("other activity");
        const QString home = QStringLiteral("home");
        const QString work = changesActivity ? QStringLiteral("work") : home;
        const bool tiles = step.contains(QLatin1String("tiles"));
        const bool startsOnTile = step == QLatin1String("move from a desktop that tiles");
        const int placedOn = changesActivity ? 1 : tiles ? 2 : 3;
        const QList<int> desktops = changesActivity ? QList{1}
            : startsOnTile                          ? QList{1, 2}
            : tiles                                 ? QList{2}
                                                    : QList{2, 3};
        auto world = std::make_unique<World>();
        QVERIFY(world->start());
        world->enterActivity(work);
        const PhosphorZones::Layout* const layout = world->addColumns(2);
        const QString snapping = layout->id().toString();
        const QString zone = layout->zones().at(1)->id().toString();
        world->useAllModes(layout);
        world->assignModes(snapping);
        if (tiles) {
            world->assignFirst(QStringLiteral("autotile:bsp"));
        }
        world->pushWindow(desktops.first(), false, desktops, false, false, work);
        if (startsOnTile) {
            world->openWindow();
        }
        if (!changesActivity) {
            world->showDesktop(placedOn);
        }
        world->runtime->snapService()->windowSnapped(kWindowId, zone, kScreen);
        settle();
        if (isRestarted) {
            world.reset();
            world = std::make_unique<World>();
            QVERIFY(world->start());
            world->enterActivity(home);
            world->useAllModes(world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping)));
            world->assignModes(snapping);
            if (tiles) {
                world->assignFirst(QStringLiteral("autotile:bsp"));
            }
            world->pushWindow(desktops.first(), false, desktops, false, false, work);
            QVERIFY(!world->restoreWindow());
            if (startsOnTile) {
                world->openWindow();
            }
        } else {
            world->enterActivity(home);
            world->showDesktop(1);
        }
        const auto zones = [&world] {
            return world->tracker()->service()->zonesForWindow(kWindowId);
        };

        if (tiles) {
            world->pushWindow(3, false, {3}, false, false, home);
            settle();
            world->showDesktop(3);
            QCOMPARE(zones(), QStringList{zone});
        } else if (step == QLatin1String("move into view")) {
            world->pushWindow(1, false, {1}, false, false, home);
            settle();
            QCOMPARE(zones(), QStringList{zone});
        } else if (step == QLatin1String("move out of view")) {
            world->pushWindow(2, false, {2}, false, false, home);
            settle();
            world->showDesktop(2);
            QCOMPARE(zones(), QStringList{zone});
        } else if (changesActivity) {
            world->pushWindow(1, false, {1}, false, false, home);
            settle();
            QCOMPARE(zones(), QStringList{zone});
        } else if (step == QLatin1String("layout switch")) {
            world->showDesktop(2);
            QCOMPARE(zones(), QStringList{});
            const PhosphorZones::Layout* const other = world->addColumns(3);
            world->runtime->layoutManager()->assignLayoutById(kScreen, 2, QString(), other->id().toString());
            settle();
            QCOMPARE(zones(), QStringList{});
            world->showDesktop(3);
            QCOMPARE(zones(), QStringList{zone});
        } else if (step == QLatin1String("float where it is free")) {
            world->showDesktop(2);
            world->tracker()->snapEngine()->toggleWindowFloat(kWindowId, kScreen);
            settle();
            QCOMPARE(zones(), QStringList{});
            QVERIFY(world->tracker()->service()->isWindowFloating(kWindowId));
            world->showDesktop(3);
            QCOMPARE(zones(), QStringList{zone});
        } else {
            world->showDesktop(2);
            QVERIFY(world->removeDesktop(2));
            settle();
            QCOMPARE(zones(), QStringList{zone});
        }
    }

    // The window has a zone on desktop 3 only. Desktop 2 tiles at the start and snaps later: the window is free there.
    void zoneOfAnotherDesktop_isNotTheZoneOfAModeThatEnds()
    {
        auto world = std::make_unique<World>();
        QVERIFY(world->start());
        const PhosphorZones::Layout* const layout = world->addColumns(2);
        const QString snapping = layout->id().toString();
        const QString zone = layout->zones().at(1)->id().toString();
        world->useAllModes(layout);
        world->assignModes(snapping);
        world->pushWindow(2, false, {2, 3});
        world->showDesktop(3);
        world->runtime->snapService()->windowSnapped(kWindowId, zone, kScreen);
        settle();
        world.reset();
        world = std::make_unique<World>();
        QVERIFY(world->start());
        PhosphorZones::LayoutRegistry* const layouts = world->runtime->layoutManager();
        world->useAllModes(layouts->layoutById(QUuid::fromString(snapping)));
        world->assignModes(snapping);
        layouts->assignLayoutById(kScreen, 2, QString(), QStringLiteral("autotile:bsp"));
        world->pushWindow(2, false, {2, 3});
        world->showDesktop(2);
        world->openWindow();
        layouts->assignLayoutById(kScreen, 2, QString(), snapping);
        settle();
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), QStringList{});
        world->showDesktop(3);
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), QStringList{zone});

        // The same for a window that only its record tells of.
        PhosphorEngine::WindowPlacement record;
        record.windowId = kAppId + QStringLiteral("|recorded");
        record.appId = kAppId;
        record.screenId = kScreen;
        record.virtualDesktop = 3;
        PhosphorEngine::EngineSlot& slot = record.engines[PhosphorEngine::WindowPlacement::snapEngineId()];
        slot.state = PhosphorEngine::WindowPlacement::stateSnapped();
        slot.zoneIds = {zone};
        slot.placeByContext = {{{3, QString()}, {false, {zone}}}};
        world->tracker()->service()->placementStore().record(record);
        QCOMPARE(world->tracker()->service()->recordedSnapZones(record.windowId), QStringList{zone});
        world->showDesktop(2);
        QCOMPARE(world->tracker()->service()->recordedSnapZones(record.windowId), QStringList{});
    }

    // After a restart, the activity gets known only when the window has its place again. Both desktops keep what they
    // had, also after one more restart.
    void lateActivity_keepsThePlaces_data()
    {
        QTest::addColumn<QString>("mode");
        QTest::addColumn<bool>("isFloat");
        QTest::newRow("zones") << QString() << false;
        QTest::newRow("zone and float") << QString() << true;
    }

    void lateActivity_keepsThePlaces()
    {
        QFETCH(QString, mode);
        QFETCH(bool, isFloat);
        const QString home = QStringLiteral("home");
        const bool snaps = mode.isEmpty();
        QString snapping;
        QStringList zones;
        std::unique_ptr<World> world;
        const auto start = [&](bool isKnown) {
            world.reset();
            world = std::make_unique<World>();
            if (!world->start()) {
                return false;
            }
            if (isKnown) {
                world->enterActivity(home);
            }
            const PhosphorZones::Layout* const layout = snapping.isEmpty()
                ? world->addColumns(2)
                : world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping));
            snapping = layout->id().toString();
            zones = {layout->zones().at(0)->id().toString(), layout->zones().at(1)->id().toString()};
            world->useAllModes(layout);
            world->assignModes(snaps ? snapping : mode);
            world->pushWindow(1, false, {1, 2});
            if (snaps) {
                world->restoreWindow();
            } else {
                world->openWindow();
            }
            settle();
            return true;
        };
        const auto check = [&](int desktop, bool floats, const QStringList& held) {
            world->showDesktop(desktop);
            settle();
            QCOMPARE(world->tracker()->isWindowFloating(kWindowId), floats);
            if (snaps) {
                QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), held);
            }
        };
        QVERIFY(start(true));
        for (const int desktop : {2, 1}) {
            world->showDesktop(desktop);
            if (snaps) {
                world->runtime->snapService()->windowSnapped(kWindowId, zones.at(desktop - 1), kScreen);
            }
            world->tracker()->setWindowFloating(kWindowId, isFloat && desktop == 2);
            settle();
        }
        const QStringList onSecond = isFloat ? QStringList{} : QStringList{zones.at(1)};
        for (const bool isKnown : {false, true}) {
            QVERIFY(start(isKnown));
            world->enterActivity(home);
            settle();
            check(1, false, {zones.at(0)});
            check(2, isFloat, onSecond);
            check(1, false, {zones.at(0)});
        }
        if (snaps) {
            // The unsnap also ends the place from the time without an activity.
            QVERIFY(start(false));
            world->enterActivity(home);
            settle();
            world->runtime->snapService()->windowUnsnapped(kWindowId);
            settle();
            QVERIFY(start(true));
            QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), QStringList{});
            check(2, isFloat, onSecond);
        }
        // A choice from that time replaces the one of the activity.
        QVERIFY(start(false));
        for (const int desktop : {2, 1}) {
            world->showDesktop(desktop);
            world->tracker()->setWindowFloating(kWindowId, false);
            if (snaps) {
                world->runtime->snapService()->windowSnapped(kWindowId, zones.at(2 - desktop), kScreen);
            }
            world->tracker()->setWindowFloating(kWindowId, !snaps && desktop == 1);
            settle();
        }
        world->enterActivity(home);
        settle();
        for (int restart = 0; restart < 2; ++restart) {
            check(1, !snaps, {zones.at(1)});
            check(2, false, {zones.at(0)});
            QVERIFY(start(true));
        }
    }

    // The window leaves its zone before the activity service answers. The zone does not come back.
    void unsnapBeforeTheActivity_staysAfterARestart()
    {
        const QString home = QStringLiteral("home");
        QString snapping;
        std::unique_ptr<World> world;
        const auto start = [&](bool isKnown) {
            world.reset();
            world = std::make_unique<World>();
            if (!world->start()) {
                return false;
            }
            if (isKnown) {
                world->enterActivity(home);
            }
            const PhosphorZones::Layout* const layout = snapping.isEmpty()
                ? world->addColumns(2)
                : world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping));
            snapping = layout->id().toString();
            world->useAllModes(layout);
            world->assignModes(snapping);
            world->pushWindow();
            world->restoreWindow();
            return true;
        };
        QVERIFY(start(true));
        const QString zone =
            world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping))->zones().at(1)->id().toString();
        world->runtime->snapService()->windowSnapped(kWindowId, zone, kScreen);
        settle();
        QVERIFY(start(false));
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), QStringList{zone});
        world->runtime->snapService()->windowUnsnapped(kWindowId);
        settle();
        world->enterActivity(home);
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), QStringList{});
        QVERIFY(start(true));
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), QStringList{});
    }

    // The window is on all activities, with zone 1 or a float in the first one and zone 2 in the second one. The
    // activity service answers late, with the activity of the last session or with the other one.
    void placesOfTwoActivities_stayWithALateAnswer_data()
    {
        QTest::addColumn<bool>("isFloat");
        QTest::addColumn<bool>("answersWithTheLast");
        QTest::addColumn<bool>("endsBeforeTheAnswer");
        for (const bool isFloat : {false, true}) {
            const char* const place = isFloat ? "float" : "zone";
            QTest::addRow("%s, the same activity", place) << isFloat << true << false;
            QTest::addRow("%s, another activity", place) << isFloat << false << false;
            QTest::addRow("%s, a session that gets no answer", place) << isFloat << false << true;
        }
    }

    void placesOfTwoActivities_stayWithALateAnswer()
    {
        QFETCH(bool, isFloat);
        QFETCH(bool, answersWithTheLast);
        QFETCH(bool, endsBeforeTheAnswer);
        const QString home = QStringLiteral("home");
        const QString work = QStringLiteral("work");
        auto world = std::make_unique<World>();
        QVERIFY(world->start());
        world->activities->setActivities({home, work});
        world->enterActivity(work);
        const PhosphorZones::Layout* const layout = world->addColumns(2);
        const QString snapping = layout->id().toString();
        const QStringList zones = {layout->zones().at(0)->id().toString(), layout->zones().at(1)->id().toString()};
        world->useAllModes(layout);
        world->assignModes(snapping);
        world->pushWindow();
        world->runtime->snapService()->windowSnapped(kWindowId, zones.at(1), kScreen);
        settle();
        world->enterActivity(home);
        world->runtime->snapService()->windowSnapped(kWindowId, zones.at(0), kScreen);
        world->tracker()->setWindowFloating(kWindowId, isFloat);
        settle();
        const auto startLate = [&] {
            world.reset();
            world = std::make_unique<World>();
            if (!world->start()) {
                return false;
            }
            world->activities->setActivities({home, work});
            world->useAllModes(world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping)));
            world->assignModes(snapping);
            world->pushWindow();
            world->restoreWindow();
            return true;
        };
        const auto check = [&](const QString& activity) {
            const bool isHome = activity == home;
            QCOMPARE(world->tracker()->isWindowFloating(kWindowId), isHome && isFloat);
            QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId),
                     isHome && isFloat ? QStringList{} : QStringList{zones.at(isHome ? 0 : 1)});
        };
        QVERIFY(startLate());
        check(home);
        if (endsBeforeTheAnswer) {
            QVERIFY(startLate());
            check(home);
        }
        for (const QString& activity : answersWithTheLast ? QStringList{home, work} : QStringList{work, home}) {
            world->enterActivity(activity);
            check(activity);
        }
    }

    // The activity with the only zone of the window goes while the host does not run. The zone shows in no other one.
    void zoneOfAnActivityThatWentWhileStopped_doesNotComeBack_data()
    {
        QTest::addColumn<bool>("isLastInView");
        QTest::addColumn<bool>("isFloat");
        QTest::addColumn<bool>("hasOwnFrame");
        QTest::addColumn<QString>("activityNow");
        const QString home = QStringLiteral("home");
        QTest::newRow("a window in each activity") << false << false << true << QString();
        QTest::newRow("a window that is only in the other activity now") << true << false << true << home;
        // Nothing is left of its record, so it opens as a new window does. Without a zone to take, that is a float.
        QTest::newRow("the same window without a frame of its own") << true << false << false << home;
        QTest::newRow("a float that is only in the other activity now") << true << true << true << home;
    }
    void zoneOfAnActivityThatWentWhileStopped_doesNotComeBack()
    {
        QFETCH(bool, isLastInView);
        QFETCH(bool, isFloat);
        QFETCH(bool, hasOwnFrame);
        QFETCH(QString, activityNow);
        const QString play = QStringLiteral("play");
        const QString home = QStringLiteral("home");
        const QString work = QStringLiteral("work");
        auto world = std::make_unique<World>();
        QVERIFY(world->start());
        world->activities->setActivities({home, work});
        world->enterActivity(work);
        const PhosphorZones::Layout* const layout = world->addColumns(2);
        const QString snapping = layout->id().toString();
        world->useAllModes(layout);
        world->assignModes(snapping);
        world->pushWindow();
        if (hasOwnFrame) {
            world->tracker()->service()->recordFreeGeometry(kWindowId, kScreen, QRect(300, 200, 640, 480), true);
        }
        world->runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(1)->id().toString(), kScreen);
        settle();
        if (isFloat) {
            world->tracker()->setWindowFloating(kWindowId, true);
            settle();
        }
        if (!isLastInView) {
            world->enterActivity(home);
            QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), QStringList{});
        }
        world.reset();
        world = std::make_unique<World>();
        world->activities->setActivities({home, play});
        world->activities->enter(home);
        QVERIFY(world->start());
        world->useAllModes(world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping)));
        world->assignModes(snapping);
        world->pushWindow(1, false, {}, false, false, activityNow);
        QVERIFY(!world->restoreWindow());
        QCOMPARE(world->tracker()->isWindowFloating(kWindowId), !hasOwnFrame);
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), QStringList{});
        // Also not when the window goes to an activity out of view.
        world->pushWindow(1, false, {}, false, false, play);
        settle();
        world->enterActivity(play);
        settle();
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), QStringList{});
    }

    // The same, but the window has a place on another desktop too. The rest of the record tells of the removed
    // activity.
    void placeOfAnActivityThatWentWhileStopped_doesNotComeBackBesideAnotherOne_data()
    {
        QTest::addColumn<bool>("isFloat");
        QTest::newRow("zone") << false;
        QTest::newRow("float") << true;
    }
    void placeOfAnActivityThatWentWhileStopped_doesNotComeBackBesideAnotherOne()
    {
        QFETCH(bool, isFloat);
        const QString play = QStringLiteral("play");
        const QString home = QStringLiteral("home");
        const QString work = QStringLiteral("work");
        auto world = std::make_unique<World>();
        QVERIFY(world->start());
        world->activities->setActivities({home, work});
        world->enterActivity(home);
        const PhosphorZones::Layout* const layout = world->addColumns(2);
        const QString snapping = layout->id().toString();
        const QString kept = layout->zones().at(0)->id().toString();
        world->useAllModes(layout);
        world->assignModes(snapping);
        world->pushWindow(1, false, {1, 2});
        world->showDesktop(2);
        world->runtime->snapService()->windowSnapped(kWindowId, kept, kScreen);
        settle();
        world->showDesktop(1);
        world->enterActivity(work);
        world->runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(1)->id().toString(), kScreen);
        settle();
        if (isFloat) {
            world->tracker()->setWindowFloating(kWindowId, true);
            settle();
        }
        world.reset();
        world = std::make_unique<World>();
        world->activities->setActivities({home, play});
        world->activities->enter(home);
        QVERIFY(world->start());
        world->useAllModes(world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping)));
        world->assignModes(snapping);
        world->pushWindow(1, false, {1, 2}, false, false, home);
        QVERIFY(!world->restoreWindow());
        QVERIFY(!world->tracker()->isWindowFloating(kWindowId));
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), QStringList{});
        world->showDesktop(2);
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), QStringList{kept});
    }

    // The user floats a window that is minimized. The record has the float before the window is shown.
    void floatOfAMinimizedWindow_isInTheRecord_data()
    {
        QTest::addColumn<bool>("bySnapping");
        QTest::newRow("window tracker") << false;
        QTest::newRow("snap service") << true;
    }
    void floatOfAMinimizedWindow_isInTheRecord()
    {
        QFETCH(bool, bySnapping);
        auto world = std::make_unique<World>();
        QVERIFY(world->start());
        const PhosphorZones::Layout* const layout = world->addColumns(2);
        world->useAllModes(layout);
        world->assignModes(layout->id().toString());
        world->pushWindow();
        world->runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(1)->id().toString(), kScreen);
        settle();
        const PhosphorEngine::DesktopContext here{1, QString()};
        world->pushWindow(1, true);
        world->tracker()->setWindowFloatingForScreen(kWindowId, kScreen, true);
        settle();
        QVERIFY(!world->snappingPlaces().value(here, true));
        // Nothing but the float is left to save.
        world->tracker()->saveState();
        if (bySnapping) {
            world->runtime->snapService()->setWindowFloat(kWindowId, true);
        } else {
            world->tracker()->setWindowFloating(kWindowId, true, QStringLiteral("test"));
        }
        QVERIFY(world->snappingPlaces().value(here, false));
        QVERIFY(world->tracker()->snapEngine()->isUserFloat(kWindowId));
        world.reset();
        world = std::make_unique<World>();
        QVERIFY(world->start());
        QVERIFY(world->snappingPlaces().value(here, false));
    }

    // Snapping is off in the activity in view only. The zone of the other one goes along to the next desktop.
    void placeOutOfView_asksTheSettingOfItsActivity()
    {
        const QString home = QStringLiteral("home");
        const QString work = QStringLiteral("work");
        const auto world = std::make_unique<World>();
        QVERIFY(world->start());
        world->activities->setActivities({home, work});
        world->enterActivity(work);
        const PhosphorZones::Layout* const layout = world->addColumns(2);
        const QString zone = layout->zones().at(1)->id().toString();
        PhosphorEngineRuntime::Settings* const settings = world->useAllModes(layout);
        world->assignModes(layout->id().toString());
        world->pushWindow();
        world->runtime->snapService()->windowSnapped(kWindowId, zone, kScreen);
        settle();
        world->enterActivity(home);
        QVERIFY(settings->setDisabledActivities(PhosphorZones::AssignmentEntry::Mode::Snapping,
                                                {kScreen + QLatin1Char('/') + home}));
        settle();
        world->pushWindow(2);
        settle();
        world->enterActivity(work);
        world->showDesktop(2);
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), QStringList{zone});
    }

    // The window goes from one activity to two others, and one of them shows.
    void zoneGoesToEachNewActivity()
    {
        const QString home = QStringLiteral("home");
        const QString work = QStringLiteral("work");
        const QString play = QStringLiteral("play");
        const auto world = std::make_unique<World>();
        QVERIFY(world->start());
        world->activities->setActivities({home, work, play});
        world->enterActivity(play);
        const PhosphorZones::Layout* const layout = world->addColumns(2);
        const QString zone = layout->zones().at(1)->id().toString();
        world->useAllModes(layout);
        world->assignModes(layout->id().toString());
        world->pushWindow(1, false, {}, false, false, play);
        world->runtime->snapService()->windowSnapped(kWindowId, zone, kScreen);
        settle();
        world->enterActivity(home);
        world->pushWindow(1, false, {}, false, false, home, {home, work});
        settle();
        for (const QString& activity : {home, work}) {
            world->enterActivity(activity);
            QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), QStringList{zone});
        }
    }

    // The window has a zone on the desktop where it floats in a tiling mode. The activity gets known late.
    void floatBesideAZone_staysWithTheLateActivity_data()
    {
        floatBeforeTheActivity_stays_data();
    }

    void floatBesideAZone_staysWithTheLateActivity()
    {
        QFETCH(QString, mode);
        const QString home = QStringLiteral("home");
        auto world = std::make_unique<World>();
        QVERIFY(world->start());
        world->enterActivity(home);
        const PhosphorZones::Layout* const layout = world->addColumns(2);
        const QString snapping = layout->id().toString();
        world->useAllModes(layout);
        world->assignModes(snapping);
        world->pushWindow();
        world->runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(1)->id().toString(), kScreen);
        settle();
        world->assignModes(mode);
        world->openWindow();
        world->tracker()->setWindowFloating(kWindowId, true);
        settle();
        for (const bool isKnown : {false, true}) {
            world.reset();
            world = std::make_unique<World>();
            QVERIFY(world->start());
            if (isKnown) {
                world->enterActivity(home);
            }
            world->useAllModes(world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping)));
            world->assignModes(mode);
            world->pushWindow();
            world->restoreWindow();
            world->openWindow();
            QVERIFY(world->tracker()->isWindowFloating(kWindowId));
            world->enterActivity(home);
            QVERIFY(world->tracker()->isWindowFloating(kWindowId));
        }
    }

    // The desktop of the closed window tiles in its activity. In the other one it snaps, and the next window of the
    // app gets the zone there.
    void nextWindow_getsTheZoneInAnotherActivity()
    {
        const QString work = QStringLiteral("work");
        const auto world = std::make_unique<World>();
        QVERIFY(world->start());
        world->activities->setActivities({QStringLiteral("home"), work});
        world->enterActivity(QStringLiteral("home"));
        const PhosphorZones::Layout* const layout = world->addColumns(2);
        const QString zone = layout->zones().at(1)->id().toString();
        world->useAllModes(layout);
        world->assignModes(layout->id().toString());
        world->pushWindow(1, false, {}, false, false, QStringLiteral("home"));
        world->runtime->snapService()->windowSnapped(kWindowId, zone, kScreen);
        settle();
        world->tracker()->windowClosed(kWindowId, kScreen);
        settle();
        world->runtime->layoutManager()->assignLayoutById(kScreen, 1, QStringLiteral("home"),
                                                          QStringLiteral("autotile:bsp"));
        settle();
        world->enterActivity(work);
        const QString next = kAppId + QStringLiteral("|next");
        world->tracker()->setWindowMetadata(QStringLiteral("next"), kAppId, kAppId, QStringLiteral("Mover"), QString(),
                                            100, 1, work, static_cast<int>(PhosphorProtocol::WindowType::Normal), {});
        world->tracker()->setFrameGeometry(next, 100, 100, 800, 600);
        int x = 0;
        int y = 0;
        int width = 0;
        int height = 0;
        bool isSnapped = false;
        world->runtime->snapService()->resolveWindowRestore(next, kScreen, false, 0, x, y, width, height, isSnapped);
        QVERIFY(isSnapped);
        QVERIFY(x >= 1280);
    }

    // The record of a closed window still names the zone of a desktop that the window had left. The compositor moves
    // the next window of the app at once only where snapping then gives it that zone too.
    void nextWindowInSnapping_takesNoZoneOfALeftDesktop_data()
    {
        QTest::addColumn<int>("desktop");
        QTest::newRow("on its desktop") << 1;
        QTest::newRow("on the left desktop") << 2;
    }
    void nextWindowInSnapping_takesNoZoneOfALeftDesktop()
    {
        QFETCH(const int, desktop);
        World world;
        QVERIFY(world.start());
        const PhosphorZones::Layout* const layout = world.addColumns(2);
        world.useAllModes(layout);
        world.assignModes(layout->id().toString());
        const QString first = layout->zones().at(0)->id().toString();
        const QString second = layout->zones().at(1)->id().toString();
        PhosphorEngine::WindowPlacement record;
        record.windowId = kWindowId;
        record.appId = kAppId;
        record.screenId = kScreen;
        record.virtualDesktop = 1;
        PhosphorEngine::EngineSlot& slot = record.engines[PhosphorEngine::WindowPlacement::snapEngineId()];
        slot.state = PhosphorEngine::WindowPlacement::stateSnapped();
        slot.zoneIds = {first};
        slot.zonesByDesktop = {{1, {first}}, {2, {second}}};
        slot.placeByContext = {{{1, QString()}, {false, {first}}}};
        world.tracker()->service()->placementStore().record(record);
        world.showDesktop(desktop);
        settle();
        const bool isMovedAtOnce = world.tracker()->service()->pendingRestoreGeometries().contains(kAppId);

        const QString next = kAppId + QStringLiteral("|next");
        world.tracker()->setWindowMetadata(
            QStringLiteral("next"), kAppId, kAppId, QStringLiteral("Mover"), QString(), 100, desktop, QString(),
            static_cast<int>(PhosphorProtocol::WindowType::Normal), {{QStringLiteral("isMinimized"), false}});
        world.tracker()->setFrameGeometry(next, 100, 100, 800, 600);
        int x = 0;
        int y = 0;
        int width = 0;
        int height = 0;
        bool isSnapped = false;
        world.runtime->snapService()->resolveWindowRestore(next, kScreen, false, 0, x, y, width, height, isSnapped);
        settle();
        QCOMPARE(isSnapped, desktop == 1);
        QCOMPARE(isMovedAtOnce, isSnapped);
    }

    // The user floats a window in snapping before the activity is known. The desktop tiles later, out of view.
    void floatOfSnappingBeforeTheActivity_startsAsAFloat_data()
    {
        floatBeforeTheActivity_stays_data();
    }
    void floatOfSnappingBeforeTheActivity_startsAsAFloat()
    {
        QFETCH(QString, mode);
        World world;
        QVERIFY(world.start());
        const PhosphorZones::Layout* const columns = world.addColumns(2);
        world.useAllModes(columns);
        world.assignModes(columns->id().toString());
        world.pushWindow(1, false, {1, 2});
        world.showDesktop(2);
        world.runtime->snapService()->windowSnapped(kWindowId, columns->zones().constFirst()->id().toString(), kScreen);
        settle();
        world.tracker()->setWindowFloating(kWindowId, true);
        settle();
        world.showDesktop(1);
        world.enterActivity(QStringLiteral("home"));
        world.runtime->layoutManager()->assignLayoutById(kScreen, 2, QString(), mode);
        settle();
        world.showDesktop(2);
        world.openWindow();
        QVERIFY(world.tracker()->isWindowFloating(kWindowId));
    }

    // The user floats a window in snapping while the activity is known. No activity is known after a restart, and the
    // window still starts in a tiling mode as a float.
    void floatOfSnappingWithoutTheActivity_startsAsAFloat_data()
    {
        floatBeforeTheActivity_stays_data();
    }
    void floatOfSnappingWithoutTheActivity_startsAsAFloat()
    {
        QFETCH(QString, mode);
        auto world = std::make_unique<World>();
        QVERIFY(world->start());
        world->enterActivity(QStringLiteral("home"));
        const PhosphorZones::Layout* const layout = world->addColumns(2);
        const QString snapping = layout->id().toString();
        world->useAllModes(layout);
        world->assignModes(snapping);
        world->pushWindow();
        world->runtime->snapService()->windowSnapped(kWindowId, layout->zones().constFirst()->id().toString(), kScreen);
        settle();
        world->tracker()->setWindowFloating(kWindowId, true);
        settle();
        world.reset();
        world = std::make_unique<World>();
        QVERIFY(world->start());
        world->useAllModes(world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping)));
        world->assignModes(snapping);
        world->pushWindow();
        world->restoreWindow();
        QVERIFY(world->tracker()->isWindowFloating(kWindowId));
        QVERIFY(world->tracker()->snapEngine()->isUserFloat(kWindowId));
        world->assignFirst(mode);
        world->openWindow();
        QVERIFY(world->tracker()->isWindowFloating(kWindowId));
    }

    // The user floats a window on a screen that tiles, and minimizes it. It goes to a screen that snaps, and the float
    // is still one of the user.
    void minimizedFloatOfTiling_onAScreenThatSnaps_data()
    {
        floatBeforeTheActivity_stays_data();
    }
    void minimizedFloatOfTiling_onAScreenThatSnaps()
    {
        QFETCH(QString, mode);
        World world;
        QVERIFY(world.start());
        world.useAllModes(world.addColumns(2));
        settle();
        const QString first = world.screens->connectSameModel();
        const QString second = kScreen + QStringLiteral("/DP-2");
        settle();
        world.tracker()->seedScreenDesktop(first, 1);
        world.tracker()->seedScreenDesktop(second, 1);
        world.runtime->layoutManager()->assignLayoutById(first, 1, QString(), mode);
        settle();
        world.pushWindow();
        world.runtime->tilingService()->windowOpened(kWindowId, first, 0, 0);
        settle();
        world.tracker()->setWindowFloating(kWindowId, true);
        settle();
        world.pushWindow(1, /*minimized=*/true);
        world.tracker()->setFrameGeometry(kWindowId, 2660, 100, 800, 600);
        world.tracker()->setWindowFloatingForScreen(kWindowId, second, true);
        settle();
        QVERIFY(world.tracker()->isWindowFloating(kWindowId));
        QVERIFY(world.tracker()->snapEngine()->isUserFloat(kWindowId));
    }

    // A new window that floats on one desktop before the activity is known.
    void floatBeforeTheActivity_stays_data()
    {
        QTest::addColumn<QString>("mode");
        QTest::newRow("tiling") << QStringLiteral("autotile:bsp");
    }

    void floatBeforeTheActivity_stays()
    {
        QFETCH(QString, mode);
        const auto world = std::make_unique<World>();
        QVERIFY(world->start());
        world->useAllModes(world->addColumns(2));
        world->assignModes(mode);
        world->pushWindow(1, false, {1, 2});
        world->openWindow();
        world->showDesktop(2);
        world->tracker()->setWindowFloating(kWindowId, true);
        settle();
        world->enterActivity(QStringLiteral("home"));
        settle();
        QVERIFY(world->tracker()->isWindowFloating(kWindowId));
        world->showDesktop(1);
        settle();
        QVERIFY(!world->tracker()->isWindowFloating(kWindowId));
    }

    // One of the two sessions knows no activity.
    void placeWithoutAnActivity_comesBack_data()
    {
        QTest::addColumn<QString>("before");
        QTest::addColumn<QString>("after");
        QTest::addColumn<int>("shown");
        QTest::addColumn<bool>("isTiling");
        for (const bool saved : {true, false}) {
            const QString before = saved ? QStringLiteral("home") : QString();
            const QString after = saved ? QString() : QStringLiteral("home");
            const char* const name = saved ? "saved with one" : "saved without one";
            QTest::addRow("%s, in view", name) << before << after << 2 << false;
            QTest::addRow("%s, out of view", name) << before << after << 1 << false;
            QTest::addRow("%s, starts on a desktop that tiles", name) << before << after << 1 << true;
        }
    }

    void placeWithoutAnActivity_comesBack()
    {
        QFETCH(QString, before);
        QFETCH(QString, after);
        QFETCH(int, shown);
        QFETCH(bool, isTiling);
        const QList<int> desktops = isTiling ? QList{1, 2} : QList{2};
        auto world = std::make_unique<World>();
        QVERIFY(world->start());
        world->enterActivity(before);
        const PhosphorZones::Layout* const layout = world->addColumns(2);
        const QString snapping = layout->id().toString();
        const QString zone = layout->zones().at(1)->id().toString();
        world->useAllModes(layout);
        world->assignModes(snapping);
        world->pushWindow(desktops.first(), false, desktops);
        world->showDesktop(2);
        world->runtime->snapService()->windowSnapped(kWindowId, zone, kScreen);
        settle();
        world.reset();
        world = std::make_unique<World>();
        QVERIFY(world->start());
        world->enterActivity(after);
        world->useAllModes(world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping)));
        world->assignModes(snapping);
        if (isTiling) {
            world->assignFirst(QStringLiteral("autotile:bsp"));
        }
        world->showDesktop(shown);
        world->pushWindow(desktops.first(), false, desktops);
        world->restoreWindow();
        world->showDesktop(2);
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), QStringList{zone});
        // The user takes it out of its zone, and nothing gives it back.
        world->runtime->snapService()->windowUnsnapped(kWindowId);
        settle();
        world->showDesktop(1);
        world->showDesktop(2);
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), QStringList{});
    }

    // Random steps of a user. The seeds run in four functions, so that they can go to different parts of the program.
    void randomSteps_keepTheChoicesOfTheUser_firstQuarter()
    {
        runRandomSteps(0);
    }
    void randomSteps_keepTheChoicesOfTheUser_secondQuarter()
    {
        runRandomSteps(1);
    }
    void randomSteps_keepTheChoicesOfTheUser_thirdQuarter()
    {
        runRandomSteps(2);
    }
    void randomSteps_keepTheChoicesOfTheUser_lastQuarter()
    {
        runRandomSteps(3);
    }

private:
    // The environment variable PHOSPHOR_PLACEMENT_SEEDS="first:last" gives other seeds.
    static void runRandomSteps(quint32 quarter)
    {
        QStringList range =
            qEnvironmentVariable("PHOSPHOR_PLACEMENT_SEEDS", QStringLiteral("1:100")).split(QLatin1Char(':'));
        const quint32 first = range.first().toUInt();
        const quint32 count = range.last().toUInt() + 1 - first;
        const quint32 end = first + count * (quarter + 1) / 4;
        QLoggingCategory::setFilterRules(QStringLiteral("*=false"));
        const auto logAgain = qScopeGuard([] {
            QLoggingCategory::setFilterRules(QString());
        });
        const int most = qEnvironmentVariableIntValue("PHOSPHOR_PLACEMENT_FAILURES");
        QStringList failures;
        for (quint32 seed = first + count * quarter / 4; seed < end && failures.size() < std::max(1, most); ++seed) {
            const QList<PlacementModel::Step> steps = PlacementModel::stepsFor(seed);
            if (PlacementModel::run(steps).isEmpty()) {
                continue;
            }
            const QList<PlacementModel::Step> fewer = PlacementModel::shortest(steps);
            failures.append(QStringLiteral("seed %1: %2\n    steps: %3")
                                .arg(seed)
                                .arg(PlacementModel::run(fewer), PlacementModel::text(fewer)));
            // QtTest shortens a long message.
            std::fprintf(stderr, "%s\n", qPrintable(failures.last()));
        }
        QVERIFY2(failures.isEmpty(), qPrintable(QLatin1Char('\n') + failures.join(QLatin1Char('\n'))));
    }

private Q_SLOTS:
    // The shortest sequences for faults that the random steps found.
    void chosenSteps_keepTheChoicesOfTheUser_data()
    {
        using Model = PlacementModel;
        QTest::addColumn<QList<Model::Step>>("steps");
        QTest::newRow("a float goes to an activity out of view")
            << QList<Model::Step>{{Model::Snap, 0, 0}, {Model::Float, 0, 0}, {Model::MoveActivity, 0, 2}};
        QTest::newRow("a zone goes to an activity out of view") << QList<Model::Step>{{Model::Snap, 0, 0},
                                                                                      {Model::MoveActivity, 0, 2},
                                                                                      {Model::Restart},
                                                                                      {Model::Enter, 0, 1}};
        QTest::newRow("a zone goes to another desktop in an activity out of view")
            << QList<Model::Step>{{Model::Snap, 0, 0}, {Model::Enter, 0, 1}, {Model::Move, 0, 1}, {Model::Show, 0, 1}};
        QTest::newRow("after a restart, a window keeps the place that it has in the activity where it goes")
            << QList<Model::Step>{{Model::Snap, 0, 0},  {Model::Enter, 0, 1},   {Model::Snap, 0, 1},
                                  {Model::Enter, 0, 0}, {Model::Restart, 0, 0}, {Model::MoveActivity, 0, 2},
                                  {Model::Enter, 0, 1}};
        QTest::newRow("after a restart, a zone of an activity out of view goes to another desktop")
            << QList<Model::Step>{{Model::Snap, 0, 0},  {Model::Enter, 0, 1},   {Model::Snap, 0, 1},
                                  {Model::Enter, 0, 0}, {Model::Restart, 0, 0}, {Model::Move, 0, 1},
                                  {Model::Enter, 0, 1}, {Model::Show, 0, 1}};
        QTest::newRow("a float of an activity out of view goes to another desktop") << QList<Model::Step>{
            {Model::Snap, 0, 0},  {Model::Enter, 0, 1}, {Model::Snap, 0, 1},  {Model::Float, 0, 0},
            {Model::Enter, 0, 0}, {Model::Move, 0, 1},  {Model::Enter, 0, 1}, {Model::Show, 0, 1}};
        QTest::newRow("after a restart, a float of an activity out of view goes to another desktop")
            << QList<Model::Step>{{Model::Snap, 0, 0},  {Model::Enter, 0, 1}, {Model::Snap, 0, 1},
                                  {Model::Float, 0, 0}, {Model::Enter, 0, 0}, {Model::Restart, 0, 0},
                                  {Model::Move, 0, 1},  {Model::Enter, 0, 1}, {Model::Show, 0, 1}};
        QTest::newRow("the activity in view gives its zone to the new activity")
            << QList<Model::Step>{{Model::Enter, 0, 1},
                                  {Model::Snap, 0, 1},
                                  {Model::AddActivity, 0, 0},
                                  {Model::MoveActivity, 0, 3}};
        QTest::newRow("after a restart, the activity out of view gives its zone to the new activity")
            << QList<Model::Step>{{Model::Snap, 0, 0},
                                  {Model::Enter, 0, 1},
                                  {Model::AddActivity, 0, 0},
                                  {Model::Restart, 0, 0},
                                  {Model::MoveActivity, 0, 3}};
        QTest::newRow("only the desktop with a zone gives it to the other activity")
            << QList<Model::Step>{{Model::Span, 0, 1},
                                  {Model::Snap, 0, 0},
                                  {Model::MoveActivity, 0, 2},
                                  {Model::Enter, 0, 1},
                                  {Model::Show, 0, 1}};
        QTest::newRow("after a restart, a window that goes from all activities to one keeps its zone")
            << QList<Model::Step>{{Model::Snap, 0, 44},
                                  {Model::Enter, 1, 55},
                                  {Model::Restart, 1, 2},
                                  {Model::MoveActivity, 0, 13}};
        QTest::newRow("a zone does not outlive its activity")
            << QList<Model::Step>{{Model::Reopen, 0, 33}, {Model::Enter, 1, 7}, {Model::RemoveActivity, 1, 52}};
        QTest::newRow("a float does not outlive its activity") << QList<Model::Step>{{Model::Reopen, 0, 33},
                                                                                     {Model::Float, 0, 48},
                                                                                     {Model::Enter, 1, 7},
                                                                                     {Model::RemoveActivity, 1, 52}};
        QTest::newRow("after a restart, the only zone goes along when the window leaves its desktop")
            << QList<Model::Step>{{Model::Span, 0, 1},    {Model::Show, 0, 1}, {Model::Enter, 0, 1},
                                  {Model::Snap, 0, 0},    {Model::Show, 0, 0}, {Model::Enter, 0, 0},
                                  {Model::Restart, 0, 0}, {Model::Span, 0, 1}, {Model::Enter, 0, 1}};
    }
    void chosenSteps_keepTheChoicesOfTheUser()
    {
        QFETCH(QList<PlacementModel::Step>, steps);
        const QString problem = PlacementModel::run(steps);
        QVERIFY2(problem.isEmpty(), qPrintable(problem));
    }

    // Without the restore to zones, a window that opens out of view gets no zone later.
    void windowOutOfView_getsNoZoneWithoutTheSetting()
    {
        auto world = std::make_unique<World>();
        QVERIFY(world->start());
        const PhosphorZones::Layout* const layout = world->addColumns(2);
        const QString snapping = layout->id().toString();
        world->useAllModes(layout);
        world->assignModes(snapping);
        world->pushWindow(2, false, {2, 3});
        world->showDesktop(3);
        world->runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(1)->id().toString(), kScreen);
        settle();
        world.reset();
        world = std::make_unique<World>();
        QVERIFY(world->start());
        world->useAllModes(world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping)))
            ->setRestoreWindowsToZonesOnLogin(false);
        world->assignModes(snapping);
        world->pushWindow(2, false, {2, 3});
        QVERIFY(!world->restoreWindow());
        world->showDesktop(3);
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), QStringList{});
    }

    // The map without activities follows a new zone, also when the window is on one desktop only by then.
    void zoneOfTheLastDesktop_isNewInTheOldMap()
    {
        World world;
        const QString snapping = world.startWithTwoPlaces(false, false);
        const PhosphorZones::Layout* const layout =
            world.runtime->layoutManager()->layoutById(QUuid::fromString(snapping));
        const auto byDesktop = [&world] {
            const auto record = world.tracker()->service()->placementStore().peekExact(kWindowId);
            return record->slotFor(PhosphorEngine::WindowPlacement::snapEngineId()).zonesByDesktop;
        };
        world.pushWindow(2, false, {2});
        world.showDesktop(1);
        world.showDesktop(2);
        QCOMPARE(byDesktop().keys(), QList{2});
        const QString other = layout->zones().at(0)->id().toString();
        world.runtime->snapService()->windowSnapped(kWindowId, other, kScreen);
        settle();
        QCOMPARE(byDesktop(), (QHash<int, QStringList>{{2, {other}}}));
    }

    // The host restarts before the activity is known. The window gets its place in the activity of the last save, and
    // not that of another one.
    void restartWithoutAnActivity_givesThePlaceOfTheLastOne_data()
    {
        QTest::addColumn<bool>("isFloat");
        QTest::newRow("zone") << false;
        QTest::newRow("float") << true;
    }

    void restartWithoutAnActivity_givesThePlaceOfTheLastOne()
    {
        QFETCH(bool, isFloat);
        auto world = std::make_unique<World>();
        QVERIFY(world->start());
        const PhosphorZones::Layout* const layout = world->addColumns(2);
        const QString snapping = layout->id().toString();
        world->useAllModes(layout);
        world->assignModes(snapping);
        world->pushWindow();
        for (const int number : {1, 0}) {
            world->enterActivity(number == 1 ? QStringLiteral("work") : QStringLiteral("home"));
            settle();
            world->runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(number)->id().toString(),
                                                         kScreen);
            settle();
        }
        const QString last = layout->zones().at(0)->id().toString();
        if (isFloat) {
            world->tracker()->setWindowFloating(kWindowId, true);
        }
        settle();
        world.reset();
        world = std::make_unique<World>();
        QVERIFY(world->start());
        world->useAllModes(world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping)));
        world->assignModes(snapping);
        world->pushWindow();
        QCOMPARE(world->restoreWindow(), !isFloat);
        QCOMPARE(world->tracker()->service()->isWindowFloating(kWindowId), isFloat);
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), isFloat ? QStringList{} : QStringList{last});
    }

    // The window goes to another desktop or activity while the host does not run, and takes its zone along. On a
    // desktop that tiles, it gets no zone.
    void windowThatMovedWithoutTheHost_takesItsZoneAlong_data()
    {
        QTest::addColumn<int>("desktop");
        QTest::addColumn<QString>("activity");
        QTest::addColumn<int>("tilingDesktop");
        QTest::newRow("another desktop") << 2 << QStringLiteral("home") << 0;
        QTest::newRow("another activity") << 1 << QStringLiteral("work") << 0;
    }

    void windowThatMovedWithoutTheHost_takesItsZoneAlong()
    {
        QFETCH(int, desktop);
        QFETCH(QString, activity);
        QFETCH(int, tilingDesktop);
        const bool isTiling = tilingDesktop > 0;
        QString snapping;
        auto world = std::make_unique<World>();
        QVERIFY(world->start());
        world->enterActivity(QStringLiteral("home"));
        const PhosphorZones::Layout* const layout = world->addColumns(2);
        snapping = layout->id().toString();
        const QString zone = layout->zones().at(1)->id().toString();
        world->useAllModes(layout);
        world->assignModes(snapping);
        world->pushWindow(1, false, {}, false, false, QStringLiteral("home"));
        world->runtime->snapService()->windowSnapped(kWindowId, zone, kScreen);
        settle();
        world.reset();
        world = std::make_unique<World>();
        QVERIFY(world->start());
        world->enterActivity(activity);
        world->useAllModes(world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping)));
        world->assignModes(snapping);
        if (isTiling) {
            world->runtime->layoutManager()->assignLayoutById(kScreen, tilingDesktop, QString(),
                                                              QStringLiteral("autotile:bsp"));
            settle();
        }
        world->pushWindow(desktop, false, {}, false, false, activity);
        QCOMPARE(world->restoreWindow(), !isTiling);
        const auto* const state = static_cast<const PhosphorSnapEngine::SnapState*>(
            std::as_const(*world->tracker()->snapEngine()).stateForContext(kScreen, desktop, activity));
        QCOMPARE(state ? state->zonesForWindow(kWindowId) : QStringList{},
                 isTiling ? QStringList{} : QStringList{zone});
    }

    // The window is in an activity that does not show at the start, and the record names no activity for its zone. The
    // zone waits there, also when the window goes to another desktop while the host does not run.
    void zoneInAHiddenActivity_waitsForAWindowThatMovedWithoutTheHost_data()
    {
        QTest::addColumn<int>("desktop");
        QTest::addColumn<QString>("modeOfOther");
        QTest::newRow("another desktop") << 2 << QString();
        QTest::newRow("the desktop tiles in the other activity") << 1 << QStringLiteral("autotile:bsp");
        QTest::newRow("the desktop has another layout in the other activity") << 1 << QStringLiteral("columns");
    }
    void zoneInAHiddenActivity_waitsForAWindowThatMovedWithoutTheHost()
    {
        QFETCH(int, desktop);
        QFETCH(QString, modeOfOther);
        const QString home = QStringLiteral("home");
        const QString work = QStringLiteral("work");
        auto world = std::make_unique<World>();
        QVERIFY(world->start());
        const PhosphorZones::Layout* const layout = world->addColumns(2);
        const QString snapping = layout->id().toString();
        const QString zone = layout->zones().at(1)->id().toString();
        world->useAllModes(layout);
        world->assignModes(snapping);
        world->pushWindow();
        world->runtime->snapService()->windowSnapped(kWindowId, zone, kScreen);
        settle();
        world.reset();
        world = std::make_unique<World>();
        world->activities->setActivities({home, work});
        world->activities->enter(work);
        QVERIFY(world->start());
        world->useAllModes(world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping)));
        world->assignModes(snapping);
        if (!modeOfOther.isEmpty()) {
            const QString other =
                modeOfOther == QLatin1String("columns") ? world->addColumns(3)->id().toString() : modeOfOther;
            world->runtime->layoutManager()->assignLayoutById(kScreen, 1, work, other);
            settle();
        }
        world->pushWindow(desktop, false, {}, false, false, home);
        QVERIFY(!world->restoreWindow());
        world->enterActivity(home);
        world->showDesktop(desktop);
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), QStringList{zone});
    }

    // Without the restore to zones, a window that moved opens as one that did not move: it gets the first empty zone.
    void windowThatMovedWithoutTheHost_getsAnEmptyZoneWithoutTheSetting_data()
    {
        QTest::addColumn<int>("desktop");
        QTest::addColumn<bool>("hasFloatBeside");
        QTest::newRow("on the same desktop") << 1 << false;
        QTest::newRow("on another desktop") << 2 << false;
        QTest::newRow("on another desktop, with a float on the one that it keeps") << 3 << true;
    }
    void windowThatMovedWithoutTheHost_getsAnEmptyZoneWithoutTheSetting()
    {
        QFETCH(int, desktop);
        QFETCH(bool, hasFloatBeside);
        auto world = std::make_unique<World>();
        QVERIFY(world->start());
        const PhosphorZones::Layout* const layout = world->addColumns(2);
        const QString snapping = layout->id().toString();
        const QString first = layout->zones().at(0)->id().toString();
        world->useAllModes(layout);
        world->assignModes(snapping);
        world->pushWindow(1, false, hasFloatBeside ? QList{1, 2} : QList<int>{});
        if (hasFloatBeside) {
            world->showDesktop(2);
            world->runtime->snapService()->windowSnapped(kWindowId, first, kScreen);
            settle();
            world->tracker()->setWindowFloating(kWindowId, true);
            settle();
            world->showDesktop(1);
        }
        world->tracker()->service()->recordFreeGeometry(kWindowId, kScreen, QRect(300, 200, 640, 480), true);
        world->runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(1)->id().toString(), kScreen);
        settle();
        world.reset();
        world = std::make_unique<World>();
        QVERIFY(world->start());
        auto* const settings =
            world->useAllModes(world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping)));
        settings->setRestoreWindowsToZonesOnLogin(false);
        settings->setAutoAssignAllLayouts(true);
        world->assignModes(snapping);
        world->showDesktop(desktop);
        world->pushWindow(desktop, false, hasFloatBeside ? QList{3, 2} : QList<int>{});
        QVERIFY(world->restoreWindow());
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), QStringList{first});
    }

    // A minimized window goes to another screen and desktop while the host does not run. Its zone does not pull it back
    // when it shows.
    void minimizedWindowThatWentToAnotherScreen_leavesItsZone()
    {
        const QString second = kScreen + QStringLiteral("/DP-2");
        QString snapping;
        for (const bool isFirst : {true, false}) {
            World world;
            QVERIFY(world.start());
            const QString first = world.screens->connectSameModel();
            settle();
            if (isFirst) {
                snapping = world.addColumns(2)->id().toString();
            }
            const PhosphorZones::Layout* const layout =
                world.runtime->layoutManager()->layoutById(QUuid::fromString(snapping));
            world.useAllModes(layout);
            for (const QString& screen : {first, second}) {
                world.tracker()->seedScreenDesktop(screen, isFirst ? 1 : 2);
                for (const int desktop : {1, 2}) {
                    world.runtime->layoutManager()->assignLayoutById(screen, desktop, QString(), snapping);
                }
            }
            settle();
            if (isFirst) {
                world.pushWindow();
                world.runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(1)->id().toString(), first);
                settle();
                QCOMPARE(world.tracker()->service()->zonesForWindow(kWindowId).size(), 1);
                continue;
            }
            world.pushWindow(2, true);
            world.tracker()->setFrameGeometry(kWindowId, 2660, 100, 800, 600);
            settle();
            world.pushWindow(2, false);
            settle();
            QCOMPARE(world.tracker()->service()->zonesForWindow(kWindowId), QStringList{});
        }
    }

    // A minimized window leaves one of its two desktops for a third one while the host does not run. The desktop that
    // it keeps shows before the window does.
    void minimizedWindowThatMovedWithoutTheHost_hasEachZone()
    {
        auto world = std::make_unique<World>();
        const QString snapping = world->startWithTwoPlaces(false, false);
        QVERIFY(!snapping.isEmpty());
        world.reset();
        world = std::make_unique<World>();
        QVERIFY(world->start());
        const PhosphorZones::Layout* const layout =
            world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping));
        world->useAllModes(layout);
        world->assignModes(snapping);
        world->pushWindow(2, true, {2, 3});
        world->showDesktop(2);
        world->pushWindow(2, false, {2, 3});
        world->restoreWindow();
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId),
                 QStringList{layout->zones().at(1)->id().toString()});
        world->showDesktop(3);
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId),
                 QStringList{layout->zones().at(0)->id().toString()});
    }

    // The desktop report comes before the restore, as in a compositor that outlives its host. The window can have moved
    // to another desktop. It gets its place in both cases, and a restart moves no focus.
    void windowAfterARestart_hasItsPlaceWithoutTheFocus_data()
    {
        QTest::addColumn<PhosphorEngine::RestoreReason>("reason");
        QTest::addColumn<int>("desktop");
        QTest::addColumn<bool>("isSettingOn");
        using PhosphorEngine::RestoreReason;
        for (const int desktop : {1, 2}) {
            for (const bool isSettingOn : {true, false}) {
                for (const auto& [name, reason] : {std::pair{"restart sweep", RestoreReason::DaemonRestartSweep},
                                                   std::pair{"pending sweep", RestoreReason::PendingSweep}}) {
                    QTest::addRow("%s, desktop %d, restore to zones %s", name, desktop, isSettingOn ? "on" : "off")
                        << reason << desktop << isSettingOn;
                }
            }
        }
    }
    void windowAfterARestart_hasItsPlaceWithoutTheFocus()
    {
        QFETCH(PhosphorEngine::RestoreReason, reason);
        QFETCH(int, desktop);
        QFETCH(bool, isSettingOn);
        auto world = std::make_unique<World>();
        QVERIFY(world->start());
        const PhosphorZones::Layout* const layout = world->addColumns(2);
        const QString snapping = layout->id().toString();
        const QString zone = layout->zones().at(1)->id().toString();
        world->useAllModes(layout);
        world->assignModes(snapping);
        world->pushWindow();
        world->runtime->snapService()->windowSnapped(kWindowId, zone, kScreen);
        settle();
        world.reset();
        world = std::make_unique<World>();
        QVERIFY(world->start());
        auto* const settings =
            world->useAllModes(world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping)));
        settings->setSnappingFocusNewWindows(true);
        settings->setRestoreWindowsToZonesOnLogin(isSettingOn);
        world->assignModes(snapping);
        world->pushWindow(desktop);
        QSignalSpy focused(world->tracker(), &WindowTracker::activateWindowRequested);
        world->showDesktop(3);
        world->showDesktop(desktop);
        world->tracker()->pruneStaleWindows({kWindowId});
        world->restoreWindow(reason);
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), QStringList{zone});
        QCOMPARE(focused.count(), 0);
    }

    // A minimized window of all activities goes to another desktop while the host does not run. It shows again before
    // its restore, and has its place in each activity there.
    void minimizedWindowOfAllActivitiesThatMovedWithoutTheHost_hasEachPlace_data()
    {
        QTest::addColumn<bool>("isSettingOn");
        QTest::addColumn<bool>("isFloat");
        for (const bool isSettingOn : {true, false}) {
            for (const bool isFloat : {false, true}) {
                QTest::addRow("%s in view, restore to zones %s", isFloat ? "a float" : "a zone",
                              isSettingOn ? "on" : "off")
                    << isSettingOn << isFloat;
            }
        }
    }
    void minimizedWindowOfAllActivitiesThatMovedWithoutTheHost_hasEachPlace()
    {
        QFETCH(bool, isSettingOn);
        QFETCH(bool, isFloat);
        const QString home = QStringLiteral("home");
        const QString work = QStringLiteral("work");
        auto world = std::make_unique<World>();
        QVERIFY(world->start());
        world->enterActivity(work);
        const PhosphorZones::Layout* const layout = world->addColumns(2);
        const QString snapping = layout->id().toString();
        const QStringList zones{layout->zones().at(0)->id().toString(), layout->zones().at(1)->id().toString()};
        world->useAllModes(layout);
        world->assignModes(snapping);
        world->pushWindow();
        world->runtime->snapService()->windowSnapped(kWindowId, zones.at(1), kScreen);
        settle();
        world->enterActivity(home);
        world->runtime->snapService()->windowSnapped(kWindowId, zones.at(0), kScreen);
        settle();
        if (isFloat) {
            world->tracker()->setWindowFloating(kWindowId, true);
            settle();
        }
        world.reset();
        world = std::make_unique<World>();
        world->activities->enter(home);
        QVERIFY(world->start());
        world->useAllModes(world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping)))
            ->setRestoreWindowsToZonesOnLogin(isSettingOn);
        world->assignModes(snapping);
        world->pushWindow(2, true);
        world->showDesktop(2);
        world->tracker()->pruneStaleWindows({kWindowId});
        world->pushWindow(2, false);
        settle();
        world->restoreWindow(PhosphorEngine::RestoreReason::Unminimize);
        QCOMPARE(world->tracker()->isWindowFloating(kWindowId), isFloat);
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId),
                 isFloat ? QStringList{} : QStringList{zones.at(0)});
        world->enterActivity(work);
        QVERIFY(!world->tracker()->isWindowFloating(kWindowId));
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), QStringList{zones.at(1)});
    }

    // The layout of the desktop that the window leaves changes while the host does not run. As in a move that the host
    // sees, the window keeps its zone where the new desktop has it, else it gets the zone at the same position. No
    // window gets a zone that its desktop does not have.
    void windowThatLeavesAChangedLayout_getsAZoneOfItsDesktop_data()
    {
        QTest::addColumn<bool>("isOldOnTheNewDesktop");
        QTest::addColumn<bool>("isOldRemoved");
        QTest::newRow("both desktops changed") << false << false;
        QTest::newRow("only the desktop that it left changed") << true << false;
        QTest::newRow("the layout is gone") << false << true;
    }
    void windowThatLeavesAChangedLayout_getsAZoneOfItsDesktop()
    {
        QFETCH(bool, isOldOnTheNewDesktop);
        QFETCH(bool, isOldRemoved);
        auto world = std::make_unique<World>();
        QVERIFY(world->start());
        const PhosphorZones::Layout* const before = world->addColumns(2);
        const QString snapping = before->id().toString();
        const QString oldZone = before->zones().at(1)->id().toString();
        world->useAllModes(before);
        world->assignModes(snapping);
        world->pushWindow();
        world->runtime->snapService()->windowSnapped(kWindowId, oldZone, kScreen);
        settle();
        world.reset();
        world = std::make_unique<World>();
        QVERIFY(world->start());
        const PhosphorZones::Layout* const after = world->addColumns(3);
        world->useAllModes(after);
        world->assignModes(after->id().toString());
        if (isOldOnTheNewDesktop) {
            world->runtime->layoutManager()->assignLayoutById(kScreen, 2, QString(), snapping);
        }
        if (isOldRemoved) {
            QVERIFY(world->runtime->layoutManager()->removeLayoutById(QUuid::fromString(snapping)));
        }
        settle();
        world->showDesktop(2);
        world->pushWindow(2);
        settle();
        world->restoreWindow(PhosphorEngine::RestoreReason::DaemonRestartSweep);
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId),
                 isOldRemoved ? QStringList{}
                              : QStringList{isOldOnTheNewDesktop ? oldZone : after->zones().at(1)->id().toString()});
    }

    // The window is on desktops 1 and 2, and the layout of desktops 1 and 3 changes while the host does not run. The
    // zone of desktop 1 waits. When the window leaves desktop 1 for 3, it gets the zone at the same position there.
    void waitingZone_goesAlongToTheSamePosition()
    {
        auto world = std::make_unique<World>();
        const QString snapping = world->startWithTwoPlaces(false, false);
        QVERIFY(!snapping.isEmpty());
        world.reset();
        world = std::make_unique<World>();
        QVERIFY(world->start());
        const PhosphorZones::Layout* const before =
            world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping));
        const QString second = before->zones().at(1)->id().toString();
        world->useAllModes(before);
        const PhosphorZones::Layout* const after = world->addColumns(3);
        world->assignModes(after->id().toString());
        world->runtime->layoutManager()->assignLayoutById(kScreen, 2, QString(), snapping);
        settle();
        world->showDesktop(2);
        world->pushWindow(2, false, {2, 1});
        world->restoreWindow(PhosphorEngine::RestoreReason::DaemonRestartSweep);
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), QStringList{second});
        world->pushWindow(2, false, {2, 3});
        settle();
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), QStringList{second});
        world->showDesktop(3);
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId),
                 QStringList{after->zones().at(0)->id().toString()});
    }

    // A rule places the window after it went to desktop 2 while the host did not run. The zone that it left on desktop
    // 1 ends there, and does not come to a desktop where the window goes later.
    void zoneThatTheWindowLeft_endsWhenARulePlacesIt()
    {
        auto world = std::make_unique<World>();
        QVERIFY(world->start());
        const PhosphorZones::Layout* layout = world->addColumns(3);
        const QString snapping = layout->id().toString();
        const QStringList zones{layout->zones().at(0)->id().toString(), layout->zones().at(1)->id().toString()};
        world->useAllModes(layout);
        world->assignModes(snapping);
        world->pushWindow();
        world->runtime->snapService()->windowSnapped(kWindowId, zones.at(0), kScreen);
        settle();
        world.reset();
        world = std::make_unique<World>();
        QVERIFY(world->start());
        world->useAllModes(world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping)));
        world->assignModes(snapping);
        QVERIFY(world->addRule(PhosphorEngineRules::ActionType::SnapToZone,
                               {{QString(PhosphorEngineRules::ActionParam::Zones), QJsonArray{2}}}));
        world->showDesktop(2);
        world->pushWindow(2);
        QVERIFY(world->restoreWindow(PhosphorEngine::RestoreReason::DaemonRestartSweep));
        world->runtime->snapService()->windowSnapped(kWindowId, zones.at(1), kScreen);
        settle();
        world->pushWindow(2, false, {2, 3});
        settle();
        world->showDesktop(3);
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), QStringList{});
        world->showDesktop(2);
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), QStringList{zones.at(1)});
    }

    // The window opens on a desktop without snapping, and takes the record of a closed window of its app. The zone in
    // that record is no place that this window left.
    void zoneOfAnotherWindow_doesNotGoAlong()
    {
        World world;
        QVERIFY(world.start());
        const PhosphorZones::Layout* const layout = world.addColumns(2);
        PhosphorEngineRuntime::Settings* const settings = world.useAllModes(layout);
        world.assignModes(layout->id().toString());
        const QString closed = QStringLiteral("mover-2");
        const QString closedId = kAppId + QLatin1Char('|') + closed;
        world.tracker()->setWindowMetadata(closed, kAppId, kAppId, QStringLiteral("Mover"), QString(), 101, 1,
                                           QString(), static_cast<int>(PhosphorProtocol::WindowType::Normal), {});
        world.tracker()->setFrameGeometry(closedId, 100, 100, 800, 600);
        world.runtime->snapService()->windowSnapped(closedId, layout->zones().at(1)->id().toString(), kScreen);
        settle();
        QCOMPARE(world.tracker()->service()->zonesForWindow(closedId).size(), 1);
        world.tracker()->windowClosed(closedId, kScreen);
        settle();
        QVERIFY(settings->setDisabledDesktops(PhosphorZones::AssignmentEntry::Mode::Snapping,
                                              {kScreen + QStringLiteral("/2")}));
        settle();
        world.showDesktop(2);
        world.pushWindow(2);
        QVERIFY(!world.restoreWindow());
        // The window took the record.
        QVERIFY(world.tracker()->service()->placementStore().peekExact(kWindowId));
        world.showDesktop(3);
        world.pushWindow(3);
        settle();
        QCOMPARE(world.tracker()->service()->zonesForWindow(kWindowId), QStringList{});
    }

    // After a restart, the frame of the window is past the edge of all screens. That tells of no other screen, so the
    // places go along when the window goes to another desktop before its restore.
    void windowPastTheEdge_takesItsPlacesAlong()
    {
        const QString home = QStringLiteral("home");
        const QString work = QStringLiteral("work");
        auto world = std::make_unique<World>();
        QVERIFY(world->start());
        world->enterActivity(work);
        const PhosphorZones::Layout* const layout = world->addColumns(2);
        const QString snapping = layout->id().toString();
        const QStringList zones{layout->zones().at(0)->id().toString(), layout->zones().at(1)->id().toString()};
        world->useAllModes(layout);
        world->assignModes(snapping);
        world->pushWindow();
        world->runtime->snapService()->windowSnapped(kWindowId, zones.at(1), kScreen);
        settle();
        world->enterActivity(home);
        world->runtime->snapService()->windowSnapped(kWindowId, zones.at(0), kScreen);
        settle();
        world.reset();
        world = std::make_unique<World>();
        world->activities->enter(home);
        QVERIFY(world->start());
        world->useAllModes(world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping)));
        world->assignModes(snapping);
        world->showDesktop(3);
        world->pushWindow(1);
        world->tracker()->setFrameGeometry(kWindowId, -3000, 100, 800, 600);
        world->pushWindow(2);
        settle();
        world->showDesktop(2);
        world->restoreWindow(PhosphorEngine::RestoreReason::DaemonRestartSweep);
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), QStringList{zones.at(0)});
        world->enterActivity(work);
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), QStringList{zones.at(1)});
    }

    // The file is that of an older program: its state tells of the last desktop, and its map the zones of the others.
    // The window leaves desktops while the host does not run. It has a zone only where the map names one, and else it
    // floats. The state goes along to no other desktop.
    void windowOfAnOldFile_hasOnlyTheZoneOfItsDesktop_data()
    {
        QTest::addColumn<int>("last");
        QTest::addColumn<bool>("floats");
        QTest::addColumn<bool>("isInMap");
        QTest::addColumn<QList<int>>("span");
        QTest::addColumn<int>("atRestore");
        QTest::addColumn<int>("shown");
        QTest::addColumn<int>("zone"); // -1: none
        QTest::addColumn<bool>("isFloat");
        const QList<int> one{1};
        const QList<int> three{3};
        const QList<int> threeAndOne{3, 1};
        QTest::newRow("float, leaves the zone") << 1 << true << false << one << 1 << 1 << -1 << true;
        QTest::newRow("float, leaves both") << 1 << true << false << three << 3 << 3 << -1 << true;
        QTest::newRow("float on the higher desktop, leaves both")
            << 2 << true << false << three << 3 << 3 << -1 << true;
        QTest::newRow("float beside a zone, leaves both") << 1 << true << true << three << 3 << 3 << -1 << true;
        QTest::newRow("float beside a zone on the higher desktop, leaves both")
            << 2 << true << true << three << 3 << 3 << -1 << true;
        QTest::newRow("float beside a zone, is still there")
            << 1 << true << true << threeAndOne << 2 << 1 << 0 << false;
        QTest::newRow("minimized, leaves the other zone") << 1 << false << false << one << 1 << 1 << -1 << true;
        QTest::newRow("minimized, leaves both") << 1 << false << false << three << 3 << 3 << -1 << true;
        QTest::newRow("minimized, leaves the other zone for a new desktop")
            << 1 << false << false << threeAndOne << 3 << 3 << -1 << true;
        QTest::newRow("snapped on the higher desktop, leaves both")
            << 2 << false << true << three << 3 << 3 << -1 << true;
    }
    void windowOfAnOldFile_hasOnlyTheZoneOfItsDesktop()
    {
        QFETCH(int, last);
        QFETCH(bool, floats);
        QFETCH(bool, isInMap);
        QFETCH(QList<int>, span);
        QFETCH(int, atRestore);
        QFETCH(int, shown);
        QFETCH(int, zone);
        QFETCH(bool, isFloat);
        auto world = std::make_unique<World>();
        const QString snapping = world->startWithTwoPlaces(floats && last == 1, floats && last == 2);
        QVERIFY(!snapping.isEmpty());
        world->showDesktop(last);
        world.reset();
        QVERIFY(makeSessionFileOlder(isInMap ? 0 : last));
        world = std::make_unique<World>();
        QVERIFY(world->start());
        const PhosphorZones::Layout* const layout =
            world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping));
        world->useAllModes(layout);
        world->assignModes(snapping);
        const QString snap = PhosphorEngine::WindowPlacement::snapEngineId();
        PhosphorPlacement::WindowTrackingService* const service = world->tracker()->service();
        auto record = service->placementStore().peekExact(kWindowId);
        QVERIFY(record);
        if (isInMap) {
            record->engines[snap].zonesByDesktop.insert(last, {layout->zones().at(last - 1)->id().toString()});
            service->recordPlacement(*record);
        }
        record = service->placementStore().peekExact(kWindowId);
        QVERIFY(record);
        const PhosphorEngine::EngineSlot slot = record->slotFor(snap);
        QCOMPARE(record->virtualDesktop, last);
        QCOMPARE(slot.state, floats ? QStringLiteral("floating") : QStringLiteral("snapped"));
        QCOMPARE(slot.zonesByDesktop.contains(last), isInMap);
        QVERIFY(slot.zonesByDesktop.contains(3 - last));
        QVERIFY(slot.placeByContext.isEmpty());

        world->showDesktop(atRestore);
        world->pushWindow(span.first(), false, span);
        const bool isSnapped = world->restoreWindow(PhosphorEngine::RestoreReason::DaemonRestartSweep);
        if (span.size() == 1) {
            QCOMPARE(isSnapped, zone >= 0);
        }
        world->showDesktop(shown);
        QCOMPARE(world->tracker()->isWindowFloating(kWindowId), isFloat);
        QCOMPARE(service->zonesForWindow(kWindowId),
                 zone < 0 ? QStringList{} : QStringList{layout->zones().at(zone)->id().toString()});
    }

    // The file is that of an older program, with zones on desktops 1 and 2. The window leaves desktop 2 for 3 while the
    // host does not run, and none of its desktops shows at the restore. The zone of desktop 2 does not come back.
    void zoneOfAnOldFile_endsWhereTheWindowLeft()
    {
        auto world = std::make_unique<World>();
        const QString snapping = world->startWithTwoPlaces(false, false);
        QVERIFY(!snapping.isEmpty());
        world->showDesktop(1);
        world.reset();
        QVERIFY(makeSessionFileOlder());
        world = std::make_unique<World>();
        QVERIFY(world->start());
        const PhosphorZones::Layout* const layout =
            world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping));
        world->useAllModes(layout);
        world->assignModes(snapping);
        world->showDesktop(2);
        world->pushWindow(3, false, {3, 1});
        QVERIFY(!world->restoreWindow(PhosphorEngine::RestoreReason::DaemonRestartSweep));
        world->showDesktop(1);
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId),
                 QStringList{layout->zones().at(0)->id().toString()});
        world->pushWindow(3, false, {3, 1, 2});
        settle();
        world->showDesktop(2);
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), QStringList{});
    }

    // The file is that of an older program: a zone or a float on desktop 1, which was last, and a zone on desktop 2.
    // The window leaves desktop 2 for 3, which tiles at the first restart and snaps at the second. The state is still
    // that of desktop 1 only, so the window has no zone on desktop 3.
    void stateOfAnOldFile_staysThatOfItsDesktop_data()
    {
        QTest::addColumn<bool>("floats");
        QTest::newRow("the zone of a minimized window") << false;
        QTest::newRow("a float") << true;
    }
    void stateOfAnOldFile_staysThatOfItsDesktop()
    {
        QFETCH(bool, floats);
        auto world = std::make_unique<World>();
        const QString snapping = world->startWithTwoPlaces(floats, false);
        QVERIFY(!snapping.isEmpty());
        world->showDesktop(1);
        world.reset();
        QVERIFY(makeSessionFileOlder(/*minimizedOn=*/1));
        for (const bool tiles : {true, false}) {
            world = std::make_unique<World>();
            QVERIFY(world->start());
            const PhosphorZones::Layout* const layout =
                world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping));
            world->useAllModes(layout);
            world->assignModes(snapping);
            if (tiles) {
                world->runtime->layoutManager()->assignLayoutById(kScreen, 3, QString(),
                                                                  QStringLiteral("autotile:bsp"));
                settle();
            }
            world->showDesktop(3);
            world->pushWindow(3, false, {3, 1});
            QVERIFY(!world->restoreWindow(PhosphorEngine::RestoreReason::DaemonRestartSweep));
            settle();
            if (tiles) {
                world.reset();
            }
        }
        PhosphorPlacement::WindowTrackingService* const service = world->tracker()->service();
        QCOMPARE(service->zonesForWindow(kWindowId), QStringList{});
        world->showDesktop(1);
        QCOMPARE(service->zonesForWindow(kWindowId), QStringList{});
    }

    // The file is that of an older program, with zones on desktops 1 and 2. Desktop 3 tiled and showed last, so the
    // record is of that desktop, and its state is still that of desktop 1. Desktop 3 snaps after the second restart,
    // and the window has no zone there.
    void stateOfAnOldFile_isNotThatOfATilingDesktop_data()
    {
        QTest::addColumn<QList<int>>("span");
        QTest::newRow("leaves both") << QList<int>{3};
        QTest::newRow("leaves one") << QList<int>{3, 1};
    }
    void stateOfAnOldFile_isNotThatOfATilingDesktop()
    {
        QFETCH(QList<int>, span);
        auto world = std::make_unique<World>();
        const QString snapping = world->startWithTwoPlaces(false, false);
        QVERIFY(!snapping.isEmpty());
        world->showDesktop(1);
        world.reset();
        QVERIFY(makeSessionFileOlder(/*minimizedOn=*/0, /*lastDesktop=*/3));
        QString zone;
        for (const bool tiles : {true, false}) {
            world.reset();
            world = std::make_unique<World>();
            QVERIFY(world->start());
            const PhosphorZones::Layout* const layout =
                world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping));
            zone = layout->zones().at(0)->id().toString();
            world->useAllModes(layout);
            world->assignModes(snapping);
            if (tiles) {
                world->runtime->layoutManager()->assignLayoutById(kScreen, 3, QString(),
                                                                  QStringLiteral("autotile:bsp"));
                settle();
            }
            world->showDesktop(tiles ? 3 : 2);
            world->pushWindow(3, false, span);
            QVERIFY(!world->restoreWindow(PhosphorEngine::RestoreReason::DaemonRestartSweep));
            settle();
        }
        PhosphorPlacement::WindowTrackingService* const service = world->tracker()->service();
        world->showDesktop(3);
        QCOMPARE(service->zonesForWindow(kWindowId), QStringList{});
        if (span.contains(1)) {
            world->showDesktop(1);
            QCOMPARE(service->zonesForWindow(kWindowId), QStringList{zone});
        }
    }

    // As for zoneOfAnOldFile_endsWhereTheWindowLeft, but the restore cannot give the window its zone. The desktop in
    // view tiles, desktop 1 has another layout now, or a rule excludes the window for now. The user snaps the window
    // later, and it goes to desktop 2 with that zone.
    void zoneOfAnOldFile_doesNotReplaceTheOneThatGoesAlong_data()
    {
        QTest::addColumn<bool>("tiles");
        QTest::addColumn<bool>("isExcluded");
        QTest::newRow("the layout has no such zone") << false << false;
        QTest::newRow("a rule excludes the window") << false << true;
    }
    void zoneOfAnOldFile_doesNotReplaceTheOneThatGoesAlong()
    {
        QFETCH(bool, tiles);
        QFETCH(bool, isExcluded);
        const QUuid exclusion = QUuid::createUuid();
        auto world = std::make_unique<World>();
        const QString snapping = world->startWithTwoPlaces(false, false);
        QVERIFY(!snapping.isEmpty());
        world->showDesktop(1);
        world.reset();
        QVERIFY(makeSessionFileOlder());
        world = std::make_unique<World>();
        QVERIFY(world->start());
        const PhosphorZones::Layout* const layout =
            world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping));
        world->useAllModes(layout);
        world->assignModes(snapping);
        if (tiles) {
            world->runtime->layoutManager()->assignLayoutById(kScreen, 3, QString(), QStringLiteral("autotile:bsp"));
        } else if (isExcluded) {
            QVERIFY(world->addRule(PhosphorEngineRules::ActionType::Exclude, {}, exclusion));
        } else {
            world->assignFirst(world->addColumns(3)->id().toString());
        }
        settle();
        world->showDesktop(tiles ? 3 : 1);
        world->pushWindow(tiles ? 3 : 1, false, tiles ? QList<int>{3, 1} : QList<int>{1});
        QVERIFY(!world->restoreWindow(PhosphorEngine::RestoreReason::DaemonRestartSweep));
        settle();
        if (isExcluded) {
            QVERIFY(world->runtime->ruleService()->removeRule(exclusion.toString()));
        }
        world->assignFirst(snapping);
        world->showDesktop(1);
        const QString zone = layout->zones().at(0)->id().toString();
        world->runtime->snapService()->windowSnapped(kWindowId, zone, kScreen);
        settle();
        world->pushWindow(2);
        settle();
        world->showDesktop(2);
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), QStringList{zone});
    }

    // The file is that of an older program, with zones on desktops 1 and 2. The window leaves desktop 2 while the host
    // does not run, opens minimized, and goes to an activity that does not show. The zone of desktop 2 does not come
    // back.
    void zoneOfAnOldFile_endsAtAMoveToAHiddenActivity()
    {
        const QString home = QStringLiteral("home");
        const QString work = QStringLiteral("work");
        QString snapping;
        for (const bool isFirst : {true, false}) {
            QVERIFY(isFirst || makeSessionFileOlder());
            World world;
            world.activities->setActivities({home, work});
            world.activities->enter(home);
            QVERIFY(world.start());
            if (isFirst) {
                snapping = world.addColumns(2)->id().toString();
            }
            const PhosphorZones::Layout* const layout =
                world.runtime->layoutManager()->layoutById(QUuid::fromString(snapping));
            const QStringList zones{layout->zones().at(0)->id().toString(), layout->zones().at(1)->id().toString()};
            world.useAllModes(layout);
            world.assignModes(snapping);
            if (isFirst) {
                world.pushWindow(1, false, {1, 2}, false, false, home);
                for (const int desktop : {2, 1}) {
                    world.showDesktop(desktop);
                    world.runtime->snapService()->windowSnapped(kWindowId, zones.at(desktop - 1), kScreen);
                    settle();
                }
                continue;
            }
            world.showDesktop(1);
            world.pushWindow(1, true, {1}, false, false, home);
            world.restoreWindow(PhosphorEngine::RestoreReason::DaemonRestartSweep);
            settle();
            world.pushWindow(1, true, {1}, false, false, work);
            settle();
            world.pushWindow(1, false, {1, 2}, false, false, home);
            settle();
            world.showDesktop(2);
            QCOMPARE(world.tracker()->service()->zonesForWindow(kWindowId), QStringList{});
            world.showDesktop(1);
            QCOMPARE(world.tracker()->service()->zonesForWindow(kWindowId), QStringList{zones.at(0)});
        }
    }

    // The file is that of an older program, which told no activity. The window changes both its desktop and its
    // activity while the host does not run, and keeps its zone.
    void zoneOfAnOldFile_goesAlongToAnotherDesktopAndActivity()
    {
        const QString home = QStringLiteral("home");
        const QString work = QStringLiteral("work");
        QString snapping;
        for (const bool isFirst : {true, false}) {
            QVERIFY(isFirst || makeSessionFileOlder());
            World world;
            world.activities->setActivities({home, work});
            world.activities->enter(isFirst ? home : work);
            QVERIFY(world.start());
            if (isFirst) {
                snapping = world.addColumns(2)->id().toString();
            }
            const PhosphorZones::Layout* const layout =
                world.runtime->layoutManager()->layoutById(QUuid::fromString(snapping));
            const QString zone = layout->zones().at(1)->id().toString();
            world.useAllModes(layout);
            world.assignModes(snapping);
            if (isFirst) {
                world.pushWindow(1, false, {}, false, false, home);
                world.runtime->snapService()->windowSnapped(kWindowId, zone, kScreen);
                settle();
                continue;
            }
            world.showDesktop(3);
            world.pushWindow(3, false, {}, false, false, work);
            QVERIFY(world.restoreWindow(PhosphorEngine::RestoreReason::DaemonRestartSweep));
            QCOMPARE(world.tracker()->service()->zonesForWindow(kWindowId), QStringList{zone});
        }
    }

    // The file is that of an older program, with zones on desktops 1 and 2. The window is in an activity that does not
    // show at the restore. It has each zone when the user goes there.
    void windowOfAnOldFile_hasEachZoneInAHiddenActivity()
    {
        const QString home = QStringLiteral("home");
        const QString work = QStringLiteral("work");
        QString snapping;
        for (const bool isFirst : {true, false}) {
            QVERIFY(isFirst || makeSessionFileOlder());
            World world;
            world.activities->setActivities({home, work});
            world.activities->enter(isFirst ? work : home);
            QVERIFY(world.start());
            if (isFirst) {
                snapping = world.addColumns(2)->id().toString();
            }
            const PhosphorZones::Layout* const layout =
                world.runtime->layoutManager()->layoutById(QUuid::fromString(snapping));
            const QStringList zones{layout->zones().at(0)->id().toString(), layout->zones().at(1)->id().toString()};
            world.useAllModes(layout);
            world.assignModes(snapping);
            world.pushWindow(1, false, {1, 2}, false, false, work);
            if (isFirst) {
                for (const int desktop : {2, 1}) {
                    world.showDesktop(desktop);
                    world.runtime->snapService()->windowSnapped(kWindowId, zones.at(desktop - 1), kScreen);
                    settle();
                }
                continue;
            }
            world.showDesktop(1);
            QVERIFY(world.restoreWindow(PhosphorEngine::RestoreReason::DaemonRestartSweep));
            settle();
            world.enterActivity(work);
            for (const int desktop : {1, 2}) {
                world.showDesktop(desktop);
                QCOMPARE(world.tracker()->service()->zonesForWindow(kWindowId), QStringList{zones.at(desktop - 1)});
            }
        }
    }

    // The file is that of an older program, with zones on desktops 1 and 2. A rule places the window on desktop 1 after
    // it went to another activity while the host does not run. The window is still on desktop 2, and has its zone
    // there.
    void zoneOfAnOldFile_staysWhenARulePlacesTheWindow()
    {
        const QString home = QStringLiteral("home");
        const QString work = QStringLiteral("work");
        QString snapping;
        for (const bool isFirst : {true, false}) {
            QVERIFY(isFirst || makeSessionFileOlder());
            World world;
            world.activities->setActivities({home, work});
            world.activities->enter(isFirst ? home : work);
            QVERIFY(world.start());
            if (isFirst) {
                snapping = world.addColumns(3)->id().toString();
            }
            const PhosphorZones::Layout* const layout =
                world.runtime->layoutManager()->layoutById(QUuid::fromString(snapping));
            world.useAllModes(layout);
            world.assignModes(snapping);
            world.pushWindow(1, false, {1, 2}, false, false, isFirst ? home : work);
            if (isFirst) {
                for (const int desktop : {2, 1}) {
                    world.showDesktop(desktop);
                    world.runtime->snapService()->windowSnapped(
                        kWindowId, layout->zones().at(desktop - 1)->id().toString(), kScreen);
                    settle();
                }
                continue;
            }
            QVERIFY(world.addRule(PhosphorEngineRules::ActionType::SnapToZone,
                                  {{QString(PhosphorEngineRules::ActionParam::Zones), QJsonArray{3}}}));
            world.showDesktop(1);
            QVERIFY(world.restoreWindow(PhosphorEngine::RestoreReason::DaemonRestartSweep));
            const auto record = world.tracker()->service()->placementStore().peekExact(kWindowId);
            QVERIFY(record);
            QCOMPARE(record->slotFor(PhosphorEngine::WindowPlacement::snapEngineId()).zonesIn({2, work}),
                     QStringList{layout->zones().at(1)->id().toString()});
        }
    }

    // Snapping released the window on desktop 1, so that place has no zone, and gave it a zone on desktop 2 later. The
    // window leaves desktop 1 while the host does not run. An ended place is none that it left, so the visit of
    // desktop 2 gives the zone at once.
    void endedPlace_isNoneThatTheWindowLeft()
    {
        auto world = std::make_unique<World>();
        const QString snapping = world->startWithTwoPlaces(false, false);
        QVERIFY(!snapping.isEmpty());
        QString zone;
        for (const bool isFirst : {true, false}) {
            world.reset();
            world = std::make_unique<World>();
            QVERIFY(world->start());
            const PhosphorZones::Layout* const layout =
                world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping));
            zone = layout->zones().at(1)->id().toString();
            world->useAllModes(layout);
            world->assignModes(snapping);
            if (isFirst) {
                world->tracker()->service()->releaseEngineSlot(kWindowId,
                                                               PhosphorEngine::WindowPlacement::snapEngineId());
                world->showDesktop(2);
                world->pushWindow(2, false, {1, 2});
                world->runtime->snapService()->windowSnapped(kWindowId, zone, kScreen);
                settle();
            }
        }
        world->pushWindow(2);
        world->showDesktop(2);
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), QStringList{zone});
    }

    // The window goes from desktops 1 and 2 to 2 and 3 while the host does not run, and desktop 2 shows before the
    // restore. The visit takes nothing, so the place of desktop 1 still goes along to 3.
    void visitBeforeTheRestore_leavesThePlacesOfAMovedWindow()
    {
        auto world = std::make_unique<World>();
        const QString snapping = world->startWithTwoPlaces(false, false);
        QVERIFY(!snapping.isEmpty());
        world.reset();
        world = std::make_unique<World>();
        QVERIFY(world->start());
        const PhosphorZones::Layout* const layout =
            world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping));
        world->useAllModes(layout);
        world->assignModes(snapping);
        world->pushWindow(2, false, {2, 3});
        world->showDesktop(2);
        world->tracker()->pruneStaleWindows({kWindowId});
        world->restoreWindow(PhosphorEngine::RestoreReason::DaemonRestartSweep);
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId),
                 QStringList{layout->zones().at(1)->id().toString()});
        world->showDesktop(3);
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId),
                 QStringList{layout->zones().at(0)->id().toString()});
    }

    // The window is minimized at the restart, and its desktop shows. It takes its zone only when it shows itself.
    void visitOfAMinimizedWindow_takesNothing()
    {
        auto world = std::make_unique<World>();
        QVERIFY(world->start());
        const PhosphorZones::Layout* const layout = world->addColumns(2);
        const QString snapping = layout->id().toString();
        const QString zone = layout->zones().at(1)->id().toString();
        world->useAllModes(layout);
        world->assignModes(snapping);
        world->pushWindow();
        world->runtime->snapService()->windowSnapped(kWindowId, zone, kScreen);
        settle();
        world.reset();
        world = std::make_unique<World>();
        QVERIFY(world->start());
        world->useAllModes(world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping)));
        world->assignModes(snapping);
        world->showDesktop(3);
        world->pushWindow(1, true);
        const QList<QRect> frames = world->framesDuring([&] {
            world->showDesktop(1);
        });
        QCOMPARE(frames, QList<QRect>{});
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), QStringList{});
        world->pushWindow(1, false);
        settle();
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), QStringList{zone});
    }

    // The monitor of the zone is not connected after the restart, and the window gets one more desktop. Snapping holds
    // it nowhere, and the zone waits in the record.
    void placeOfAnAbsentMonitor_isNotTaken()
    {
        QString snapping;
        for (const bool isFirst : {true, false}) {
            World world(isFirst ? QStringLiteral("test:gone") : kScreen);
            QVERIFY(world.start());
            settle();
            if (isFirst) {
                snapping = world.addColumns(2)->id().toString();
            }
            const PhosphorZones::Layout* const layout =
                world.runtime->layoutManager()->layoutById(QUuid::fromString(snapping));
            world.useAllModes(layout);
            world.assignModes(snapping);
            if (isFirst) {
                world.pushWindow(1);
                const QString gone = QStringLiteral("test:gone");
                world.tracker()->seedScreenDesktop(gone, 1);
                for (const int desktop : {1, 2}) {
                    world.runtime->layoutManager()->assignLayoutById(gone, desktop, QString(), snapping);
                }
                settle();
                world.runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(1)->id().toString(), gone);
                settle();
                QCOMPARE(world.tracker()->service()->zonesForWindow(kWindowId).size(), 1);
                continue;
            }
            const auto own = world.tracker()->service()->placementStore().peekExact(kWindowId);
            QVERIFY(own);
            QCOMPARE(own->screenId, QStringLiteral("test:gone"));
            // The window stands where the monitor was. Its first metadata is no change, and then it is on desktop 2
            // too.
            for (const QVariantList& desktops : {QVariantList{1}, QVariantList{1, 2}}) {
                world.tracker()->setWindowMetadata(kInstance, kAppId, kAppId, QStringLiteral("Mover"), QString(), 100,
                                                   1, QString(), static_cast<int>(PhosphorProtocol::WindowType::Normal),
                                                   {{QString(MetaKey::PositionX), -3000},
                                                    {QString(MetaKey::PositionY), 100},
                                                    {QString(MetaKey::Width), 800},
                                                    {QString(MetaKey::Height), 600},
                                                    {QString(MetaKey::VirtualDesktops), desktops}});
                world.tracker()->setFrameGeometry(kWindowId, -3000, 100, 800, 600);
                settle();
                QVERIFY(!world.tracker()->snapEngine()->heldKeyForWindow(kWindowId));
            }
            const auto after = world.tracker()->service()->placementStore().peekExact(kWindowId);
            QVERIFY(after);
            QCOMPARE(after->slotFor(PhosphorEngine::WindowPlacement::snapEngineId()).zonesIn({1, QString()}),
                     QStringList{layout->zones().at(1)->id().toString()});
        }
    }

    // The place of desktop 1 waits for its layout, and the window is there without a zone. The layout comes back, and
    // the window leaves its other desktop. That change gives it the place.
    void waitingPlace_isTakenAtTheNextChange()
    {
        auto world = std::make_unique<World>();
        const QString snapping = world->startWithTwoPlaces(false, false);
        QVERIFY(!snapping.isEmpty());
        world.reset();
        world = std::make_unique<World>();
        QVERIFY(world->start());
        const PhosphorZones::Layout* const layout =
            world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping));
        world->useAllModes(layout);
        world->assignModes(snapping);
        world->assignFirst(world->addColumns(3)->id().toString());
        world->showDesktop(2);
        world->pushWindow(2, false, {2, 1});
        world->restoreWindow(PhosphorEngine::RestoreReason::DaemonRestartSweep);
        world->showDesktop(1);
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), QStringList{});
        world->showDesktop(2);
        world->assignFirst(snapping);
        world->pushWindow(1, false, {1, 3});
        settle();
        world->showDesktop(1);
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId),
                 QStringList{layout->zones().at(0)->id().toString()});
    }

    // The window had a zone on each of two desktops. The one of desktop 2 waits for its layout when the window leaves
    // desktop 1, so its record is released and keeps that zone. Then the window goes to the other monitor, and the
    // layout comes back. The old desktop does not pull the window back.
    void waitingPlace_endsWhenTheWindowGoesToAnotherScreen_data()
    {
        QTest::addColumn<bool>("isWithHost");
        QTest::addColumn<bool>("isOlder");
        QTest::newRow("while the host runs") << true << false;
        QTest::newRow("while the host does not run") << false << false;
        QTest::newRow("while the host does not run, an older file") << false << true;
    }
    void waitingPlace_endsWhenTheWindowGoesToAnotherScreen()
    {
        QFETCH(bool, isWithHost);
        QFETCH(bool, isOlder);
        const QString second = kScreen + QStringLiteral("/DP-2");
        QString snapping;
        const auto snapSlot = [](const World& world) {
            const auto own = world.tracker()->service()->placementStore().peekExact(kWindowId);
            return own ? own->slotFor(PhosphorEngine::WindowPlacement::snapEngineId()) : PhosphorEngine::EngineSlot{};
        };
        for (const int session : {1, 2, 3}) {
            QVERIFY(!isOlder || session != 3 || makeSessionFileOlder());
            World world;
            QVERIFY(world.start());
            const QString first = world.screens->connectSameModel();
            settle();
            if (session == 1) {
                snapping = world.addColumns(2)->id().toString();
            }
            const PhosphorZones::Layout* const layout =
                world.runtime->layoutManager()->layoutById(QUuid::fromString(snapping));
            world.useAllModes(layout);
            const auto show = [&world, &first](int desktop) {
                world.runtime->virtualDesktopManager()->updateScreenDesktop(first, desktop);
                settle();
            };
            const auto standOnSecond = [&world] {
                world.pushWindow(2);
                world.tracker()->setFrameGeometry(kWindowId, 2660, 100, 800, 600);
                settle();
            };
            for (const QString& screen : {first, second}) {
                world.tracker()->seedScreenDesktop(screen, 1);
                for (const int desktop : {1, 2}) {
                    world.runtime->layoutManager()->assignLayoutById(screen, desktop, QString(), snapping);
                }
            }
            settle();
            if (session == 1) {
                world.pushWindow(1, false, {1, 2});
                for (const int desktop : {2, 1}) {
                    show(desktop);
                    world.runtime->snapService()->windowSnapped(
                        kWindowId, layout->zones().at(desktop - 1)->id().toString(), first);
                    settle();
                }
                continue;
            }
            if (session == 2) {
                const QString other = world.addColumns(3)->id().toString();
                world.runtime->layoutManager()->assignLayoutById(first, 2, QString(), other);
                settle();
                world.pushWindow(1, false, {1, 2});
                int x = 0;
                int y = 0;
                int width = 0;
                int height = 0;
                bool isSnapped = false;
                world.runtime->snapService()->resolveWindowRestore(
                    kWindowId, first, false, static_cast<int>(PhosphorEngine::RestoreReason::DaemonRestartSweep), x, y,
                    width, height, isSnapped);
                settle();
                world.pushWindow(2);
                settle();
                const PhosphorEngine::EngineSlot slot = snapSlot(world);
                QCOMPARE(slot.state, QString(PhosphorEngine::WindowPlacement::stateReleased()));
                QCOMPARE(slot.zonesIn({2, QString()}), QStringList{layout->zones().at(1)->id().toString()});
                if (!isWithHost) {
                    continue;
                }
                standOnSecond();
                world.tracker()->windowCrossedScreens(kWindowId, first, second);
                settle();
                world.runtime->layoutManager()->assignLayoutById(first, 2, QString(), snapping);
                settle();
            } else {
                standOnSecond();
            }
            show(2);
            QCOMPARE(world.tracker()->service()->zonesForWindow(kWindowId), QStringList{});
            // The host reports its windows one time after the start. The place ends then.
            world.tracker()->pruneStaleWindows({kWindowId});
            show(1);
            show(2);
            QCOMPARE(world.tracker()->service()->zonesForWindow(kWindowId), QStringList{});
            QCOMPARE(snapSlot(world).zonesIn({2, QString()}), QStringList{});
            break;
        }
    }

    // The window has a zone in both activities, and the layout of the hidden one is another after the restart. Its zone
    // there waits for the old layout. A move that leaves another context does not write over it.
    void waitingPlaceInAHiddenActivity_staysAtAMove_data()
    {
        QTest::addColumn<bool>("isActivityMove");
        QTest::newRow("the window leaves the activity that shows") << true;
        QTest::newRow("the window leaves a desktop") << false;
    }
    void waitingPlaceInAHiddenActivity_staysAtAMove()
    {
        QFETCH(bool, isActivityMove);
        const QString home = QStringLiteral("home");
        const QString work = QStringLiteral("work");
        // The zone that waits is on desktop 2 of the activity "work".
        const QList<int> span = isActivityMove ? QList{2} : QList{2, 1};
        QString snapping;
        for (const bool isFirst : {true, false}) {
            World world;
            world.activities->setActivities({home, work});
            world.activities->enter(home);
            QVERIFY(world.start());
            if (isFirst) {
                snapping = world.addColumns(2)->id().toString();
            }
            const PhosphorZones::Layout* const layout =
                world.runtime->layoutManager()->layoutById(QUuid::fromString(snapping));
            const QStringList zones{layout->zones().at(0)->id().toString(), layout->zones().at(1)->id().toString()};
            world.useAllModes(layout);
            world.assignModes(snapping);
            if (isFirst) {
                world.pushWindow(2, false, span, false, false, home, {home, work});
                for (const QString& activity : {work, home}) {
                    world.enterActivity(activity);
                    for (const int desktop : span) {
                        const bool isWaiting = activity == work && desktop == 2;
                        world.showDesktop(desktop);
                        world.runtime->snapService()->windowSnapped(kWindowId, zones.at(isWaiting ? 1 : 0), kScreen);
                        settle();
                    }
                }
                continue;
            }
            const QString other = world.addColumns(3)->id().toString();
            world.runtime->layoutManager()->assignLayoutById(kScreen, 2, work, other);
            settle();
            world.showDesktop(2);
            world.pushWindow(2, false, span, false, false, home, {home, work});
            world.restoreWindow(PhosphorEngine::RestoreReason::DaemonRestartSweep);
            settle();
            if (isActivityMove) {
                world.pushWindow(2, false, {}, false, false, work);
            } else {
                world.pushWindow(2, false, {}, false, false, home, {home, work});
            }
            settle();
            world.runtime->layoutManager()->assignLayoutById(kScreen, 2, work, snapping);
            settle();
            world.enterActivity(work);
            QCOMPARE(world.tracker()->service()->zonesForWindow(kWindowId), QStringList{zones.at(1)});
        }
    }

    // A zone from a time without an activity stays beside the newer one of "home", and the layout of "work" has
    // neither. The window goes from one activity to the other. The place that it leaves goes along, in the layout of
    // "work".
    void placeWithoutAnActivity_doesNotStopAMoveToAnotherActivity_data()
    {
        QTest::addColumn<bool>("isOutOfView");
        QTest::newRow("to the activity that shows") << false;
        QTest::newRow("to an activity out of view") << true;
    }
    void placeWithoutAnActivity_doesNotStopAMoveToAnotherActivity()
    {
        QFETCH(bool, isOutOfView);
        const QString home = QStringLiteral("home");
        const QString work = QStringLiteral("work");
        QString snapping;
        for (const int start : {0, 1, 2}) {
            World world;
            world.activities->setActivities({home, work});
            if (start > 0) {
                world.activities->enter(home);
            }
            QVERIFY(world.start());
            if (start == 0) {
                snapping = world.addColumns(2)->id().toString();
            }
            const PhosphorZones::Layout* const layout =
                world.runtime->layoutManager()->layoutById(QUuid::fromString(snapping));
            world.useAllModes(layout);
            world.assignModes(snapping);
            if (start < 2) {
                world.pushWindow(1, false, {}, false, false, start == 0 ? QString() : home);
                world.restoreWindow();
                world.runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(start)->id().toString(),
                                                            kScreen);
                settle();
                continue;
            }
            const PhosphorZones::Layout* const other = world.addColumns(3);
            world.runtime->layoutManager()->assignLayoutById(kScreen, 1, work, other->id().toString());
            settle();
            world.pushWindow(1, false, {}, false, false, home);
            QVERIFY(world.restoreWindow());
            world.runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(1)->id().toString(), kScreen);
            settle();
            if (!isOutOfView) {
                world.enterActivity(work);
            }
            world.pushWindow(1, false, {}, false, false, work);
            settle();
            world.enterActivity(work);
            QCOMPARE(world.tracker()->service()->zonesForWindow(kWindowId),
                     QStringList{other->zones().at(1)->id().toString()});
        }
    }

    // As waitingPlaceInAHiddenActivity_staysAtAMove(), but the user deletes the layout of the zone that waits. It waits
    // for nothing then, and the zone that the window leaves goes along.
    void zoneOfADeletedLayout_doesNotStopAMove()
    {
        const QString home = QStringLiteral("home");
        const QString work = QStringLiteral("work");
        QString snapping;
        QString old;
        for (const bool isFirst : {true, false}) {
            World world;
            world.activities->setActivities({home, work});
            world.activities->enter(home);
            QVERIFY(world.start());
            PhosphorZones::LayoutRegistry* const layouts = world.runtime->layoutManager();
            if (isFirst) {
                snapping = world.addColumns(2)->id().toString();
                old = world.addColumns(4)->id().toString();
            }
            const PhosphorZones::Layout* const layout = layouts->layoutById(QUuid::fromString(snapping));
            world.useAllModes(layout);
            world.assignModes(snapping);
            if (isFirst) {
                layouts->assignLayoutById(kScreen, 1, work, old);
                settle();
                world.pushWindow(1, false, {}, false, false, home, {home, work});
                world.enterActivity(work);
                world.runtime->snapService()->windowSnapped(
                    kWindowId, layouts->layoutById(QUuid::fromString(old))->zones().at(3)->id().toString(), kScreen);
                settle();
                world.enterActivity(home);
                world.runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(0)->id().toString(), kScreen);
                settle();
                continue;
            }
            const PhosphorZones::Layout* const other = world.addColumns(3);
            layouts->assignLayoutById(kScreen, 1, work, other->id().toString());
            settle();
            QVERIFY(layouts->removeLayoutById(QUuid::fromString(old)));
            settle();
            world.pushWindow(1, false, {}, false, false, home, {home, work});
            world.restoreWindow(PhosphorEngine::RestoreReason::DaemonRestartSweep);
            world.pushWindow(1, false, {}, false, false, work);
            settle();
            world.enterActivity(work);
            QCOMPARE(world.tracker()->service()->zonesForWindow(kWindowId),
                     QStringList{other->zones().at(0)->id().toString()});
        }
    }

    // A rule places the window on desktop 1 at its open, without the restore to zones. Its zone on desktop 2 ends.
    void zoneBesideARule_endsAtAnOpenWithoutTheSetting_data()
    {
        QTest::addColumn<bool>("isOlder");
        QTest::newRow("new file") << false;
        QTest::newRow("older file") << true;
    }
    void zoneBesideARule_endsAtAnOpenWithoutTheSetting()
    {
        QFETCH(bool, isOlder);
        QString snapping;
        for (const bool isFirst : {true, false}) {
            QVERIFY(isFirst || !isOlder || makeSessionFileOlder());
            World world;
            QVERIFY(world.start());
            if (isFirst) {
                snapping = world.addColumns(2)->id().toString();
            }
            const PhosphorZones::Layout* const layout =
                world.runtime->layoutManager()->layoutById(QUuid::fromString(snapping));
            world.useAllModes(layout)->setRestoreWindowsToZonesOnLogin(false);
            world.assignModes(snapping);
            world.pushWindow(1, false, {1, 2});
            if (isFirst) {
                for (const int desktop : {2, 1}) {
                    world.showDesktop(desktop);
                    world.runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(0)->id().toString(),
                                                                kScreen);
                    settle();
                }
                continue;
            }
            QVERIFY(world.addRule(PhosphorEngineRules::ActionType::SnapToZone,
                                  {{QString(PhosphorEngineRules::ActionParam::Zones), QJsonArray{2}}}));
            QVERIFY(world.restoreWindow());
            world.runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(1)->id().toString(), kScreen);
            settle();
            world.showDesktop(2);
            QCOMPARE(world.tracker()->service()->zonesForWindow(kWindowId), QStringList{});
        }
    }

    // The next window of an app opens with a new id, without the restore to zones. It takes the record of the closed
    // window by a rule for a zone on desktop 1. The zone of desktop 2 ends.
    void nextWindow_takesNoOldZoneWithoutTheSetting()
    {
        World world;
        QVERIFY(world.start());
        const PhosphorZones::Layout* const layout = world.addColumns(2);
        world.useAllModes(layout)->setRestoreWindowsToZonesOnLogin(false);
        world.assignModes(layout->id().toString());
        const auto snap = [&world, layout](const QString& windowId, int zone) {
            world.runtime->snapService()->windowSnapped(windowId, layout->zones().at(zone)->id().toString(), kScreen);
            settle();
        };
        world.pushWindow(1, false, {1, 2});
        world.showDesktop(2);
        snap(kWindowId, 0);
        world.showDesktop(1);
        snap(kWindowId, 0);
        world.tracker()->windowClosed(kWindowId, kScreen);
        settle();
        QVERIFY(world.addRule(PhosphorEngineRules::ActionType::SnapToZone,
                              {{QString(PhosphorEngineRules::ActionParam::Zones), QJsonArray{2}}}));
        const QString next = kAppId + QStringLiteral("|next");
        world.tracker()->setWindowMetadata(QStringLiteral("next"), kAppId, kAppId, QStringLiteral("Mover"), QString(),
                                           100, 1, QString(), static_cast<int>(PhosphorProtocol::WindowType::Normal),
                                           {{QString(MetaKey::VirtualDesktops), QVariantList{1, 2}}});
        world.tracker()->setFrameGeometry(next, 100, 100, 800, 600);
        int x = 0;
        int y = 0;
        int width = 0;
        int height = 0;
        bool isSnapped = false;
        world.runtime->snapService()->resolveWindowRestore(next, kScreen, false, 0, x, y, width, height, isSnapped);
        QVERIFY(isSnapped);
        snap(next, 1);
        world.showDesktop(2);
        QCOMPARE(world.tracker()->service()->zonesForWindow(next), QStringList{});
    }

    // The window has a zone on desktop 1 only. It opens again on desktop 2, which does not show, without the restore to
    // zones, and it is maximized, so that it has no free position to save. After a restart, it has no zone on
    // desktop 2.
    void zoneInTheState_endsAtAnOpenOutOfView_data()
    {
        QTest::addColumn<QString>("mode");
        QTest::addColumn<bool>("isOlder");
        QTest::newRow("desktop 2 snaps") << QString() << false;
        QTest::newRow("desktop 2 tiles") << QStringLiteral("autotile:bsp") << false;
        QTest::newRow("desktop 2 tiles, an older file") << QStringLiteral("autotile:bsp") << true;
    }
    void zoneInTheState_endsAtAnOpenOutOfView()
    {
        QFETCH(QString, mode);
        QFETCH(bool, isOlder);
        QString snapping;
        for (const int session : {1, 2, 3}) {
            QVERIFY(!isOlder || session != 2 || makeSessionFileOlder());
            World world;
            QVERIFY(world.start());
            if (session == 1) {
                snapping = world.addColumns(2)->id().toString();
            }
            const PhosphorZones::Layout* const layout =
                world.runtime->layoutManager()->layoutById(QUuid::fromString(snapping));
            world.useAllModes(layout)->setRestoreWindowsToZonesOnLogin(false);
            world.assignModes(snapping);
            if (session == 1) {
                world.pushWindow();
                world.runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(1)->id().toString(), kScreen);
                settle();
            } else if (session == 2) {
                if (!mode.isEmpty()) {
                    world.runtime->layoutManager()->assignLayoutById(kScreen, 2, QString(), mode);
                    settle();
                }
                world.pushWindow(2, false, {}, false, /*fullscreen=*/true);
                QVERIFY(!world.restoreWindow());
            } else {
                world.showDesktop(2);
                world.pushWindow(2);
                QVERIFY(!world.restoreWindow(PhosphorEngine::RestoreReason::DaemonRestartSweep));
                QCOMPARE(world.tracker()->service()->zonesForWindow(kWindowId), QStringList{});
            }
        }
    }

    // The window opens without the restore to zones. It has a zone on another desktop, and on this one when that tiles.
    // The zones of its record end, also those of an older program, which told no activity. No later request gives one.
    void zonesOfTheRecord_endAtAnOpenWithoutTheSetting_data()
    {
        QTest::addColumn<bool>("isOlder");
        QTest::addColumn<bool>("hasActivity");
        QTest::addColumn<bool>("isTiling");
        for (const bool isTiling : {true, false}) {
            for (const bool isOlder : {false, true}) {
                for (const bool hasActivity : {false, true}) {
                    QTest::addRow("%s file, %s activity, the desktop %s", isOlder ? "older" : "new",
                                  hasActivity ? "an" : "no", isTiling ? "tiles" : "snaps")
                        << isOlder << hasActivity << isTiling;
                }
            }
        }
    }
    void zonesOfTheRecord_endAtAnOpenWithoutTheSetting()
    {
        QFETCH(bool, isOlder);
        QFETCH(bool, hasActivity);
        QFETCH(bool, isTiling);
        const QString home = hasActivity ? QStringLiteral("home") : QString();
        QString snapping;
        for (const bool isFirst : {true, false}) {
            QVERIFY(isFirst || !isOlder || makeSessionFileOlder());
            World world;
            if (hasActivity) {
                world.activities->enter(home);
            }
            QVERIFY(world.start());
            if (isFirst) {
                snapping = world.addColumns(2)->id().toString();
            }
            const PhosphorZones::Layout* const layout =
                world.runtime->layoutManager()->layoutById(QUuid::fromString(snapping));
            world.useAllModes(layout)->setRestoreWindowsToZonesOnLogin(false);
            world.assignModes(snapping);
            if (isFirst) {
                world.pushWindow(1, false, {1, 2}, false, false, home);
                for (const int desktop : isTiling ? QList{2, 1} : QList{2}) {
                    world.showDesktop(desktop);
                    world.runtime->snapService()->windowSnapped(
                        kWindowId, layout->zones().at(desktop - 1)->id().toString(), kScreen);
                    settle();
                }
                continue;
            }
            if (isTiling) {
                world.assignFirst(QStringLiteral("autotile:bsp"));
            }
            world.pushWindow(1, false, {1, 2}, false, false, home);
            QVERIFY(!world.restoreWindow());
            world.openWindow();
            world.showDesktop(2);
            QCOMPARE(world.tracker()->service()->zonesForWindow(kWindowId), QStringList{});
            QVERIFY(!world.restoreWindow(PhosphorEngine::RestoreReason::DesktopArrival));
            QCOMPARE(world.tracker()->service()->zonesForWindow(kWindowId), QStringList{});
            world.showDesktop(1);
            world.assignFirst(snapping);
            QCOMPARE(world.tracker()->service()->zonesForWindow(kWindowId), QStringList{});
        }
    }

    // The window has a zone on desktop 1 and goes to desktop 2 while snapping cannot place it: snapping is off, or a
    // rule excludes the window. Its zone ends there, also when snapping did not take the window after a restart. So the
    // window gets no zone when it comes back.
    void zoneOfALeftDesktop_endsWhileSnappingCannotPlaceTheWindow_data()
    {
        QTest::addColumn<bool>("isExcluded");
        QTest::addColumn<QString>("leaves");
        for (const bool isExcluded : {false, true}) {
            const char* const cause = isExcluded ? "excluded" : "snapping is off";
            QTest::addRow("%s, in the session of the snap", cause) << isExcluded << QStringLiteral("at once");
            QTest::addRow("%s, after a restart", cause) << isExcluded << QStringLiteral("after");
            QTest::addRow("%s, during a restart", cause) << isExcluded << QStringLiteral("during");
        }
    }
    void zoneOfALeftDesktop_endsWhileSnappingCannotPlaceTheWindow()
    {
        QFETCH(bool, isExcluded);
        QFETCH(QString, leaves);
        QString snapping;
        for (const bool isFirst : {true, false}) {
            World world;
            QVERIFY(world.start());
            if (isFirst) {
                snapping = world.addColumns(2)->id().toString();
            }
            const PhosphorZones::Layout* const layout =
                world.runtime->layoutManager()->layoutById(QUuid::fromString(snapping));
            PhosphorEngineRuntime::Settings* const settings = world.useAllModes(layout);
            // With a tiling mode on, the desktops go to that mode when snapping goes off.
            settings->setAutotileEnabled(false);
            settings->setScrollingEnabled(false);
            world.assignModes(snapping);
            if (isFirst) {
                world.pushWindow(1);
                world.runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(0)->id().toString(), kScreen);
                settle();
                QCOMPARE(world.tracker()->service()->zonesForWindow(kWindowId).size(), 1);
                if (leaves != QLatin1String("at once")) {
                    continue;
                }
            }
            const QUuid exclusion = QUuid::createUuid();
            if (isExcluded) {
                QVERIFY(world.addRule(PhosphorEngineRules::ActionType::Exclude, {}, exclusion));
            } else {
                settings->setSnappingEnabled(false);
            }
            settle();
            if (!isFirst) {
                world.pushWindow(leaves == QLatin1String("during") ? 2 : 1);
                QVERIFY(!world.restoreWindow());
            }
            world.pushWindow(2);
            settle();
            QVERIFY(!world.snappingPlaces().contains({1, QString()}));
            if (isExcluded) {
                QVERIFY(world.runtime->ruleService()->removeRule(exclusion.toString()));
            } else {
                settings->setSnappingEnabled(true);
            }
            settle();
            world.showDesktop(2);
            QCOMPARE(world.tracker()->service()->zonesForWindow(kWindowId), QStringList{});
            world.pushWindow(1);
            world.showDesktop(1);
            QCOMPARE(world.runtime->layoutManager()->modeForScreen(kScreen, 1, QString()),
                     PhosphorZones::AssignmentEntry::Mode::Snapping);
            QCOMPARE(world.tracker()->service()->zonesForWindow(kWindowId), QStringList{});
            QVERIFY(!world.restoreWindow(PhosphorEngine::RestoreReason::DesktopArrival));
            QCOMPARE(world.tracker()->service()->zonesForWindow(kWindowId), QStringList{});
            break;
        }
    }

    // The window has a zone on each of two desktops. After a restart, it leaves desktop 1 while snapping is off. Its
    // zone on desktop 2 stays, and the one on desktop 1 does not come back.
    void zoneOfTheOtherDesktop_staysWhileSnappingIsOff()
    {
        QString snapping;
        for (const bool isFirst : {true, false}) {
            World world;
            QVERIFY(world.start());
            if (isFirst) {
                snapping = world.addColumns(2)->id().toString();
            }
            const PhosphorZones::Layout* const layout =
                world.runtime->layoutManager()->layoutById(QUuid::fromString(snapping));
            PhosphorEngineRuntime::Settings* const settings = world.useAllModes(layout);
            settings->setAutotileEnabled(false);
            settings->setScrollingEnabled(false);
            world.assignModes(snapping);
            if (isFirst) {
                world.pushWindow(1, false, {1, 2});
                for (const int desktop : {2, 1}) {
                    world.showDesktop(desktop);
                    world.runtime->snapService()->windowSnapped(
                        kWindowId, layout->zones().at(desktop - 1)->id().toString(), kScreen);
                    settle();
                }
                continue;
            }
            settings->setSnappingEnabled(false);
            world.pushWindow(1, false, {1, 2});
            QVERIFY(!world.restoreWindow());
            world.pushWindow(2);
            settings->setSnappingEnabled(true);
            settle();
            world.showDesktop(2);
            QCOMPARE(world.tracker()->service()->zonesForWindow(kWindowId),
                     QStringList{layout->zones().at(1)->id().toString()});
            world.pushWindow(2, false, {2, 1});
            world.showDesktop(1);
            QCOMPARE(world.tracker()->service()->zonesForWindow(kWindowId), QStringList{});
            QVERIFY(!world.restoreWindow(PhosphorEngine::RestoreReason::DesktopArrival));
        }
    }

    // The window has a zone on desktop 2 of the left part of a monitor, and it waits for its layout. While a rule
    // excludes the window, it opens on the right part and on desktop 3. The record tells of the left part, so the zone
    // stays.
    void waitingPlaceOnAnotherPart_staysWhileTheWindowIsExcluded()
    {
        const QString left = kScreen + QStringLiteral("/vs:0");
        const QString right = kScreen + QStringLiteral("/vs:1");
        QString snapping;
        for (const int session : {1, 2, 3}) {
            World world;
            QVERIFY(world.start());
            QVERIFY(world.runtime->settings()->setVirtualScreenConfig(kScreen, twoParts(kScreen)));
            settle();
            if (session == 1) {
                snapping = world.addColumns(2)->id().toString();
            }
            const PhosphorZones::Layout* const layout =
                world.runtime->layoutManager()->layoutById(QUuid::fromString(snapping));
            const QString zone = layout->zones().at(1)->id().toString();
            world.useAllModes(layout);
            for (const QString& part : {left, right}) {
                world.tracker()->seedScreenDesktop(part, 1);
                for (const int desktop : {1, 2, 3}) {
                    world.runtime->layoutManager()->assignLayoutById(part, desktop, QString(), snapping);
                }
            }
            settle();
            const auto restoreOn = [&world](const QString& part) {
                int x = 0;
                int y = 0;
                int width = 0;
                int height = 0;
                bool isSnapped = false;
                world.runtime->snapService()->resolveWindowRestore(
                    kWindowId, part, false, static_cast<int>(PhosphorEngine::RestoreReason::DaemonRestartSweep), x, y,
                    width, height, isSnapped);
                settle();
            };
            if (session == 1) {
                world.pushWindow(1, false, {1, 2});
                for (const int desktop : {2, 1}) {
                    world.runtime->virtualDesktopManager()->updateScreenDesktop(left, desktop);
                    settle();
                    world.runtime->snapService()->windowSnapped(kWindowId,
                                                                layout->zones().at(desktop - 1)->id().toString(), left);
                    settle();
                }
                continue;
            }
            const auto slot = [&world] {
                const auto own = world.tracker()->service()->placementStore().peekExact(kWindowId);
                return own ? own->slotFor(PhosphorEngine::WindowPlacement::snapEngineId())
                           : PhosphorEngine::EngineSlot{};
            };
            if (session == 2) {
                const QString other = world.addColumns(3)->id().toString();
                world.runtime->layoutManager()->assignLayoutById(left, 2, QString(), other);
                settle();
                world.pushWindow(1, false, {1, 2});
                restoreOn(left);
                world.pushWindow(2);
                settle();
                QCOMPARE(slot().state, QString(PhosphorEngine::WindowPlacement::stateReleased()));
                QCOMPARE(slot().zonesIn({2, QString()}), QStringList{zone});
                continue;
            }
            QVERIFY(world.addRule(PhosphorEngineRules::ActionType::Exclude, {}));
            settle();
            world.frame.moveLeft(1500);
            world.pushWindow(3);
            restoreOn(right);
            QCOMPARE(slot().zonesIn({2, QString()}), QStringList{zone});
        }
    }

    // Snapping is off, and the window has a zone on desktop 3. Desktop 1 goes away, so the compositor counts desktop 3
    // as 2, and the list of the desktops does not tell it yet. The restore of the window ends nothing.
    void zoneWhileSnappingIsOff_staysWhileTheDesktopNumbersDiffer_data()
    {
        QTest::addColumn<QString>("list");
        QTest::newRow("the list comes after the window") << QStringLiteral("late");
        QTest::newRow("the list did not come in time") << QStringLiteral("given up");
        QTest::newRow("the first list after a restart comes late") << QStringLiteral("first");
    }
    void zoneWhileSnappingIsOff_staysWhileTheDesktopNumbersDiffer()
    {
        QFETCH(QString, list);
        const bool isFirstList = list == QLatin1String("first");
        // Without a list, the program knows only desktop 1, so desktop 2 becomes that one.
        const int before = isFirstList ? 2 : 3;
        QString snapping;
        for (const bool isFirst : {true, false}) {
            World world(kScreen, !isFirst && isFirstList ? 2 : 3);
            if (!isFirst && isFirstList) {
                world.desktops->startWith({2, 3});
                world.desktops->failReads = true;
            }
            QVERIFY(world.start());
            if (isFirst) {
                snapping = world.addColumns(2)->id().toString();
            }
            const PhosphorZones::Layout* const layout =
                world.runtime->layoutManager()->layoutById(QUuid::fromString(snapping));
            PhosphorEngineRuntime::Settings* const settings = world.useAllModes(layout);
            settings->setAutotileEnabled(false);
            settings->setScrollingEnabled(false);
            world.assignModes(snapping);
            if (isFirst) {
                world.pushWindow(before);
                world.showDesktop(before);
                world.runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(0)->id().toString(), kScreen);
                settle();
                continue;
            }
            settings->setSnappingEnabled(false);
            if (!isFirstList) {
                QSignalSpy settled(world.runtime->virtualDesktopManager(),
                                   &PhosphorWorkspaces::VirtualDesktopManager::desktopListChangeSettled);
                world.desktops->failReads = true;
                Q_EMIT world.desktops->desktopDataChanged(desktopId(2), 0, QString());
                if (list == QLatin1String("given up")) {
                    QTRY_COMPARE_WITH_TIMEOUT(settled.count(), 1, 10000);
                }
            }
            world.pushWindow(before - 1);
            QVERIFY(!world.restoreWindow());
            QCOMPARE(world.snappingPlaces(),
                     (QHash<PhosphorEngine::DesktopContext, bool>{{{before, QString()}, false}}));
        }
    }

    // Without the restore to zones, a window that opens is a new one. That is so too when the record tells of a float:
    // that of a minimize, or that of a desktop where the window has no zone.
    void windowWithAFloatInItsRecord_getsAnEmptyZoneWithoutTheSetting_data()
    {
        QTest::addColumn<bool>("isMinimized");
        QTest::addColumn<bool>("isTiling");
        QTest::newRow("minimized") << true << false;
        QTest::newRow("on a desktop without a zone") << false << false;
    }
    void windowWithAFloatInItsRecord_getsAnEmptyZoneWithoutTheSetting()
    {
        QFETCH(bool, isMinimized);
        QFETCH(bool, isTiling);
        const QList<int> span = isMinimized ? QList<int>{} : QList{2, 1};
        const int desktop = isMinimized ? 1 : 2;
        auto world = std::make_unique<World>();
        QVERIFY(world->start());
        const PhosphorZones::Layout* const layout = world->addColumns(2);
        const QString snapping = layout->id().toString();
        const QString first = layout->zones().at(0)->id().toString();
        world->useAllModes(layout);
        world->assignModes(snapping);
        world->pushWindow(desktop, false, span);
        world->tracker()->service()->recordFreeGeometry(kWindowId, kScreen, QRect(300, 200, 640, 480), true);
        world->runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(1)->id().toString(), kScreen);
        settle();
        if (isMinimized) {
            world->pushWindow(desktop, true, span);
            world->tracker()->setWindowFloatingForScreen(kWindowId, kScreen, true);
            settle();
        } else {
            world->showDesktop(2);
        }
        world.reset();
        world = std::make_unique<World>();
        QVERIFY(world->start());
        auto* const settings =
            world->useAllModes(world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping)));
        settings->setRestoreWindowsToZonesOnLogin(false);
        settings->setAutoAssignAllLayouts(true);
        world->assignModes(snapping);
        if (isTiling) {
            world->assignFirst(QStringLiteral("autotile:bsp"));
        }
        world->showDesktop(desktop);
        world->pushWindow(desktop, false, span);
        QCOMPARE(world->restoreWindow(), !isTiling);
        if (isTiling) {
            const auto record = world->tracker()->service()->placementStore().peekExact(kWindowId);
            QVERIFY(record);
            QCOMPARE(record->slotFor(PhosphorEngine::WindowPlacement::snapEngineId()).state,
                     QString(PhosphorEngine::WindowPlacement::stateReleased()));
            return;
        }
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), QStringList{first});
    }

    // The window floats on desktop 1 and has a zone on desktop 2. It is minimized, and leaves desktop 1 while the host
    // does not run. When it shows again, it gets the rectangle of its zone.
    void minimizedWindowThatLeftItsFloat_getsTheRectangleOfItsZone()
    {
        auto world = std::make_unique<World>();
        const QString snapping = world->startWithTwoPlaces(true, false);
        QVERIFY(!snapping.isEmpty());
        world->showDesktop(1);
        world.reset();
        world = std::make_unique<World>();
        QVERIFY(world->start());
        const PhosphorZones::Layout* const layout =
            world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping));
        world->useAllModes(layout);
        world->assignModes(snapping);
        world->pushWindow(2, true);
        world->tracker()->pruneStaleWindows({kWindowId});
        world->showDesktop(2);
        bool isAnswered = false;
        const QList<QRect> frames = world->framesDuring([&] {
            world->pushWindow(2, false);
            settle();
            isAnswered = world->restoreWindow(PhosphorEngine::RestoreReason::Unminimize);
        });
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId),
                 QStringList{layout->zones().at(1)->id().toString()});
        QVERIFY(isAnswered || !frames.isEmpty());
    }

    // The window goes to an activity out of view while the host does not run. Its place is there, and snapping does not
    // hold it in the activity that shows.
    void windowThatWentToAHiddenActivity_isNotHeldInTheOneInView()
    {
        const QString home = QStringLiteral("home");
        const QString work = QStringLiteral("work");
        auto world = std::make_unique<World>();
        QVERIFY(world->start());
        world->enterActivity(home);
        const PhosphorZones::Layout* const layout = world->addColumns(2);
        const QString snapping = layout->id().toString();
        const QString zone = layout->zones().at(1)->id().toString();
        world->useAllModes(layout);
        world->assignModes(snapping);
        world->pushWindow(1, false, {}, false, false, home);
        world->tracker()->service()->recordFreeGeometry(kWindowId, kScreen, QRect(300, 200, 640, 480), true);
        world->runtime->snapService()->windowSnapped(kWindowId, zone, kScreen);
        settle();
        world.reset();
        world = std::make_unique<World>();
        world->activities->enter(home);
        QVERIFY(world->start());
        world->useAllModes(world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping)))
            ->setSnappingRestoreFloatedWindowsOnLogin(true);
        world->assignModes(snapping);
        world->pushWindow(1, false, {}, false, false, work);
        const auto* const engine = world->tracker()->snapEngine();
        const QSignalSpy moves(engine, &PhosphorEngine::PlacementEngineBase::geometryRestoreRequested);
        const QSignalSpy sizes(engine, &PhosphorEngine::PlacementEngineBase::sizeRestoreRequested);
        QVERIFY(!world->restoreWindow());
        QCOMPARE(moves.count(), 0);
        QCOMPARE(sizes.count(), 0);
        const auto held = engine->heldKeyForWindow(kWindowId);
        QVERIFY(held);
        QCOMPARE(held->activity, work);
        world->enterActivity(work);
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), QStringList{zone});
    }

    // A window of the app has a zone on desktop 3 and closes as a float on desktop 1. The next one opens on desktops 2
    // and 1, and floats only where it opens.
    void nextWindow_takesTheFloatOnlyWhereItOpens()
    {
        World world;
        QVERIFY(world.start());
        const PhosphorZones::Layout* const layout = world.addColumns(2);
        world.useAllModes(layout);
        world.assignModes(layout->id().toString());
        const QString closed = QStringLiteral("mover-2");
        const QString closedId = kAppId + QLatin1Char('|') + closed;
        world.tracker()->setWindowMetadata(closed, kAppId, kAppId, QStringLiteral("Mover"), QString(), 101, 1,
                                           QString(), static_cast<int>(PhosphorProtocol::WindowType::Normal),
                                           {{QString(MetaKey::VirtualDesktops), QVariantList{1, 3}}});
        world.tracker()->setFrameGeometry(closedId, 100, 100, 800, 600);
        for (const int desktop : {3, 1}) {
            world.showDesktop(desktop);
            world.runtime->snapService()->windowSnapped(closedId, layout->zones().at(1)->id().toString(), kScreen);
            settle();
        }
        world.tracker()->setWindowFloating(closedId, true);
        settle();
        world.tracker()->windowClosed(closedId, kScreen);
        settle();
        world.showDesktop(2);
        world.pushWindow(2, false, {2, 1});
        QVERIFY(!world.restoreWindow());
        QVERIFY(world.tracker()->isWindowFloating(kWindowId));
        const auto* const state = static_cast<const PhosphorSnapEngine::SnapState*>(
            std::as_const(*world.tracker()->snapEngine()).stateForContext(kScreen, 1, QString()));
        QVERIFY(!state || !state->isFloating(kWindowId));
    }

    // A window of the app closes in one activity, and the next one opens in another activity. It takes both zones, and
    // the one out of view counts as occupied at once.
    void nextWindowInAnotherActivity_holdsTheZoneOutOfView()
    {
        const QString home = QStringLiteral("home");
        const QString work = QStringLiteral("work");
        World world;
        QVERIFY(world.start());
        world.enterActivity(home);
        const PhosphorZones::Layout* const layout = world.addColumns(2);
        const QStringList zones{layout->zones().at(0)->id().toString(), layout->zones().at(1)->id().toString()};
        world.useAllModes(layout);
        world.assignModes(layout->id().toString());
        const QString closed = QStringLiteral("mover-2");
        const QString closedId = kAppId + QLatin1Char('|') + closed;
        world.tracker()->setWindowMetadata(closed, kAppId, kAppId, QStringLiteral("Mover"), QString(), 101, 1, home,
                                           static_cast<int>(PhosphorProtocol::WindowType::Normal),
                                           {{QString(MetaKey::VirtualDesktops), QVariantList{1, 2}}});
        world.tracker()->setFrameGeometry(closedId, 100, 100, 800, 600);
        for (const int desktop : {2, 1}) {
            world.showDesktop(desktop);
            world.runtime->snapService()->windowSnapped(closedId, zones.at(desktop - 1), kScreen);
            settle();
        }
        world.tracker()->windowClosed(closedId, kScreen);
        settle();
        world.enterActivity(work);
        world.pushWindow(1, false, {1, 2}, false, false, work);
        QVERIFY(world.restoreWindow());
        const auto* const state = static_cast<const PhosphorSnapEngine::SnapState*>(
            std::as_const(*world.tracker()->snapEngine()).stateForContext(kScreen, 2, work));
        QVERIFY(state);
        QCOMPARE(state->zonesForWindow(kWindowId), QStringList{zones.at(1)});
    }

    // The window goes to another screen while the host does not run. The desktop of its zone shows before the prune,
    // and does not pull the window back. The record is not lost by that: the prune and the restore judge it.
    void windowThatWentToAnotherScreen_isNotPulledBack_data()
    {
        QTest::addColumn<bool>("isMinimized");
        QTest::newRow("in view") << false;
        QTest::newRow("minimized") << true;
    }
    void windowThatWentToAnotherScreen_isNotPulledBack()
    {
        QFETCH(bool, isMinimized);
        const QString second = kScreen + QStringLiteral("/DP-2");
        QString snapping;
        for (const bool isFirst : {true, false}) {
            World world;
            QVERIFY(world.start());
            const QString first = world.screens->connectSameModel();
            settle();
            if (isFirst) {
                snapping = world.addColumns(2)->id().toString();
            }
            const PhosphorZones::Layout* const layout =
                world.runtime->layoutManager()->layoutById(QUuid::fromString(snapping));
            world.useAllModes(layout);
            for (const QString& screen : {first, second}) {
                world.tracker()->seedScreenDesktop(screen, isFirst ? 1 : 2);
                for (const int desktop : {1, 2}) {
                    world.runtime->layoutManager()->assignLayoutById(screen, desktop, QString(), snapping);
                }
            }
            settle();
            if (isFirst) {
                world.pushWindow(1, false, {});
                world.runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(1)->id().toString(), first);
                settle();
                QCOMPARE(world.tracker()->service()->zonesForWindow(kWindowId).size(), 1);
                continue;
            }
            world.pushWindow(1, isMinimized, {});
            world.tracker()->setFrameGeometry(kWindowId, 2660, 100, 800, 600);
            const QList<QRect> frames = world.framesDuring([&] {
                world.runtime->virtualDesktopManager()->updateScreenDesktop(first, 1);
            });
            QCOMPARE(frames, QList<QRect>{});
            QCOMPARE(world.tracker()->service()->zonesForWindow(kWindowId), QStringList{});
            const auto isLive = [&world] {
                const auto record = world.tracker()->service()->placementStore().peekExact(kWindowId);
                return record
                    && record->slotFor(PhosphorEngine::WindowPlacement::snapEngineId()).state
                    == PhosphorEngine::WindowPlacement::stateSnapped();
            };
            QVERIFY(isLive());
            world.tracker()->pruneStaleWindows({kWindowId});
            QVERIFY(!isLive());
        }
    }

    // Desktop 1 goes, and the host tells the new desktop number of the window before the list of desktops is complete.
    // The window did not go to another desktop, so it keeps each of its places.
    void windowTellsItsNewNumberBeforeTheList_keepsItsPlaces_data()
    {
        QTest::addColumn<bool>("hasZoneOnTwo");
        QTest::newRow("a zone on desktop 3") << false;
        QTest::newRow("a zone on desktops 2 and 3") << true;
    }
    void windowTellsItsNewNumberBeforeTheList_keepsItsPlaces()
    {
        QFETCH(bool, hasZoneOnTwo);
        World world;
        QVERIFY(world.start());
        const PhosphorZones::Layout* const layout = world.addColumns(2);
        world.useAllModes(layout);
        world.assignModes(layout->id().toString());
        const QString zone = layout->zones().at(1)->id().toString();
        const QList<int> span = hasZoneOnTwo ? QList<int>{2, 3} : QList<int>{3};
        world.showDesktop(span.first());
        world.pushWindow(span.first(), false, span);
        for (const int desktop : span) {
            world.showDesktop(desktop);
            world.runtime->snapService()->windowSnapped(kWindowId, zone, kScreen);
            settle();
        }
        QHash<PhosphorEngine::DesktopContext, bool> zones;
        if (hasZoneOnTwo) {
            zones.insert({1, QString()}, false);
        }
        zones.insert({2, QString()}, false);

        qsizetype desktopsAtReport = 0;
        world.desktops->duringRemoval = [&] {
            desktopsAtReport = world.runtime->virtualDesktopManager()->desktopIds().size();
            world.pushWindow(hasZoneOnTwo ? 1 : 2, false, hasZoneOnTwo ? QList<int>{1, 2} : QList<int>{2});
        };
        QVERIFY(world.removeDesktop(1));
        settle();
        QCOMPARE(desktopsAtReport, 3);
        QCOMPARE(world.runtime->virtualDesktopManager()->desktopIds().size(), 2);

        QCOMPARE(world.snappingPlaces(), zones);
        for (auto it = zones.cbegin(); it != zones.cend(); ++it) {
            world.showDesktop(it.key().desktop);
            QCOMPARE(world.tracker()->service()->zonesForWindow(kWindowId), QStringList{zone});
        }
    }

    // The window goes to another desktop while the list of the desktops changes. Its zone goes along, also when its
    // desktop goes, and when the change ends with the same list or is given up.
    void windowMovesWhileTheListChanges_takesItsZoneAlong_data()
    {
        QTest::addColumn<int>("from");
        QTest::addColumn<int>("to"); ///< its new number
        QTest::addColumn<int>("removed"); ///< 0: the list stays the same, -1: it does not come
        QTest::addColumn<bool>("isFloat"); ///< of the user, in place of the zone
        QTest::newRow("desktop 1 goes") << 3 << 1 << 1 << false;
        QTest::newRow("the last desktop goes, with the window on it") << 3 << 2 << 3 << false;
        QTest::newRow("the last desktop goes, with a float on it") << 3 << 2 << 3 << true;
        QTest::newRow("the middle desktop goes, with the window on it") << 2 << 1 << 2 << false;
        QTest::newRow("the list stays the same") << 3 << 2 << 0 << false;
        QTest::newRow("the list does not come") << 3 << 2 << -1 << false;
    }
    void windowMovesWhileTheListChanges_takesItsZoneAlong()
    {
        QFETCH(int, from);
        QFETCH(int, to);
        QFETCH(int, removed);
        QFETCH(bool, isFloat);
        World world;
        QVERIFY(world.start());
        const PhosphorZones::Layout* const layout = world.addColumns(2);
        world.useAllModes(layout);
        world.assignModes(layout->id().toString());
        const QString zone = layout->zones().at(1)->id().toString();
        world.showDesktop(from);
        world.pushWindow(from);
        world.runtime->snapService()->windowSnapped(kWindowId, zone, kScreen);
        if (isFloat) {
            world.tracker()->setWindowFloating(kWindowId, true);
        }
        settle();
        if (removed > 0) {
            qsizetype desktopsAtReport = 0;
            world.desktops->duringRemoval = [&] {
                desktopsAtReport = world.runtime->virtualDesktopManager()->desktopIds().size();
                world.pushWindow(to);
            };
            QVERIFY(world.removeDesktop(removed));
            QCOMPARE(desktopsAtReport, 3);
        } else {
            QSignalSpy settled(world.runtime->virtualDesktopManager(),
                               &PhosphorWorkspaces::VirtualDesktopManager::desktopListChangeSettled);
            world.desktops->failReads = true;
            Q_EMIT world.desktops->desktopDataChanged(desktopId(2), 0, QString());
            world.pushWindow(to);
            QCOMPARE(settled.count(), 0);
            world.desktops->failReads = removed < 0;
            QTRY_COMPARE_WITH_TIMEOUT(settled.count(), 1, 10000);
            world.desktops->failReads = false;
        }
        settle();
        QCOMPARE(world.snappingPlaces(), (QHash<PhosphorEngine::DesktopContext, bool>{{{to, QString()}, isFloat}}));
        world.showDesktop(to);
        QCOMPARE(world.tracker()->isWindowFloating(kWindowId), isFloat);
        if (!isFloat) {
            QCOMPARE(world.tracker()->service()->zonesForWindow(kWindowId), QStringList{zone});
        }
    }

    // The window has a zone on desktop 3. Desktop 1 goes while the program does not run, and the next start gets the
    // list of the desktops late. The host tells the window, now on desktop 2, when the program is ready.
    void firstListComesLate_keepsTheZone_data()
    {
        QTest::addColumn<bool>("isLate");
        QTest::newRow("the list is there at the start") << false;
        QTest::newRow("the list comes late") << true;
    }
    void firstListComesLate_keepsTheZone()
    {
        QFETCH(bool, isLate);
        QString snapping;
        for (const bool isFirst : {true, false}) {
            World world(kScreen, isFirst ? 3 : 2);
            if (!isFirst) {
                world.desktops->startWith({2, 3});
                world.desktops->failReads = isLate;
                world.desktops->holdReads = isLate;
            }
            bool isReady = false;
            QVERIFY(world.runtime->init());
            connect(world.runtime->layoutService(), &PhosphorEngineRuntime::LayoutService::daemonReady,
                    world.runtime.get(), [&isReady] {
                        QVERIFY(!isReady);
                        isReady = true;
                    });
            world.runtime->start();
            world.started = true;
            if (isFirst) {
                snapping = world.addColumns(2)->id().toString();
            }
            const PhosphorZones::Layout* const layout =
                world.runtime->layoutManager()->layoutById(QUuid::fromString(snapping));
            const QString zone = layout->zones().at(1)->id().toString();
            world.useAllModes(layout);
            world.assignModes(snapping);
            if (isFirst) {
                QVERIFY(isReady);
                world.pushWindow(3);
                world.showDesktop(3);
                world.runtime->snapService()->windowSnapped(kWindowId, zone, kScreen);
                settle();
                continue;
            }
            if (isLate) {
                QVERIFY(world.runtime->virtualDesktopManager()->desktopIds().isEmpty());
                settle();
                QVERIFY(!isReady);
                world.desktops->failReads = false;
                world.desktops->answerHeldReads();
            }
            QTRY_VERIFY(isReady);
            QCOMPARE(world.runtime->virtualDesktopManager()->desktopIds().size(), 2);
            world.pushWindow(2);
            world.restoreWindow(PhosphorEngine::RestoreReason::DaemonRestartSweep);
            world.showDesktop(2);
            QCOMPARE(world.snappingPlaces(), (QHash<PhosphorEngine::DesktopContext, bool>{{{2, QString()}, false}}));
            QCOMPARE(world.tracker()->service()->zonesForWindow(kWindowId), QStringList{zone});
        }
    }

    void firstListDoesNotCome_theProgramIsReadyInTheEnd()
    {
        World world(kScreen, 2);
        world.desktops->failReads = true;
        QVERIFY(world.runtime->init());
        QSignalSpy ready(world.runtime->layoutService(), &PhosphorEngineRuntime::LayoutService::daemonReady);
        world.runtime->start();
        world.started = true;
        QCOMPARE(ready.count(), 0);
        QTRY_COMPARE(ready.count(), 1);
        QVERIFY(world.runtime->virtualDesktopManager()->desktopIds().isEmpty());
    }

    void stopBeforeTheFirstList_isNotReady()
    {
        World world(kScreen, 2);
        world.desktops->failReads = true;
        QVERIFY(world.runtime->init());
        QSignalSpy ready(world.runtime->layoutService(), &PhosphorEngineRuntime::LayoutService::daemonReady);
        QSignalSpy settled(world.runtime->virtualDesktopManager(),
                           &PhosphorWorkspaces::VirtualDesktopManager::firstListSettled);
        world.runtime->start();
        world.runtime->stop();
        QTRY_COMPARE(settled.count(), 1);
        QCOMPARE(ready.count(), 0);
    }

    // Without the restore to zones, a window opens on a desktop that tiles. Its zone on the other desktop does not come
    // back when that one shows. A float of the user does.
    void windowThatOpensOnATilingDesktop_getsNoZoneWithoutTheSetting_data()
    {
        QTest::addColumn<bool>("isFloat");
        QTest::newRow("a zone") << false;
        QTest::newRow("a float") << true;
    }
    void windowThatOpensOnATilingDesktop_getsNoZoneWithoutTheSetting()
    {
        QFETCH(bool, isFloat);
        auto world = std::make_unique<World>();
        const QString snapping = world->startWithTwoPlaces(false, isFloat);
        QVERIFY(!snapping.isEmpty());
        world.reset();
        world = std::make_unique<World>();
        QVERIFY(world->start());
        world->useAllModes(world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping)))
            ->setRestoreWindowsToZonesOnLogin(false);
        world->assignModes(snapping);
        world->assignFirst(QStringLiteral("autotile:bsp"));
        world->pushWindow(1, false, {1, 2});
        QVERIFY(!world->restoreWindow());
        world->showDesktop(2);
        QCOMPARE(world->tracker()->isWindowFloating(kWindowId), isFloat);
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), QStringList{});
    }

    // The desktop shows with another layout after a restart, and gets its layout back before the restore of the window.
    void placeWhoseLayoutReturnsBeforeTheRestore_shows()
    {
        auto world = std::make_unique<World>();
        const QString snapping = world->startWithTwoPlaces(false, false);
        QVERIFY(!snapping.isEmpty());
        world.reset();
        world = std::make_unique<World>();
        QVERIFY(world->start());
        const PhosphorZones::Layout* const layout =
            world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping));
        const QStringList zones{layout->zones().at(0)->id().toString(), layout->zones().at(1)->id().toString()};
        world->useAllModes(layout);
        world->assignModes(snapping);
        world->assignFirst(world->addColumns(3)->id().toString());
        world->pushWindow(1, false, {1, 2});
        world->showDesktop(3);
        world->showDesktop(1);
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), QStringList{});
        world->assignFirst(snapping);
        world->restoreWindow(PhosphorEngine::RestoreReason::DaemonRestartSweep);
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), QStringList{zones.at(0)});
        world->showDesktop(2);
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), QStringList{zones.at(1)});
    }

    // While the host does not run, desktop 2 gets another layout, and the window goes from desktops 1 and 2 to 2 and 3.
    // The place of desktop 1 goes along to 3 only. The one of desktop 2 waits for its layout.
    void placeWithoutItsLayout_isNotOverwrittenByAMove()
    {
        auto world = std::make_unique<World>();
        const QString snapping = world->startWithTwoPlaces(false, false);
        QVERIFY(!snapping.isEmpty());
        world.reset();
        world = std::make_unique<World>();
        QVERIFY(world->start());
        const PhosphorZones::Layout* const layout =
            world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping));
        const QStringList zones{layout->zones().at(0)->id().toString(), layout->zones().at(1)->id().toString()};
        world->useAllModes(layout);
        world->assignModes(snapping);
        world->runtime->layoutManager()->assignLayoutById(kScreen, 2, QString(), world->addColumns(3)->id().toString());
        settle();
        world->showDesktop(3);
        world->pushWindow(2, false, {2, 3});
        world->restoreWindow(PhosphorEngine::RestoreReason::DaemonRestartSweep);
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), QStringList{zones.at(0)});
        const auto record = world->tracker()->service()->placementStore().peekExact(kWindowId);
        QVERIFY(record);
        const auto place = record->slotFor(PhosphorEngine::WindowPlacement::snapEngineId())
                               .placeIn(PhosphorEngine::DesktopContext{2, QString()});
        QVERIFY(place);
        QCOMPARE(place->zoneIds, QStringList{zones.at(1)});
    }

    // The window floats, and goes to another desktop or activity while the host does not run. The float goes along, and
    // with it the one who made it.
    void floatThatMovedWithoutTheHost_hasTheSameOrigin_data()
    {
        QTest::addColumn<int>("desktop");
        QTest::addColumn<QString>("activity");
        QTest::addColumn<bool>("isDrag");
        for (const bool isDrag : {false, true}) {
            const char* const origin = isDrag ? "a drag" : "a command";
            QTest::addRow("another desktop, %s", origin) << 2 << QStringLiteral("home") << isDrag;
            QTest::addRow("another activity, %s", origin) << 1 << QStringLiteral("work") << isDrag;
        }
    }
    void floatThatMovedWithoutTheHost_hasTheSameOrigin()
    {
        QFETCH(int, desktop);
        QFETCH(QString, activity);
        QFETCH(bool, isDrag);
        auto world = std::make_unique<World>();
        QVERIFY(world->start());
        world->enterActivity(QStringLiteral("home"));
        const PhosphorZones::Layout* const layout = world->addColumns(2);
        const QString snapping = layout->id().toString();
        world->useAllModes(layout);
        world->assignModes(snapping);
        world->pushWindow(1, false, {}, false, false, QStringLiteral("home"));
        world->runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(1)->id().toString(), kScreen);
        settle();
        if (isDrag) {
            world->tracker()->notifyDragOutUnsnap(kWindowId);
        } else {
            world->tracker()->setWindowFloating(kWindowId, true);
        }
        settle();
        world.reset();
        world = std::make_unique<World>();
        QVERIFY(world->start());
        world->enterActivity(activity);
        world->useAllModes(world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping)));
        world->assignModes(snapping);
        world->showDesktop(desktop);
        world->pushWindow(desktop, false, {}, false, false, activity);
        QVERIFY(!world->restoreWindow());
        QVERIFY(world->tracker()->isWindowFloating(kWindowId));
        QCOMPARE(world->tracker()->snapEngine()->isUserFloat(kWindowId), !isDrag);
    }

    // The window floats on desktop 2, which snaps. The record names desktop 1, which tiles, because that one showed
    // last. The float still goes along.
    void floatOfADesktopOutOfViewThatMovedWithoutTheHost_goesAlong()
    {
        auto world = std::make_unique<World>();
        QVERIFY(world->start());
        const PhosphorZones::Layout* const layout = world->addColumns(2);
        const QString snapping = layout->id().toString();
        const QString tiling = QStringLiteral("autotile:bsp");
        world->useAllModes(layout);
        world->assignModes(snapping);
        world->assignFirst(tiling);
        world->pushWindow(1, false, {1, 2});
        world->showDesktop(2);
        world->runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(1)->id().toString(), kScreen);
        settle();
        world->tracker()->setWindowFloating(kWindowId, true);
        settle();
        world->showDesktop(1);
        world->openWindow();
        world->tracker()->captureWindowPlacement(kWindowId);
        QCOMPARE(world->tracker()->service()->placementStore().peekExact(kWindowId)->virtualDesktop, 1);
        world.reset();
        world = std::make_unique<World>();
        QVERIFY(world->start());
        world->useAllModes(world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping)));
        world->assignModes(snapping);
        world->assignFirst(tiling);
        world->showDesktop(3);
        world->pushWindow(3);
        QVERIFY(!world->restoreWindow());
        QVERIFY(world->tracker()->isWindowFloating(kWindowId));
        QVERIFY(world->tracker()->snapEngine()->isUserFloat(kWindowId));
    }

    // The host did not know the activity when it saved the place. The desktop of the place tiles, so the place stays
    // there, also when the activity is known after the restart. From a desktop that snaps, it goes along.
    void placeWithoutAnActivityThatMovedWithoutTheHost_asksTheMode_data()
    {
        QTest::addColumn<bool>("isFloat");
        QTest::addColumn<bool>("isTiling");
        for (const bool isFloat : {false, true}) {
            QTest::addRow("%s, from a desktop that snaps", isFloat ? "float" : "zone") << isFloat << false;
        }
    }
    void placeWithoutAnActivityThatMovedWithoutTheHost_asksTheMode()
    {
        QFETCH(bool, isFloat);
        QFETCH(bool, isTiling);
        const QString home = QStringLiteral("home");
        const QString tiling = QStringLiteral("autotile:bsp");
        auto world = std::make_unique<World>();
        QVERIFY(world->start());
        const PhosphorZones::Layout* const layout = world->addColumns(2);
        const QString snapping = layout->id().toString();
        const QString zone = layout->zones().at(1)->id().toString();
        world->useAllModes(layout);
        world->assignModes(snapping);
        world->pushWindow();
        world->runtime->snapService()->windowSnapped(kWindowId, zone, kScreen);
        settle();
        if (isFloat) {
            world->tracker()->setWindowFloating(kWindowId, true);
            settle();
        }
        if (isTiling) {
            world->assignFirst(tiling);
        }
        world.reset();
        world = std::make_unique<World>();
        world->activities->setActivities({home});
        world->activities->enter(home);
        QVERIFY(world->start());
        world->useAllModes(world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping)));
        world->assignModes(snapping);
        if (isTiling) {
            world->assignFirst(tiling);
        }
        world->showDesktop(2);
        world->pushWindow(2, false, {}, false, false, home);
        QCOMPARE(world->restoreWindow(), !isFloat && !isTiling);
        QCOMPARE(world->tracker()->isWindowFloating(kWindowId), isFloat && !isTiling);
    }

    // The first place was saved before an activity was known, and the next one with the activity. The newer one goes
    // along.
    void newerPlaceWithAnActivity_goesAlongAndNotTheOneWithout()
    {
        const QString home = QStringLiteral("home");
        QString snapping;
        QStringList zones;
        for (const int start : {0, 1, 2}) {
            auto world = std::make_unique<World>();
            if (start > 0) {
                world->activities->setActivities({home});
                world->activities->enter(home);
            }
            QVERIFY(world->start());
            if (start == 0) {
                const PhosphorZones::Layout* const layout = world->addColumns(2);
                snapping = layout->id().toString();
                zones = {layout->zones().at(0)->id().toString(), layout->zones().at(1)->id().toString()};
            }
            world->useAllModes(world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping)));
            world->assignModes(snapping);
            if (start == 2) {
                world->showDesktop(2);
                world->pushWindow(2, false, {}, false, false, home);
                QVERIFY(world->restoreWindow());
                QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), QStringList{zones.at(1)});
                return;
            }
            world->pushWindow(1, false, {}, false, false, start == 0 ? QString() : home);
            world->restoreWindow();
            world->runtime->snapService()->windowSnapped(kWindowId, zones.at(start), kScreen);
            settle();
        }
    }

    // Another engine took the window, so its place in snapping ended. The record keeps an empty entry, which gives the
    // window neither a zone nor a float.
    void placeThatEnded_givesNoFloatAfterARestart_data()
    {
        QTest::addColumn<int>("desktop");
        QTest::newRow("on the same desktop") << 1;
        QTest::newRow("on another desktop") << 2;
    }
    void placeThatEnded_givesNoFloatAfterARestart()
    {
        QFETCH(int, desktop);
        auto world = std::make_unique<World>();
        QVERIFY(world->start());
        const PhosphorZones::Layout* const layout = world->addColumns(2);
        const QString snapping = layout->id().toString();
        world->useAllModes(layout);
        world->assignModes(snapping);
        world->pushWindow();
        world->tracker()->service()->recordFreeGeometry(kWindowId, kScreen, QRect(300, 200, 640, 480), true);
        world->runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(1)->id().toString(), kScreen);
        settle();
        // As a move to a desktop with another mode does it.
        world->tracker()->snapEngine()->handoffRelease(kWindowId);
        world->tracker()->service()->releaseEngineSlot(kWindowId, PhosphorEngine::WindowPlacement::snapEngineId());
        world.reset();
        world = std::make_unique<World>();
        QVERIFY(world->start());
        world->useAllModes(world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping)));
        world->assignModes(snapping);
        world->showDesktop(desktop);
        world->pushWindow(desktop);
        QVERIFY(!world->restoreWindow());
        QVERIFY(!world->tracker()->isWindowFloating(kWindowId));
    }

    // The window goes to several new contexts while the host does not run. Each one gets the place, as in a move that
    // the host sees, whichever shows first.
    void windowThatMovedToSeveralContexts_hasItsPlaceInEach_data()
    {
        QTest::addColumn<bool>("isFloat");
        QTest::addColumn<QList<int>>("desktops");
        QTest::addColumn<int>("first");
        for (const bool isFloat : {false, true}) {
            const char* const place = isFloat ? "float" : "zone";
            QTest::addRow("%s, to two desktops", place) << isFloat << QList{2, 3} << 2;
            QTest::addRow("%s, to two desktops, the last one shows first", place) << isFloat << QList{2, 3} << 3;
            QTest::addRow("%s, to two desktops, none of them shows first", place) << isFloat << QList{2, 3} << 1;
        }
    }
    void windowThatMovedToSeveralContexts_hasItsPlaceInEach()
    {
        QFETCH(bool, isFloat);
        QFETCH(QList<int>, desktops);
        QFETCH(int, first);
        auto world = std::make_unique<World>();
        QVERIFY(world->start());
        const PhosphorZones::Layout* const layout = world->addColumns(2);
        const QString snapping = layout->id().toString();
        const QString zone = layout->zones().at(1)->id().toString();
        world->useAllModes(layout);
        world->assignModes(snapping);
        world->pushWindow();
        world->runtime->snapService()->windowSnapped(kWindowId, zone, kScreen);
        settle();
        if (isFloat) {
            world->tracker()->setWindowFloating(kWindowId, true);
            settle();
        }
        world.reset();
        world = std::make_unique<World>();
        QVERIFY(world->start());
        world->useAllModes(world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping)));
        world->assignModes(snapping);
        world->showDesktop(first);
        world->pushWindow(desktops.first(), false, desktops);
        world->restoreWindow();
        for (const int desktop : {first, 2, 3}) {
            world->showDesktop(desktop);
            if (desktops.contains(desktop)) {
                QCOMPARE(world->tracker()->isWindowFloating(kWindowId), isFloat);
                QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId),
                         isFloat ? QStringList{} : QStringList{zone});
            }
        }
    }

    // The window has a zone on two desktops of one activity, and goes to the other activity while the host does not
    // run. It has each zone on its desktop there.
    void windowThatChangedItsActivityWithoutTheHost_hasEachZone()
    {
        const QString home = QStringLiteral("home");
        const QString work = QStringLiteral("work");
        auto world = std::make_unique<World>();
        QVERIFY(world->start());
        world->activities->setActivities({home, work});
        world->enterActivity(home);
        const PhosphorZones::Layout* const layout = world->addColumns(2);
        const QString snapping = layout->id().toString();
        const QStringList zones{layout->zones().at(0)->id().toString(), layout->zones().at(1)->id().toString()};
        world->useAllModes(layout);
        world->assignModes(snapping);
        world->pushWindow(1, false, {1, 2}, false, false, home);
        for (const int desktop : {1, 2}) {
            world->showDesktop(desktop);
            world->runtime->snapService()->windowSnapped(kWindowId, zones.at(desktop - 1), kScreen);
            settle();
        }
        world.reset();
        world = std::make_unique<World>();
        world->activities->setActivities({home, work});
        world->activities->enter(work);
        QVERIFY(world->start());
        world->useAllModes(world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping)));
        world->assignModes(snapping);
        world->pushWindow(1, false, {1, 2}, false, false, work);
        world->restoreWindow();
        for (const int desktop : {1, 2}) {
            world->showDesktop(desktop);
            QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), QStringList{zones.at(desktop - 1)});
        }
    }

    // The window is in all activities, with another zone in each. It goes to another desktop while the host does not
    // run. It has the zone of each activity there.
    void windowOfAllActivitiesThatMovedWithoutTheHost_hasEachZone_data()
    {
        QTest::addColumn<bool>("isKnownLater");
        QTest::newRow("the activity is known at the start") << false;
        QTest::newRow("the activity is known after the restore") << true;
    }
    void windowOfAllActivitiesThatMovedWithoutTheHost_hasEachZone()
    {
        QFETCH(bool, isKnownLater);
        const QString home = QStringLiteral("home");
        const QString work = QStringLiteral("work");
        auto world = std::make_unique<World>();
        QVERIFY(world->start());
        world->activities->setActivities({home, work});
        world->enterActivity(home);
        const PhosphorZones::Layout* const layout = world->addColumns(2);
        const QString snapping = layout->id().toString();
        const QStringList zones{layout->zones().at(0)->id().toString(), layout->zones().at(1)->id().toString()};
        const QStringList activities{home, work};
        world->useAllModes(layout);
        world->assignModes(snapping);
        world->pushWindow();
        for (const int number : {0, 1}) {
            world->enterActivity(activities.at(number));
            world->runtime->snapService()->windowSnapped(kWindowId, zones.at(number), kScreen);
            settle();
        }
        world.reset();
        world = std::make_unique<World>();
        world->activities->setActivities(activities);
        if (!isKnownLater) {
            world->activities->enter(home);
        }
        QVERIFY(world->start());
        world->useAllModes(world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping)));
        world->assignModes(snapping);
        world->showDesktop(2);
        world->pushWindow(2);
        world->restoreWindow();
        for (const int number : {0, 1}) {
            world->enterActivity(activities.at(number));
            QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), QStringList{zones.at(number)});
        }
    }

    // The window goes to a desktop with another layout while the host does not run. It gets the zone in the same
    // position there.
    void windowThatMovedToAnotherLayoutWithoutTheHost_getsTheEquivalentZone()
    {
        auto world = std::make_unique<World>();
        QVERIFY(world->start());
        const PhosphorZones::Layout* const layout = world->addColumns(2);
        const PhosphorZones::Layout* const other = world->addColumns(3);
        const QString snapping = layout->id().toString();
        const QString second = other->id().toString();
        const QString equivalent = other->zones().at(1)->id().toString();
        const auto useBoth = [&] {
            world->useAllModes(world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping)));
            world->assignModes(snapping);
            world->runtime->layoutManager()->assignLayoutById(kScreen, 2, QString(), second);
            settle();
        };
        useBoth();
        world->pushWindow();
        world->runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(1)->id().toString(), kScreen);
        settle();
        world.reset();
        world = std::make_unique<World>();
        QVERIFY(world->start());
        useBoth();
        world->showDesktop(2);
        world->pushWindow(2);
        QVERIFY(world->restoreWindow());
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), QStringList{equivalent});
    }

    // The window has a zone on each of two desktops, and is minimized when the host stops. It has its zone after it.
    void minimizedWindowWithTwoPlaces_keepsItsZoneOverARestart_data()
    {
        QTest::addColumn<bool>("isShownBefore");
        QTest::newRow("still minimized at the start") << false;
        QTest::newRow("shown while the host does not run") << true;
    }
    void minimizedWindowWithTwoPlaces_keepsItsZoneOverARestart()
    {
        QFETCH(bool, isShownBefore);
        auto world = std::make_unique<World>();
        QVERIFY(world->start());
        const PhosphorZones::Layout* const layout = world->addColumns(2);
        const QString snapping = layout->id().toString();
        const QString zone = layout->zones().at(0)->id().toString();
        world->useAllModes(layout);
        world->assignModes(snapping);
        world->pushWindow(1, false, {1, 2});
        world->showDesktop(2);
        world->runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(1)->id().toString(), kScreen);
        settle();
        world->showDesktop(1);
        world->runtime->snapService()->windowSnapped(kWindowId, zone, kScreen);
        settle();
        world->pushWindow(1, true, {1, 2});
        world->tracker()->setWindowFloatingForScreen(kWindowId, kScreen, true);
        settle();
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), QStringList{});
        const PhosphorEngine::DesktopContext here{1, QString()};
        QCOMPARE(world->snappingPlaces().value(here, true), false);
        world.reset();
        world = std::make_unique<World>();
        QVERIFY(world->start());
        world->useAllModes(world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping)));
        world->assignModes(snapping);
        world->pushWindow(1, !isShownBefore, {1, 2});
        QVERIFY(world->restoreWindow());
        QCOMPARE(world->tracker()
                     ->service()
                     ->placementStore()
                     .peekExact(kWindowId)
                     ->slotFor(PhosphorEngine::WindowPlacement::snapEngineId())
                     .zonesIn(here),
                 QStringList{zone});
    }

    // The window has a zone or a float on one of its two desktops, and both were shown. While the host does not run,
    // the window leaves the desktop with the place for desktop 3. The place goes along, whichever desktop showed last.
    void placeOfOneOfTwoDesktopsThatMovedWithoutTheHost_goesAlong_data()
    {
        QTest::addColumn<bool>("isFloat");
        QTest::addColumn<int>("shownLast");
        QTest::addColumn<QList<int>>("desktops");
        for (const bool isFloat : {false, true}) {
            for (const int shownLast : {1, 2}) {
                const char* const place = isFloat ? "float" : "zone";
                QTest::addRow("%s, stays on the other desktop, %d shown last", place, shownLast)
                    << isFloat << shownLast << QList{1, 3};
                QTest::addRow("%s, leaves both desktops, %d shown last", place, shownLast)
                    << isFloat << shownLast << QList{3};
            }
        }
    }
    void placeOfOneOfTwoDesktopsThatMovedWithoutTheHost_goesAlong()
    {
        QFETCH(bool, isFloat);
        QFETCH(int, shownLast);
        QFETCH(QList<int>, desktops);
        auto world = std::make_unique<World>();
        QVERIFY(world->start());
        const PhosphorZones::Layout* const layout = world->addColumns(2);
        const QString snapping = layout->id().toString();
        const QString zone = layout->zones().at(1)->id().toString();
        world->useAllModes(layout);
        world->assignModes(snapping);
        world->pushWindow(1, false, {1, 2});
        world->showDesktop(2);
        world->runtime->snapService()->windowSnapped(kWindowId, zone, kScreen);
        settle();
        if (isFloat) {
            world->tracker()->setWindowFloating(kWindowId, true);
            settle();
        }
        world->showDesktop(1);
        world->showDesktop(shownLast);
        world->tracker()->captureWindowPlacement(kWindowId);
        QCOMPARE(world->tracker()->service()->placementStore().peekExact(kWindowId)->virtualDesktop, shownLast);
        world.reset();
        world = std::make_unique<World>();
        QVERIFY(world->start());
        world->useAllModes(world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping)));
        world->assignModes(snapping);
        world->showDesktop(3);
        world->pushWindow(desktops.first(), false, desktops);
        QCOMPARE(world->restoreWindow(), !isFloat);
        QCOMPARE(world->tracker()->isWindowFloating(kWindowId), isFloat);
        QCOMPARE(world->tracker()->snapEngine()->isUserFloat(kWindowId), isFloat);
        const auto* const state = static_cast<const PhosphorSnapEngine::SnapState*>(
            std::as_const(*world->tracker()->snapEngine()).stateForContext(kScreen, 3, QString()));
        QCOMPARE(state ? state->zonesForWindow(kWindowId) : QStringList{}, isFloat ? QStringList{} : QStringList{zone});
    }

    // The window has a zone on desktop 1 and none on desktop 2, which shows. After a restart it is free there, and no
    // float. The app's next window is a new one on this desktop, so it floats. Both get the position and size back.
    void freeWindowAfterARestart_getsItsFrameBack_data()
    {
        QTest::addColumn<bool>("isSameWindow");
        QTest::addColumn<bool>("isMoved");
        QTest::newRow("the same window, position and size") << true << true;
        QTest::newRow("the next window, position and size") << false << true;
        QTest::newRow("the next window, only the size") << false << false;
    }
    void freeWindowAfterARestart_getsItsFrameBack()
    {
        QFETCH(bool, isSameWindow);
        QFETCH(bool, isMoved);
        const QRect frame(300, 200, 640, 480);
        auto world = std::make_unique<World>();
        QVERIFY(world->start());
        const PhosphorZones::Layout* const layout = world->addColumns(2);
        const QString snapping = layout->id().toString();
        world->useAllModes(layout);
        world->assignModes(snapping);
        world->pushWindow(1, false, {1, 2});
        world->runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(1)->id().toString(), kScreen);
        settle();
        world->showDesktop(2);
        world->tracker()->setFrameGeometry(kWindowId, frame.x(), frame.y(), frame.width(), frame.height());
        settle();
        if (!isSameWindow) {
            world->tracker()->windowClosed(kWindowId, kScreen);
            settle();
        }
        world.reset();
        world = std::make_unique<World>();
        QVERIFY(world->start());
        world->runtime->settings()->setSnappingRestoreFloatedWindowsOnLogin(isMoved);
        world->useAllModes(world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping)));
        world->assignModes(snapping);
        world->showDesktop(2);
        const QString instance = isSameWindow ? kInstance : QStringLiteral("next");
        const QString id = kAppId + QLatin1Char('|') + instance;
        QSignalSpy moves(world->tracker()->snapEngine(), &PhosphorSnapEngine::SnapEngine::geometryRestoreRequested);
        QSignalSpy sizes(world->tracker()->snapEngine(), &PhosphorSnapEngine::SnapEngine::sizeRestoreRequested);
        QVariantMap extended;
        if (isSameWindow) {
            extended.insert(QString(MetaKey::VirtualDesktops), QVariantList{1, 2});
        }
        world->tracker()->setWindowMetadata(instance, kAppId, kAppId, QStringLiteral("Mover"), QString(), 100,
                                            isSameWindow ? 1 : 2, QString(),
                                            static_cast<int>(PhosphorProtocol::WindowType::Normal), extended);
        int x = 0;
        int y = 0;
        int width = 0;
        int height = 0;
        bool isSnapped = false;
        world->runtime->snapService()->resolveWindowRestore(id, kScreen, false, 0, x, y, width, height, isSnapped);
        settle();
        QVERIFY(!isSnapped);
        QCOMPARE(world->tracker()->snapEngine()->isFloating(id), !isSameWindow);
        QCOMPARE(moves.count(), isMoved ? 1 : 0);
        QCOMPARE(sizes.count(), isMoved ? 0 : 1);
        if (isMoved) {
            QCOMPARE(moves.first().at(1).toRect(), frame);
        } else {
            QCOMPARE(sizes.first().at(1).toSize(), frame.size());
        }
    }

    // The window has another zone on each desktop of an activity out of view. After a restart it goes to one more
    // desktop. The zone of the first desktop goes along, in each run.
    void zonesOutOfViewAfterARestart_goAlongInAFixedOrder()
    {
        const QString home = QStringLiteral("home");
        const QString work = QStringLiteral("work");
        QStringList zones;
        QString snapping;
        const QList<int> desktops{1, 2, 3, 4};
        auto world = std::make_unique<World>(kScreen, 5);
        const auto assign = [&] {
            for (const int desktop : {1, 2, 3, 4, 5}) {
                world->runtime->layoutManager()->assignLayoutById(kScreen, desktop, QString(), snapping);
            }
            settle();
        };
        QVERIFY(world->start());
        world->activities->setActivities({home, work});
        world->enterActivity(work);
        const PhosphorZones::Layout* const layout = world->addColumns(4);
        snapping = layout->id().toString();
        for (const PhosphorZones::Zone* const zone : layout->zones()) {
            zones.append(zone->id().toString());
        }
        world->useAllModes(layout);
        assign();
        world->pushWindow(1, false, desktops);
        for (const int desktop : desktops) {
            world->showDesktop(desktop);
            world->runtime->snapService()->windowSnapped(kWindowId, zones.at(desktop - 1), kScreen);
            settle();
        }
        world->showDesktop(1);
        world->enterActivity(home);
        world.reset();
        world = std::make_unique<World>(kScreen, 5);
        QVERIFY(world->start());
        world->activities->setActivities({home, work});
        world->enterActivity(home);
        world->useAllModes(world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping)));
        assign();
        world->pushWindow(1, false, desktops);
        QVERIFY(!world->restoreWindow());
        world->pushWindow(5);
        settle();
        world->showDesktop(5);
        world->enterActivity(work);
        QCOMPARE(world->tracker()->service()->zonesForWindow(kWindowId), QStringList{zones.constFirst()});
    }

    // The window has a zone on desktop 1 in two activities. After a restart, only the record knows the one of the
    // activity that was not shown. An unsnap or a float in the other activity must not take it away.
    void changeInAnotherActivity_keepsTheRecordedZone_data()
    {
        QTest::addColumn<bool>("isFloat");
        QTest::newRow("unsnap") << false;
        QTest::newRow("float") << true;
    }

    void changeInAnotherActivity_keepsTheRecordedZone()
    {
        QFETCH(bool, isFloat);
        const QString home = QStringLiteral("home");
        const QString work = QStringLiteral("work");
        QString snapping;
        auto world = std::make_unique<World>();
        const auto zone = [&](int number) {
            return world->runtime->layoutManager()
                ->layoutById(QUuid::fromString(snapping))
                ->zones()
                .at(number)
                ->id()
                .toString();
        };
        QVERIFY(world->start());
        snapping = world->addColumns(2)->id().toString();
        world->useAllModes(world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping)));
        world->assignModes(snapping);
        world->pushWindow(1, false, {1, 2});
        for (const auto& [activity, number] : {std::pair{work, 1}, std::pair{home, 0}}) {
            world->enterActivity(activity);
            settle();
            world->runtime->snapService()->windowSnapped(kWindowId, zone(number), kScreen);
            settle();
        }
        const PhosphorEngine::DesktopContext atHome{1, home};
        const PhosphorEngine::DesktopContext atWork{1, work};
        QVERIFY(world->snappingPlaces().contains(atHome));
        QVERIFY(world->snappingPlaces().contains(atWork));
        world.reset();
        world = std::make_unique<World>();
        QVERIFY(world->start());
        world->enterActivity(home);
        world->useAllModes(world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping)));
        world->assignModes(snapping);
        world->pushWindow(1, false, {1, 2});
        world->runtime->snapService()->windowSnapped(kWindowId, zone(0), kScreen);
        settle();
        QVERIFY(world->snappingPlaces().contains(atWork));
        if (isFloat) {
            world->tracker()->setWindowFloating(kWindowId, true);
        } else {
            world->runtime->snapService()->windowUnsnapped(kWindowId);
        }
        settle();
        QVERIFY(world->snappingPlaces().contains(atWork));
        QCOMPARE(world->snappingPlaces().contains(atHome), isFloat);

        // The zone of the other activity does not count here, also after one more restart.
        world.reset();
        world = std::make_unique<World>();
        QVERIFY(world->start());
        world->enterActivity(home);
        world->useAllModes(world->runtime->layoutManager()->layoutById(QUuid::fromString(snapping)));
        world->assignModes(snapping);
        QCOMPARE(world->snappingPlaces().contains(atHome), isFloat);
        QCOMPARE(world->snappingPlaces().value(atHome, false), isFloat);
        world->pushWindow(1, false, {1, 2});
        QVERIFY(!world->restoreWindow());
        QVERIFY(world->tracker()->service()->zonesForWindow(kWindowId).isEmpty());
        QVERIFY(world->snappingPlaces().contains(atWork));
    }

    // A minimized window closes on another screen than that of its record.
    void minimizedWindow_closesWithoutTheFloatsOfItsOldScreen()
    {
        for (const bool isOldScreen : {true, false}) {
            World world;
            QVERIFY(world.start());
            world.pushWindow(1, true);
            PhosphorEngine::WindowPlacement placement;
            placement.windowId = kWindowId;
            placement.appId = kAppId;
            placement.screenId = isOldScreen ? kScreen : QStringLiteral("Acme:DisplayB:1002");
            placement.virtualDesktop = 1;
            placement.freeGeometryByScreen.insert(placement.screenId, QRect(100, 100, 800, 600));
            PhosphorEngine::EngineSlot slot;
            slot.state = PhosphorEngine::WindowPlacement::stateFloating();
            slot.userFloat = true;
            slot.placeByContext = {{{1, QString()}, true}, {{2, QString()}, false}};
            const QString engine = PhosphorEngine::WindowPlacement::autotileEngineId();
            placement.engines.insert(engine, slot);
            PhosphorEngine::WindowPlacementStore& store = world.tracker()->service()->placementStore();
            QVERIFY(store.record(placement));
            world.tracker()->windowClosed(kWindowId, kScreen);
            const auto record = store.peekExact(kWindowId);
            QVERIFY(record);
            QCOMPARE(record->screenId, kScreen);
            QCOMPARE(record->slotFor(engine).placeByContext.isEmpty(), !isOldScreen);
        }
    }

    // The policy goes off while a window is minimized, before that takes effect, or in the grace of the restore. The
    // window gets its place back when it is shown again, and the next minimize floats nothing.
    void minimizePolicy_offLeavesNoFloat_data()
    {
        QTest::addColumn<QString>("mode");
        QTest::addColumn<QString>("when");
        for (const char* const when : {"debounce", "minimized", "grace", "minimized again in the grace"}) {
            QTest::addRow("snaps, %s", when) << QString() << QString::fromLatin1(when);
        }
    }

    void minimizePolicy_offLeavesNoFloat()
    {
        QFETCH(QString, mode);
        QFETCH(QString, when);
        World world;
        QVERIFY(world.start());
        const PhosphorZones::Layout* const layout = world.addColumns(2);
        world.useAllModes(layout);
        const bool isDebounce = when == QLatin1String("debounce");
        world.tracker()->setMinimizeFloatPolicy(true, isDebounce ? kPolicyDelayMs : 0, kPolicyDelayMs);
        if (!mode.isEmpty()) {
            world.runtime->layoutManager()->assignLayoutById(kScreen, 1, QString(), mode);
            settle();
        }
        world.pushWindow();
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        if (mode.isEmpty()) {
            world.runtime->snapService()->windowSnapped(kWindowId, layout->zones().at(1)->id().toString(), kScreen);
        }
        settle();
        const auto floats = [&world] {
            return world.tracker()->isWindowFloating(kWindowId);
        };
        QVERIFY(!floats());

        world.pushWindow(1, true);
        QCOMPARE(floats(), !isDebounce);
        if (when.contains(QLatin1String("grace"))) {
            world.pushWindow(1, false);
            QVERIFY(floats());
        }
        world.tracker()->setMinimizeFloatPolicy(false, 0, kPolicyDelayMs);
        if (when == QLatin1String("minimized again in the grace")) {
            world.pushWindow(1, true);
        }
        waitForPolicy();
        if (isDebounce) {
            QVERIFY2(!floats(), "a minimize that waited must not start after the policy went off");
        }
        world.pushWindow(1, false);
        waitForPolicy();
        QVERIFY(!floats());
        QVERIFY(!world.tracker()->service()->isSuspensionFloat(kWindowId));
        const PhosphorEngine::PlacementEngineBase* engine = world.tracker()->snapEngine();
        if (!mode.isEmpty()) {
            engine = mode == QLatin1String("scrolling:")
                ? static_cast<const PhosphorEngine::PlacementEngineBase*>(world.runtime->scrollEngine())
                : world.runtime->autotileEngine();
        }
        QVERIFY(engine->isWindowTracked(kWindowId));
        if (mode.isEmpty()) {
            QCOMPARE(world.tracker()->service()->zoneForWindow(kWindowId), layout->zones().at(1)->id().toString());
        }

        world.pushWindow(1, true);
        waitForPolicy();
        QVERIFY(!floats());
    }

    // A minimized window gives its space away in each case, and gets its place back when it is shown again. Only a
    // float that a client asks for in the meantime stays.
    void minimizePolicy_givesThePlaceBack_data()
    {
        QTest::addColumn<QString>("mode");
        QTest::addColumn<QString>("when");
        for (const char* const when :
             {"full screen", "out of view", "the user ends its float", "a client toggles its float",
              "a client ends its float", "a client snaps it", "a client floats it"}) {
            QTest::addRow("snaps, %s", when) << QString() << QString::fromLatin1(when);
        }
    }

    void minimizePolicy_givesThePlaceBack()
    {
        QFETCH(QString, mode);
        QFETCH(QString, when);
        World world;
        QVERIFY(world.start());
        const PhosphorZones::Layout* const layout = world.addColumns(2);
        world.useAllModes(layout);
        world.tracker()->setMinimizeFloatPolicy(true, 0, 0);
        const auto show = [&world](int desktop) {
            world.runtime->virtualDesktopManager()->updateScreenDesktop(kScreen, desktop);
            settle();
        };
        const PhosphorEngine::PlacementEngineBase* engine = world.tracker()->snapEngine();
        if (!mode.isEmpty()) {
            world.runtime->layoutManager()->assignLayoutById(kScreen, 2, QString(), mode);
            engine = mode == QLatin1String("scrolling:")
                ? static_cast<const PhosphorEngine::PlacementEngineBase*>(world.runtime->scrollEngine())
                : world.runtime->autotileEngine();
        }
        show(2);
        world.pushWindow(2);
        world.runtime->tilingService()->windowOpened(kWindowId, kScreen, 0, 0);
        const QString zoneId = layout->zones().at(1)->id().toString();
        if (mode.isEmpty()) {
            world.runtime->snapService()->windowSnapped(kWindowId, zoneId, kScreen);
        }
        settle();
        const auto hasPlace = [&] {
            const PhosphorEngine::IPlacementState* const state = engine->stateForContext(kScreen, 2, QString());
            return state && state->containsWindow(kWindowId) && !state->isFloating(kWindowId);
        };
        QVERIFY(hasPlace());

        const bool isFullscreen = when == QLatin1String("full screen");
        if (isFullscreen) {
            world.pushWindow(2, false, {}, false, true);
            QVERIFY(hasPlace());
        } else if (when == QLatin1String("out of view")) {
            show(1);
        }
        world.pushWindow(2, true, {}, false, isFullscreen);
        settle();
        if (when == QLatin1String("out of view")) {
            show(2);
        } else if (when == QLatin1String("the user ends its float")) {
            world.tracker()->setWindowFloating(kWindowId, true);
            world.tracker()->setWindowFloating(kWindowId, false);
            settle();
        } else if (when == QLatin1String("a client toggles its float")) {
            world.runtime->snapService()->toggleFloatForWindow(kWindowId, kScreen);
            settle();
        } else if (when == QLatin1String("a client ends its float")) {
            world.runtime->snapService()->setWindowFloat(kWindowId, false);
            settle();
        } else if (when == QLatin1String("a client snaps it")) {
            world.runtime->snapService()->moveWindowToZoneOnScreen(kWindowId, zoneId, kScreen);
            settle();
        } else if (when == QLatin1String("a client floats it")) {
            world.runtime->snapService()->setWindowFloat(kWindowId, true);
            settle();
        }
        QVERIFY(!hasPlace());

        world.pushWindow(2, false, {}, false, isFullscreen);
        settle();
        if (when == QLatin1String("a client floats it")) {
            QVERIFY(!hasPlace());
            QVERIFY(world.tracker()->isWindowFloating(kWindowId));
            QVERIFY(!world.tracker()->service()->isSuspensionFloat(kWindowId));
            return;
        }
        QVERIFY(hasPlace());
        QVERIFY(!world.tracker()->service()->isSuspensionFloat(kWindowId));
        if (mode.isEmpty()) {
            QCOMPARE(world.tracker()->service()->zoneForWindow(kWindowId), zoneId);
        }
    }

    // Between the compositor's first signal of a change and its commit, the
    // daemon numbers everything by the old list. A screen report in the new
    // numbering waits for the commit, so a move decided from a screen's
    // desktop names the desktop that the screen showed.
    void moveDuringAPendingChange_usesTheOldNumbering()
    {
        World world;
        QVERIFY(world.start());
        world.pushWindow();
        PhosphorWorkspaces::VirtualDesktopManager* vdm = world.runtime->virtualDesktopManager();
        vdm->updateScreenDesktop(kScreen, 3);

        // desktop-1 is going: desktop-2 and desktop-3 are at positions 0 and
        // 1 now, and the read that commits the change has no answer yet. The
        // compositor reports the screen on desktop-3 in the new numbering.
        world.desktops->holdReads = true;
        Q_EMIT world.desktops->desktopDataChanged(desktopId(2), 0, QString());
        Q_EMIT world.desktops->desktopDataChanged(desktopId(3), 1, QString());
        QCoreApplication::processEvents();
        vdm->updateScreenDesktop(kScreen, 2);
        QCOMPARE(vdm->currentDesktopForScreen(kScreen), 3);

        QSignalSpy moves(world.tracker(), &WindowTracker::windowWorkspaceMoveRequested);
        world.tracker()->moveWindowToDesktop(kWindowId, vdm->currentDesktopForScreen(kScreen));
        Move move;
        TAKE_ONLY_MOVE(moves, move);
        QCOMPARE(move.desktopId, desktopId(3));
    }

    // A change that the manager gives up keeps the screen report it held:
    // the report is in the compositor's numbering, which the next commit
    // brings in. If the abandon put it in the mirror, the next commit's map
    // would move it a second time.
    void abandonedChange_keepsTheHeldReportForTheNextCommit()
    {
        World world;
        QVERIFY(world.start());
        PhosphorWorkspaces::VirtualDesktopManager* vdm = world.runtime->virtualDesktopManager();
        vdm->updateScreenDesktop(kScreen, 1);
        QSignalSpy settled(vdm, &PhosphorWorkspaces::VirtualDesktopManager::desktopListChangeSettled);

        world.desktops->failReads = true;
        Q_EMIT world.desktops->desktopDataChanged(desktopId(2), 0, QString());
        vdm->updateScreenDesktop(kScreen, 2); // desktop-3, in the new numbering
        QTRY_COMPARE_WITH_TIMEOUT(settled.count(), 1, 10000);
        QCOMPARE(vdm->currentDesktopForScreen(kScreen), 1);
        // A report after the change was given up is in the compositor's
        // numbering too: desktop-3 again. The read it starts fails too, so
        // the report stays held.
        const int readsBefore = world.desktops->reads;
        vdm->updateScreenDesktop(kScreen, 2);
        QCOMPARE(world.desktops->reads, readsBefore + 1);
        QCOMPARE(vdm->currentDesktopForScreen(kScreen), 1);

        world.desktops->failReads = false;
        QVERIFY(world.removeDesktop(1));
        QCOMPARE(vdm->desktopIds(), QStringList({desktopId(2), desktopId(3)}));
        QCOMPARE(vdm->currentDesktopForScreen(kScreen), 2); // desktop-3
    }

    // After a change was given up, a report starts a read, and the commit of
    // that read applies the report. No desktop signal has to come.
    void abandonedChange_aReportStartsTheReadThatReleasesIt()
    {
        World world;
        QVERIFY(world.start());
        PhosphorWorkspaces::VirtualDesktopManager* vdm = world.runtime->virtualDesktopManager();
        vdm->updateScreenDesktop(kScreen, 1);
        QSignalSpy settled(vdm, &PhosphorWorkspaces::VirtualDesktopManager::desktopListChangeSettled);

        world.desktops->failReads = true;
        Q_EMIT world.desktops->desktopDataChanged(desktopId(2), 0, QString());
        QTRY_COMPARE_WITH_TIMEOUT(settled.count(), 1, 10000);

        world.desktops->failReads = false;
        const int readsBefore = world.desktops->reads;
        vdm->updateScreenDesktop(kScreen, 3);
        QCOMPARE(world.desktops->reads, readsBefore + 1); // held, so it asked for a read
        QCOMPARE(vdm->currentDesktopForScreen(kScreen), 3);
    }

    // A RouteToDesktop rule moves an opening window by the id of the desktop
    // it names.
    void routeToDesktop_namesTheDesktopById()
    {
        World world;
        QVERIFY(world.start());
        QVERIFY(world.addRule(PhosphorEngineRules::ActionType::RouteToDesktop,
                              {{QString(PhosphorEngineRules::ActionParam::TargetDesktop), 3}}));
        world.pushWindow();

        QSignalSpy moves(world.tracker(), &WindowTracker::windowWorkspaceMoveRequested);
        QVERIFY(world.tracker()->applyOpenDesktopRouting(kWindowId, kScreen));
        Move move;
        TAKE_ONLY_MOVE(moves, move);
        QCOMPARE(move.desktopId, desktopId(3));
        QCOMPARE(move.desktop, 3);
        QCOMPARE(world.tracker()->placementZonesByRule(kWindowId, kScreen).targetDesktop, 3);

        // desktop-3 is number 2 now. The re-announce moves nothing, and the
        // snap placement goes to desktop-3 at its new number, not to the
        // rule's number, which no desktop holds now.
        QVERIFY(world.removeDesktop(1));
        moves.clear();
        QVERIFY(world.tracker()->applyOpenDesktopRouting(kWindowId, kScreen));
        QCOMPARE(moves.count(), 0);
        QCOMPARE(world.tracker()->placementZonesByRule(kWindowId, kScreen).targetDesktop, 2);

        // desktop-3 goes too. The window went to the desktop that took its
        // place, so the latched route names no desktop.
        QVERIFY(world.removeDesktop(3));
        QVERIFY(world.tracker()->applyOpenDesktopRouting(kWindowId, kScreen));
        QCOMPARE(moves.count(), 0);
        QCOMPARE(world.tracker()->placementZonesByRule(kWindowId, kScreen).targetDesktop, 0);
    }

    // The routing verdict of an open is latched until the window closes, and
    // a re-announce publishes it again. After a renumber it must name the same
    // desktop, at its new number.
    void latchedOpenRoute_followsItsDesktopThroughARenumber()
    {
        World world;
        QVERIFY(world.start());
        // A declared workspace realized on desktop 3 of the screen.
        world.tracker()->setWorkspaceRouteResolver(
            [](const QString&, const QString&, const QString&, bool, QString* ownerScreen) {
                if (ownerScreen) {
                    *ownerScreen = kScreen;
                }
                return 3;
            });
        QVERIFY(
            world.addRule(PhosphorEngineRules::ActionType::RouteToWorkspace,
                          {{QString(PhosphorEngineRules::ActionParam::TargetWorkspaceName), QStringLiteral("Mail")}}));
        world.pushWindow();

        QVERIFY(world.tracker()->applyOpenDesktopRouting(kWindowId, kScreen));
        QCOMPARE(world.tracker()->placementZonesByRule(kWindowId, kScreen).targetDesktop, 3);

        // desktop-3 is number 2 now. The re-announce moves nothing and
        // publishes the latched verdict again.
        QVERIFY(world.removeDesktop());
        QSignalSpy moves(world.tracker(), &WindowTracker::windowWorkspaceMoveRequested);
        QVERIFY(world.tracker()->applyOpenDesktopRouting(kWindowId, kScreen));
        QCOMPARE(moves.count(), 0);
        QCOMPARE(world.tracker()->placementZonesByRule(kWindowId, kScreen).targetDesktop, 2);
    }

    // The rules editor, a client or a new rule file can change the mode of a desktop out of view, or turn it off. A map
    // of that desktop reads it again only when a signal names the screen, because the states of the screens have only
    // the desktops in view.
    void ruleEditForAHiddenDesktop_isAnnounced()
    {
        namespace Bridge = PhosphorEngineRules::ContextRuleBridge;
        World world;
        QVERIFY(world.start());
        world.useAllModes(world.addColumns(2));
        PhosphorEngineRuntime::LayoutService* const layouts = world.runtime->layoutService();
        PhosphorEngineRuntime::RuleService* const rules = world.runtime->ruleService();
        settle();
        QCOMPARE(layouts->getModeForScreenDesktop(kScreen, 2), 0);

        QSignalSpy announced(layouts, &PhosphorEngineRuntime::LayoutService::screenLayoutChanged);
        const auto add = [rules](const PhosphorRules::Rule& rule) {
            return rules->addRule(QString::fromUtf8(QJsonDocument(rule.toJson()).toJson(QJsonDocument::Compact)));
        };
        const auto announcedDesktops = [&announced] {
            settle();
            QList<int> desktops;
            for (const QList<QVariant>& signal : std::as_const(announced)) {
                if (signal.at(0).toString() == kScreen) {
                    desktops.append(signal.at(2).toInt());
                }
            }
            announced.clear();
            return desktops;
        };

        const PhosphorRules::Rule off =
            Bridge::makeDisableRule(QStringLiteral("Off"), kScreen, 2, QString(), QStringLiteral("snapping"), 1000000);
        QVERIFY(add(off));
        QCOMPARE(announcedDesktops(), QList<int>{2});
        QCOMPARE(layouts->getModeForScreenDesktop(kScreen, 2), -1);
        QVERIFY(rules->removeRule(off.id.toString()));
        QCOMPARE(announcedDesktops(), QList<int>{2});
        QCOMPARE(layouts->getModeForScreenDesktop(kScreen, 2), 0);

        QVERIFY(
            add(Bridge::makeAssignmentRule(QStringLiteral("Tiles"), kScreen, 3, QString(), QStringLiteral("autotile"),
                                           QString(), QStringLiteral("bsp"), 1000000, QString())));
        QCOMPARE(announcedDesktops(), QList<int>{3});
        QCOMPARE(layouts->getModeForScreenDesktop(kScreen, 3), 1);

        // A desktop in view that goes off keeps its layout, so the signals for the layout in view do not tell it.
        QVERIFY(add(Bridge::makeDisableRule(QStringLiteral("Off"), kScreen, 1, QString(), QStringLiteral("snapping"),
                                            1000000)));
        QCOMPARE(announcedDesktops(), QList<int>{1});
        QCOMPARE(layouts->getModeForScreenDesktop(kScreen, 1), -1);

        // The template of a strip is its layout.
        PhosphorZones::ScrollingTemplate strip;
        strip.id = QUuid::createUuid();
        strip.name = QStringLiteral("Strip");
        strip.columns = {{0.6, 0}, {0.4, 1}};
        const QUuid stripId = world.runtime->layoutManager()->scrollingTemplateStore()->saveTemplate(strip);
        QVERIFY(!stripId.isNull());
        const auto scrolls = [](const QString& templateId) {
            return Bridge::makeAssignmentRule(QStringLiteral("Scrolls"), kScreen, 2, QString(),
                                              QStringLiteral("scrolling"), QString(), QString(), 1000000, templateId);
        };
        QVERIFY(add(scrolls(QString())));
        QCOMPARE(announcedDesktops(), QList<int>{2});
        QVERIFY(rules->updateRule(
            QString::fromUtf8(QJsonDocument(scrolls(stripId.toString()).toJson()).toJson(QJsonDocument::Compact))));
        QCOMPARE(announcedDesktops(), QList<int>{2});

        // A rule that moves to another desktop changes both.
        PhosphorRules::Rule moved = scrolls(stripId.toString());
        moved.match = Bridge::makeContextMatch(kScreen, 3, QString());
        QVERIFY(rules->updateRule(QString::fromUtf8(QJsonDocument(moved.toJson()).toJson(QJsonDocument::Compact))));
        QList<int> both = announcedDesktops();
        std::ranges::sort(both);
        QCOMPARE(both, (QList<int>{2, 3}));

        // The assignment tells about its own desktop, so an edit at the same time tells only about the other one.
        QVERIFY(rules->removeRule(Bridge::assignmentRuleIdFor(kScreen, 3, QString()).toString()));
        world.runtime->layoutManager()->assignLayoutById(kScreen, 2, QString(), QStringLiteral("autotile:bsp"));
        both = announcedDesktops();
        std::ranges::sort(both);
        QCOMPARE(both, (QList<int>{2, 3}));
        QVERIFY(add(Bridge::makeDisableRule(QStringLiteral("Off"), kScreen, 2, QString(), QStringLiteral("snapping"),
                                            1000000)));
        world.runtime->layoutManager()->assignLayoutById(kScreen, 2, QString(), QStringLiteral("autotile:columns"));
        QCOMPARE(announcedDesktops(), QList<int>{2});

        // A rule for a window changes no desktop, also not one that is new.
        world.desktops->appendDesktopNow();
        QTRY_COMPARE(world.runtime->virtualDesktopManager()->desktopCount(), 4);
        settle();
        announced.clear();
        QVERIFY(world.addRule(PhosphorEngineRules::ActionType::Float, {}));
        QCOMPARE(announcedDesktops(), QList<int>());
    }

    // A monitor with no data has the name of its connector as its id. The names of a part of it then have the id of the
    // monitor too, and a rule for this part still names only this part.
    void ruleEditForAPartOfAMonitorWithNoData_namesOnlyThisPart()
    {
        const QString connector = QStringLiteral("WL-1");
        QVERIFY(QGuiApplication::primaryScreen());
        QCOMPARE(QGuiApplication::primaryScreen()->name(), connector);
        World world(connector);
        QVERIFY(world.start());
        world.useAllModes(world.addColumns(2));
        QVERIFY(world.runtime->settings()->setVirtualScreenConfig(connector, twoParts(connector)));
        const QString left = connector + QStringLiteral("/vs:0"), right = connector + QStringLiteral("/vs:1");
        QTRY_COMPARE(world.runtime->screenManager()->effectiveScreenIds(), (QStringList{left, right}));
        QVERIFY(PhosphorScreens::ScreenIdentity::variantsFor(left).contains(connector));
        settle();

        QSignalSpy announced(world.runtime->layoutService(),
                             &PhosphorEngineRuntime::LayoutService::screenLayoutChanged);
        const auto edit = [&world, &announced](const QString& screenId, int desktop) {
            announced.clear();
            const PhosphorRules::Rule off = PhosphorEngineRules::ContextRuleBridge::makeDisableRule(
                QStringLiteral("Off"), screenId, desktop, QString(), QStringLiteral("snapping"), 1000000);
            world.runtime->ruleService()->addRule(
                QString::fromUtf8(QJsonDocument(off.toJson()).toJson(QJsonDocument::Compact)));
            settle();
            QStringList screens;
            for (const QList<QVariant>& signal : std::as_const(announced)) {
                screens.append(signal.at(0).toString());
            }
            screens.sort();
            return screens;
        };
        QCOMPARE(edit(left, 2), QStringList{left});
        QCOMPARE(edit(connector, 3), (QStringList{left, right}));
    }

    // A choice of a mode writes the assignment and the "off" lists. A client gets one signal for both, and it reads the
    // end of them. A choice that writes nothing sends none.
    void modeChoiceForAHiddenDesktop_isAnnouncedOnce()
    {
        using Mode = PhosphorZones::AssignmentEntry::Mode;
        World world;
        QVERIFY(world.start());
        PhosphorEngineRuntime::Settings* const settings = world.useAllModes(world.addColumns(2));
        PhosphorEngineRuntime::LayoutService* const layouts = world.runtime->layoutService();
        const auto turnOff = [settings] {
            return std::ranges::all_of(std::array{Mode::Snapping, Mode::Autotile, Mode::Scrolling}, [&](Mode mode) {
                return settings->setDisabledDesktops(mode, {kScreen + QStringLiteral("/3")});
            });
        };
        QStringList announced;
        connect(layouts, &PhosphorEngineRuntime::LayoutService::screenLayoutChanged, this,
                [&](const QString& screenId, const QString& layoutId, int desktop) {
                    const bool isOff = settings->isDesktopDisabled(Mode::Autotile, kScreen, 3)
                        || settings->isDesktopDisabled(Mode::Scrolling, kScreen, 3);
                    announced.append(QStringLiteral("%1/%2 %3%4")
                                         .arg(screenId)
                                         .arg(desktop)
                                         .arg(layoutId)
                                         .arg(isOff ? QStringLiteral(" off") : QString()));
                });
        const auto choose = [&](Mode mode) {
            settle();
            announced.clear();
            const bool isChosen = layouts->chooseMode(kScreen, 3, QString(), static_cast<int>(mode)).has_value();
            settle();
            return isChosen;
        };
        const auto once = [&] {
            return QStringList{kScreen + QStringLiteral("/3 ")
                               + world.runtime->layoutManager()->assignmentIdForScreen(kScreen, 3, QString())};
        };

        PhosphorZones::AssignmentEntry initial;
        initial.mode = Mode::Autotile;
        world.runtime->layoutManager()->setAssignmentEntryDirect(kScreen, 3, QString(), initial);
        QVERIFY(turnOff());
        QVERIFY(choose(Mode::Snapping));
        QCOMPARE(world.runtime->layoutManager()->modeForScreen(kScreen, 3, QString()), Mode::Snapping);
        QCOMPARE(announced, once()); // The assignment and the lists
        QVERIFY(turnOff());
        QVERIFY(choose(Mode::Snapping));
        QCOMPARE(announced, once()); // The lists only
        QVERIFY(choose(Mode::Snapping));
        QCOMPARE(announced, QStringList());
        QVERIFY(!choose(Mode::Autotile));
        QCOMPARE(announced, QStringList());
    }

    // An assignment of a monitor and an "off" entry with its connector apply to each part. The choice names each part
    // that changes, also one that it was not made for.
    void modeChoiceOnASplitMonitor_namesEachPartThatChanges()
    {
        using Mode = PhosphorZones::AssignmentEntry::Mode;
        const QString connector = QStringLiteral("WL-1");
        World world(connector);
        QVERIFY(world.start());
        PhosphorEngineRuntime::Settings* const settings = world.useAllModes(world.addColumns(2));
        QVERIFY(settings->setVirtualScreenConfig(connector, twoParts(connector)));
        const QString left = connector + QStringLiteral("/vs:0"), right = connector + QStringLiteral("/vs:1");
        QTRY_COMPARE(world.runtime->screenManager()->effectiveScreenIds(), (QStringList{left, right}));
        PhosphorEngineRuntime::LayoutService* const layouts = world.runtime->layoutService();
        const auto turnOff = [&] {
            return std::ranges::all_of(std::array{Mode::Snapping, Mode::Autotile, Mode::Scrolling}, [&](Mode mode) {
                return settings->setDisabledDesktops(mode, {connector + QStringLiteral("/3")})
                    && settings->isDesktopDisabled(mode, right, 3);
            });
        };
        const QSignalSpy announced(layouts, &PhosphorEngineRuntime::LayoutService::screenLayoutChanged);
        const auto choose = [&](const QString& screenId, Mode mode) {
            settle();
            const qsizetype first = announced.count();
            QStringList screens;
            if (!layouts->chooseMode(screenId, 3, QString(), static_cast<int>(mode))) {
                screens.append(QStringLiteral("refused"));
            }
            settle();
            for (const QList<QVariant>& signal : announced.sliced(first)) {
                screens.append(signal.at(0).toString());
            }
            screens.sort();
            return screens;
        };

        PhosphorZones::AssignmentEntry initial;
        initial.mode = Mode::Autotile;
        world.runtime->layoutManager()->setAssignmentEntryDirect(connector, 3, QString(), initial);
        QCOMPARE(choose(connector, Mode::Snapping), (QStringList{connector, left, right}));
        QCOMPARE(choose(connector, Mode::Snapping), QStringList());
        // The choice ends a switch of this session for all desktops, so there is a signal for desktop 0 too.
        PhosphorZones::LayoutRegistry::AssignmentUpdate session;
        session.screenId = connector;
        session.entry.mode = Mode::Autotile;
        world.runtime->layoutManager()->setSessionAssignmentEntries({session});
        QCOMPARE(world.runtime->layoutManager()->modeForScreen(right, 3, QString()), Mode::Autotile);
        QCOMPARE(choose(connector, Mode::Snapping), (QStringList{connector, connector, left, left, right, right}));
        QVERIFY(turnOff());
        QCOMPARE(choose(left, Mode::Snapping), (QStringList{left, right}));
        QVERIFY(!settings->isDesktopDisabled(Mode::Snapping, right, 3));
        // The left part has an assignment of its own now, and it comes on with the monitor.
        world.runtime->layoutManager()->setAssignmentEntryDirect(left, 3, QString(), initial);
        QVERIFY(turnOff());
        QCOMPARE(choose(connector, Mode::Snapping), (QStringList{connector, left, right}));
        QCOMPARE(world.runtime->layoutManager()->modeForScreen(left, 3, QString()), Mode::Autotile);
    }

    // The signal names the screens that exist: a rule can have no screen, or the monitor of virtual screens. An edit
    // during the save of a client is announced after that save.
    void ruleEditForAHiddenDesktop_namesEachScreen()
    {
        namespace Bridge = PhosphorEngineRules::ContextRuleBridge;
        using Contexts = QSet<QPair<QString, int>>;
        World world;
        QVERIFY(world.start());
        world.useAllModes(world.addColumns(2));
        PhosphorEngineRuntime::LayoutService* const layouts = world.runtime->layoutService();
        PhosphorEngineRuntime::RuleService* const rules = world.runtime->ruleService();
        settle();

        QSignalSpy signalsSent(layouts, &PhosphorEngineRuntime::LayoutService::screenLayoutChanged);
        const auto add = [rules](const PhosphorRules::Rule& rule) {
            return rules->addRule(QString::fromUtf8(QJsonDocument(rule.toJson()).toJson(QJsonDocument::Compact)));
        };
        const auto announced = [&signalsSent] {
            settle();
            Contexts contexts;
            for (const QList<QVariant>& signal : std::as_const(signalsSent)) {
                const QPair<QString, int> context(signal.at(0).toString(), signal.at(2).toInt());
                [&] {
                    QVERIFY2(!contexts.contains(context), "a context has two signals");
                }();
                contexts.insert(context);
            }
            signalsSent.clear();
            return contexts;
        };
        const auto off = [](const QString& screenId, int desktop) {
            return Bridge::makeDisableRule(QStringLiteral("Off"), screenId, desktop, QString(),
                                           QStringLiteral("snapping"), 1000000);
        };

        const QStringList screenIds = world.runtime->screenManager()->effectiveScreenIds();
        QVERIFY(screenIds.contains(kScreen));
        Contexts everyScreen;
        for (const QString& screenId : screenIds) {
            everyScreen.insert({screenId, 2});
        }
        QVERIFY(add(off(QString(), 2)));
        QCOMPARE(announced(), everyScreen);

        // A rule that takes the default layout away also changes the desktop.
        PhosphorRules::Rule noDefault = off(kScreen, 3);
        noDefault.id = QUuid::createUuid();
        PhosphorRules::RuleAction action;
        action.type = QString(PhosphorEngineRules::ActionType::DefaultLayoutAssignment);
        action.params.insert(QLatin1String("value"), false);
        noDefault.actions = {action};
        QVERIFY(add(noDefault));
        QCOMPARE(announced(), (Contexts{{kScreen, 3}}));

        layouts->setSaveBatchMode(true);
        QVERIFY(rules->removeRule(noDefault.id.toString()));
        QCOMPARE(announced(), Contexts{});
        layouts->setSaveBatchMode(false);
        QCOMPARE(announced(), (Contexts{{kScreen, 3}}));

        // An assignment of another activity does not apply now, so the last signal has the layout of the edited rule.
        PhosphorZones::LayoutRegistry* const registry = world.runtime->layoutManager();
        const QString here = registry->currentActivity();
        QVERIFY(add(Bridge::makeAssignmentRule(QStringLiteral("Tiles"), kScreen, 3, here, QStringLiteral("autotile"),
                                               QString(), QStringLiteral("bsp"), 1000000, QString())));
        registry->assignLayout(kScreen, 3, QStringLiteral("another-activity"), world.addColumns(3));
        settle();
        QVERIFY(!signalsSent.isEmpty());
        QCOMPARE(signalsSent.last().at(0).toString(), kScreen);
        QCOMPARE(signalsSent.last().at(2).toInt(), 3);
        QCOMPARE(signalsSent.last().at(1).toString(), registry->assignmentIdForScreen(kScreen, 3, here));

        // The end of a session switch of all desktops tells the layout with no activity. The last signal has the one
        // of the current activity.
        const QString work = QStringLiteral("work");
        registry->setCurrentActivity(work);
        registry->setSessionOnlyLayoutSwitchProvider([] {
            return true;
        });
        {
            const PhosphorZones::LayoutRegistry::LayoutSwitchScope layoutSwitch(registry);
            registry->assignLayoutById(kScreen, 0, QString(), QStringLiteral("autotile:columns"));
        }
        QVERIFY(registry->hasSessionAssignment(kScreen, 0, QString()));
        settle();
        signalsSent.clear();
        QVERIFY(add(Bridge::makeAssignmentRule(QStringLiteral("Tiles"), kScreen, 0, work, QStringLiteral("autotile"),
                                               QString(), QStringLiteral("bsp"), 1000000, QString())));
        settle();
        QVERIFY(!registry->hasSessionAssignment(kScreen, 0, QString()));
        QVERIFY(registry->assignmentIdForScreen(kScreen, 0, work)
                != registry->assignmentIdForScreen(kScreen, 0, QString()));
        QString last;
        for (const QList<QVariant>& signal : std::as_const(signalsSent)) {
            if (signal.at(0).toString() == kScreen && signal.at(2).toInt() == 0) {
                last = signal.at(1).toString();
            }
        }
        QCOMPARE(last, registry->assignmentIdForScreen(kScreen, 0, work));
        registry->setCurrentActivity(here);

        QVERIFY(world.runtime->settings()->setVirtualScreenConfig(kScreen, twoParts(kScreen)));
        QTRY_VERIFY(!world.runtime->screenManager()->effectiveScreenIds().contains(kScreen));
        settle();
        signalsSent.clear();
        QVERIFY(add(off(kScreen, 3)));
        QCOMPARE(announced(),
                 (Contexts{{kScreen + QStringLiteral("/vs:0"), 3}, {kScreen + QStringLiteral("/vs:1"), 3}}));
        QVERIFY(add(off(kScreen + QStringLiteral("/vs:0"), 2)));
        QCOMPARE(announced(), (Contexts{{kScreen + QStringLiteral("/vs:0"), 2}}));
    }

    // On a split monitor, a physical-only host answer keeps a tiled window on a live virtual screen.
    // A real move to the sibling virtual screen or a split/unsplit change releases the stale record.
    void tiledWindowPastEdgeOnVirtualScreen_usesHostScreenSafely_data()
    {
        QTest::addColumn<QString>("scenario");
        QTest::addColumn<bool>("useSecondVs");
        QTest::addColumn<bool>("expectKept");
        QTest::newRow("host reports exact vs:0, frame center on neighbor")
            << QStringLiteral("exact-vs-over-neighbor") << false << true;
        QTest::newRow("host reports exact vs:1, frame center on neighbor")
            << QStringLiteral("exact-vs-over-neighbor") << true << true;
        QTest::newRow("host reports physical output for vs:0, frame center on neighbor")
            << QStringLiteral("physical-over-neighbor") << false << true;
        QTest::newRow("host reports physical output for vs:1, frame center on neighbor")
            << QStringLiteral("physical-over-neighbor") << true << true;
        QTest::newRow("host reports connector alias vs:1, frame center on neighbor")
            << QStringLiteral("connector-alias-vs") << true << true;
        QTest::newRow("host reports physical output for vs:0, normal window moved to vs:1")
            << QStringLiteral("physical-moved-sibling") << false << false;
        QTest::newRow("host reports physical output for vs:1, normal window moved to vs:0")
            << QStringLiteral("physical-moved-sibling") << true << false;
        QTest::newRow("host reports physical output for vs:0, maximized window over vs:1")
            << QStringLiteral("physical-maximized-sibling") << false << true;
        QTest::newRow("host reports physical output for vs:1, maximized window over vs:0")
            << QStringLiteral("physical-maximized-sibling") << true << true;
        QTest::newRow("host reports sibling vs:1 explicitly") << QStringLiteral("explicit-sibling") << false << false;
        QTest::newRow("host reports sibling vs:0 explicitly") << QStringLiteral("explicit-sibling") << true << false;
        QTest::newRow("host reports neighboring physical monitor for vs:0")
            << QStringLiteral("neighbor-monitor") << false << false;
        QTest::newRow("host reports neighboring physical monitor for vs:1")
            << QStringLiteral("neighbor-monitor") << true << false;
        QTest::newRow("monitor split while daemon was down, frame center on neighbor")
            << QStringLiteral("split-during-downtime") << false << false;
        QTest::newRow("monitor unsplit while daemon was down, host reports stale vs:0")
            << QStringLiteral("unsplit-during-downtime") << false << false;
        QTest::newRow("monitor unsplit while daemon was down, host reports stale vs:1")
            << QStringLiteral("unsplit-during-downtime") << true << false;
    }
    void tiledWindowPastEdgeOnVirtualScreen_usesHostScreenSafely()
    {
        QFETCH(QString, scenario);
        QFETCH(bool, useSecondVs);
        QFETCH(bool, expectKept);

        const QString second = kScreen + QStringLiteral("/DP-2");
        const bool splitFirstSession = scenario != QLatin1String("split-during-downtime");
        const bool splitSecondSession = scenario != QLatin1String("unsplit-during-downtime");
        QString snapping;
        QString zone;

        for (const bool isFirst : {true, false}) {
            World world;
            QVERIFY(world.start());
            const QString first = world.screens->connectSameModel();
            const QString vsLeft = first + QStringLiteral("/vs:0");
            const QString vsRight = first + QStringLiteral("/vs:1");
            const QString primaryVs = useSecondVs ? vsRight : vsLeft;
            const QString siblingVs = useSecondVs ? vsLeft : vsRight;
            const QRect primaryFrame = useSecondVs ? QRect(1500, 100, 800, 600) : QRect(100, 100, 800, 600);
            const QRect siblingFrame = useSecondVs ? QRect(100, 100, 800, 600) : QRect(1500, 100, 800, 600);
            settle();
            const bool splitHere = isFirst ? splitFirstSession : splitSecondSession;
            if (splitHere) {
                QVERIFY(world.runtime->settings()->setVirtualScreenConfig(first, twoParts(first)));
                QTRY_VERIFY(world.runtime->screenManager()->effectiveScreenIds().contains(vsLeft));
                settle();
            } else if (!isFirst && splitFirstSession) {
                QVERIFY(world.runtime->settings()->setVirtualScreenConfig(first, {}));
                QTRY_VERIFY(world.runtime->screenManager()->effectiveScreenIds().contains(first));
                settle();
            }
            if (isFirst) {
                const PhosphorZones::Layout* const created = world.addColumns(2);
                snapping = created->id().toString();
                zone = created->zones().at(1)->id().toString();
            }
            const PhosphorZones::Layout* const layout =
                world.runtime->layoutManager()->layoutById(QUuid::fromString(snapping));
            world.useAllModes(layout);
            const QStringList firstScreens = splitHere ? QStringList{vsLeft, vsRight} : QStringList{first};
            for (const QString& screen : firstScreens + QStringList{second}) {
                world.tracker()->seedScreenDesktop(screen, isFirst ? 1 : 2);
                for (const int desktop : {1, 2}) {
                    world.runtime->layoutManager()->assignLayoutById(screen, desktop, QString(), snapping);
                }
            }
            const QString targetScreen = splitHere ? primaryVs : first;
            world.runtime->layoutManager()->assignLayoutById(targetScreen, 2, QString(),
                                                             QStringLiteral("autotile:bsp"));
            settle();
            if (isFirst) {
                world.frame = primaryFrame;
                world.pushWindow(1, false, {1, 2});
                world.runtime->snapService()->windowSnapped(kWindowId, zone, targetScreen);
                settle();
                QCOMPARE(world.tracker()->service()->zonesForWindow(kWindowId), QStringList{zone});
                continue;
            }

            QString hostScreen;
            QRect frame(2660, 100, 800, 600); // center on second ([2560, 0, 2560, 1440])
            bool maximized = false;
            if (scenario == QLatin1String("exact-vs-over-neighbor")) {
                hostScreen = primaryVs;
            } else if (scenario == QLatin1String("physical-over-neighbor")) {
                hostScreen = first;
            } else if (scenario == QLatin1String("connector-alias-vs")) {
                hostScreen = useSecondVs ? QStringLiteral("DP-1/vs:1") : QStringLiteral("DP-1/vs:0");
            } else if (scenario == QLatin1String("physical-moved-sibling")) {
                hostScreen = first;
                frame = siblingFrame;
            } else if (scenario == QLatin1String("physical-maximized-sibling")) {
                hostScreen = first;
                frame = siblingFrame;
                maximized = true;
            } else if (scenario == QLatin1String("explicit-sibling")) {
                hostScreen = siblingVs;
            } else if (scenario == QLatin1String("neighbor-monitor")) {
                hostScreen = second;
            } else if (scenario == QLatin1String("split-during-downtime")) {
                hostScreen = first;
            } else if (scenario == QLatin1String("unsplit-during-downtime")) {
                hostScreen = primaryVs;
            }

            if (scenario == QLatin1String("split-during-downtime")) {
                // Seed the persisted record as it stood before the split (live setVirtualScreenConfig migrates
                // records).
                auto record = world.tracker()->service()->placementStore().peekExact(kWindowId);
                QVERIFY(record.has_value());
                record->screenId = first;
                world.tracker()->service()->placementStore().record(*record);
            } else if (scenario == QLatin1String("unsplit-during-downtime")) {
                // Seed the persisted record as it stood before the unsplit (live unsplit migrates records).
                auto record = world.tracker()->service()->placementStore().peekExact(kWindowId);
                QVERIFY(record.has_value());
                record->screenId = primaryVs;
                world.tracker()->service()->placementStore().record(*record);
            }

            world.tracker()->setWindowScreenResolver([hostScreen](const QString& windowId) {
                return windowId == kWindowId ? hostScreen : QString();
            });
            world.frame = frame;
            world.pushWindow(2, false, {2, 1}, false, false, {}, {}, maximized);
            settle();
            world.tracker()->pruneStaleWindows({kWindowId});
            settle();

            const auto record = world.tracker()->service()->placementStore().peekExact(kWindowId);
            QVERIFY(record.has_value());
            const bool isSnapLive = record->slotFor(PhosphorEngine::WindowPlacement::snapEngineId()).state
                == PhosphorEngine::WindowPlacement::stateSnapped();
            QCOMPARE(isSnapLive, expectKept);

            if (maximized) {
                // Restore from maximized before visiting desktop 1 so the preserved virtual-screen zone can be
                // reclaimed.
                world.pushWindow(2, false, {2, 1}, false, false, {}, {}, false);
                settle();
            }
            world.runtime->virtualDesktopManager()->updateScreenDesktop(targetScreen, 1);
            settle();
            QCOMPARE(world.tracker()->service()->zonesForWindow(kWindowId),
                     expectKept ? QStringList{zone} : QStringList{});
        }
    }

    // Anti-regressions for host-reported screens across restart.
    // Closing a window drops its places, and changing desktops drops the left desktop's zone.
    // Floating targets the host screen, and an unframed moved window is released on prune.
    void tiledWindowPastEdgeOverRestart_antiRegressions()
    {
        const QString second = kScreen + QStringLiteral("/DP-2");
        const QString otherId = kAppId + QStringLiteral("|other-1");

        // 1. Closed window (absent from aliveWindowIds) leaves no old place behind even if resolver returns recorded
        // screen.
        {
            QString snapping;
            QString zone;
            for (const bool isFirst : {true, false}) {
                World world;
                QVERIFY(world.start());
                const QString first = world.screens->connectSameModel();
                settle();
                if (isFirst) {
                    const PhosphorZones::Layout* const created = world.addColumns(2);
                    snapping = created->id().toString();
                    zone = created->zones().at(1)->id().toString();
                }
                const PhosphorZones::Layout* const layout =
                    world.runtime->layoutManager()->layoutById(QUuid::fromString(snapping));
                world.useAllModes(layout);
                world.tracker()->seedScreenDesktop(first, isFirst ? 1 : 2);
                world.runtime->layoutManager()->assignLayoutById(first, 1, QString(), snapping);
                world.runtime->layoutManager()->assignLayoutById(first, 2, QString(), QStringLiteral("autotile:bsp"));
                settle();
                if (isFirst) {
                    world.pushWindow(1, false, {1, 2});
                    world.runtime->snapService()->windowSnapped(kWindowId, zone, first);
                    settle();
                    continue;
                }
                world.tracker()->setWindowScreenResolver([first](const QString&) {
                    return first;
                });
                world.tracker()->pruneStaleWindows({otherId});
                settle();
                world.runtime->virtualDesktopManager()->updateScreenDesktop(first, 1);
                settle();
                QCOMPARE(world.tracker()->service()->zonesForWindow(kWindowId), QStringList{});
            }
        }

        // 2. Window leaves desktop 1 (changes span from {1, 2} to {2, 3}) while its frame sits past the edge.
        //    Desktop 1's zone is dropped, and floating targets first.
        cleanup();
        init();
        {
            QString snapping;
            QString zone;
            for (const bool isFirst : {true, false}) {
                World world;
                QVERIFY(world.start());
                const QString first = world.screens->connectSameModel();
                settle();
                if (isFirst) {
                    const PhosphorZones::Layout* const created = world.addColumns(2);
                    snapping = created->id().toString();
                    zone = created->zones().at(1)->id().toString();
                }
                const PhosphorZones::Layout* const layout =
                    world.runtime->layoutManager()->layoutById(QUuid::fromString(snapping));
                world.useAllModes(layout);
                for (const int desktop : {1, 3}) {
                    world.runtime->layoutManager()->assignLayoutById(first, desktop, QString(), snapping);
                }
                world.runtime->layoutManager()->assignLayoutById(first, 2, QString(), QStringLiteral("autotile:bsp"));
                world.tracker()->seedScreenDesktop(first, isFirst ? 1 : 2);
                settle();
                if (isFirst) {
                    world.pushWindow(1, false, {1, 2});
                    world.runtime->snapService()->windowSnapped(kWindowId, zone, first);
                    settle();
                    continue;
                }
                world.tracker()->setWindowScreenResolver([first](const QString& windowId) {
                    return windowId == kWindowId ? first : QString();
                });
                world.frame = QRect(2660, 100, 800, 600);
                world.pushWindow(2, false, {2, 1});
                world.tracker()->pruneStaleWindows({kWindowId});
                settle();
                // User floats on desktop 1 after switching back: float lands on first, not second.
                world.runtime->virtualDesktopManager()->updateScreenDesktop(first, 1);
                settle();
                QCOMPARE(world.tracker()->service()->zonesForWindow(kWindowId), QStringList{zone});
                world.tracker()->setWindowFloating(kWindowId, true);
                settle();
                QVERIFY(world.tracker()->isWindowFloating(kWindowId));
                QCOMPARE(world.tracker()->service()->zonesForWindow(kWindowId), QStringList{});
                // Now unfloat, re-snap on desktop 1, return to desktop 2, and leave desktop 1 for desktop 3.
                world.tracker()->setWindowFloating(kWindowId, false);
                settle();
                world.runtime->snapService()->windowSnapped(kWindowId, zone, first);
                settle();
                world.runtime->virtualDesktopManager()->updateScreenDesktop(first, 2);
                settle();
                world.pushWindow(2, false, {2, 3});
                settle();
                world.runtime->virtualDesktopManager()->updateScreenDesktop(first, 1);
                settle();
                const auto* const desktop1State = static_cast<const PhosphorSnapEngine::SnapState*>(
                    std::as_const(*world.tracker()->snapEngine()).stateForContext(first, 1, QString()));
                QVERIFY(!desktop1State || !desktop1State->isWindowSnapped(kWindowId));
            }
        }

        // 3. Unframed live window whose host resolver reports a move to second is still released by pruneStaleWindows.
        cleanup();
        init();
        {
            QString snapping;
            QString zone;
            for (const bool isFirst : {true, false}) {
                World world;
                QVERIFY(world.start());
                const QString first = world.screens->connectSameModel();
                settle();
                if (isFirst) {
                    const PhosphorZones::Layout* const created = world.addColumns(2);
                    snapping = created->id().toString();
                    zone = created->zones().at(1)->id().toString();
                }
                const PhosphorZones::Layout* const layout =
                    world.runtime->layoutManager()->layoutById(QUuid::fromString(snapping));
                world.useAllModes(layout);
                world.tracker()->seedScreenDesktop(first, isFirst ? 1 : 2);
                world.runtime->layoutManager()->assignLayoutById(first, 1, QString(), snapping);
                world.runtime->layoutManager()->assignLayoutById(first, 2, QString(), QStringLiteral("autotile:bsp"));
                settle();
                if (isFirst) {
                    world.pushWindow(1, false, {1, 2});
                    world.runtime->snapService()->windowSnapped(kWindowId, zone, first);
                    settle();
                    continue;
                }
                world.tracker()->setWindowScreenResolver([second](const QString& windowId) {
                    return windowId == kWindowId ? second : QString();
                });
                // Deliberately do NOT call setFrameGeometry before pruneStaleWindows.
                world.tracker()->pruneStaleWindows({kWindowId});
                settle();
                const auto record = world.tracker()->service()->placementStore().peekExact(kWindowId);
                QVERIFY(record.has_value());
                QCOMPARE(record->slotFor(PhosphorEngine::WindowPlacement::snapEngineId()).state,
                         QString(PhosphorEngine::WindowPlacement::stateReleased()));
            }
        }
    }

    // Non-visit left-screen checks consult the host screen resolver first.
    // They fail closed when an unframed window on a split monitor only has a guessed physical screen.
    void leftScreenPredicateNonVisit_usesHostResolverAndFailsClosedOnUnframedSplit()
    {
        const QString second = kScreen + QStringLiteral("/DP-2");

        // 1. Desktop span change before desktop 1 is visited while the frame sits past the edge drops desktop 1's zone
        //    through takeRecordedPlaces (m_leftScreenPredicate(..., isVisit=false)).
        {
            QString snapping;
            QString zone;
            for (const bool isFirst : {true, false}) {
                World world;
                QVERIFY(world.start());
                const QString first = world.screens->connectSameModel();
                settle();
                if (isFirst) {
                    const PhosphorZones::Layout* const created = world.addColumns(2);
                    snapping = created->id().toString();
                    zone = created->zones().at(1)->id().toString();
                }
                const PhosphorZones::Layout* const layout =
                    world.runtime->layoutManager()->layoutById(QUuid::fromString(snapping));
                world.useAllModes(layout);
                for (const int desktop : {1, 3}) {
                    world.runtime->layoutManager()->assignLayoutById(first, desktop, QString(), snapping);
                }
                world.runtime->layoutManager()->assignLayoutById(first, 2, QString(), QStringLiteral("autotile:bsp"));
                world.tracker()->seedScreenDesktop(first, isFirst ? 1 : 2);
                settle();
                if (isFirst) {
                    world.pushWindow(1, false, {1, 2});
                    world.runtime->snapService()->windowSnapped(kWindowId, zone, first);
                    settle();
                    continue;
                }
                world.tracker()->setWindowScreenResolver([first](const QString& windowId) {
                    return windowId == kWindowId ? first : QString();
                });
                world.frame = QRect(2660, 100, 800, 600);
                world.pushWindow(2, false, {2, 1});
                world.tracker()->pruneStaleWindows({kWindowId});
                settle();
                // Change span from {2, 1} to {2, 3} BEFORE visiting desktop 1 so SnapEngine has no live hold yet.
                world.pushWindow(2, false, {2, 3});
                settle();
                // takeRecordedPlaces ran because m_leftScreenPredicate(..., isVisit=false) trusted the host screen
                // resolver: desktop 1's zone moved out of desktop 1 and carried to desktop 3.
                QVERIFY(!world.snappingPlaces().contains({1, QString()}));
                QVERIFY(world.snappingPlaces().contains({3, QString()}));
                world.runtime->virtualDesktopManager()->updateScreenDesktop(first, 1);
                settle();
                const auto* const desktop1State = static_cast<const PhosphorSnapEngine::SnapState*>(
                    std::as_const(*world.tracker()->snapEngine()).stateForContext(first, 1, QString()));
                QVERIFY(!desktop1State || !desktop1State->isWindowSnapped(kWindowId));
            }
        }

        // 2. Unframed window on a split monitor (vs:1).
        //    A physical-only host answer fails closed on reclaimWaitingZonesForContexts.
        //    An explicit vs:1 answer or a valid frame past the edge reclaims the zone.
        cleanup();
        init();
        {
            QString snapping;
            QString zone;
            for (const int phase : {0, 1, 2}) {
                World world;
                QVERIFY(world.start());
                const QString first = world.screens->connectSameModel();
                const QString vsLeft = first + QStringLiteral("/vs:0");
                const QString vsRight = first + QStringLiteral("/vs:1");
                settle();
                QVERIFY(world.runtime->settings()->setVirtualScreenConfig(first, twoParts(first)));
                QTRY_VERIFY(world.runtime->screenManager()->effectiveScreenIds().contains(vsRight));
                settle();
                if (phase == 0) {
                    const PhosphorZones::Layout* const created = world.addColumns(2);
                    snapping = created->id().toString();
                    zone = created->zones().at(1)->id().toString();
                }
                const PhosphorZones::Layout* const layout =
                    world.runtime->layoutManager()->layoutById(QUuid::fromString(snapping));
                world.useAllModes(layout);
                for (const QString& screen : {vsLeft, vsRight, second}) {
                    world.tracker()->seedScreenDesktop(screen, 1);
                    world.runtime->layoutManager()->assignLayoutById(screen, 1, QString(), snapping);
                }
                settle();
                if (phase == 0) {
                    world.frame = QRect(1500, 100, 800, 600);
                    world.pushWindow(1);
                    world.runtime->snapService()->windowSnapped(kWindowId, zone, vsRight);
                    settle();
                    QCOMPARE(world.tracker()->service()->zonesForWindow(kWindowId), QStringList{zone});
                    continue;
                }

                // Register metadata WITHOUT calling setFrameGeometry so the window starts unframed.
                QVariantMap extended;
                extended.insert(QString(MetaKey::IsMinimized), false);
                extended.insert(QString(MetaKey::IsFullscreen), false);
                world.tracker()->setWindowMetadata(kInstance, kAppId, kAppId, QStringLiteral("Mover"), QString(), 100,
                                                   1, QString(), static_cast<int>(PhosphorProtocol::WindowType::Normal),
                                                   extended);
                settle();

                const PhosphorEngine::PlacementStateKey vsRightKey{vsRight, 1, QString()};
                if (phase == 1) {
                    world.tracker()->setWindowScreenResolver([first](const QString& windowId) {
                        return windowId == kWindowId ? first : QString();
                    });
                    world.tracker()->snapEngine()->reclaimWaitingZonesForContexts({vsRightKey});
                    settle();
                    // Physical-only guess without a frame must fail closed and refuse reclaim.
                    QCOMPARE(world.tracker()->service()->zonesForWindow(kWindowId), QStringList{});

                    // Explicit virtual screen answer is not guessed and allows reclaim without a frame.
                    world.tracker()->setWindowScreenResolver([vsRight](const QString& windowId) {
                        return windowId == kWindowId ? vsRight : QString();
                    });
                    world.tracker()->snapEngine()->reclaimWaitingZonesForContexts({vsRightKey});
                    settle();
                    QCOMPARE(world.tracker()->service()->zonesForWindow(kWindowId), QStringList{zone});
                } else {
                    world.tracker()->setWindowScreenResolver([first](const QString& windowId) {
                        return windowId == kWindowId ? first : QString();
                    });
                    // Once a valid frame arrives (even past the edge onto second), reclaim proceeds.
                    world.tracker()->setFrameGeometry(kWindowId, 2660, 100, 800, 600);
                    world.tracker()->snapEngine()->reclaimWaitingZonesForContexts({vsRightKey});
                    settle();
                    QCOMPARE(world.tracker()->service()->zonesForWindow(kWindowId), QStringList{zone});
                }
            }
        }
    }

    // Connector-alias host answers resolve to the connected monitor.
    // Disconnected answers fall back to frame geometry.
    // An absent recorded output keeps its parked record even when the host reports another monitor.
    void hostScreenResolver_connectorAliasDisconnectedAndAbsentOutput()
    {
        // 1. Connector-alias answers ("DP-1" keeps zone, "DP-2" releases zone) and disconnected answer ("HDMI-9"
        //    falls back to frame center after restart).
        for (const auto& [hostAnswer, expectKept] :
             {std::pair{QStringLiteral("DP-1"), true}, std::pair{QStringLiteral("DP-2"), false},
              std::pair{QStringLiteral("HDMI-9"), false}}) {
            cleanup();
            init();
            QString snapping;
            QString zone;
            for (const bool isFirst : {true, false}) {
                World world;
                QVERIFY(world.start());
                const QString first = world.screens->connectSameModel();
                settle();
                if (isFirst) {
                    const PhosphorZones::Layout* const created = world.addColumns(2);
                    snapping = created->id().toString();
                    zone = created->zones().at(1)->id().toString();
                }
                const PhosphorZones::Layout* const layout =
                    world.runtime->layoutManager()->layoutById(QUuid::fromString(snapping));
                world.useAllModes(layout);
                world.tracker()->seedScreenDesktop(first, isFirst ? 1 : 2);
                world.runtime->layoutManager()->assignLayoutById(first, 1, QString(), snapping);
                world.runtime->layoutManager()->assignLayoutById(first, 2, QString(), QStringLiteral("autotile:bsp"));
                settle();
                if (isFirst) {
                    world.pushWindow(1, false, {1, 2});
                    world.runtime->snapService()->windowSnapped(kWindowId, zone, first);
                    settle();
                    continue;
                }
                world.tracker()->setWindowScreenResolver([hostAnswer](const QString& windowId) {
                    return windowId == kWindowId ? hostAnswer : QString();
                });
                world.frame = QRect(2660, 100, 800, 600);
                world.pushWindow(2, false, {2, 1});
                world.tracker()->pruneStaleWindows({kWindowId});
                settle();
                world.runtime->virtualDesktopManager()->updateScreenDesktop(first, 1);
                settle();
                QCOMPARE(world.tracker()->service()->zonesForWindow(kWindowId),
                         expectKept ? QStringList{zone} : QStringList{});
            }
        }

        // 2. Absent recorded output stays parked across restart even when the host resolver reports the window on
        //    another connected monitor.
        cleanup();
        init();
        {
            const QString otherMonitor = QStringLiteral("Acme:Other:2002");
            QString snapping;
            QString zone;
            for (const bool isFirst : {true, false}) {
                World world(isFirst ? kScreen : otherMonitor);
                QVERIFY(world.start());
                const QString screen = isFirst ? kScreen : otherMonitor;
                if (isFirst) {
                    const PhosphorZones::Layout* const created = world.addColumns(2);
                    snapping = created->id().toString();
                    zone = created->zones().at(1)->id().toString();
                }
                const PhosphorZones::Layout* const layout =
                    world.runtime->layoutManager()->layoutById(QUuid::fromString(snapping));
                world.useAllModes(layout);
                world.tracker()->seedScreenDesktop(screen, 1);
                world.runtime->layoutManager()->assignLayoutById(screen, 1, QString(), snapping);
                settle();
                if (isFirst) {
                    world.pushWindow(1);
                    world.runtime->snapService()->windowSnapped(kWindowId, zone, kScreen);
                    settle();
                    QCOMPARE(world.tracker()->service()->zonesForWindow(kWindowId), QStringList{zone});
                    continue;
                }
                world.tracker()->setWindowScreenResolver([otherMonitor](const QString& windowId) {
                    return windowId == kWindowId ? otherMonitor : QString();
                });
                world.pushWindow(1);
                world.tracker()->pruneStaleWindows({kWindowId});
                settle();
                const auto record = world.tracker()->service()->placementStore().peekExact(kWindowId);
                QVERIFY(record.has_value());
                QCOMPARE(record->screenId, kScreen);
                QCOMPARE(record->slotFor(PhosphorEngine::WindowPlacement::snapEngineId()).state,
                         QString(PhosphorEngine::WindowPlacement::stateSnapped()));
            }
        }
    }
};

PARTED_TEST_MAIN(TestDesktopIdMoves)
#include "test_desktop_id_moves.moc"
