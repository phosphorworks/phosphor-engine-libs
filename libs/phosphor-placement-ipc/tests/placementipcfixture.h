// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

// An engine without a display, with its targets on a socket and one client.

#include <PhosphorPlacementIpc/Names.h>
#include <PhosphorPlacementIpc/PlacementIpcHost.h>
#include <PhosphorPlacementIpc/PlacementTypes.h>

#include <PhosphorEngine/PlacementEngineBase.h>
#include <PhosphorEngineRules/ActionTypes.h>
#include <PhosphorEngineRules/ContextRuleBridge.h>
#include <PhosphorEngineRules/MatchFields.h>
#include <PhosphorEngineRules/Registration.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/ControlService.h>
#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/ISurfacePresentationHost.h>
#include <PhosphorEngineRuntime/IWorkspaceHost.h>
#include <PhosphorEngineRuntime/LayoutService.h>
#include <PhosphorEngineRuntime/RuleService.h>
#include <PhosphorEngineRuntime/ScrollingService.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/ScreenModeRouter.h>
#include <PhosphorEngineRuntime/SnapService.h>
#include <PhosphorEngineRuntime/TilingService.h>
#include <PhosphorEngineRuntime/WindowTracker.h>
#include <PhosphorIpc/IpcAccess.h>
#include <PhosphorIpc/IpcClient.h>
#include <PhosphorIpc/IpcRouter.h>
#include <PhosphorLayer/ILayerShellTransport.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorProtocol/ServiceConstants.h>
#include <PhosphorProtocol/WindowTypeEnum.h>
#include <PhosphorRules/FieldRegistry.h>
#include <PhosphorRules/MatchExpression.h>
#include <PhosphorRules/MatchTypes.h>
#include <PhosphorRules/Rule.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorScreens/IPhysicalScreenSource.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorScreens/VirtualScreen.h>
#include <PhosphorWorkspaces/IActivityBackend.h>
#include <PhosphorWorkspaces/IVirtualDesktopBackend.h>
#include <PhosphorZones/AssignmentEntry.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/Zone.h>

#include <QCoreApplication>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QLoggingCategory>
#include <QRect>
#include <QRegularExpression>
#include <QSet>
#include <QSignalSpy>
#include <QStringList>
#include <QTemporaryDir>
#include <QTest>
#include <QUuid>

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>

namespace PlacementIpcTest {

using namespace PhosphorPlacementIpc;
using PhosphorEngineRuntime::EngineRuntime;
using PhosphorIpc::IpcAccess;
using PhosphorIpc::IpcCallInfo;
using PhosphorIpc::IpcClient;
using PhosphorIpc::IpcReply;
using PhosphorIpc::IpcRouter;
using PhosphorScreens::IPhysicalScreenSource;
using PhosphorScreens::PhysicalScreen;

inline const QString kScreenA = QStringLiteral("Acme:DisplayA:1001");
inline const QString kScreenB = QStringLiteral("Acme:DisplayB:2002");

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

    void resizeScreen(const QString& name, const QRect& geometry)
    {
        for (PhysicalScreen& screen : m_screens) {
            if (screen.name == name) {
                screen.geometry = geometry;
                Q_EMIT screenGeometryChanged(screen);
                return;
            }
        }
    }

    /// No signal of this source tells the change.
    void renameSilently(qsizetype index, const QString& name)
    {
        m_screens[index].name = name;
    }

