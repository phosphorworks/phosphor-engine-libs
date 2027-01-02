// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "placementsettingsnamespace.h"
#include "services/placementhostresolver.h"
#include "services/settingssession.h"

#include <PhosphorControl/ConfigPageController.h>
#include <PhosphorLayoutApi/LayoutSourceBundle.h>
#include <PhosphorPlacementControlCore/PlacementControlSession.h>

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QString>

#include <memory>

namespace PhosphorEngineRuntime {
class Settings;
class ShaderRegistry;
} // namespace PhosphorEngineRuntime
namespace PhosphorControl {
class ApplicationController;
class ModuleContext;
class PageController;
} // namespace PhosphorControl
namespace PhosphorShaders {
class ShaderPresetStore;
}
namespace PhosphorAnimationShaders {
class AnimationShaderRegistry;
}
namespace PhosphorSurfaceShaders {
class SurfaceShaderRegistry;
}
namespace PhosphorPointerShaders {
class PointerShaderRegistry;
}
namespace PhosphorTiles {
class AlgorithmRegistry;
class ScriptedAlgorithmLoader;
} // namespace PhosphorTiles
namespace PhosphorZones {
class LayoutRegistry;
class ScrollingTemplateStore;
} // namespace PhosphorZones

namespace PhosphorPlacementSettings {

class AlgorithmCatalog;
class AlgorithmService;
class AlgorithmTuning;
class AnimationsPageController;
class ConfigFileState;
class ConfigPage;
class DecorationPageController;
class DirtyState;
class EditActions;
class FallbackModeSearchProvider;
class LibrarySets;
class PackRemoval;
class WorkspaceShortcutsSearchProvider;
class LayoutLibrary;
class LayoutStore;
class LayoutsSearchProvider;
class MonitorScope;
class NamedWorkspaces;
class OverlaysPageController;
class PageRegistry;
class PlacementChrome;
class ProfilePageController;
class ProfilesSearchProvider;
class RegistryShaderPreviewBackend;
class RuleController;
class RulesSearchProvider;
class ScreenAssignments;
class ScreenHelper;
class SettingsCatalog;
class SettingsTransfer;
class SettingsValueSource;
class ShaderPresetBridge;
class ShaderPreviewController;
class StagingService;
class ViewState;

/// The objects of the placement settings module for one application: the
/// settings, the stores, the session, the parts and the page controllers,
/// wired as the pages need them, and their registration with the host.
/// PlacementSettingsModule makes one in each registerInto() call
/// (placementsettingsmodule.cpp).
///
/// The members are declared in the order of their lifetime. A member
/// outlives each member declared after it, so a member never borrows one
/// declared after it. The page controllers live in m_pagesOwner, which is
/// destroyed first, and the parts that they read, the slices of the app
/// state among them, in m_partsOwner, which is destroyed next. The session,
/// the page registry, the stores and the settings are destroyed after both,
/// so no slice and no page outlives the session or the registry that it
/// holds. m_context, the context of every connection to a lambda, is
/// declared last, so the destruction of the members runs no lambda.
class PlacementComposition : public QObject
{
    Q_OBJECT

public:
    /// Builds the objects for @p host and registers them through @p context.
    /// Registers nothing when the context gives no config backend, so the host
    /// refuses the module.
    PlacementComposition(PhosphorControl::ModuleContext& context, ResolvedPlacementHost host, QObject* parent);
    ~PlacementComposition() override;

    /// Whether the host kept the registration: its application is alive and
    /// shows this composition's General page. False for a registration that
    /// the host refused, which no host asks anything of.
    bool isBound() const;

    /// Whether each sibling standalone mode module is present in the host's
    /// module catalog (`placement-snapping`, `placement-tiling`,
    /// `placement-scrolling`), checked independently.
    bool hasStandaloneSnappingModule() const;
    bool hasStandaloneTilingModule() const;
    bool hasStandaloneScrollingModule() const;

    /// Install the Settings of this composition as the one that the QML of
    /// the pages reads (PlacementContext). The value is one for the process.
    void installSettings();

    /// Disconnect every object of this composition from @p application,
    /// which is being destroyed. The application connects to the signals of
    /// what it registered, such as the destroyed() of a domain, and must not
    /// get them while its own destructor runs.
    void detachFrom(QObject* application);

private:
    void build();
    void buildPages();
    void registerInto(PhosphorControl::ModuleContext& context);
    /// The page controller and the QML file of each page, by local id.
    struct PageSlot
    {
        PhosphorControl::PageController* controller = nullptr;
        QString qmlFile;
    };
    void addPage(const QString& localId, PhosphorControl::PageController* controller, const QString& qmlFile);
    ConfigPage* makePage(const QString& localId, const QList<PhosphorControl::ConfigEntry>& entries,
                         const QVariantMap& parts = {});

    QPointer<PhosphorControl::ApplicationController> m_app;
    bool m_hasStandaloneSnappingModule = false;
    bool m_hasStandaloneTilingModule = false;
    bool m_hasStandaloneScrollingModule = false;

    // ── Lifetime order: each member outlives the ones below it. ──

