// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/// Integration tests for modular placement mode plugins and registry-driven runtime routing.

#include <PhosphorContext/ContextResolver.h>
#include <PhosphorEngine/IPlacementModePlugin.h>
#include <PhosphorEngine/IPlacementState.h>
#include <PhosphorEngine/PlacementEngineBase.h>
#include <PhosphorEngine/PlacementModeDescriptor.h>
#include <PhosphorEngine/PlacementModeRegistry.h>
#include <PhosphorEngine/PlacementModeServices.h>
#include <PhosphorEngineRuntime/ControlService.h>
#include <PhosphorEngineRuntime/DragResolver.h>
#include <PhosphorEngineRuntime/EngineFactory.h>
#include <PhosphorEngineRuntime/EngineRouting.h>
#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/OverlayService.h>
#include <PhosphorEngineRuntime/RuleService.h>
#include <PhosphorEngineRuntime/ScreenModeRouter.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/ShortcutManager.h>
#include <PhosphorEngineRuntime/TilingService.h>
#include <PhosphorEngineRuntime/UnifiedLayoutController.h>
#include <PhosphorEngineRuntime/WindowTracker.h>
#include <PhosphorEngineRules/MatchFields.h>
#include <PhosphorEngineRules/Registration.h>
#include <PhosphorLayer/ILayerShellTransport.h>
#include <PhosphorLayoutApi/LayoutId.h>
#include <PhosphorLayoutApi/ModeId.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorPlacement/WindowTrackingService.h>
#include <PhosphorProtocol/ServiceConstants.h>
#include <PhosphorProtocol/WindowTypeEnum.h>
#include <PhosphorRules/FieldRegistry.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorScreens/IPhysicalScreenSource.h>
#include <PhosphorScrollEngine/ScrollEngine.h>
#include <PhosphorScrollEngine/ScrollModePlugin.h>
#include <PhosphorShortcuts/IBackend.h>
#include <PhosphorSnapEngine/SnapEngine.h>
#include <PhosphorSnapEngine/SnapModePlugin.h>
#include <PhosphorTileEngine/AutotileEngine.h>
#include <PhosphorTileEngine/AutotileModePlugin.h>
#include <PhosphorWorkspaces/IVirtualDesktopBackend.h>
#include <PhosphorWorkspaces/VirtualDesktopManager.h>
#include <PhosphorZones/AssignmentEntry.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/ScrollingTemplateStore.h>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QHash>
#include <QRect>
#include <QSet>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QUuid>
#include <QtTest/QtTest>

#include <limits>
#include <memory>
#include <vector>

namespace PlacementModesTest {

using PhosphorEngine::ContextClaimQuery;
using PhosphorEngine::IPlacementEngine;
using PhosphorEngine::IPlacementModePlugin;
using PhosphorEngine::IPlacementState;
using PhosphorEngine::NavigationContext;
using PhosphorEngine::PlacementEngineBase;
using PhosphorEngine::PlacementModeDescriptor;
using PhosphorEngine::PlacementModeDragModel;
using PhosphorEngine::PlacementModeOverviewAction;
using PhosphorEngine::PlacementModePreset;
using PhosphorEngine::PlacementModeRegistry;
using PhosphorEngine::PlacementModeServices;
using PhosphorEngineRuntime::DragResolver;
namespace EngineRouting = PhosphorEngineRuntime::EngineRouting;
using PhosphorEngineRuntime::EngineRuntime;
using PhosphorEngineRuntime::ScreenModeRouter;
using PhosphorEngineRuntime::UnifiedLayoutController;
using PhosphorScreens::IPhysicalScreenSource;
using PhosphorScreens::PhysicalScreen;
using Mode = PhosphorZones::AssignmentEntry::Mode;
namespace MetaKey = PhosphorProtocol::Service::WindowMetadataKey;

const QString kScreen = QStringLiteral("Acme:DisplayA:1001");
const QString kMonocleModeId = QStringLiteral("monocle");

class OneScreenSource final : public IPhysicalScreenSource
{
    Q_OBJECT
public:
    QVector<PhysicalScreen> screens() const override
    {
        return {primaryScreen()};
    }

    PhysicalScreen primaryScreen() const override
    {
        return PhysicalScreen{
            .name = QStringLiteral("DP-1"),
            .identifier = kScreen,
            .geometry = QRect(0, 0, 2560, 1440),
            .qscreen = nullptr,
        };
    }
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
        return;
    }
};

