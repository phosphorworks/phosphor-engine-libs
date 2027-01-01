// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The construction and teardown of the module's objects. The order of the
// steps below is the order in which the objects need each other. The
// registration with the host is in placementcomposition_register.cpp.

#include "placementcomposition.h"

#include "placementchrome.h"
#include "placementmodulelogging.h"
#include "placementservicewatcher.h"

#include "appstate/appstate.h"
#include "appstate/settingstransfer.h"
#include "pageids.h"
#include "pages/algorithmcatalog.h"
#include "pages/algorithmtuning.h"
#include "pages/animationconstants.h"
#include "pages/animationspagecontroller.h"
#include "pages/configpage.h"
#include "pages/decorationpagecontroller.h"
#include "pages/fontstyles.h"
#include "pages/generalpagecontroller.h"
#include "pages/gesturebindingspart.h"
#include "pages/layoutlibrary.h"
#include "pages/monitorscope.h"
#include "pages/namedworkspaces.h"
#include "pages/overlayspagecontroller.h"
#include "pages/pagedata.h"
#include "pages/pagekeys.h"
#include "pages/pagetopology.h"
#include "pages/perscreenoverrides.h"
#include "pages/placementorder.h"
#include "pages/profilepagecontroller.h"
#include "pages/quicklayoutslots.h"
#include "pages/runningwindows.h"
#include "pages/screenassignments.h"
#include "pages/scrollingconstants.h"
#include "pages/scrollingtriggers.h"
#include "pages/settingscatalog.h"
#include "pages/settingsvaluesource.h"
#include "pages/shortcutrecorder.h"
#include "pages/snappingtriggers.h"
#include "pages/tilingtriggers.h"
#include "pages/virtualscreenstaging.h"
#include "qml/placementcontext.h"
#include "rules/rulecontroller.h"
#include "rules/rulelookups.h"
#include "rules/rulemodel.h"
#include "search/searchproviders.h"
#include "services/algorithmservice.h"
#include "services/layoutstore.h"
#include "services/pageregistry.h"
#include "services/stagingservice.h"
#include "shaderpreview/shaderpreviewcontroller.h"
#include "stores/profilestore.h"
#include "stores/shaderpresetbridge.h"
#include "utils/placementipcclient.h"
#include "utils/registryshaderpreviewbackend.h"
#include "utils/screenhelper.h"

#include <PhosphorAnimation/AnimationShaderRegistry.h>
#include <PhosphorControl/ApplicationController.h>
#include <PhosphorControl/ModuleContext.h>
#include <PhosphorControl/ModuleMetadata.h>
#include <PhosphorControl/PageRegistry.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/Constants.h>
#include <PhosphorEngineRuntime/LayoutBundleBuilder.h>
#include <PhosphorEngineRuntime/PlacementSettingsHost.h>
#include <PhosphorEngineRuntime/ScreenIdResolver.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/ShaderRegistry.h>
#include <PhosphorPointer/PointerShaderRegistry.h>
#include <PhosphorRules/RuleStoreWatcher.h>
#include <PhosphorShaders/ShaderPresetRegistry.h>
#include <PhosphorShaders/ShaderPresetStore.h>
#include <PhosphorSurface/SurfaceShaderRegistry.h>
#include <PhosphorTiles/AlgorithmRegistry.h>
#include <PhosphorTiles/ScriptedAlgorithmLoader.h>
#include <PhosphorWorkspaces/WorkspaceReconciler.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/ScrollingTemplateStore.h>

#include <QDir>
#include <QGuiApplication>
#include <QStandardPaths>
#include <QStringList>

#include <algorithm>
#include <memory>
#include <type_traits>
#include <utility>