    void removeScreen(const QString& name)
    {
        for (int i = 0; i < m_screens.size(); ++i) {
            if (m_screens.at(i).name == name) {
                const PhysicalScreen screen = m_screens.takeAt(i);
                Q_EMIT screenRemoved(screen);
                return;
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

class FakeWorkspaceHost final : public PhosphorEngineRuntime::IWorkspaceHost
{
public:
    bool supportsDynamicWorkspaces() const override
    {
        return false;
    }
    bool runsOwnDynamicWorkspaces() const override
    {
        return isDynamic;
    }
    bool perOutputDesktopsConfigured() const override
    {
        return false;
    }
    bool perOutputDesktopsConsented() const override
    {
        return false;
    }
    bool enablePerOutputDesktops() override
    {
        return false;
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

    bool isDynamic = false;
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
        return m_names.value(activityId, activityId);
    }

    /// The interface has no signal for a new name.
    void renameActivity(const QString& activityId, const QString& name)
    {
        m_names.insert(activityId, name);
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
    QHash<QString, QString> m_names;
};

inline QJsonObject part(const QString& name, double x, double width)
{
    return {{QStringLiteral("name"), name}, {QStringLiteral("region"), rectToJson(QRectF(x, 0, width, 1))}};
}

inline QJsonArray halves()
{
    return {part(QStringLiteral("Left"), 0, 0.5), part(QStringLiteral("Right"), 0.5, 0.5)};
}

/// The reads of the engine while it lives, from the debug log.
class ReadCounter
{
public:
    ReadCounter()
    {
        s_parts.clear();
        QLoggingCategory::setFilterRules(QStringLiteral("org.phosphor.placementipc.reads.debug=true"));
        s_before = qInstallMessageHandler([](QtMsgType type, const QMessageLogContext& context, const QString& text) {
            if (QLatin1StringView(context.category) == QLatin1StringView("org.phosphor.placementipc.reads")) {
                s_parts.append(text.trimmed());
            } else if (s_before) {
                s_before(type, context, text);
            }
        });
    }
    ~ReadCounter()
    {
        qInstallMessageHandler(s_before);
        QLoggingCategory::setFilterRules(QString());
    }
    Q_DISABLE_COPY_MOVE(ReadCounter)

    QStringList& parts()
    {
        return s_parts;
    }

private:
    static inline QStringList s_parts;
    static inline QtMessageHandler s_before = nullptr;
};

inline const QString kNoFault = QStringLiteral("no error");

/// A path that refuses each write of the file, because a directory is in the place of
/// its lock file.
class RefusedWrites
{
public:
    explicit RefusedWrites(const QString& file)
        : m_lock(file + QStringLiteral(".lock"))
    {
        QFile::remove(m_lock);
        m_isReady = QDir().mkpath(m_lock);
    }
    ~RefusedWrites()
    {
        QDir().rmdir(m_lock);
    }
    Q_DISABLE_COPY_MOVE(RefusedWrites)
    bool isReady() const
    {
        return m_isReady;
    }

private:
    QString m_lock;
    bool m_isReady = false;
};

/// The base of a test. Each test function gets a new engine.
class Fixture : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        QVERIFY(m_dataDir.isValid());
        const QString algorithms = m_dataDir.path() + QStringLiteral("/phosphor-works/algorithms");
        QVERIFY(QDir().mkpath(algorithms));
        for (const QString& name : {QStringLiteral("/bsp.luau"), QStringLiteral("/columns.luau")}) {
            QVERIFY(QFile::copy(QStringLiteral(PHOSPHOR_ENGINE_DATA_DIR "/algorithms") + name, algorithms + name));
        }
        qputenv("XDG_DATA_DIRS", m_dataDir.path().toUtf8());
        PhosphorPaths::setAppDirectoryName(QStringLiteral("test-placement-ipc"));
        PhosphorEngineRules::registerAllActions(PhosphorRules::ActionRegistry::instance());
        PhosphorEngineRules::registerPlacementFields(PhosphorRules::FieldRegistry::instance());
    }

protected Q_SLOTS:
    void init()
    {
        m_dir = std::make_unique<QTemporaryDir>();
        QVERIFY(m_dir->isValid());
        for (const char* const name : {"CONFIG", "DATA", "STATE", "CACHE"}) {
            const QString path = QDir(m_dir->path()).filePath(QString::fromLatin1(name));
            QVERIFY(QDir().mkpath(path));
            const QByteArray variable = QByteArray("XDG_") + name + "_HOME";
            qputenv(variable.constData(), path.toUtf8());
        }

        EngineRuntime::Platform platform;
        platform.layerShell = std::make_unique<StubLayerShellTransport>();
        auto screens = std::make_unique<FakePhysicalScreenSource>(QVector<PhysicalScreen>{
            {.name = QStringLiteral("DP-1"),
             .identifier = kScreenA,
             .geometry = QRect(0, 0, 2560, 1440),
             .qscreen = nullptr},
            {.name = QStringLiteral("DP-2"),
             .identifier = kScreenB,
             .geometry = QRect(2560, 0, 1920, 1080),
             .qscreen = nullptr},
        });
        m_screens = screens.get();
        platform.physicalScreens = std::move(screens);
        auto desktops = std::make_unique<FakeVirtualDesktopBackend>(3);
        m_desktops = desktops.get();
        platform.desktops = std::move(desktops);
        auto activities =
            std::make_unique<FakeActivityBackend>(QStringList{QStringLiteral("work"), QStringLiteral("home")});
        m_activities = activities.get();
        platform.activities = std::move(activities);
        platform.useGeometrySensors = false;
        platform.presentation = presentation();
        platform.discoverModePlugins = true;
        platform.hostCapabilities = {QStringLiteral("zones"), QStringLiteral("tiling"), QStringLiteral("scrolling"),
                                     QStringLiteral("drag-insert")};
#ifdef PHOSPHOR_CORE_MODE_PLUGIN_DIR
        platform.pluginSearchDirs = {QStringLiteral(PHOSPHOR_CORE_MODE_PLUGIN_DIR)};
#else
        platform.modePlugins = EngineRuntime::defaultBuiltInModePlugins();
#endif
        m_runtime = std::make_unique<EngineRuntime>(std::move(platform));
        m_workspaceHost = {};
        m_runtime->setWorkspaceHost(&m_workspaceHost);
        QVERIFY(m_runtime->init());
        m_runtime->start();
        QCoreApplication::processEvents();

        m_host = std::make_unique<PlacementIpcHost>(m_runtime.get(), hostOptions());
        m_router = std::make_unique<IpcRouter>();
        m_router->setAccessCheck([this](const IpcCallInfo& call) {
            return m_host->hasTarget(call.target) ? m_host->checkAccess(call) : IpcAccess{};
        });
        QVERIFY(m_host->registerOn(*m_router));
        QVERIFY(m_router->start(m_dir->filePath(QStringLiteral("a.sock"))));
        m_host->setSessionLocked(false);
        m_client = std::make_unique<IpcClient>();
        QVERIFY(m_client->connectToServer(m_dir->filePath(QStringLiteral("a.sock"))));
        connect(m_client.get(), &IpcClient::eventReceived, this,
                [this](qint64, const QString& target, const QString& event, const QJsonArray& args) {
                    m_events.append({target + QLatin1Char('.') + event, args.at(0).toObject()});
                });
    }

    void cleanup()
    {
        m_client.reset();
        m_host.reset();
        m_router.reset();
        if (m_runtime) {
            m_runtime->stop();
        }
        m_runtime.reset();
        m_events.clear();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        m_dir.reset();
    }

protected:
    virtual HostOptions hostOptions()
    {
        return {.hostName = QStringLiteral("test"), .hostVersion = QStringLiteral("1.2")};
    }

    virtual std::unique_ptr<PhosphorEngineRuntime::ISurfacePresentationHost> presentation()
    {
        return {};
    }

    IpcReply call(const QString& target, const QString& function, const QJsonArray& args = {})
    {
        std::optional<IpcReply> answer;
        m_client->call(target, function, args, [&answer](const IpcReply& reply) {
            answer = reply;
        });
        if (!QTest::qWaitFor([&answer] {
                return answer.has_value();
            })) {
            // The callback must not write to it later.
            qFatal("no answer");
        }
        if (!answer->isError()) {
            compareWithTable(target, function, answer->result);
        }
        return *answer;
    }
    IpcReply call(QLatin1StringView target, const QString& function, const QJsonArray& args = {})
    {
        return call(QString(target), function, args);
    }
    /// Fails when the answer has not the fields and the types of the table.
    void compareWithTable(const QString& target, const QString& function, const QJsonValue& result)
    {
        // The description of these fields tells when they are missing.
        static const QSet<QString> sometimes{QStringLiteral("placement.window.desktops"),
                                             QStringLiteral("placement.windows.desktops"),
                                             QStringLiteral("screens.list.pixelSize"),
                                             QStringLiteral("screens.list.pixelSizeKnown"),
                                             QStringLiteral("screens.list.stripAxis"),
                                             QStringLiteral("screens.get.pixelSize"),
                                             QStringLiteral("screens.get.pixelSizeKnown"),
                                             QStringLiteral("screens.get.stripAxis"),
                                             QStringLiteral("screens.get.parts"),
                                             QStringLiteral("screens.get.monitor"),
                                             QStringLiteral("screens.get.index"),
                                             QStringLiteral("screens.get.region"),
                                             QStringLiteral("screens.setVirtual.pixelSize"),
                                             QStringLiteral("screens.setVirtual.pixelSizeKnown"),
                                             QStringLiteral("screens.setVirtual.stripAxis"),
                                             QStringLiteral("strip.focus.column"),
                                             QStringLiteral("strip.focusStep.column"),
                                             QStringLiteral("layouts.list.description"),
                                             QStringLiteral("assignments.list.desktop"),
                                             QStringLiteral("assignments.list.activity"),
                                             QStringLiteral("assignments.list.layout"),
                                             QStringLiteral("assignments.list.template"),
                                             QStringLiteral("assignments.resolve.activity"),
                                             QStringLiteral("assignments.resolve.layout"),
                                             QStringLiteral("assignments.resolve.template"),
                                             QStringLiteral("assignments.choose.activity"),
                                             QStringLiteral("assignments.choose.layout"),
                                             QStringLiteral("assignments.choose.template"),
                                             QStringLiteral("assignments.applySlot.layout"),
                                             QStringLiteral("assignments.applySlot.template"),
                                             QStringLiteral("assignments.applySlot.activity"),
                                             QStringLiteral("assignments.states.tiledWindowCount"),
                                             QStringLiteral("rules.list.managed"),
                                             QStringLiteral("rules.get.managed"),
                                             QStringLiteral("rules.save.managed"),
                                             QStringLiteral("rules.setEnabled.managed")};
        const QList<PhosphorIpc::IpcFunctionInfo> table = m_router->functionInfo(target);
        const auto info = std::ranges::find(table, function, &PhosphorIpc::IpcFunctionInfo::name);
        if (info == table.cend()) {
            return;
        }
        const auto typeFits = [](const QString& type, const QJsonValue& value) {
            switch (value.type()) {
            case QJsonValue::Bool:
                return type == QLatin1StringView("boolean");
            case QJsonValue::Double:
                return type == QLatin1StringView("integer") && value.toDouble() == value.toInteger();
            case QJsonValue::String:
                return type == QLatin1StringView("string");
            case QJsonValue::Array:
                return type == QLatin1StringView("array");
            case QJsonValue::Object:
                return type == QLatin1StringView("object");
            default:
                return false;
            }
        };
        const QString name = target + QLatin1Char('.') + function;
        const QJsonArray functions = m_router->schemaFor(target)[QLatin1StringView("functions")].toArray();
        const auto described = std::ranges::find_if(functions, [&function](const QJsonValue& value) {
            return value[QLatin1StringView("name")].toString() == function;
        });
        QVERIFY2(described != functions.end(), qPrintable(name));
        const QString type = (*described)[QLatin1StringView("returns")][QLatin1StringView("type")].toString();
        QVERIFY2(result.isNull() || typeFits(type, result),
                 qPrintable(name + QStringLiteral(" is described as '") + type + QLatin1Char('\'')));
        if (info->result.fields.isEmpty()) {
            return;
        }
        const QJsonArray entries = result.isArray() ? result.toArray() : QJsonArray{result};
        for (const QJsonValue& entry : entries) {
            QJsonObject answer = entry.toObject();
            for (const PhosphorIpc::IpcResultField& field : info->result.fields) {
                const QString path = name + QLatin1Char('.') + field.name;
                const QJsonValue value = answer.take(field.name);
                // A reduced answer leaves out the private fields.
                const bool fits =
                    value.isUndefined() ? field.isPrivate || sometimes.contains(path) : typeFits(field.type, value);
                QVERIFY2(fits, qPrintable(path + QStringLiteral(" is not in the answer, or is no ") + field.type));
            }
            // The text tells that a layout has more members.
            QVERIFY2(answer.isEmpty() || target == Target::Layouts,
                     qPrintable(name + QStringLiteral(" does not describe ") + answer.keys().join(QLatin1Char(' '))));
        }
    }
    /// The code, and the argument, the index and the path of the detail.
    static QString faultOf(const IpcReply& reply)
    {
        if (!reply.isError()) {
            return kNoFault;
        }
        QStringList words{reply.errorCode};
        if (reply.errorCode == QLatin1StringView("INVALID_ARG")) {
            words.append(reply.errorDetail.value(QLatin1StringView("argument")).toString());
            const QJsonValue index = reply.errorDetail.value(QLatin1StringView("index"));
            words.append(index.isUndefined() ? QString() : QString::number(index.toInt()));
            words.append(reply.errorDetail.value(QLatin1StringView("path")).toString());
            words.removeAll(QString());
        }
        return words.join(QLatin1Char(' '));
    }
    IpcReply setVirtual(const QString& screen, const QJsonArray& parts)
    {
        return call(Target::Screens, QStringLiteral("setVirtual"), QJsonArray{screen, QJsonValue(parts)});
    }
    QList<ScreenInfo> listScreens()
    {
        return listFromJson<ScreenInfo>(call(Target::Screens, QStringLiteral("list")).result.toArray());
    }
    std::optional<PlacementStatus> currentStatus()
    {
        return PlacementStatus::fromJson(call(Target::Placement, QStringLiteral("status")).result.toObject());
    }
    QList<WindowInfo> windows(const QJsonObject& filter = {})
    {
        const QJsonArray args = filter.isEmpty() ? QJsonArray() : QJsonArray{filter};
        return listFromJson<WindowInfo>(call(Target::Placement, QStringLiteral("windows"), args).result.toArray());
    }
    qsizetype columnCount(const QString& screen)
    {
        return call(Target::Strip, QStringLiteral("get"), {screen})
            .result.toObject()
            .value(QLatin1StringView("model"))
            .toObject()
            .value(QLatin1StringView("columns"))
            .toArray()
            .size();
    }
    QList<WindowInfo> changedWindows(int event) const
    {
        return listFromJson<WindowInfo>(m_events.at(event).second.value(QLatin1StringView("changed")).toArray());
    }
    void pushWindow(const QString& title, const QRect& frame, int desktop = 1, QVariantMap extended = {},
                    const QString& desktopFile = {},
                    PhosphorProtocol::WindowType type = PhosphorProtocol::WindowType::Normal)
    {
        namespace Key = PhosphorProtocol::Service::WindowMetadataKey;
        extended.insert(QString(Key::Width), frame.width());
        extended.insert(QString(Key::Height), frame.height());
        extended.insert(QString(Key::PositionX), frame.x());
        extended.insert(QString(Key::PositionY), frame.y());
        m_runtime->windowTracker()->setWindowMetadata(QStringLiteral("1"), kApp,
                                                      desktopFile.isEmpty() ? kApp : desktopFile, title, QString(), 100,
                                                      desktop, QString(), static_cast<int>(type), extended);
        m_runtime->windowTracker()->setFrameGeometry(kWindow, frame.x(), frame.y(), frame.width(), frame.height());
    }
    void useMode(const QString& screen, PhosphorZones::AssignmentEntry::Mode mode, const QString& layout = {})
    {
        m_runtime->settings()->setSnappingEnabled(true);
        m_runtime->settings()->setAutotileEnabled(true);
        m_runtime->settings()->setScrollingEnabled(true);
        PhosphorZones::AssignmentEntry entry;
        entry.mode = mode;
        entry.snappingLayout = layout;
        entry.tilingAlgorithm = QStringLiteral("bsp");
        m_runtime->layoutManager()->setAssignmentEntryDirect(screen, 0, QString(), entry);
        QCoreApplication::processEvents();
    }
    /// A template with @p columns columns. The result is the ID.
    QString addTemplate(int columns = 1, const QJsonArray& presetWidths = {0.5})
    {
        QJsonArray list;
        for (int i = 0; i < columns; ++i) {
            list.append(QJsonObject{{QStringLiteral("width"), 0.5}});
        }
        const QJsonObject columnTemplate{{QStringLiteral("name"), QStringLiteral("Columns")},
                                         {QStringLiteral("columns"), list},
                                         {QStringLiteral("presetColumnWidths"), presetWidths}};
        return m_runtime->layoutService()->saveScrollingTemplate(
            QString::fromUtf8(QJsonDocument(columnTemplate).toJson(QJsonDocument::Compact)));
    }
    /// Another process adds the rule to the file.
    void saveRuleOutside(const PhosphorRules::Rule& rule)
    {
        PhosphorRules::RuleStore other(PhosphorEngineRuntime::ConfigDefaults::rulesFilePath());
        other.load();
        QVERIFY(other.addRule(rule));
        m_runtime->ruleService()->reloadRules();
    }
    /// A rule of the user that goes before each assignment. Gives its ID.
    QString saveModeRule(const QString& screen, const QString& mode)
    {
        PhosphorRules::Rule rule;
        rule.id = QUuid::createUuid();
        rule.name = QStringLiteral("One mode on this screen");
        rule.enabled = true;
        rule.priority = 1000000;
        rule.match = PhosphorRules::MatchExpression::makeLeaf(PhosphorRules::Field::ScreenId,
                                                              PhosphorRules::Operator::Equals, screen);
        PhosphorRules::RuleAction setMode;
        setMode.type = QString(PhosphorEngineRules::ActionType::SetEngineMode);
        setMode.params = QJsonObject{{QString(PhosphorEngineRules::ActionParam::Mode), mode}};
        rule.actions.append(setMode);
        saveRuleOutside(rule);
        QCoreApplication::processEvents();
        return rule.id.toString();
    }
    /// The desktop 2 of a monitor that stands upright tiles.
    void saveRuleForAPortrait(const QString& screen)
    {
        PhosphorRules::Rule rule = PhosphorEngineRules::ContextRuleBridge::makeAssignmentRule(
            QStringLiteral("Portrait"), screen, 2, QString(), QStringLiteral("autotile"), QString(),
            QStringLiteral("bsp"), 1000, QString());
        rule.match = PhosphorRules::MatchExpression::makeAll(
            {rule.match,
             PhosphorRules::MatchExpression::makeLeaf(PhosphorRules::Field::ScreenOrientation,
                                                      PhosphorRules::Operator::Equals, QStringLiteral("portrait"))});
        saveRuleOutside(rule);
        QCoreApplication::processEvents();
    }
    /// Two halves. The result has the IDs of the zones.
    QStringList useZones(const QString& screen)
    {
        PhosphorZones::LayoutRegistry* const registry = m_runtime->layoutManager();
        auto* const layout = new PhosphorZones::Layout(QStringLiteral("Halves"), registry);
        QStringList zones;
        for (int i = 0; i < 2; ++i) {
            auto* const zone = new PhosphorZones::Zone(layout);
            zone->setZoneNumber(i + 1);
            zone->setRelativeGeometry(QRectF(i * 0.5, 0, 0.5, 1));
            layout->addZone(zone);
            zones.append(zone->id().toString());
        }
        registry->addLayout(layout);
        useMode(screen, PhosphorZones::AssignmentEntry::Snapping, layout->id().toString());
        return zones;
    }
    void readAll(QLatin1StringView target)
    {
        if (target == Target::Placement) {
            for (const char* const name : {"status", "windows", "tiles"}) {
                call(target, QString::fromLatin1(name));
            }
        } else if (target == Target::Strip) {
            call(target, QStringLiteral("get"));
        } else if (target == Target::Settings) {
            call(target, QStringLiteral("get"));
            call(target, QStringLiteral("status"));
        } else {
            call(target, QStringLiteral("list"));
            if (target == Target::Desktops) {
                call(target, QStringLiteral("activities"));
            } else if (target == Target::Assignments) {
                call(target, QStringLiteral("slots"));
            }
        }
    }
    /// The layout in effect for the desktop.
    QString layoutOf(const QString& screen, int desktop)
    {
        return call(Target::Assignments, QStringLiteral("resolve"), {screen, desktop})
            .result.toObject()
            .value(QLatin1StringView("layout"))
            .toString();
    }
    /// Desktop 2 of the first screen has a tile, which gives it another layout by a
    /// rule. The screen shows desktop 1.
    void tileOnAHiddenDesktop()
    {
        useMode(kScreenA, PhosphorZones::AssignmentEntry::Autotile);
        PhosphorRules::Rule rule;
        rule.id = QUuid::createUuid();
        rule.name = QStringLiteral("One tile");
        rule.enabled = true;
        rule.priority = 1000000;
        rule.match = PhosphorRules::MatchExpression::makeLeaf(PhosphorEngineRules::MatchField::TiledWindowCount,
                                                              PhosphorRules::Operator::GreaterThan, 0);
        PhosphorRules::RuleAction action;
        action.type = QString(PhosphorEngineRules::ActionType::SetTilingAlgorithm);
        action.params = QJsonObject{{QString(PhosphorEngineRules::ActionParam::Algorithm), QStringLiteral("columns")}};
        rule.actions.append(action);
        QVERIFY(m_runtime->ruleService()->addRule(
            QString::fromUtf8(QJsonDocument(rule.toJson()).toJson(QJsonDocument::Compact))));
        m_runtime->windowTracker()->screenDesktopChanged(kScreenA, 2);
        QTest::qWait(50);
        pushWindow(QStringLiteral("Text"), QRect(100, 100, 800, 600), 2);
        m_runtime->tilingService()->windowOpened(kWindow, kScreenA, 0, 0);
        QTRY_COMPARE(layoutOf(kScreenA, 2), QStringLiteral("autotile:columns"));
        m_runtime->windowTracker()->screenDesktopChanged(kScreenA, 1);
        QTest::qWait(50);
        QCOMPARE(layoutOf(kScreenA, 2), QStringLiteral("autotile:columns"));
        QCOMPARE(layoutOf(kScreenA, 1), QStringLiteral("autotile:bsp"));
    }
    void subscribe(QLatin1StringView target, QLatin1StringView event)
    {
        // Nothing of the start comes as an event. The queries read what changed.
        QCoreApplication::processEvents();
        readAll(target);
        std::optional<IpcReply> answer;
        m_client->subscribe(QString(target), QString(event), [&answer](const IpcReply& reply) {
            answer = reply;
        });
        if (!QTest::qWaitFor([&answer] {
                return answer.has_value();
            })
            || answer->isError()) {
            qFatal("no subscription");
        }
    }

    const QString kApp = QStringLiteral("org.example.app");
    const QString kWindow = QStringLiteral("org.example.app|1");
    QTemporaryDir m_dataDir;
    std::unique_ptr<QTemporaryDir> m_dir;
    FakeWorkspaceHost m_workspaceHost;
    std::unique_ptr<EngineRuntime> m_runtime;
    // The runtime owns them.
    FakePhysicalScreenSource* m_screens = nullptr;
    FakeVirtualDesktopBackend* m_desktops = nullptr;
    FakeActivityBackend* m_activities = nullptr;
    std::unique_ptr<PlacementIpcHost> m_host;
    std::unique_ptr<IpcRouter> m_router;
    std::unique_ptr<IpcClient> m_client;
    QList<std::pair<QString, QJsonObject>> m_events;
};

} // namespace PlacementIpcTest