class FixedDesktopBackend final : public PhosphorWorkspaces::IVirtualDesktopBackend
{
public:
    explicit FixedDesktopBackend(int count)
    {
        for (int i = 1; i <= count; ++i) {
            m_snapshot.desktops.append(PhosphorWorkspaces::DesktopEntry{
                .position = i - 1,
                .id = QStringLiteral("desktop-%1").arg(i),
                .name = QStringLiteral("Desktop %1").arg(i),
            });
        }
        m_snapshot.currentId = QStringLiteral("desktop-1");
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

class MonocleState final : public IPlacementState
{
public:
    explicit MonocleState(QString screenId)
        : m_screenId(std::move(screenId))
    {
    }

    QString screenId() const override
    {
        return m_screenId;
    }

    int windowCount() const override
    {
        return m_windows.size();
    }

    QStringList managedWindows() const override
    {
        return m_windows;
    }

    bool containsWindow(const QString& windowId) const override
    {
        return m_windows.contains(windowId) || m_floats.contains(windowId);
    }

    bool isFloating(const QString& windowId) const override
    {
        return m_floats.contains(windowId);
    }

    QStringList floatingWindows() const override
    {
        return m_floats;
    }

    QString placementIdForWindow(const QString& windowId) const override
    {
        return m_windows.contains(windowId) ? QStringLiteral("monocle:top") : QString();
    }

    QStringList m_windows;
    QStringList m_floats;
    QString m_focused;

private:
    QString m_screenId;
};

class StubShortcutBackend final : public PhosphorShortcuts::IBackend
{
    Q_OBJECT
public:
    void registerShortcut(const QString& id, const QKeySequence&, const QKeySequence& currentSeq, const QString&,
                          bool = true) override
    {
        m_registered.insert(id, currentSeq);
    }

    void updateShortcut(const QString& id, const QKeySequence&, const QKeySequence& newTrigger) override
    {
        m_registered.insert(id, newTrigger);
    }

    void unregisterShortcut(const QString& id) override
    {
        m_registered.remove(id);
    }

    void flush() override
    {
        Q_EMIT ready();
    }

    void trigger(const QString& id)
    {
        Q_EMIT activated(id);
    }

    QHash<QString, QKeySequence> m_registered;
};

/// Mock fourth placement mode proving end-to-end plugin integration without runtime hardcoding.
class MonocleEngine final : public PlacementEngineBase
{
    Q_OBJECT
public:
    explicit MonocleEngine(PhosphorZones::LayoutRegistry* layoutManager,
                           PlacementModeDragModel dragModel = PlacementModeDragModel::EngineBypass,
                           LayoutSupport layoutSupport = LayoutSupport::Placement, QObject* parent = nullptr)
        : PlacementEngineBase(parent)
        , m_layoutManager(layoutManager)
        , m_dragModel(dragModel)
        , m_layoutSupport(layoutSupport)
    {
    }

    QString modeId() const override
    {
        return kMonocleModeId;
    }

    QString engineId() const override
    {
        return kMonocleModeId;
    }

    bool isEnabled() const noexcept override
    {
        return m_masterEnabled && !m_activeScreens.isEmpty();
    }

    bool isMasterEnabled() const override
    {
        return m_masterEnabled;
    }

    LayoutSupport layoutSupport() const override
    {
        return m_layoutSupport;
    }

    bool isActiveOnScreen(const QString& screenId) const override
    {
        return m_activeScreens.contains(screenId);
    }

    QSet<QString> activeScreens() const override
    {
        return m_activeScreens;
    }

    void setActiveScreens(const QSet<QString>& screens) override
    {
        const QSet<QString> removed = m_activeScreens - screens;
        m_activeScreens = screens;
        if (!removed.isEmpty()) {
            QStringList released;
            for (const QString& sid : removed) {
                if (auto it = m_states.find(sid); it != m_states.end()) {
                    released += it.value()->m_windows;
                    released += it.value()->m_floats;
                    m_states.erase(it);
                }
            }
            for (const QString& wid : released) {
                m_windowScreens.remove(wid);
            }
            if (!released.isEmpty()) {
                Q_EMIT windowsReleased(released, removed);
            }
        }
        for (const QString& sid : screens) {
            if (!m_states.contains(sid)) {
                m_states.insert(sid, std::make_shared<MonocleState>(sid));
            }
            Q_EMIT placementChanged(sid);
        }
    }

    bool shouldClaimContext(const ContextClaimQuery& query) const override
    {
        return m_masterEnabled && !query.contextDisabled && query.assignedModeId == kMonocleModeId;
    }

    QString formatActiveLayoutId(const QString& payload) const override
    {
        return QStringLiteral("monocle:") + (payload.isEmpty() ? m_activePreset : payload);
    }

    std::optional<QString> parseLayoutId(const QString& id) const override
    {
        const QString prefix = QStringLiteral("monocle:");
        if (id.startsWith(prefix)) {
            return id.mid(prefix.size());
        }
        return std::nullopt;
    }

    QList<PlacementModePreset> availablePresets(const QString&) const override
    {
        return {
            PlacementModePreset{
                .id = QStringLiteral("monocle:focus"),
                .name = QStringLiteral("Monocle Focus"),
                .description = QStringLiteral("Single full-screen active window"),
                .icon = QStringLiteral("view-fullscreen"),
            },
            PlacementModePreset{
                .id = QStringLiteral("monocle:stack"),
                .name = QStringLiteral("Monocle Stack"),
                .description = QStringLiteral("Stacked monocle deck"),
                .icon = QStringLiteral("view-list-details"),
            },
        };
    }

    bool applyPreset(const QString& screenId, const QString& presetId, bool) override
    {
        const auto parsed = parseLayoutId(presetId);
        const QString payload = parsed ? *parsed : presetId;
        if (payload != QLatin1String("focus") && payload != QLatin1String("stack")) {
            return false;
        }
        m_activePreset = payload;
        m_presetByScreen.insert(screenId, payload);
        if (m_layoutManager) {
            PhosphorZones::AssignmentEntry entry;
            entry.setModeId(kMonocleModeId);
            entry.setPayload(kMonocleModeId, payload);
            m_layoutManager->setAssignmentEntryDirect(screenId,
                                                      m_layoutManager->currentVirtualDesktopForScreen(screenId),
                                                      m_layoutManager->currentActivity(), entry);
        }
        Q_EMIT placementChanged(screenId);
        return true;
    }

    PlacementModeDragModel dragPolicyForScreen(const QString& screenId) const override
    {
        return isActiveOnScreen(screenId) ? m_dragModel : PlacementModeDragModel::Passthrough;
    }

    QVariantMap overlayVisualModel(const QString& screenId, const QString& role, const QVariantMap&) const override
    {
        const auto it = m_states.constFind(screenId);
        return {
            {QStringLiteral("modeId"), kMonocleModeId},
            {QStringLiteral("role"), role},
            {QStringLiteral("active"), isActiveOnScreen(screenId)},
            {QStringLiteral("preset"), m_presetByScreen.value(screenId, m_activePreset)},
            {QStringLiteral("windowCount"), it != m_states.constEnd() ? it.value()->windowCount() : 0},
        };
    }

    QVariantMap describeContextOsd(const QString& screenId, const QString& payload) const override
    {
        const QString effectivePayload = payload.isEmpty() ? m_presetByScreen.value(screenId, m_activePreset) : payload;
        return {
            {QStringLiteral("modeId"), kMonocleModeId},
            {QStringLiteral("title"), QStringLiteral("Monocle (%1)").arg(effectivePayload)},
            {QStringLiteral("category"), QStringLiteral("mode")},
            {QStringLiteral("screenId"), screenId},
        };
    }

    QVariantMap invokeModeAction(const QString& actionId, const QVariantMap& params) override
    {
        const QString screenId = params.value(QStringLiteral("screenId")).toString();
        if (actionId == QLatin1String("cycleTop")) {
            auto it = m_states.find(screenId);
            if (it == m_states.end() || it.value()->m_windows.isEmpty()) {
                return {{QStringLiteral("handled"), false}};
            }
            const auto& wins = it.value()->m_windows;
            const int idx = wins.indexOf(it.value()->m_focused);
            const QString next = wins.at((idx + 1) % wins.size());
            it.value()->m_focused = next;
            Q_EMIT activateWindowRequested(next);
            return {{QStringLiteral("handled"), true}, {QStringLiteral("focused"), next}};
        }
        return {{QStringLiteral("handled"), false}};
    }

    QVariantMap queryModeState(const QString& screenId) const override
    {
        const auto it = m_states.constFind(screenId);
        return {
            {QStringLiteral("modeId"), kMonocleModeId},
            {QStringLiteral("active"), isActiveOnScreen(screenId)},
            {QStringLiteral("preset"), m_presetByScreen.value(screenId, m_activePreset)},
            {QStringLiteral("windowCount"), it != m_states.constEnd() ? it.value()->windowCount() : 0},
            {QStringLiteral("focusedWindow"), it != m_states.constEnd() ? it.value()->m_focused : QString()},
        };
    }

    void windowOpened(const QString& windowId, const QString& screenId, int, int) override
    {
        if (!isActiveOnScreen(screenId)) {
            return;
        }
        auto& state = m_states[screenId];
        if (!state) {
            state = std::make_shared<MonocleState>(screenId);
        }
        if (!state->m_windows.contains(windowId)) {
            state->m_windows.append(windowId);
        }
        state->m_focused = windowId;
        m_windowScreens.insert(windowId, screenId);
        Q_EMIT placementChanged(screenId);
    }

    void windowClosed(const QString& windowId) override
    {
        const QString sid = m_windowScreens.take(windowId);
        if (auto it = m_states.find(sid); it != m_states.end()) {
            it.value()->m_windows.removeAll(windowId);
            it.value()->m_floats.removeAll(windowId);
            if (it.value()->m_focused == windowId) {
                it.value()->m_focused = it.value()->m_windows.isEmpty() ? QString() : it.value()->m_windows.last();
            }
            Q_EMIT placementChanged(sid);
        }
    }

    void windowFocused(const QString& windowId, const QString& screenId) override
    {
        if (auto it = m_states.find(screenId); it != m_states.end() && it.value()->m_windows.contains(windowId)) {
            it.value()->m_focused = windowId;
        }
    }

    bool isWindowTracked(const QString& windowId) const override
    {
        return m_windowScreens.contains(windowId);
    }

    bool isWindowTiled(const QString& windowId) const override
    {
        const QString sid = m_windowScreens.value(windowId);
        const auto it = m_states.constFind(sid);
        return it != m_states.constEnd() && it.value()->m_windows.contains(windowId);
    }

    QString heldScreenForWindow(const QString& windowId) const override
    {
        const QString sid = m_windowScreens.value(windowId);
        return isActiveOnScreen(sid) ? sid : QString();
    }

    QString screenForTrackedWindow(const QString& windowId) const override
    {
        return m_windowScreens.value(windowId);
    }

    bool isWindowFloating(const QString& windowId) const override
    {
        const QString sid = m_windowScreens.value(windowId);
        const auto it = m_states.constFind(sid);
        return it != m_states.constEnd() && it.value()->m_floats.contains(windowId);
    }

    QStringList floatingWindows() const override
    {
        QStringList out;
        for (const auto& state : m_states) {
            out += state->m_floats;
        }
        return out;
    }

    using PlacementEngineBase::managedWindowOrder;
    QStringList managedWindowOrder(const QString& screenId) const override
    {
        const auto it = m_states.constFind(screenId);
        return it != m_states.constEnd() ? it.value()->m_windows : QStringList();
    }

    QString managedFocusedWindow(const QString& screenId) const override
    {
        const auto it = m_states.constFind(screenId);
        return it != m_states.constEnd() ? it.value()->m_focused : QString();
    }

    void toggleWindowFloat(const QString& windowId, const QString& screenId) override
    {
        setWindowFloat(windowId, !isWindowFloating(windowId), screenId);
    }

    void setWindowFloat(const QString& windowId, bool shouldFloat, const QString& screenId) override
    {
        const QString sid = screenId.isEmpty() ? m_windowScreens.value(windowId) : screenId;
        auto it = m_states.find(sid);
        if (it == m_states.end()) {
            return;
        }
        if (shouldFloat) {
            it.value()->m_windows.removeAll(windowId);
            if (!it.value()->m_floats.contains(windowId)) {
                it.value()->m_floats.append(windowId);
            }
        } else {
            it.value()->m_floats.removeAll(windowId);
            if (!it.value()->m_windows.contains(windowId)) {
                it.value()->m_windows.append(windowId);
            }
        }
        Q_EMIT windowFloatingChanged(windowId, shouldFloat, sid);
        Q_EMIT placementChanged(sid);
    }

    void focusInDirection(const QString&, const NavigationContext&) override
    {
    }
    void moveFocusedInDirection(const QString&, const NavigationContext&) override
    {
    }
    void swapFocusedInDirection(const QString&, const NavigationContext&) override
    {
    }
    void moveFocusedToPosition(int, const NavigationContext&) override
    {
    }
    void rotateWindows(bool, const NavigationContext&) override
    {
    }
    void reapplyLayout(const NavigationContext&) override
    {
    }
    void snapAllWindows(const NavigationContext&) override
    {
    }
    void cycleFocus(bool, const NavigationContext& ctx) override
    {
        invokeModeAction(QStringLiteral("cycleTop"), {{QStringLiteral("screenId"), ctx.screenId}});
    }
    void pushToEmptyZone(const NavigationContext&) override
    {
    }
    void restoreFocusedWindow(const NavigationContext&) override
    {
    }
    void toggleFocusedFloat(const NavigationContext& ctx) override
    {
        toggleWindowFloat(ctx.windowId, ctx.screenId);
    }
    void saveState() override
    {
    }
    void loadState() override
    {
    }
    IPlacementState* stateForScreen(const QString& screenId) override
    {
        const auto it = m_states.find(screenId);
        return it != m_states.end() ? it.value().get() : nullptr;
    }
    const IPlacementState* stateForScreen(const QString& screenId) const override
    {
        const auto it = m_states.constFind(screenId);
        return it != m_states.constEnd() ? it.value().get() : nullptr;
    }

private:
    PhosphorZones::LayoutRegistry* m_layoutManager = nullptr;
    PlacementModeDragModel m_dragModel = PlacementModeDragModel::EngineBypass;
    LayoutSupport m_layoutSupport = LayoutSupport::Placement;
    bool m_masterEnabled = true;
    QString m_activePreset = QStringLiteral("focus");
    QSet<QString> m_activeScreens;
    QHash<QString, QString> m_presetByScreen;
    QHash<QString, std::shared_ptr<MonocleState>> m_states;
    QHash<QString, QString> m_windowScreens;
};

class MonocleModePlugin final : public IPlacementModePlugin
{
public:
    explicit MonocleModePlugin(PlacementModeDragModel dragModel = PlacementModeDragModel::EngineBypass,
                               PhosphorEngine::LayoutSupport layoutSupport = PhosphorEngine::LayoutSupport::Placement)
        : m_dragModel(dragModel)
        , m_layoutSupport(layoutSupport)
    {
    }

    PlacementModeDescriptor descriptor() const override
    {
        PlacementModeDescriptor desc;
        desc.id = kMonocleModeId;
        desc.apiVersion = PlacementModeDescriptor::CurrentApiVersion;
        desc.name = QStringLiteral("Monocle");
        desc.description = QStringLiteral("Single focused full-area window mode");
        desc.icon = QStringLiteral("view-fullscreen");
        desc.order = 40;
        desc.layoutIdPrefix = QStringLiteral("monocle:");
        desc.supportsLayouts = (m_layoutSupport != PhosphorEngine::LayoutSupport::None);
        desc.layoutSupport = m_layoutSupport;
        desc.dragModel = m_dragModel;
        desc.settingsModuleId = QStringLiteral("monocle");
        desc.defaultEnabled = true;
        desc.fallbackEligible = false;
        desc.shortcutScope = QStringLiteral("monocle");
        desc.overviewActions = {
            PlacementModeOverviewAction{
                .id = QStringLiteral("monocle-cycle"),
                .icon = QStringLiteral("view-refresh"),
                .label = QStringLiteral("Cycle Monocle Window"),
            },
        };
        return desc;
    }

    void registerRuleActions(PhosphorRules::ActionRegistry& registry) const override
    {
        PhosphorRules::ActionDescriptor action;
        action.type = QStringLiteral("monocle.pinTop");
        action.domain = PhosphorRules::ActionDomain::Window;
        action.slotFor = [](const QJsonObject&) {
            return QStringLiteral("monocle.pinTop");
        };
        registry.registerAction(action);
    }

    void registerShortcuts(PhosphorEngine::ShortcutCatalogBuilder& builder) const override
    {
        builder.addShortcut(PhosphorEngine::PlacementModeShortcutSpec{
            .id = QStringLiteral("monocle_cycle"),
            .label = QStringLiteral("Cycle Monocle Window"),
            .category = QStringLiteral("Monocle"),
            .modeScope = kMonocleModeId,
            .description = QStringLiteral("Cycle top window in monocle stack"),
            .defaultSequence = QStringLiteral("Meta+Alt+M"),
            .actionId = QStringLiteral("cycleTop"),
        });
    }

    std::unique_ptr<PlacementEngineBase> createEngine(const PlacementModeServices& services,
                                                      QObject* parent = nullptr) const override
    {
        auto* layoutManager = qobject_cast<PhosphorZones::LayoutRegistry*>(services.layoutRegistry);
        return std::make_unique<MonocleEngine>(layoutManager, m_dragModel, m_layoutSupport, parent);
    }

private:
    PlacementModeDragModel m_dragModel = PlacementModeDragModel::EngineBypass;
    PhosphorEngine::LayoutSupport m_layoutSupport = PhosphorEngine::LayoutSupport::Placement;
};

struct World
{
    std::unique_ptr<EngineRuntime> runtime;
    QPointer<StubShortcutBackend> shortcutBackend;
    bool started = false;

    explicit World(QList<std::shared_ptr<IPlacementModePlugin>> plugins)
    {
        EngineRuntime::Platform platform;
        platform.layerShell = std::make_unique<StubLayerShellTransport>();
        platform.physicalScreens = std::make_unique<OneScreenSource>();
        platform.desktops = std::make_unique<FixedDesktopBackend>(3);
        platform.useGeometrySensors = false;
        platform.modePlugins = std::move(plugins);
        runtime = std::make_unique<EngineRuntime>(std::move(platform));
    }

    ~World()
    {
        if (started && runtime) {
            runtime->stop();
        }
    }

    bool start()
    {
        if (!runtime->init()) {
            return false;
        }
        auto backend = std::make_unique<StubShortcutBackend>();
        shortcutBackend = backend.get();
        runtime->shortcutManager()->setBackendForTesting(std::move(backend));
        runtime->start();
        started = true;
        runtime->settings()->setScrollingEnabled(true);
        runtime->windowTracker()->seedScreenDesktop(kScreen, 1);
        return runtime->ruleService()->setAllRules(QStringLiteral("{\"rules\":[]}"));
    }

    void assignMode(int desktop, Mode mode) const
    {
        PhosphorZones::AssignmentEntry entry;
        entry.mode = mode;
        entry.tilingAlgorithm = QStringLiteral("master-stack");
        runtime->layoutManager()->setAssignmentEntryDirect(kScreen, desktop, QString(), entry);
        QCoreApplication::processEvents();
    }

    void assignModeId(int desktop, const QString& modeId, const QString& payload = QString()) const
    {
        PhosphorZones::AssignmentEntry entry;
        entry.setModeId(modeId);
        if (!payload.isEmpty()) {
            entry.setPayload(modeId, payload);
        }
        runtime->layoutManager()->setAssignmentEntryDirect(kScreen, desktop, QString(), entry);
        QCoreApplication::processEvents();
    }

    QString openWindow(const QString& instanceId, int desktop = 1) const
    {
        const QString appId = QStringLiteral("org.example.modeapp");
        QVariantMap extended;
        extended.insert(QString(MetaKey::IsMinimized), false);
        extended.insert(QString(MetaKey::Width), 800);
        extended.insert(QString(MetaKey::Height), 600);
        extended.insert(QString(MetaKey::PositionX), 100);
        extended.insert(QString(MetaKey::PositionY), 100);
        runtime->windowTracker()->setWindowMetadata(instanceId, appId, appId, instanceId, QString(), 100, desktop,
                                                    QString(), static_cast<int>(PhosphorProtocol::WindowType::Normal),
                                                    extended);
        const QString windowId = QStringLiteral("%1|%2").arg(appId, instanceId);
        runtime->windowTracker()->setFrameGeometry(windowId, 100, 100, 800, 600);
        runtime->tilingService()->windowOpened(windowId, kScreen, 0, 0);
        QCoreApplication::processEvents();
        return windowId;
    }

    void closeWindow(const QString& windowId) const
    {
        runtime->tilingService()->windowClosed(windowId);
        runtime->windowTracker()->windowClosed(windowId, kScreen);
        QCoreApplication::processEvents();
    }
};

} // namespace PlacementModesTest

class TestPlacementModes final : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_dataDir;
    std::unique_ptr<QTemporaryDir> m_xdgDir;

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
        qputenv("XDG_DATA_DIRS", m_dataDir.path().toUtf8());
        PhosphorPaths::setAppDirectoryName(QStringLiteral("test-placement-modes"));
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
        PhosphorRules::ActionRegistry::instance().unregisterAction(QStringLiteral("monocle.pinTop"));
        m_xdgDir.reset();
    }

    void runtimeWithoutSnapping()
    {
        using namespace PlacementModesTest;
        QList<std::shared_ptr<IPlacementModePlugin>> plugins;
        plugins.append(std::make_shared<PhosphorTileEngine::AutotileModePlugin>());
        plugins.append(std::make_shared<PhosphorScrollEngine::ScrollModePlugin>());

        World world(std::move(plugins));
        QVERIFY(world.start());
        QCOMPARE(world.runtime->snapEngine(), nullptr);
        QCOMPARE(world.runtime->snapService(), nullptr);
        QVERIFY(world.runtime->autotileEngine() != nullptr);
        QVERIFY(world.runtime->scrollEngine() != nullptr);
        QVERIFY(world.runtime->modeRegistry()->fallbackModeId().isEmpty());

        world.assignMode(1, Mode::Autotile);
        QCOMPARE(world.runtime->screenModeRouter()->modeIdFor(kScreen), QString(PhosphorLayout::ModeId::Autotile));
        const QString w1 = world.openWindow(QStringLiteral("w-nosnap-1"));
        QVERIFY(world.runtime->autotileEngine()->isWindowTracked(w1));

        const auto dragPolicy = DragResolver::computeDragPolicy(
            world.runtime->settings(), world.runtime->modeRegistry(), w1, kScreen, world.runtime->contextResolver(),
            /*reorderMode=*/false, /*activeLayoutSuppressed=*/false);
        QVERIFY(!dragPolicy.showOverlay);
        QCOMPARE(dragPolicy.bypassReason, PhosphorProtocol::DragBypassReason::EngineOwnedScreen);

        world.assignMode(1, Mode::Scrolling);
        QCOMPARE(world.runtime->screenModeRouter()->modeIdFor(kScreen), QString(PhosphorLayout::ModeId::Scrolling));

        // Assigning Snapping when snapping is omitted degrades cleanly without crashing.
        world.assignMode(1, Mode::Snapping);
        QVERIFY(world.runtime->screenModeRouter()->modeIdFor(kScreen).isEmpty());
        QCOMPARE(world.runtime->screenModeRouter()->engineFor(kScreen), nullptr);
        const auto noSnapPolicy = DragResolver::computeDragPolicy(
            world.runtime->settings(), world.runtime->modeRegistry(), w1, kScreen, world.runtime->contextResolver(),
            /*reorderMode=*/false, /*activeLayoutSuppressed=*/false);
        QVERIFY(!noSnapPolicy.showOverlay);
        QCOMPARE(noSnapPolicy.bypassReason, PhosphorProtocol::DragBypassReason::SnappingDisabled);

        world.closeWindow(w1);
    }

    void runtimeWithoutAutotile()
    {
        using namespace PlacementModesTest;
        QList<std::shared_ptr<IPlacementModePlugin>> plugins;
        plugins.append(std::make_shared<PhosphorSnapEngine::SnapModePlugin>());
        plugins.append(std::make_shared<PhosphorScrollEngine::ScrollModePlugin>());

        World world(std::move(plugins));
        QVERIFY(world.start());
        QVERIFY(world.runtime->snapEngine() != nullptr);
        QCOMPARE(world.runtime->autotileEngine(), nullptr);
        QCOMPARE(world.runtime->autotileService(), nullptr);
        QVERIFY(world.runtime->scrollEngine() != nullptr);

        // Requesting autotile when absent degrades cleanly to fallback snapping.
        world.assignMode(1, Mode::Autotile);
        QCOMPARE(world.runtime->screenModeRouter()->modeIdFor(kScreen), QString(PhosphorLayout::ModeId::Snapping));

        world.assignMode(1, Mode::Scrolling);
        QCOMPARE(world.runtime->screenModeRouter()->modeIdFor(kScreen), QString(PhosphorLayout::ModeId::Scrolling));
        const QString w1 = world.openWindow(QStringLiteral("w-noauto-1"));
        QVERIFY(world.runtime->scrollEngine()->isWindowTracked(w1));
        world.closeWindow(w1);
    }

    void runtimeWithoutScrolling()
    {
        using namespace PlacementModesTest;
        QList<std::shared_ptr<IPlacementModePlugin>> plugins;
        plugins.append(std::make_shared<PhosphorSnapEngine::SnapModePlugin>());
        plugins.append(std::make_shared<PhosphorTileEngine::AutotileModePlugin>());

        World world(std::move(plugins));
        QVERIFY(world.start());
        QVERIFY(world.runtime->snapEngine() != nullptr);
        QVERIFY(world.runtime->autotileEngine() != nullptr);
        QCOMPARE(world.runtime->scrollEngine(), nullptr);
        QCOMPARE(world.runtime->scrollingService(), nullptr);

        // Requesting scrolling when absent degrades cleanly to fallback snapping.
        world.assignMode(1, Mode::Scrolling);
        QCOMPARE(world.runtime->screenModeRouter()->modeIdFor(kScreen), QString(PhosphorLayout::ModeId::Snapping));

        world.assignMode(1, Mode::Autotile);
        QCOMPARE(world.runtime->screenModeRouter()->modeIdFor(kScreen), QString(PhosphorLayout::ModeId::Autotile));
        const QString w1 = world.openWindow(QStringLiteral("w-noscroll-1"));
        QVERIFY(world.runtime->autotileEngine()->isWindowTracked(w1));
        world.closeWindow(w1);
    }

    void runtimeWithZeroModes()
    {
        using namespace PlacementModesTest;
        QList<std::shared_ptr<IPlacementModePlugin>> plugins;

        World world(std::move(plugins));
        QVERIFY(world.start());
        QVERIFY(world.runtime->modeRegistry()->isEmpty());
        QVERIFY(world.runtime->modeRegistry()->fallbackModeId().isEmpty());
        QCOMPARE(world.runtime->snapEngine(), nullptr);
        QCOMPARE(world.runtime->autotileEngine(), nullptr);
        QCOMPARE(world.runtime->scrollEngine(), nullptr);
        QCOMPARE(world.runtime->screenModeRouter()->engineFor(kScreen), nullptr);
        QVERIFY(world.runtime->screenModeRouter()->modeIdFor(kScreen).isEmpty());
        QCOMPARE(world.runtime->layoutSupportForScreen(kScreen), IPlacementEngine::LayoutSupport::None);
        QVERIFY(!world.runtime->anyModeEnabled());

        const QString w1 = world.openWindow(QStringLiteral("w-zero-1"));
        const auto dragPolicy = DragResolver::computeDragPolicy(
            world.runtime->settings(), world.runtime->modeRegistry(), w1, kScreen, world.runtime->contextResolver(),
            /*reorderMode=*/false, /*activeLayoutSuppressed=*/false);
        QVERIFY(!dragPolicy.showOverlay);
        QCOMPARE(dragPolicy.bypassReason, PhosphorProtocol::DragBypassReason::SnappingDisabled);

        world.runtime->virtualDesktopManager()->updateScreenDesktop(kScreen, 2);
        QCoreApplication::processEvents();
        world.closeWindow(w1);
    }

    void mockFourthModeEndToEnd()
    {
        using namespace PlacementModesTest;
        QList<std::shared_ptr<IPlacementModePlugin>> plugins = EngineRuntime::defaultBuiltInModePlugins();
        plugins.append(std::make_shared<PhosphorScrollEngine::ScrollModePlugin>());
        plugins.append(std::make_shared<MonocleModePlugin>());

        World world(std::move(plugins));
        QVERIFY(world.start());

        const PlacementModeRegistry* registry = world.runtime->modeRegistry();
        QVERIFY(registry != nullptr);
        QCOMPARE(registry->modeIds(),
                 QStringList({QStringLiteral("snapping"), QStringLiteral("autotile"), QStringLiteral("scrolling"),
                              kMonocleModeId}));
        QCOMPARE(registry->shortcutScopeForMode(kMonocleModeId), kMonocleModeId);
        QCOMPARE(registry->overviewActionsForMode(kMonocleModeId).size(), 1);
        QCOMPARE(registry->overviewActionsForMode(kMonocleModeId).first().id, QStringLiteral("monocle-cycle"));

        PlacementEngineBase* monocle = world.runtime->engine(kMonocleModeId);
        QVERIFY(monocle != nullptr);

        // Assign screen to custom fourth mode "monocle".
        world.assignModeId(1, kMonocleModeId, QStringLiteral("focus"));
        QVERIFY(monocle->isActiveOnScreen(kScreen));
        QCOMPARE(world.runtime->screenModeRouter()->modeIdFor(kScreen), kMonocleModeId);
        QCOMPARE(world.runtime->screenModeRouter()->engineFor(kScreen), monocle);

        // Verify DragResolver resolves EngineBypass from the custom plugin.
        const auto dragPolicy = DragResolver::computeDragPolicy(
            world.runtime->settings(), registry, QStringLiteral("w-any"), kScreen, world.runtime->contextResolver(),
            /*reorderMode=*/false, /*activeLayoutSuppressed=*/false);
        QVERIFY(!dragPolicy.showOverlay);
        QCOMPARE(dragPolicy.bypassReason, PhosphorProtocol::DragBypassReason::EngineOwnedScreen);

        // Verify OverlayService queries custom mode visual model, OSD description, and preset rows.
        const QVariantMap osdDesc =
            world.runtime->overlayService()->describeContextOsdForScreen(kScreen, QStringLiteral("focus"));
        QCOMPARE(osdDesc.value(QStringLiteral("modeId")).toString(), kMonocleModeId);
        QCOMPARE(osdDesc.value(QStringLiteral("title")).toString(), QStringLiteral("Monocle (focus)"));
        QCOMPARE(world.runtime->overlayService()->visibleLayoutCount(kScreen), 2);
        const QVariantList overlayRows = world.runtime->overlayService()->buildLayoutsList(kScreen);
        QCOMPARE(overlayRows.size(), 2);
        QCOMPARE(overlayRows.at(0).toMap().value(QStringLiteral("id")).toString(), QStringLiteral("monocle:focus"));
        QCOMPARE(overlayRows.at(1).toMap().value(QStringLiteral("id")).toString(), QStringLiteral("monocle:stack"));

        // Verify plugin rule action registration reached ActionRegistry.
        QVERIFY(PhosphorRules::ActionRegistry::instance().isRegistered(QStringLiteral("monocle.pinTop")));

        // Verify plugin shortcut appears in both shortcutCatalog and cheatsheetModel.
        const auto hasShortcutId = [](const QVariantList& rows, const QString& id) {
            for (const QVariant& row : rows) {
                if (row.toMap().value(QStringLiteral("id")).toString() == id) {
                    return true;
                }
            }
            return false;
        };
        QVERIFY(hasShortcutId(world.runtime->shortcutManager()->shortcutCatalog(), QStringLiteral("monocle_cycle")));
        QVERIFY(hasShortcutId(world.runtime->shortcutManager()->cheatsheetModel(), QStringLiteral("monocle_cycle")));

        // Verify UnifiedLayoutController exposes and applies custom mode presets.
        UnifiedLayoutController* controller = world.runtime->unifiedLayoutController();
        QVERIFY(controller != nullptr);
        controller->setCurrentScreenName(kScreen);
        controller->setCurrentLayoutSupport(world.runtime->layoutSupportForScreen(kScreen));
        const auto layouts = controller->layouts();
        bool foundStackPreset = false;
        for (const auto& info : layouts) {
            if (info.id == QLatin1String("monocle:stack")) {
                foundStackPreset = true;
                break;
            }
        }
        QVERIFY(foundStackPreset);

        QSignalSpy presetSpy(controller, &UnifiedLayoutController::modePresetApplied);
        QVERIFY(controller->applyLayoutById(QStringLiteral("monocle:stack")));
        QCoreApplication::processEvents();
        QCOMPARE(presetSpy.count(), 1);
        QCOMPARE(presetSpy.first().at(0).toString(), kMonocleModeId);
        QCOMPARE(presetSpy.first().at(1).toString(), QStringLiteral("monocle:stack"));

        // Open two windows and verify MonocleEngine tracks, focuses, and routes them end-to-end.
        const QString w1 = world.openWindow(QStringLiteral("w-monocle-1"));
        const QString w2 = world.openWindow(QStringLiteral("w-monocle-2"));
        QVERIFY(monocle->isWindowTracked(w1));
        QVERIFY(monocle->isWindowTracked(w2));
        QVERIFY(monocle->isWindowTiled(w1));
        QVERIFY(monocle->isWindowTiled(w2));

        // Verify EngineRouting resolves held, live, screenOverride, and hidden-context paths.
        EngineRouting::ModeRoutingInputs routing;
        routing.trackedScreen = [&](const QString& wid) {
            return world.runtime->windowTracker()->service()->screenForWindow(wid);
        };
        routing.placeOnScreen = [](const QString& wid, const QString&) {
            if (wid == QLatin1String("hidden-win")) {
                return EngineRouting::WindowPlace{.desktop = 2, .activity = QString(), .inView = false};
            }
            return EngineRouting::WindowPlace{.desktop = 1, .activity = QString(), .inView = true};
        };
        routing.configuredModeId = [](const QString&, int desktop, const QString&) {
            return desktop == 2 ? kMonocleModeId : QString(PhosphorLayout::ModeId::Snapping);
        };
        routing.liveModeId = [&](const QString& sid) {
            if (sid == QLatin1String("override-screen")) {
                return QString(PhosphorLayout::ModeId::Scrolling);
            }
            return QString(PhosphorLayout::ModeId::Snapping);
        };
        routing.heldModeId = [&](const QString& wid) {
            return !monocle->heldScreenForWindow(wid).isEmpty() ? monocle->modeId() : QString();
        };
        routing.fallbackModeId = registry->fallbackModeId();

        // Held window wins even when liveModeId reports snapping.
        QCOMPARE(EngineRouting::windowEngineModeId(routing, w1), kMonocleModeId);
        // Unheld window with screenOverride uses liveModeId(screenOverride).
        QCOMPARE(
            EngineRouting::windowEngineModeId(routing, QStringLiteral("unheld-win"), QStringLiteral("override-screen")),
            QString(PhosphorLayout::ModeId::Scrolling));
        // Hidden-context window uses configuredModeId(screen, desktop, activity).
        QCOMPARE(EngineRouting::windowEngineModeId(routing, QStringLiteral("hidden-win"), kScreen), kMonocleModeId);
        // Registry-aware engineId lookup resolves custom mode engines.
        QCOMPARE(EngineRouting::engineIdForModeId(kMonocleModeId, registry), kMonocleModeId);

        // Verify overlayVisualModel, queryModeState, invokeModeAction, and shortcut dispatch.
        const QVariantMap visualModel =
            world.runtime->overlayService()->overlayVisualModelForScreen(kScreen, QStringLiteral("card"), {});
        QCOMPARE(visualModel.value(QStringLiteral("modeId")).toString(), kMonocleModeId);
        QCOMPARE(visualModel.value(QStringLiteral("preset")).toString(), QStringLiteral("stack"));
        QCOMPARE(visualModel.value(QStringLiteral("windowCount")).toInt(), 2);

        const QVariantMap stateBefore = monocle->queryModeState(kScreen);
        QCOMPARE(stateBefore.value(QStringLiteral("focusedWindow")).toString(), w2);

        const QVariantMap actionResult =
            monocle->invokeModeAction(QStringLiteral("cycleTop"), {{QStringLiteral("screenId"), kScreen}});
        QVERIFY(actionResult.value(QStringLiteral("handled")).toBool());
        QCOMPARE(actionResult.value(QStringLiteral("focused")).toString(), w1);
        QCOMPARE(monocle->queryModeState(kScreen).value(QStringLiteral("focusedWindow")).toString(), w1);

        // Trigger the registered plugin shortcut and verify dispatch back to MonocleEngine::invokeModeAction.
        QVERIFY(!world.shortcutBackend.isNull());
        world.shortcutBackend->trigger(QStringLiteral("monocle_cycle"));
        QCOMPARE(monocle->queryModeState(kScreen).value(QStringLiteral("focusedWindow")).toString(), w2);

        // Switch away to snapping and confirm clean release of tracked windows.
        world.assignMode(1, Mode::Snapping);
        QVERIFY(!monocle->isActiveOnScreen(kScreen));
        QVERIFY(!monocle->isWindowTracked(w1));
        QVERIFY(!monocle->isWindowTracked(w2));
        QCOMPARE(world.runtime->screenModeRouter()->modeIdFor(kScreen), QString(PhosphorLayout::ModeId::Snapping));

        world.closeWindow(w1);
        world.closeWindow(w2);
    }

    void builtInPluginsAndEngineHooks()
    {
        using namespace PlacementModesTest;

        // Verify built-in plugin descriptors.
        PhosphorSnapEngine::SnapModePlugin snapPlugin;
        PhosphorTileEngine::AutotileModePlugin autotilePlugin;
        PhosphorScrollEngine::ScrollModePlugin scrollPlugin;

        const PlacementModeDescriptor snapDesc = snapPlugin.descriptor();
        QVERIFY(snapDesc.isValid());
        QCOMPARE(snapDesc.id, QString(PhosphorLayout::ModeId::Snapping));
        QVERIFY(snapDesc.fallbackEligible);
        QVERIFY(snapDesc.layoutIdPrefix.isEmpty());
        QCOMPARE(snapDesc.dragModel, PlacementModeDragModel::ZoneOverlay);

        const PlacementModeDescriptor autoDesc = autotilePlugin.descriptor();
        QVERIFY(autoDesc.isValid());
        QCOMPARE(autoDesc.id, QString(PhosphorLayout::ModeId::Autotile));
        QVERIFY(!autoDesc.fallbackEligible);
        QCOMPARE(autoDesc.layoutIdPrefix, QStringLiteral("autotile:"));
        QCOMPARE(autoDesc.dragModel, PlacementModeDragModel::DragInsert);

        const PlacementModeDescriptor scrollDesc = scrollPlugin.descriptor();
        QVERIFY(scrollDesc.isValid());
        QCOMPARE(scrollDesc.id, QString(PhosphorLayout::ModeId::Scrolling));
        QVERIFY(!scrollDesc.fallbackEligible);
        QCOMPARE(scrollDesc.layoutIdPrefix, QStringLiteral("scrolling:"));
        QCOMPARE(scrollDesc.dragModel, PlacementModeDragModel::DragInsert);

        auto plugins = EngineRuntime::defaultBuiltInModePlugins();
        QCOMPARE(plugins.size(), 2);
        plugins.append(std::make_shared<PhosphorScrollEngine::ScrollModePlugin>());
        World world(std::move(plugins));
        QVERIFY(world.start());

        auto* snap = world.runtime->snapEngine();
        auto* autotile = world.runtime->autotileEngine();
        auto* scroll = world.runtime->scrollEngine();
        QVERIFY(snap != nullptr);
        QVERIFY(autotile != nullptr);
        QVERIFY(scroll != nullptr);

        // --- SnapEngine hooks ---
        world.assignMode(1, Mode::Snapping);
        QVERIFY(snap->isActiveOnScreen(kScreen));
        QCOMPARE(snap->dragPolicyForScreen(kScreen), PlacementModeDragModel::ZoneOverlay);
        QCOMPARE(autotile->dragPolicyForScreen(kScreen), PlacementModeDragModel::Passthrough);
        QCOMPARE(scroll->dragPolicyForScreen(kScreen), PlacementModeDragModel::Passthrough);

        const QUuid sampleUuid = QUuid::createUuid();
        const QString bracedUuid = sampleUuid.toString();
        const QString unbracedUuid = sampleUuid.toString(QUuid::WithoutBraces);
        QCOMPARE(snap->formatActiveLayoutId(bracedUuid), bracedUuid);
        QCOMPARE(snap->parseLayoutId(bracedUuid), std::optional<QString>(bracedUuid));
        QCOMPARE(snap->parseLayoutId(unbracedUuid), std::optional<QString>(bracedUuid));
        QCOMPARE(snap->parseLayoutId(QStringLiteral("snapping:") + unbracedUuid), std::optional<QString>(bracedUuid));
        QCOMPARE(snap->parseLayoutId(QString(PhosphorZones::NoSnappingLayout)),
                 std::optional<QString>(QString(PhosphorZones::NoSnappingLayout)));
        QVERIFY(!snap->parseLayoutId(QStringLiteral("autotile:bsp")).has_value());

        const auto snapPresets = snap->availablePresets(kScreen);
        QVERIFY(!snapPresets.isEmpty());
        QVERIFY(snapPresets.last().isNone);
        QVERIFY(!snap->applyPreset(kScreen, QStringLiteral("autotile:bsp"), false));
        QVERIFY(!snap->applyPreset(kScreen, QUuid::createUuid().toString(), false));
        QVERIFY(!snap->applyPreset(kScreen, QUuid::createUuid().toString(), true));
        QVERIFY(snap->applyPreset(kScreen, QString(PhosphorZones::NoSnappingLayout), true));
        const QVariantMap noSnapOsd = snap->describeContextOsd(kScreen, QString(PhosphorZones::NoSnappingLayout));
        QCOMPARE(noSnapOsd.value(QStringLiteral("id")).toString(), QString(PhosphorZones::NoSnappingLayout));
        QCOMPARE(noSnapOsd.value(QStringLiteral("title")).toString(), QStringLiteral("Snapping"));
        QCOMPARE(
            snap->overlayVisualModel(kScreen, QStringLiteral("zones"), {}).value(QStringLiteral("modeId")).toString(),
            QString(PhosphorLayout::ModeId::Snapping));
        QCOMPARE(snap->handoffMetadata(QStringLiteral("w-none")).value(QStringLiteral("modeId")).toString(),
                 QString(PhosphorLayout::ModeId::Snapping));
        QCOMPARE(snap->queryModeState(kScreen).value(QStringLiteral("modeId")).toString(),
                 QString(PhosphorLayout::ModeId::Snapping));
        QVERIFY(!snap->invokeModeAction(QStringLiteral("unknownAction"), {}).value(QStringLiteral("handled")).toBool());

        // --- AutotileEngine hooks ---
        world.assignMode(1, Mode::Autotile);
        QVERIFY(autotile->isActiveOnScreen(kScreen));
        QCOMPARE(autotile->dragPolicyForScreen(kScreen), PlacementModeDragModel::DragInsert);
        QCOMPARE(snap->dragPolicyForScreen(kScreen), PlacementModeDragModel::Passthrough);
        QCOMPARE(autotile->formatActiveLayoutId(QStringLiteral("bsp")), QStringLiteral("autotile:bsp"));
        QCOMPARE(autotile->parseLayoutId(QStringLiteral("autotile:bsp")),
                 std::optional<QString>(QStringLiteral("bsp")));
        QVERIFY(!autotile->parseLayoutId(QStringLiteral("scrolling:none")).has_value());
        QVERIFY(!autotile->availablePresets(kScreen).isEmpty());
        QVERIFY(!autotile->applyPreset(kScreen, QStringLiteral("scrolling:none"), false));
        QVERIFY(!autotile->applyPreset(kScreen, QStringLiteral("autotile:nonexistent-algo"), false));
        QVERIFY(autotile->applyPreset(kScreen, QStringLiteral("autotile:bsp"), true));
        QCOMPARE(autotile->overlayVisualModel(kScreen, QStringLiteral("tile"), {})
                     .value(QStringLiteral("modeId"))
                     .toString(),
                 QString(PhosphorLayout::ModeId::Autotile));
        QCOMPARE(autotile->describeContextOsd(kScreen, QStringLiteral("bsp"))
                     .value(QStringLiteral("algorithmId"))
                     .toString(),
                 QStringLiteral("bsp"));
        QCOMPARE(autotile->handoffMetadata(QStringLiteral("w-none")).value(QStringLiteral("modeId")).toString(),
                 QString(PhosphorLayout::ModeId::Autotile));
        QCOMPARE(autotile->queryModeState(kScreen).value(QStringLiteral("modeId")).toString(),
                 QString(PhosphorLayout::ModeId::Autotile));
        QVERIFY(!autotile
                     ->invokeModeAction(QStringLiteral("increaseMasterRatio"),
                                        {{QStringLiteral("screenId"), kScreen},
                                         {QStringLiteral("delta"), QStringLiteral("not-a-number")}})
                     .value(QStringLiteral("handled"))
                     .toBool());
        QVERIFY(!autotile
                     ->invokeModeAction(QStringLiteral("increaseMasterRatio"),
                                        {{QStringLiteral("screenId"), kScreen},
                                         {QStringLiteral("delta"), std::numeric_limits<double>::quiet_NaN()}})
                     .value(QStringLiteral("handled"))
                     .toBool());
        QVERIFY(autotile
                    ->invokeModeAction(QStringLiteral("increaseMasterRatio"),
                                       {{QStringLiteral("screenId"), kScreen}, {QStringLiteral("delta"), 0.05}})
                    .value(QStringLiteral("handled"))
                    .toBool());

        // --- ScrollEngine hooks ---
        world.assignMode(1, Mode::Scrolling);
        QVERIFY(scroll->isActiveOnScreen(kScreen));
        QCOMPARE(scroll->dragPolicyForScreen(kScreen), PlacementModeDragModel::DragInsert);
        QCOMPARE(autotile->dragPolicyForScreen(kScreen), PlacementModeDragModel::Passthrough);
        QCOMPARE(scroll->formatActiveLayoutId(bracedUuid), QStringLiteral("scrolling:") + bracedUuid);
        QCOMPARE(scroll->parseLayoutId(QStringLiteral("scrolling:") + bracedUuid), std::optional<QString>(bracedUuid));
        QCOMPARE(scroll->parseLayoutId(QStringLiteral("scrolling:none")),
                 std::optional<QString>(QStringLiteral("none")));
        QVERIFY(!scroll->parseLayoutId(QStringLiteral("autotile:bsp")).has_value());
        QVERIFY(!scroll->availablePresets(kScreen).isEmpty());
        QVERIFY(!scroll->applyPreset(kScreen, QStringLiteral("scrolling:") + QUuid::createUuid().toString(), false));
        QVERIFY(!scroll->applyPreset(kScreen, QStringLiteral("scrolling:") + QUuid::createUuid().toString(), true));
        QVERIFY(scroll->applyPreset(kScreen, QStringLiteral("scrolling:none"), true));
        QCOMPARE(scroll->overlayVisualModel(kScreen, QStringLiteral("stripAxis"), {})
                     .value(QStringLiteral("modeId"))
                     .toString(),
                 QString(PhosphorLayout::ModeId::Scrolling));
        QCOMPARE(scroll->describeContextOsd(kScreen, QStringLiteral("none")).value(QStringLiteral("modeId")).toString(),
                 QString(PhosphorLayout::ModeId::Scrolling));
        QCOMPARE(scroll->handoffMetadata(QStringLiteral("w-none")).value(QStringLiteral("modeId")).toString(),
                 QString(PhosphorLayout::ModeId::Scrolling));
        QCOMPARE(scroll->queryModeState(kScreen).value(QStringLiteral("modeId")).toString(),
                 QString(PhosphorLayout::ModeId::Scrolling));
        QVERIFY(scroll->invokeModeAction(QStringLiteral("centerColumn"), {{QStringLiteral("screenId"), kScreen}})
                    .value(QStringLiteral("handled"))
                    .toBool());
    }

    void passthroughDragModelAndLayoutSupportNone()
    {
        using namespace PlacementModesTest;
        QList<std::shared_ptr<IPlacementModePlugin>> plugins = EngineRuntime::defaultBuiltInModePlugins();
        plugins.append(std::make_shared<MonocleModePlugin>(PlacementModeDragModel::Passthrough,
                                                           PhosphorEngine::LayoutSupport::None));

        World world(std::move(plugins));
        QVERIFY(world.start());

        world.assignModeId(1, kMonocleModeId, QStringLiteral("focus"));
        PlacementEngineBase* monocle = world.runtime->engine(kMonocleModeId);
        QVERIFY(monocle != nullptr);
        QVERIFY(monocle->isActiveOnScreen(kScreen));
        QCOMPARE(monocle->dragPolicyForScreen(kScreen), PlacementModeDragModel::Passthrough);
        QCOMPARE(world.runtime->layoutSupportForScreen(kScreen), IPlacementEngine::LayoutSupport::None);

        // Passthrough drag policy must not trigger EngineOwnedScreen float bypass.
        const QString w1 = world.openWindow(QStringLiteral("w-pass-1"));
        const auto dragPolicy = DragResolver::computeDragPolicy(
            world.runtime->settings(), world.runtime->modeRegistry(), w1, kScreen, world.runtime->contextResolver(),
            /*reorderMode=*/false, /*activeLayoutSuppressed=*/false);
        QVERIFY(!dragPolicy.showOverlay);
        QCOMPARE(dragPolicy.bypassReason, PhosphorProtocol::DragBypassReason::SnappingDisabled);

        // Live beginDrag / endDrag returns NoOp (not ApplyFloat) on a Passthrough mode screen.
        DragResolver* dragResolver = world.runtime->dragResolver();
        QVERIFY(dragResolver != nullptr);
        const auto livePolicy = dragResolver->beginDrag(w1, 100, 100, 800, 600, kScreen, 0);
        QCOMPARE(livePolicy.bypassReason, PhosphorProtocol::DragBypassReason::SnappingDisabled);
        const auto outcome = dragResolver->endDrag(w1, 400, 400, 0, 0, false);
        QCOMPARE(outcome.action, PhosphorProtocol::DragOutcome::Action::NoOp);

        // LayoutSupport::None hides layouts in both UnifiedLayoutController and OverlayService.
        UnifiedLayoutController* controller = world.runtime->unifiedLayoutController();
        controller->setCurrentScreenName(kScreen);
        controller->setCurrentLayoutSupport(world.runtime->layoutSupportForScreen(kScreen));
        QVERIFY(controller->layouts().isEmpty());
        QVERIFY(!controller->applyLayoutById(QStringLiteral("monocle:stack")));
        QCOMPARE(world.runtime->overlayService()->visibleLayoutCount(kScreen), 0);
        QVERIFY(world.runtime->overlayService()->buildLayoutsList(kScreen).isEmpty());

        // toggleScreenMode() must cleanly toggle OUT of a custom mode into Snapping and Autotile.
        auto* snapLayout = new PhosphorZones::Layout(QStringLiteral("Two Halves"), world.runtime->layoutManager());
        world.runtime->layoutManager()->addLayout(snapLayout);
        world.runtime->layoutManager()->setActiveLayout(snapLayout);
        world.runtime->windowTracker()->cursorScreenChanged(kScreen);
        Q_EMIT world.runtime->shortcutManager()->toggleAutotileRequested();
        QCoreApplication::processEvents();
        QCOMPARE(world.runtime->screenModeRouter()->modeIdFor(kScreen), QString(PhosphorLayout::ModeId::Snapping));

        world.assignModeId(1, kMonocleModeId, QStringLiteral("focus"));
        QCOMPARE(world.runtime->screenModeRouter()->modeIdFor(kScreen), kMonocleModeId);
        const auto toggleToAutotile = world.runtime->controlService()->toggleAutotileForScreen(kScreen);
        QVERIFY(toggleToAutotile.has_value());
        QCoreApplication::processEvents();
        QCOMPARE(world.runtime->screenModeRouter()->modeIdFor(kScreen), QString(PhosphorLayout::ModeId::Autotile));

        world.closeWindow(w1);
    }

    void initStopInitReentry()
    {
        using namespace PlacementModesTest;
        EngineRuntime::Platform platform;
        platform.layerShell = std::make_unique<StubLayerShellTransport>();
        platform.physicalScreens = std::make_unique<OneScreenSource>();
        platform.desktops = std::make_unique<FixedDesktopBackend>(3);
        platform.useGeometrySensors = false;
        auto plugins = EngineRuntime::defaultBuiltInModePlugins();
        plugins.append(std::make_shared<PhosphorScrollEngine::ScrollModePlugin>());
        platform.modePlugins = std::move(plugins);
        EngineRuntime runtime(std::move(platform));

        // First init() followed by stop() without start() must tear down cleanly.
        QVERIFY(runtime.init());
        QVERIFY(runtime.modeRegistry() != nullptr);
        QVERIFY(runtime.snapEngine() != nullptr);
        runtime.stop();
        QCOMPARE(runtime.modeRegistry(), nullptr);
        QCOMPARE(runtime.snapEngine(), nullptr);

        // Second init() + start() + stop() succeeds with fresh registry and engines.
        QVERIFY(runtime.init());
        runtime.shortcutManager()->setBackendForTesting(std::make_unique<StubShortcutBackend>());
        runtime.start();
        QVERIFY(runtime.modeRegistry() != nullptr);
        QCOMPARE(runtime.modeRegistry()->count(), 3);
        QVERIFY(runtime.snapEngine() != nullptr);
        QCOMPARE(runtime.screenModeRouter()->modeIdFor(kScreen), QString(PhosphorLayout::ModeId::Snapping));
        runtime.stop();
    }
};

QTEST_MAIN(TestPlacementModes)
#include "test_placement_modes.moc"