namespace PhosphorPlacementSettings {

namespace {

/// Register the XDG search folders of the shader pack registry @p registry
/// (an animation, surface or pointer registry). The system folders come
/// lowest priority first, since the loaders take the last match, and the
/// user folder comes last, so it wins. The user folder is made first, so
/// that the watcher watches it directly. @p subdir is the user*Subdir()
/// constant of ConfigDefaults, with its leading '/'. A subdirectory that the
/// host did not set (the surface packs, PhosphorSurfaceShaders::
/// setSurfacePackDataSubdir()) is empty. Then the registry gets no folder,
/// since the folder would be each XDG data directory itself.
template<typename Registry>
void registerXdgPackDirs(Registry& registry, const QString& subdir)
{
    if (QStringView(subdir).mid(1).isEmpty()) {
        qCWarning(lcPlacementModule) << "The host set no data subdirectory for a shader pack family, so the module"
                                     << "reads none of its installed or user packs";
        return;
    }
    QStringList dirs =
        QStandardPaths::locateAll(QStandardPaths::GenericDataLocation, subdir.mid(1), QStandardPaths::LocateDirectory);
    std::reverse(dirs.begin(), dirs.end());
    const QString userDir = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + subdir;
    if (!dirs.contains(userDir)) {
        dirs.append(userDir);
    }
    QDir().mkpath(userDir);
    registry.setUserPath(userDir);
    registry.addSearchPaths(dirs);
}

/// The QObject that @p member holds, or null for a member that is not a
/// QObject or holds nothing.
template<typename T>
QObject* qObjectOf(const std::unique_ptr<T>& member)
{
    if constexpr (std::is_base_of_v<QObject, T>) {
        return member.get();
    } else {
        return nullptr;
    }
}

QVariant part(QObject* object)
{
    return QVariant::fromValue(object);
}

} // namespace

PlacementComposition::PlacementComposition(PhosphorControl::ModuleContext& context, ResolvedPlacementHost host,
                                           QObject* parent)
    : QObject(parent)
    , m_app(context.application())
    , m_partsOwner(std::make_unique<QObject>())
    , m_pagesOwner(std::make_unique<QObject>())
    , m_context(std::make_unique<QObject>())
{
    const QStringList moduleIds = context.moduleIds();
    m_hasStandaloneSnappingModule = moduleIds.contains(QStringLiteral("placement-snapping"));
    m_hasStandaloneTilingModule = moduleIds.contains(QStringLiteral("placement-tiling"));
    m_hasStandaloneScrollingModule = moduleIds.contains(QStringLiteral("placement-scrolling"));
    // The screen-id resolver goes in before Settings loads, so the first load
    // turns connector names in per-screen keys into screen ids.
    ensureScreenIdResolver();

    // Shared control-core session: opens the host's config backend through
    // ModuleContext::configBackend(), creates the RuleStore beside it, and
    // owns the shared Settings, PlacementIpcClient, PlacementServiceWatcher,
    // and PlacementCoreSettings for placement.so and sibling mode modules.
    m_controlSession = PhosphorPlacementControlCore::PlacementControlSession::acquire(context, std::move(host));
    if (!m_controlSession) {
        return;
    }

    m_settings = m_controlSession->ensureSettings();
    if (m_settings == nullptr) {
        return;
    }
    // The QML of the pages reads this Settings and PlacementControlSession
    // (PlacementContext). The module hands the slot back to another composition
    // when this one goes.
    installSettings();

    m_pages = std::make_unique<PageRegistry>();
    m_staging = std::make_unique<StagingService>();
    m_screenHelper = std::make_unique<ScreenHelper>(m_settings, nullptr, m_controlSession->ipcClient());
    m_settingsValues = std::make_unique<SettingsValueSource>(*m_settings);
    connect(m_controlSession.get(), &PhosphorPlacementControlCore::PlacementControlSession::settingsBaselineChanged,
            m_settingsValues.get(), &PhosphorControl::ConfigValueSource::baselineChanged);

    build();
    buildPages();
    m_controlSession->startIpc();
    registerInto(context);
}

PlacementComposition::~PlacementComposition()
{
    // The lambdas go first, so nothing below runs one.
    m_context.reset();
    // Stop the shared IPC connection when this composition is the last holder.
    if (m_controlSession && m_controlSession.use_count() == 1) {
        m_controlSession->stopIpc();
    }
    // The label lookups of the rule controller read the catalog, the scope,
    // the registries and the rest. Remove them while all of that is alive.
    if (m_rulesPage != nullptr) {
        RuleLookups::clear(*m_rulesPage);
    }
    // The registry borrows the template store through a plain pointer.
    if (m_layoutRegistry) {
        m_layoutRegistry->setScrollingTemplateStore(nullptr);
    }
    if (m_settings != nullptr && PlacementContext::installedSettings() == m_settings) {
        PlacementContext::setSettings(nullptr);
    }
    if (m_controlSession
        && PhosphorPlacementControlCore::PlacementControlSession::activeSession() == m_controlSession.get()) {
        PhosphorPlacementControlCore::PlacementControlSession::setActiveSession(nullptr);
    }
    if (m_controlSession && PlacementContext::installedSession() == m_controlSession.get()) {
        PlacementContext::setSession(nullptr);
    }
    // The members go in the reverse order of their declaration
    // (placementcomposition.h): the chrome, the search providers, the pages,
    // the parts and slices, the session, and then the stores and settings.
}

void PlacementComposition::detachFrom(QObject* application)
{
    if (m_controlSession) {
        m_controlSession->detachFrom(application);
    }
    QList<QObject*> roots{this};
    for (QObject* root : {qObjectOf(m_pages),
                          qObjectOf(m_staging),
                          qObjectOf(m_screenHelper),
                          qObjectOf(m_settingsValues),
                          qObjectOf(m_algorithmRegistry),
                          qObjectOf(m_templateStore),
                          qObjectOf(m_layoutRegistry),
                          qObjectOf(m_scriptLoader),
                          qObjectOf(m_algorithmService),
                          qObjectOf(m_layoutStore),
                          qObjectOf(m_animationShaderRegistry),
                          qObjectOf(m_surfaceShaderRegistry),
                          qObjectOf(m_pointerShaderRegistry),
                          qObjectOf(m_overlayShaderRegistry),
                          qObjectOf(m_presetStore),
                          qObjectOf(m_shaderPreviewBackend),
                          qObjectOf(m_shaderPreviewController),
                          qObjectOf(m_session),
                          qObjectOf(m_partsOwner),
                          qObjectOf(m_algorithmTuning),
                          qObjectOf(m_animationPresets),
                          qObjectOf(m_surfacePresets),
                          qObjectOf(m_pointerPresets),
                          qObjectOf(m_overlayPresets),
                          qObjectOf(m_overlaysPage),
                          qObjectOf(m_profilesPage),
                          qObjectOf(m_pagesOwner),
                          qObjectOf(m_layoutsSearch),
                          qObjectOf(m_rulesSearch),
                          qObjectOf(m_profilesSearch),
                          qObjectOf(m_fallbackModeSearch),
                          qObjectOf(m_chrome),
                          qObjectOf(m_context)}) {
        if (root != nullptr) {
            roots.append(root);
        }
    }
    for (QObject* root : std::as_const(roots)) {
        QObject::disconnect(root, nullptr, application, nullptr);
        const QList<QObject*> children = root->findChildren<QObject*>();
        for (QObject* child : children) {
            QObject::disconnect(child, nullptr, application, nullptr);
        }
    }
}

void PlacementComposition::installSettings()
{
    if (m_controlSession) {
        PhosphorPlacementControlCore::PlacementControlSession::setActiveSession(m_controlSession.get());
        PlacementContext::setSession(m_controlSession.get());
    }
    if (m_settings != nullptr) {
        PlacementContext::setSettings(m_settings);
    }
}

bool PlacementComposition::isBound() const
{
    if (!m_app) {
        return false;
    }
    const auto it = m_pageSlots.constFind(QStringLiteral("general"));
    return it != m_pageSlots.constEnd() && it->controller != nullptr
        && m_app->registry()->controller(scopedPageId(QStringLiteral("general"))) == it->controller;
}

bool PlacementComposition::hasStandaloneSnappingModule() const
{
    return m_hasStandaloneSnappingModule;
}

bool PlacementComposition::hasStandaloneTilingModule() const
{
    return m_hasStandaloneTilingModule;
}

bool PlacementComposition::hasStandaloneScrollingModule() const
{
    return m_hasStandaloneScrollingModule;
}

void PlacementComposition::build()
{
    QObject* const parts = m_partsOwner.get();
    QObject* const ctx = m_context.get();
    Settings& settings = *m_settings;

    m_services.settings = m_settings;
    m_services.pages = m_pages.get();
    m_services.staging = m_staging.get();
    m_services.screens = m_screenHelper.get();
    m_services.localRuleStore = m_controlSession->ruleStore();
    m_services.ipc = m_controlSession->ipcClient();
    m_session = std::make_unique<SettingsSession>(m_services);
    m_controlSession->setSettingsSession(m_session.get());
    connect(m_session.get(), &SettingsSession::savingFinished, m_controlSession.get(),
            &PhosphorPlacementControlCore::PlacementControlSession::notifySettingsBaselineChanged);
    connect(m_controlSession.get(), &PhosphorPlacementControlCore::PlacementControlSession::settingsBaselineChanged,
            ctx, [this] {
                if (!m_session->loading() && !m_session->saving() && m_session->needsSave()) {
                    m_session->reconcilePagesDirty(m_pages->markedPages());
                }
            });
    connect(m_pages.get(), &PageRegistry::dirtyPagesChanged, m_controlSession.get(),
            &PhosphorPlacementControlCore::PlacementControlSession::notifySettingsDirtyChanged);

    // The layout list and the algorithms. Every linked provider library
    // registered its builder at static init, so the bundle needs only the
    // registries of this process. The previews of the pickers stay live
    // when the placement service is down.
    m_algorithmRegistry = std::make_unique<PhosphorTiles::AlgorithmRegistry>(nullptr);
    m_layoutRegistry =
        std::make_unique<PhosphorZones::LayoutRegistry>(m_controlSession->ruleStore(), ConfigDefaults::layoutsSubdir());
    m_templateStore =
        std::make_unique<PhosphorZones::ScrollingTemplateStore>(ConfigDefaults::scrollingTemplatesSubdir());
    m_templateStore->loadTemplates();
    buildStandardLayoutSourceBundle(m_sources, m_layoutRegistry.get(), m_algorithmRegistry.get(),
                                    m_templateStore.get());
    m_layoutRegistry->setScrollingTemplateStore(m_templateStore.get());
    m_layoutRegistry->loadAssignments();
    connect(m_layoutRegistry.get(), &PhosphorZones::LayoutRegistry::quickLayoutSlotsChanged, m_session.get(),
            &SettingsSession::quickLayoutSlotsChanged);
    // External writes of the rules file reach the layout registry with no
    // service running too. load() is idempotent, so an overlap costs nothing.
    m_controlSession->ruleStoreWatcher()->start();

    m_layoutStore = std::make_unique<LayoutStore>(*m_layoutRegistry, m_sources, *m_templateStore, nullptr,
                                                  m_controlSession->ipcClient());
    m_services.layoutStore = m_layoutStore.get();
    // The zone names of the rule editor come from the registry, so every
    // registry reload refreshes them.
    connect(m_layoutStore.get(), &LayoutStore::registryReloaded, ctx, [this] {
        if (m_rulesPage != nullptr) {
            m_rulesPage->refreshZoneLists();
        }
    });
    m_layoutStore->loadLocal();

    // The scripted algorithms. The service is made and wired before the scan,
    // so the first algorithmsChanged reaches every subscriber.
    m_scriptLoader =
        std::make_unique<PhosphorTiles::ScriptedAlgorithmLoader>(scriptedAlgorithmSubdir(), m_algorithmRegistry.get());
    m_algorithmService = std::make_unique<AlgorithmService>(settings, *m_algorithmRegistry, *m_scriptLoader);
    // The layout pickers list the algorithms too.
    connect(m_scriptLoader.get(), &PhosphorTiles::ScriptedAlgorithmLoader::algorithmsChanged, m_layoutStore.get(),
            &LayoutStore::layoutsChanged);
    m_scriptLoader->scanAndRegister();

    m_session->subscribeToDaemon();
    m_layoutStore->subscribeToDaemon();
    m_layoutStore->refreshPrimaryScreenScale();

    // Every Settings NOTIFY is an edit of the active page. Wired before any
    // page binds Settings, so an edit is marked before the pages rebind.
    m_session->connectSettingsEdits();

    // The layouts, desktops and activities that several pages name.
    m_catalog = new SettingsCatalog(*m_layoutStore, parts, m_controlSession->ipcClient());
    m_services.catalog = m_catalog;
    m_catalog->subscribeToDaemon();
    m_workspaces = new NamedWorkspaces(
        settings,
        [this] {
            // A count that did not come from the service is the display
            // fallback of 1 and says nothing about the cap.
            return m_catalog->virtualDesktopCountFromDaemon()
                && m_catalog->virtualDesktopCount() >= PhosphorWorkspaces::WorkspaceReconciler::DefaultDesktopCap;
        },
        PhosphorWorkspaces::WorkspaceReconciler::DefaultDesktopCap, parts,
        m_controlSession->supportsDynamicWorkspaces());
    m_services.workspaces = m_workspaces;
    connect(m_catalog, &SettingsCatalog::virtualDesktopsChanged, m_workspaces, &NamedWorkspaces::atCapChanged);

    // An external config reload waits while there are unsaved edits, and
    // runs once they are gone.
    connect(m_pages.get(), &PageRegistry::dirtyPagesChanged, m_session.get(),
            &SettingsSession::maybeDrainPendingExternalReload);

    // The per-monitor scope that every per-monitor page shares.
    m_monitorScope = new MonitorScope(
        [this] {
            return m_screenHelper->screens();
        },
        parts);
    // The app state, as slices, each over the page registry and the session
    // that are its data. They are children of m_partsOwner, which is
    // destroyed before the session and the registry.
    m_transfer = new SettingsTransfer(settings, parts);
    m_dirty = new DirtyState(*m_pages, *m_session, parts);
    m_edits = new EditActions(*m_pages, *m_session, parts);
    m_view = new ViewState(*m_pages, parts);
    m_configFile = new ConfigFileState(*m_session, parts);
    forwardSessionSignals(*m_session, *m_edits, *m_configFile, m_transfer);

    // The assignments of the Overview page. They are staged, not config: the
    // session keeps their dirty mark, Apply and Discard.
    m_screenAssignments = new ScreenAssignments(
        settings, *m_staging, *m_catalog,
        [this] {
            return m_controlSession->isServiceRunning();
        },
        parts, m_controlSession->ipcClient());
    connect(m_screenAssignments, &ScreenAssignments::edited, ctx, [this] {
        m_session->setNeedsSave(true);
    });
    connect(m_catalog, &SettingsCatalog::activitiesChanged, m_screenAssignments, &ScreenAssignments::scheduleRefresh);
    m_screenAssignments->subscribeToDaemon();
    connect(m_controlSession->serviceWatcher(), &PlacementServiceWatcher::runningChanged, m_screenAssignments,
            &ScreenAssignments::daemonRunningChanged);
    // A per-monitor override can move the strip direction of a screen.
    for (void (Settings::*signal)() :
         {&Settings::perScreenAutotileSettingsChanged, &Settings::perScreenSnappingSettingsChanged,
          &Settings::perScreenZoneSelectorSettingsChanged, &Settings::perScreenScrollingZoneSelectorSettingsChanged,
          &Settings::perScreenScrollingSettingsChanged}) {
        connect(m_settings, signal, m_screenAssignments, &ScreenAssignments::stripAxisChanged);
    }
    connect(m_pages.get(), &PageRegistry::dirtyPagesChanged, m_screenAssignments, &ScreenAssignments::stagingChanged);

    // The shader pack registries, which scan the same XDG folders as the
    // service and follow them through file watching.
    m_animationShaderRegistry = std::make_unique<PhosphorAnimationShaders::AnimationShaderRegistry>();
    registerXdgPackDirs(*m_animationShaderRegistry, ConfigDefaults::userAnimationsSubdir());
    m_surfaceShaderRegistry = std::make_unique<PhosphorSurfaceShaders::SurfaceShaderRegistry>();
    registerXdgPackDirs(*m_surfaceShaderRegistry, ConfigDefaults::userSurfaceSubdir());
    m_pointerShaderRegistry = std::make_unique<PhosphorPointerShaders::PointerShaderRegistry>();
    registerXdgPackDirs(*m_pointerShaderRegistry, ConfigDefaults::userPointerSubdir());
    // The overlay registry adds the standard search folders itself.
    m_overlayShaderRegistry = std::make_unique<ShaderRegistry>();

    // The presets of each family, seeded from the packs found so far and
    // again on each rescan, so a pack added while the window is open brings
    // its presets.
    m_presetStore = std::make_unique<PhosphorShaders::ShaderPresetStore>(nullptr);
    m_presetStore->load(PhosphorShaders::standardUserPresetRoot(ConfigDefaults::shaderPresetsSubdir()));
    const auto syncAnimation = [this] {
        PhosphorShaders::seedPackPresets(m_presetStore->registry(), PhosphorShaders::ShaderFamily::Animation,
                                         m_animationShaderRegistry->availableEffects());
    };
    const auto syncSurface = [this] {
        PhosphorShaders::seedPackPresets(m_presetStore->registry(), PhosphorShaders::ShaderFamily::Surface,
                                         m_surfaceShaderRegistry->availableEffects());
    };
    const auto syncPointer = [this] {
        PhosphorShaders::seedPackPresets(m_presetStore->registry(), PhosphorShaders::ShaderFamily::Pointer,
                                         m_pointerShaderRegistry->availableEffects());
    };
    const auto syncOverlay = [this] {
        PhosphorShaders::seedPackPresets(m_presetStore->registry(), PhosphorShaders::ShaderFamily::Overlay,
                                         m_overlayShaderRegistry->availableShaders());
    };
    syncAnimation();
    syncSurface();
    syncPointer();
    syncOverlay();
    connect(m_animationShaderRegistry.get(), &PhosphorAnimationShaders::AnimationShaderRegistry::effectsChanged, ctx,
            syncAnimation);
    connect(m_surfaceShaderRegistry.get(), &PhosphorSurfaceShaders::SurfaceShaderRegistry::effectsChanged, ctx,
            syncSurface);
    connect(m_pointerShaderRegistry.get(), &PhosphorPointerShaders::PointerShaderRegistry::effectsChanged, ctx,
            syncPointer);
    connect(m_overlayShaderRegistry.get(), &PhosphorShaders::ShaderRegistry::shadersChanged, ctx, syncOverlay);
    m_animationPresets =
        std::make_unique<ShaderPresetBridge>(*m_presetStore, PhosphorShaders::ShaderFamily::Animation, parts);
    m_surfacePresets =
        std::make_unique<ShaderPresetBridge>(*m_presetStore, PhosphorShaders::ShaderFamily::Surface, parts);
    m_pointerPresets =
        std::make_unique<ShaderPresetBridge>(*m_presetStore, PhosphorShaders::ShaderFamily::Pointer, parts);
    m_overlayPresets =
        std::make_unique<ShaderPresetBridge>(*m_presetStore, PhosphorShaders::ShaderFamily::Overlay, parts);

    // The animations controller: the per-event timing and pack assignment,
    // both config keys.
    m_animationsPage = new AnimationsPageController(m_animationShaderRegistry.get(), m_settings, parts);
    m_services.animations = m_animationsPage;
    // An unsaved animation change can come from a file watcher while the
    // user is on another page. Mark the animations page that the user is on,
    // or else Animations > General.
    connect(m_animationsPage, &AnimationsPageController::pendingChangesChanged, ctx, [this] {
        if (m_session->loading() || m_session->saving() || !m_animationsPage->hasPendingChanges()) {
            return;
        }
        const QString activePage = m_pages->activePage();
        const QString target =
            activePage.startsWith(QLatin1String("animations-")) ? activePage : QStringLiteral("animations-general");
        m_pages->beginExternalEdit(target);
        m_session->setNeedsSave(true);
        m_pages->endExternalEdit();
    });

    // The decoration controller: the decoration tree, a config key whose
    // NOTIFY already marks the page, so the controller stages nothing. It is
    // a headless domain (placementcomposition_register.cpp), and owns the
    // pointer, which is one of its surfaces.
    m_decorationPage =
        new DecorationPageController(m_surfaceShaderRegistry.get(), m_settings, m_pointerShaderRegistry.get(), parts);

    // The rule controller: stages rules and commits them directly to the
    // locked, 3-way-merged local RuleStore so the daemon's file watcher picks
    // them up with no wire push.
    m_rulesPage = new RuleController(scopedPageId(QStringLiteral("rules")), m_controlSession->ruleStore(), parts);
    m_services.rules = m_rulesPage;
    // The dirty mark of the Rules page compares the staged model with the
    // last snapshot, so it follows each edit of the model. modelReset is not
    // wired: it fires before the snapshot is taken again, and would mark the
    // page on every load. rulesLoaded, revertFinished and applyResult come
    // after the snapshot and after load() and save() cleared the marks.
    const auto reattributeRuleDirty = [this] {
        if (m_session->loading() || m_session->saving()) {
            return;
        }
        m_session->reconcileRuleBackedDirty();
    };
    connect(m_rulesPage, &RuleController::dirtyChanged, ctx, reattributeRuleDirty);
    connect(m_rulesPage, &RuleController::hasInvalidDraftChanged, ctx, reattributeRuleDirty);
    connect(m_rulesPage, &RuleController::rulesLoaded, ctx, [this] {
        m_session->reconcileRuleBackedDirty();
    });
    connect(m_rulesPage, &RuleController::revertFinished, ctx, [this](bool) {
        m_session->reconcileRuleBackedDirty();
    });
    connect(m_rulesPage, &RuleController::applyResult, ctx, [this](bool, const QString&) {
        m_session->reconcileRuleBackedDirty();
    });
    if (RuleModel* ruleModel = m_rulesPage->model()) {
        connect(ruleModel, &QAbstractItemModel::dataChanged, ctx, reattributeRuleDirty);
        connect(ruleModel, &QAbstractItemModel::rowsInserted, ctx, reattributeRuleDirty);
        connect(ruleModel, &QAbstractItemModel::rowsRemoved, ctx, reattributeRuleDirty);
        connect(ruleModel, &QAbstractItemModel::rowsMoved, ctx, reattributeRuleDirty);
    }

    // The profiles controller stages the active profile. It is a headless
    // domain attached to the Profiles page.
    m_profilesPage = std::make_unique<ProfilePageController>(settings, *m_rulesPage, parts);
    m_services.profiles = m_profilesPage.get();

    // The rule list labels and the zone pickers of the rule editor, after
    // the last registry that they read.
    RuleLookups::install(*m_rulesPage,
                         {
                             .catalog = *m_catalog,
                             .scope = *m_monitorScope,
                             .workspaces = *m_workspaces,
                             .settings = settings,
                             .layouts = *m_layoutRegistry,
                             .animationShaders = *m_animationShaderRegistry,
                             .animations = *m_animationsPage,
                             .overlayShaders = *m_overlayShaderRegistry,
                             .surfaceShaders = *m_surfaceShaderRegistry,
                             .ipc = m_controlSession->ipcClient(),
                         });

    // The live preview of an overlay shader, and the overlays controller.
    m_shaderPreviewBackend = std::make_unique<RegistryShaderPreviewBackend>(m_overlayShaderRegistry.get(), &settings);
    m_shaderPreviewController = std::make_unique<ShaderPreviewController>(m_shaderPreviewBackend.get());
    m_overlaysPage = std::make_unique<OverlaysPageController>(m_overlayShaderRegistry.get(), m_layoutRegistry.get(),
                                                              &settings, m_shaderPreviewController.get(), parts);

    // The algorithm tuning, the algorithm list and the layout library.
    m_algorithmTuning = std::make_unique<AlgorithmTuning>(
        settings, *m_algorithmRegistry,
        [this] {
            return m_algorithmService->availableAlgorithms();
        },
        parts);
    connect(m_algorithmService.get(), &AlgorithmService::availableAlgorithmsChanged, m_algorithmTuning.get(),
            &AlgorithmTuning::algorithmsChanged);
    connect(m_algorithmTuning.get(), &AlgorithmTuning::changed, m_session.get(),
            &SettingsSession::onSettingsPropertyChanged);
    m_algorithmCatalog = new AlgorithmCatalog(*m_algorithmService, parts);
    m_layoutLibrary = new LayoutLibrary(*m_layoutStore, *m_algorithmService, parts);
    connect(m_session.get(), &SettingsSession::layoutOperationFailed, m_layoutLibrary,
            &LayoutLibrary::layoutOperationFailed);

    // The service came up: reload layout store metadata from it. The IPC
    // consumers (SettingsCatalog, ScreenHelper, ScreenAssignments) refresh on
    // PlacementIpcClient::ready and ScreenAssignments::daemonRunningChanged.
    connect(m_controlSession->serviceWatcher(), &PlacementServiceWatcher::runningChanged, ctx, [this] {
        if (!m_controlSession->isServiceRunning()) {
            return;
        }
        m_layoutStore->scheduleLoad();
        m_layoutStore->refreshPrimaryScreenScale();
    });

    // The screens. Wired before the first refresh, so its screensChanged
    // reaches every forwarder. The scope drops a monitor that went away
    // before the pages hear of the change.
    connect(m_screenHelper.get(), &ScreenHelper::screensChanged, m_screenAssignments,
            &ScreenAssignments::scheduleRefresh);
    // The screen states are read again when the window comes back to the
    // front, so a change missed while the service restarted does not stay.
    // A host without a GUI application (one that only builds the search
    // index) has no application state.
    if (auto* guiApp = qobject_cast<QGuiApplication*>(QCoreApplication::instance())) {
        connect(guiApp, &QGuiApplication::applicationStateChanged, ctx, [this](Qt::ApplicationState state) {
            if (state == Qt::ApplicationActive) {
                m_screenAssignments->scheduleRefresh();
            }
        });
    }
    m_screenHelper->connectToDaemonSignals();
    connect(m_screenHelper.get(), &ScreenHelper::screensChanged, m_monitorScope, &MonitorScope::refreshScreens);
    connect(m_screenHelper.get(), &ScreenHelper::needsSave, ctx, [this] {
        if (m_session->loading() || m_session->saving()) {
            return;
        }
        m_session->setNeedsSave(true);
    });

    m_layoutStore->scheduleLoad();
}

ConfigPage* PlacementComposition::makePage(const QString& localId, const QList<PhosphorControl::ConfigEntry>& entries,
                                           const QVariantMap& parts)
{
    auto* page = new ConfigPage(scopedPageId(localId), *m_settingsValues, entries, parts, m_pagesOwner.get());
    page->setStandaloneModules(m_hasStandaloneSnappingModule, m_hasStandaloneTilingModule,
                               m_hasStandaloneScrollingModule);
    return page;
}

void PlacementComposition::addPage(const QString& localId, PhosphorControl::PageController* controller,
                                   const QString& qmlFile)
{
    m_pageSlots.insert(localId, PageSlot{controller, qmlFile});
}

void PlacementComposition::buildPages()
{
    QObject* const parts = m_partsOwner.get();
    QObject* const ctx = m_context.get();
    Settings& settings = *m_settings;
    const auto page = [this](const QString& localId, const QString& qmlFile,
                             const QList<PhosphorControl::ConfigEntry>& entries, const QVariantMap& pageParts) {
        ConfigPage* config = makePage(localId, entries, pageParts);
        addPage(localId, config, qmlFile);
        return config;
    };

    // Overview: the staged assignments of each screen.
    page(QStringLiteral("overview"), QStringLiteral("pages/screens/MonitorStatePage.qml"), {},
         {{QStringLiteral("scope"), part(m_monitorScope)},
          {QStringLiteral("catalog"), part(m_catalog)},
          {QStringLiteral("assignments"), part(m_screenAssignments)}});

    // Virtual Screens: staged splits. The session keeps the dirty mark,
    // Reset and Discard.
    auto* virtualScreens = new VirtualScreenStaging(&settings, parts);
    m_services.virtualScreens = virtualScreens;
    connect(virtualScreens, &VirtualScreenStaging::edited, ctx, [this] {
        m_session->setNeedsSave(true);
    });
    connect(m_pages.get(), &PageRegistry::dirtyPagesChanged, virtualScreens, &VirtualScreenStaging::stagingChanged);
    page(QStringLiteral("virtualscreens"), QStringLiteral("pages/screens/VirtualScreensPage.qml"), {},
         {{QStringLiteral("scope"), part(m_monitorScope)}, {QStringLiteral("virtualScreens"), part(virtualScreens)}});

    // The chord recorders of the Editor page and the workspaces pages.
    auto* shortcutRecorder = new ShortcutRecorder(settings, parts);
    page(QStringLiteral("workspaces-behavior"), QStringLiteral("pages/workspaces/WorkspacesBehaviorPage.qml"),
         workspacesBehaviorPageEntries(), {{QStringLiteral("workspaces"), part(m_workspaces)}});
    page(QStringLiteral("workspaces-named"), QStringLiteral("pages/workspaces/NamedWorkspacesPage.qml"),
         workspacesNamedPageEntries(),
         {{QStringLiteral("workspaces"), part(m_workspaces)},
          {QStringLiteral("scope"), part(m_monitorScope)},
          {QStringLiteral("shortcuts"), part(shortcutRecorder)}});
    page(QStringLiteral("workspaces-shortcuts"), QStringLiteral("pages/workspaces/WorkspacesShortcutsPage.qml"),
         workspacesShortcutsPageEntries(),
         {{QStringLiteral("workspaces"), part(m_workspaces)}, {QStringLiteral("shortcuts"), part(shortcutRecorder)}});
    // The Editor.* keys are not Q_PROPERTY of Settings, so the page's own
    // changed() drives the dirty mark.
    ConfigPage* editor = page(QStringLiteral("editor"), QStringLiteral("EditorPage.qml"), editorPageEntries(),
                              {{QStringLiteral("shortcuts"), part(shortcutRecorder)}});
    connect(editor, &ConfigPage::changed, m_session.get(), &SettingsSession::onSettingsPropertyChanged);

    auto* fontStyles = new FontStyles(parts);
    page(QStringLiteral("scrolling-tabs"), QStringLiteral("pages/scrolling/ScrollingTabsPage.qml"),
         scrollingTabsPageEntries(),
         {{QStringLiteral("fonts"), part(fontStyles)}, {QStringLiteral("scrollingConstants"), scrollingConstants()}});
    page(QStringLiteral("overlays-appearance"), QStringLiteral("pages/overlays/OverlaysAppearancePage.qml"),
         overlaysAppearancePageEntries(), {{QStringLiteral("fonts"), part(fontStyles)}});

    // The pages that share the trigger lists of their mode.
    auto* snappingTriggers = new SnappingTriggers(settings, parts);
    const QVariantMap snappingParts{{QStringLiteral("triggers"), part(snappingTriggers)}};
    page(QStringLiteral("snapping-simple"), QStringLiteral("pages/snapping/SnappingSimplePage.qml"),
         snappingSimplePageEntries(), snappingParts);
    page(QStringLiteral("snapping-overlay-behavior"), QStringLiteral("pages/snapping/SnappingOverlayBehaviorPage.qml"),
         snappingOverlayBehaviorPageEntries(), snappingParts);
    page(QStringLiteral("snapping-window-behavior"), QStringLiteral("pages/snapping/SnappingWindowBehaviorPage.qml"),
         snappingWindowBehaviorPageEntries(), snappingParts);
    auto* tilingTriggers = new TilingTriggers(settings, parts);
    page(QStringLiteral("tiling-behavior"), QStringLiteral("pages/tiling/TilingBehaviorPage.qml"),
         tilingBehaviorPageEntries(), {{QStringLiteral("triggers"), part(tilingTriggers)}});

    // The per-screen overrides that the per-monitor cards of each mode
    // share.
    PerScreenOverrides* autotileOverrides = PerScreenOverrides::autotile(settings, parts);
    PerScreenOverrides* scrollingOverrides = PerScreenOverrides::scrolling(settings, parts);
    const QVariantMap tilingAlgorithmParts{{QStringLiteral("scope"), part(m_monitorScope)},
                                           {QStringLiteral("overrides"), part(autotileOverrides)},
                                           {QStringLiteral("tuning"), part(m_algorithmTuning.get())},
                                           {QStringLiteral("catalog"), part(m_catalog)},
                                           {QStringLiteral("algorithms"), part(m_algorithmCatalog)}};
    page(QStringLiteral("tiling-simple"), QStringLiteral("pages/tiling/TilingSimplePage.qml"),
         tilingSimplePageEntries(), tilingAlgorithmParts);
    page(QStringLiteral("tiling-algorithm"), QStringLiteral("pages/tiling/TilingAlgorithmPage.qml"),
         tilingAlgorithmPageEntries(), tilingAlgorithmParts);

    auto* scrollingTriggers = new ScrollingTriggers(settings, parts);
    auto* gestureBindings = new GestureBindingsPart(settings, parts);
    page(QStringLiteral("gestures"), QStringLiteral("pages/gestures/GesturesPage.qml"), gesturesPageEntries(),
         {{QStringLiteral("gestures"), part(gestureBindings)}});
    page(QStringLiteral("scrolling-window"), QStringLiteral("pages/scrolling/ScrollingWindowPage.qml"),
         scrollingWindowPageEntries(),
         {{QStringLiteral("triggers"), part(scrollingTriggers)},
          {QStringLiteral("scope"), part(m_monitorScope)},
          {QStringLiteral("overrides"), part(scrollingOverrides)}});
    page(QStringLiteral("scrolling-simple"), QStringLiteral("pages/scrolling/ScrollingSimplePage.qml"),
         scrollingSimplePageEntries(),
         {{QStringLiteral("triggers"), part(scrollingTriggers)},
          {QStringLiteral("scope"), part(m_monitorScope)},
          {QStringLiteral("overrides"), part(scrollingOverrides)},
          {QStringLiteral("scrollingConstants"), scrollingConstants()}});

    // The Quick Shortcuts pages have no settings. The service keeps the
    // slots, and the session keeps the dirty mark of the staged slots.
    const auto quickShortcutsPage = [this, &page, parts](int wireMode, const QString& qmlFile) {
        auto* slots = new QuickLayoutSlots(*m_layoutStore, *m_settings, *m_staging, wireMode, parts);
        // An edit of one mode marks the page and refreshes the slots of
        // every mode, as a reset, a discard or a change of the service does.
        connect(slots, &QuickLayoutSlots::edited, m_session.get(), &SettingsSession::markQuickLayoutSlotsEdited);
        connect(m_session.get(), &SettingsSession::quickLayoutSlotsChanged, slots, &QuickLayoutSlots::slotsChanged);
        page(quickShortcutsPageId(wireMode), qmlFile, {}, {{QStringLiteral("quickLayoutSlots"), part(slots)}});
    };
    quickShortcutsPage(QuickSlotModeSnapping, QStringLiteral("pages/snapping/SnappingQuickShortcutsPage.qml"));
    quickShortcutsPage(QuickSlotModeTiling, QStringLiteral("pages/tiling/TilingQuickShortcutsPage.qml"));
    quickShortcutsPage(QuickSlotModeScrolling, QStringLiteral("pages/scrolling/ScrollingQuickShortcutsPage.qml"));

    // The Priority pages have no settings either. Each order stages its
    // order until Save, and an edit reconciles the dirty mark of the page.
    // The library page of the same mode reads the order too.
    const auto orderingPage = [this, &page, parts, ctx](const QString& id, const QString& qmlFile,
                                                        PlacementOrder::Mode mode,
                                                        PlacementOrder::Candidates candidates) {
        auto* order = new PlacementOrder(*m_settings, mode, std::move(candidates), parts);
        connect(order, &PlacementOrder::edited, ctx, [this, id] {
            m_session->reconcilePageDirty(id);
        });
        page(id, qmlFile, {}, {{QStringLiteral("order"), part(order)}});
        return order;
    };
    const auto layoutRows = [this](bool) {
        return m_layoutStore->layouts();
    };
    PlacementOrder* snappingOrder =
        orderingPage(QStringLiteral("snapping-ordering"), QStringLiteral("pages/snapping/SnappingOrderingPage.qml"),
                     PlacementOrder::Mode::Snapping, layoutRows);
    connect(m_layoutStore.get(), &LayoutStore::layoutsChanged, snappingOrder, &PlacementOrder::itemsChanged);
    PlacementOrder* tilingOrder =
        orderingPage(QStringLiteral("tiling-ordering"), QStringLiteral("pages/tiling/TilingOrderingPage.qml"),
                     PlacementOrder::Mode::Tiling, [this](bool withPreviews) {
                         QVariantList rows = m_algorithmService->availableAlgorithms();
                         if (withPreviews) {
                             // Each preview runs the algorithm, which is why a move asks
                             // for none.
                             for (QVariant& row : rows) {
                                 QVariantMap map = row.toMap();
                                 const QString id = map.value(QStringLiteral("id")).toString();
                                 if (!id.isEmpty()) {
                                     map.insert(QStringLiteral("previewZones"),
                                                m_algorithmService->generateAlgorithmDefaultPreview(id));
                                     row = map;
                                 }
                             }
                         }
                         return rows;
                     });
    connect(m_algorithmService.get(), &AlgorithmService::availableAlgorithmsChanged, tilingOrder,
            &PlacementOrder::itemsChanged);
    PlacementOrder* scrollingOrder =
        orderingPage(QStringLiteral("scrolling-ordering"), QStringLiteral("pages/scrolling/ScrollingOrderingPage.qml"),
                     PlacementOrder::Mode::Scrolling, layoutRows);
    connect(m_layoutStore.get(), &LayoutStore::layoutsChanged, scrollingOrder, &PlacementOrder::itemsChanged);
    m_services.snappingOrder = snappingOrder;
    m_services.tilingOrder = tilingOrder;
    m_services.scrollingOrder = scrollingOrder;

    // The two drag selector pages are per-monitor, and show the same preview
    // sizes.
    const QVariantMap previewSizes{
        {QStringLiteral("small"), ConfigDefaults::previewWidthSmall()},
        {QStringLiteral("medium"), ConfigDefaults::previewWidth()},
        {QStringLiteral("large"), ConfigDefaults::previewWidthLarge()},
    };
    page(QStringLiteral("snapping-zoneselector"), QStringLiteral("pages/snapping/SnappingZoneSelectorPage.qml"),
         snappingZoneSelectorPageEntries(),
         {{QStringLiteral("scope"), part(m_monitorScope)},
          {QStringLiteral("overrides"), part(PerScreenOverrides::zoneSelector(settings, parts))},
          {QStringLiteral("previewSizes"), previewSizes}});
    page(QStringLiteral("scrolling-zoneselector"), QStringLiteral("pages/scrolling/ScrollingZoneSelectorPage.qml"),
         scrollingZoneSelectorPageEntries(),
         {{QStringLiteral("scope"), part(m_monitorScope)},
          {QStringLiteral("overrides"), part(PerScreenOverrides::scrollingZoneSelector(settings, parts))},
          {QStringLiteral("previewSizes"), previewSizes}});
    page(QStringLiteral("scrolling-columns"), QStringLiteral("pages/scrolling/ScrollingColumnsPage.qml"),
         scrollingColumnsPageEntries(),
         {{QStringLiteral("scope"), part(m_monitorScope)},
          {QStringLiteral("overrides"), part(scrollingOverrides)},
          {QStringLiteral("scrollingConstants"), scrollingConstants()}});

    // Appearance > Decorations > General. Its Gaps card is per-monitor.
    page(QStringLiteral("window-appearance"), QStringLiteral("pages/decoration/WindowAppearancePage.qml"),
         windowAppearancePageEntries(),
         {{QStringLiteral("scope"), part(m_monitorScope)},
          {QStringLiteral("overrides"), part(autotileOverrides)},
          {QStringLiteral("view"), part(m_view)},
          {QStringLiteral("appliesWindowAppearance"), m_controlSession->appliesWindowAppearance()}});

    // General. The host adds its own sections through the extension slots
    // of the page (GeneralPage.qml).
    auto* general = new GeneralPageController(parts);
    page(QStringLiteral("general"), QStringLiteral("GeneralPage.qml"), generalPageEntries(),
         {{QStringLiteral("general"), part(general)},
          {QStringLiteral("host"), part(m_controlSession.get())},
          {QStringLiteral("view"), part(m_view)},
          {QStringLiteral("edits"), part(m_edits)},
          {QStringLiteral("transfer"), part(m_transfer)}});

    // The pages of the shader domains, each over its domain controller. The
    // animation event pages and Animations > Presets edit the per-event
    // trees, whose dirty mark, Reset and Discard the Animations tree keeps
    // (animationPageScope()).
    page(QStringLiteral("animations-motionsets"), QStringLiteral("pages/animations/AnimationsMotionSetsPage.qml"), {},
         {{QStringLiteral("sets"), part(m_animationsPage->setsBridge())}, {QStringLiteral("dirty"), part(m_dirty)}});
    const QVariantMap animationParts{{QStringLiteral("shaders"), part(m_animationsPage)},
                                     {QStringLiteral("presets"), part(m_animationPresets.get())}};
    page(QStringLiteral("animations-shaders"), QStringLiteral("pages/animations/AnimationsShadersPage.qml"), {},
         animationParts);
    static const QHash<QString, QString> animationPageFiles{
        {QStringLiteral("animations-windows"), QStringLiteral("pages/animations/AnimationsWindowsPage.qml")},
        {QStringLiteral("animations-osds"), QStringLiteral("pages/animations/AnimationsOsdsPage.qml")},
        {QStringLiteral("animations-overlays"), QStringLiteral("pages/animations/AnimationsOverlaysPage.qml")},
        {QStringLiteral("animations-desktops"), QStringLiteral("pages/animations/AnimationsDesktopsPage.qml")},
        {QStringLiteral("animations-scrolling"), QStringLiteral("pages/animations/AnimationsScrollingPage.qml")},
        {QStringLiteral("animations-window-motion"), QStringLiteral("pages/animations/AnimationsWindowMotionPage.qml")},
        {QStringLiteral("animations-window-dragging"),
         QStringLiteral("pages/animations/AnimationsWindowDraggingPage.qml")},
        {QStringLiteral("animations-side-panels"), QStringLiteral("pages/animations/AnimationsSidePanelsPage.qml")},
        {QStringLiteral("animations-widgets"), QStringLiteral("pages/animations/AnimationsWidgetsPage.qml")},
        {QStringLiteral("animations-editor"), QStringLiteral("pages/animations/AnimationsEditorPage.qml")},
        {QStringLiteral("animations-presets"), QStringLiteral("pages/animations/AnimationsPresetsPage.qml")},
        {QStringLiteral("animations-shell"), QStringLiteral("pages/animations/AnimationsShellPage.qml")},
    };
    for (const QString& id : animationControllerPageIds()) {
        const auto file = animationPageFiles.constFind(id);
        if (file == animationPageFiles.constEnd()) {
            qCWarning(lcPlacementModule) << "No QML file for the animation page" << id;
            continue;
        }
        // Windows has no row of the config file of its own. The rows that
        // another module adds at its extension point "focused-event" have
        // their own domains.
        const bool windows = id == QLatin1String("animations-windows");
        page(id, *file, windows ? animationsWindowsPageEntries() : QList<PhosphorControl::ConfigEntry>{},
             animationParts);
    }
    page(QStringLiteral("animations-simple"), QStringLiteral("pages/animations/AnimationsSimplePage.qml"),
         animationsGeneralPageEntries(), animationParts);
    page(QStringLiteral("animations-general"), QStringLiteral("pages/animations/AnimationsGeneralPage.qml"),
         animationsGeneralPageEntries(),
         {{QStringLiteral("animationConstants"), animationConstants()},
          {QStringLiteral("shaders"), part(m_animationsPage)}});

    // The decoration surface pages edit the decoration tree, whose dirty
    // mark, Reset and Discard the Decorations tree keeps
    // (isDecorationPage()). The pointer card takes the pointer presets.
    const QVariantMap decorationSurfaceParts{{QStringLiteral("shaders"), part(m_decorationPage)},
                                             {QStringLiteral("presets"), part(m_surfacePresets.get())},
                                             {QStringLiteral("pointerPresets"), part(m_pointerPresets.get())}};
    static const QHash<QString, QString> decorationPageFiles{
        {QStringLiteral("decorations-windows"), QStringLiteral("pages/decoration/DecorationWindowsPage.qml")},
        {QStringLiteral("decorations-osds"), QStringLiteral("pages/decoration/DecorationOsdsPage.qml")},
        {QStringLiteral("decorations-popups"), QStringLiteral("pages/decoration/DecorationPopupsPage.qml")},
        {QStringLiteral("decorations-pointer"), QStringLiteral("pages/decoration/DecorationPointerPage.qml")},
        {QStringLiteral("decorations-shell"), QStringLiteral("pages/decoration/DecorationShellPage.qml")},
    };
    for (const QString& id : pageGroupChildren().value(QStringLiteral("decorations-surfaces"))) {
        const auto file = decorationPageFiles.constFind(id);
        if (file == decorationPageFiles.constEnd()) {
            qCWarning(lcPlacementModule) << "No QML file for the decoration surface page" << id;
            continue;
        }
        page(id, *file, {}, decorationSurfaceParts);
    }
    page(QStringLiteral("decorations-sets"), QStringLiteral("pages/decoration/DecorationSetsPage.qml"), {},
         {{QStringLiteral("sets"), part(m_decorationPage->setsBridge())}, {QStringLiteral("dirty"), part(m_dirty)}});
    page(QStringLiteral("decorations-shaders"), QStringLiteral("pages/decoration/DecorationShadersPage.qml"), {},
         decorationSurfaceParts);

    page(QStringLiteral("overlays-sets"), QStringLiteral("pages/overlays/OverlaySetsPage.qml"), {},
         {{QStringLiteral("sets"), part(m_overlaysPage->setsBridge())},
          {QStringLiteral("overlays"), part(m_overlaysPage.get())},
          {QStringLiteral("dirty"), part(m_dirty)}});
    page(QStringLiteral("overlays-assignments"), QStringLiteral("pages/overlays/OverlaysAssignmentsPage.qml"),
         overlaysAssignmentsPageEntries(),
         {{QStringLiteral("overlays"), part(m_overlaysPage.get())},
          {QStringLiteral("presets"), part(m_overlayPresets.get())}});
    page(QStringLiteral("overlays-shaders"), QStringLiteral("pages/overlays/OverlaysLibraryPage.qml"), {},
         {{QStringLiteral("shaders"), part(m_overlaysPage.get())},
          {QStringLiteral("presets"), part(m_overlayPresets.get())}});

    // The Rules page. RuleController stages the rules and is the page
    // controller, so the catalogs and helpers of the rule editor are its
    // parts.
    auto* runningWindows = new RunningWindows(
        [this] {
            return m_controlSession->isServiceRunning();
        },
        parts, m_controlSession->ipcClient());
    m_rulesPage->setParts({{QStringLiteral("catalog"), part(m_catalog)},
                           {QStringLiteral("scope"), part(m_monitorScope)},
                           {QStringLiteral("assignments"), part(m_screenAssignments)},
                           {QStringLiteral("workspaces"), part(m_workspaces)},
                           {QStringLiteral("animationPresets"), part(m_animationPresets.get())},
                           {QStringLiteral("overlayPresets"), part(m_overlayPresets.get())},
                           {QStringLiteral("surfacePresets"), part(m_surfacePresets.get())},
                           {QStringLiteral("animations"), part(m_animationsPage)},
                           {QStringLiteral("overlays"), part(m_overlaysPage.get())},
                           {QStringLiteral("decorations"), part(m_decorationPage)},
                           {QStringLiteral("tuning"), part(m_algorithmTuning.get())},
                           {QStringLiteral("runningWindows"), part(runningWindows)}});
    addPage(QStringLiteral("rules"), m_rulesPage, QStringLiteral("pages/rules/RulesPage.qml"));

    // The three library pages: the layout list, the actions on the stores,
    // the algorithm list and the order of their mode, the per-monitor
    // scope and the edit actions that the layout context menu uses, and the
    // screen states that mark the cards in use. The
    // stores write at once, so the pages have no settings and are never
    // dirty.
    const auto libraryPage = [this, &page](const QString& id, const QString& qmlFile, PlacementOrder* order) {
        page(id, qmlFile, {},
             {{QStringLiteral("catalog"), part(m_catalog)},
              {QStringLiteral("library"), part(m_layoutLibrary)},
              {QStringLiteral("algorithms"), part(m_algorithmCatalog)},
              {QStringLiteral("order"), part(order)},
              {QStringLiteral("scope"), part(m_monitorScope)},
              {QStringLiteral("edits"), part(m_edits)},
              {QStringLiteral("assignments"), part(m_screenAssignments)}});
    };
    libraryPage(QStringLiteral("snapping-layouts"), QStringLiteral("pages/snapping/SnappingLayoutsPage.qml"),
                snappingOrder);
    libraryPage(QStringLiteral("tiling-library"), QStringLiteral("pages/tiling/TilingLibraryPage.qml"), tilingOrder);
    libraryPage(QStringLiteral("scrolling-templates"), QStringLiteral("pages/scrolling/ScrollingTemplatesPage.qml"),
                scrollingOrder);

    // The Profiles page. Its state is the profile files and the staged
    // active profile: the profiles controller stages it and is attached to
    // the page (placementcomposition_register.cpp). The profile diff names
    // layouts, screens, desktops and shader packs, so the page takes their
    // catalogs.
    page(QStringLiteral("profiles"), QStringLiteral("pages/profiles/ProfilesPage.qml"), {},
         {{QStringLiteral("profiles"), part(m_profilesPage->bridge())},
          {QStringLiteral("catalog"), part(m_catalog)},
          {QStringLiteral("scope"), part(m_monitorScope)},
          {QStringLiteral("animations"), part(m_animationsPage)},
          {QStringLiteral("decorations"), part(m_decorationPage)},
          {QStringLiteral("overlays"), part(m_overlaysPage.get())},
          {QStringLiteral("dirty"), part(m_dirty)}});

    // Every page follows the session: its dirty mark and its Reset.
    for (const PageSlot& slot : std::as_const(m_pageSlots)) {
        if (auto* config = qobject_cast<ConfigPage*>(slot.controller)) {
            config->setSession(m_session.get(), m_pages.get());
        }
    }
}

} // namespace PhosphorPlacementSettings