    std::shared_ptr<PhosphorPlacementControlCore::PlacementControlSession> m_controlSession;
    SettingsSession::Services m_services;
    Settings* m_settings = nullptr;
    std::unique_ptr<PageRegistry> m_pages;
    std::unique_ptr<StagingService> m_staging;
    std::unique_ptr<ScreenHelper> m_screenHelper;
    std::unique_ptr<SettingsValueSource> m_settingsValues;

    // The layout and algorithm stores. The loader and the service borrow the
    // registry, and the layout store borrows the layout registry, the bundle
    // and the template store.
    std::unique_ptr<PhosphorTiles::AlgorithmRegistry> m_algorithmRegistry;
    std::unique_ptr<PhosphorZones::ScrollingTemplateStore> m_templateStore;
    std::unique_ptr<PhosphorZones::LayoutRegistry> m_layoutRegistry;
    PhosphorLayout::LayoutSourceBundle m_sources;
    std::unique_ptr<PhosphorTiles::ScriptedAlgorithmLoader> m_scriptLoader;
    std::unique_ptr<AlgorithmService> m_algorithmService;
    std::unique_ptr<LayoutStore> m_layoutStore;

    // The four shader pack registries, the presets seeded from them, and the
    // live preview of an overlay shader.
    std::unique_ptr<PhosphorAnimationShaders::AnimationShaderRegistry> m_animationShaderRegistry;
    std::unique_ptr<PhosphorSurfaceShaders::SurfaceShaderRegistry> m_surfaceShaderRegistry;
    std::unique_ptr<PhosphorPointerShaders::PointerShaderRegistry> m_pointerShaderRegistry;
    std::unique_ptr<ShaderRegistry> m_overlayShaderRegistry;
    std::unique_ptr<PhosphorShaders::ShaderPresetStore> m_presetStore;
    std::unique_ptr<RegistryShaderPreviewBackend> m_shaderPreviewBackend;
    std::unique_ptr<ShaderPreviewController> m_shaderPreviewController;

    // The session reads and writes the services above, and the parts below
    // that m_services names.
    std::unique_ptr<SettingsSession> m_session;

    // The parts and the domain controllers. Each is a child of m_partsOwner,
    // except the ones below it that need an order of their own.
    std::unique_ptr<QObject> m_partsOwner;
    // Children of m_partsOwner that a unique_ptr destroys earlier: the
    // tuning borrows the algorithm registry, the bridges borrow the preset
    // store, the overlays controller borrows the overlay registry, the
    // layout registry and the preview, and the profiles controller borrows
    // the rule controller.
    std::unique_ptr<AlgorithmTuning> m_algorithmTuning;
    std::unique_ptr<ShaderPresetBridge> m_animationPresets;
    std::unique_ptr<ShaderPresetBridge> m_surfacePresets;
    std::unique_ptr<ShaderPresetBridge> m_pointerPresets;
    std::unique_ptr<ShaderPresetBridge> m_overlayPresets;
    std::unique_ptr<OverlaysPageController> m_overlaysPage;
    std::unique_ptr<ProfilePageController> m_profilesPage;

    // Children of m_partsOwner, for the wiring and the registration.
    DirtyState* m_dirty = nullptr;
    EditActions* m_edits = nullptr;
    ViewState* m_view = nullptr;
    ConfigFileState* m_configFile = nullptr;
    SettingsTransfer* m_transfer = nullptr;
    SettingsCatalog* m_catalog = nullptr;
    NamedWorkspaces* m_workspaces = nullptr;
    MonitorScope* m_monitorScope = nullptr;
    ScreenAssignments* m_screenAssignments = nullptr;
    AlgorithmCatalog* m_algorithmCatalog = nullptr;
    LayoutLibrary* m_layoutLibrary = nullptr;
    AnimationsPageController* m_animationsPage = nullptr;
    DecorationPageController* m_decorationPage = nullptr;
    LibrarySets* m_librarySets = nullptr;
    PackRemoval* m_packRemoval = nullptr;
    RuleController* m_rulesPage = nullptr;

    // The page controllers, as children of m_pagesOwner, by local id.
    std::unique_ptr<QObject> m_pagesOwner;
    QHash<QString, PageSlot> m_pageSlots;

    // The search providers and their notifiers (a child of m_partsOwner
    // each). The host asks them for as long as it lives, and it never
    // outlives the application. The composition is destroyed only when its
    // application is gone or its registration was refused.
    std::unique_ptr<LayoutsSearchProvider> m_layoutsSearch;
    std::unique_ptr<RulesSearchProvider> m_rulesSearch;
    std::unique_ptr<ProfilesSearchProvider> m_profilesSearch;
    std::unique_ptr<FallbackModeSearchProvider> m_fallbackModeSearch;
    std::unique_ptr<WorkspaceShortcutsSearchProvider> m_workspaceShortcutsSearch;

    // The toggles, notices and notifications of the module in the window.
    std::unique_ptr<PlacementChrome> m_chrome;

    /// The context of every connection to a lambda. Destroyed first, so the
    /// destruction of the members above runs none of them.
    std::unique_ptr<QObject> m_context;
};

} // namespace PhosphorPlacementSettings
