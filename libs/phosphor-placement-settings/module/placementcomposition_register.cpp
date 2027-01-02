// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The registration of the module's objects with the host: the pages, the
// staging domains, the search providers and the chrome.

#include "placementcomposition.h"

#include "placementchrome.h"
#include "placementmodulelogging.h"

#include "appstate/settingstransfer.h"
#include "pageids.h"
#include "pages/animationspagecontroller.h"
#include "pages/decorationpagecontroller.h"
#include "pages/layoutlibrary.h"
#include "pages/namedworkspaces.h"
#include "pages/overlayspagecontroller.h"
#include "pages/profilepagecontroller.h"
#include "rules/rulecontroller.h"
#include "rules/rulemodel.h"
#include "search/searchproviders.h"
#include "services/algorithmservice.h"
#include "services/layoutstore.h"
#include "services/packremoval.h"
#include "services/pageregistry.h"
#include "services/settingssession.h"
#include "services/settingsstagingdomain.h"
#include "stores/librarysets.h"
#include "stores/profilestore.h"

#include <PhosphorControl/ApplicationController.h>
#include <PhosphorControl/ISearchProvider.h>
#include <PhosphorControl/ModuleContext.h>
#include <PhosphorControl/ModuleMetadata.h>

#include <QSet>
#include <QUrl>

namespace PhosphorPlacementSettings {

namespace {

/// Where the QML module of the library serves its files.
QString qmlPrefix()
{
    return QStringLiteral("qrc:/qt/qml/org/phosphor/placementsettings/qml/");
}

/// @p root and every page under it, by the parents that @p pages declare.
QSet<QString> subtree(const QList<PhosphorControl::ModulePageMetadata>& pages, const QString& root)
{
    QSet<QString> ids{root};
    bool grew = true;
    while (grew) {
        grew = false;
        for (const PhosphorControl::ModulePageMetadata& page : pages) {
            if (!ids.contains(page.id) && ids.contains(page.parent)) {
                ids.insert(page.id);
                grew = true;
            }
        }
    }
    return ids;
}

} // namespace

void PlacementComposition::registerInto(PhosphorControl::ModuleContext& context)
{
    const QList<PhosphorControl::ModulePageMetadata>& declared = context.metadata().pages;

    // The workspaces pages exist only in a host with dynamic workspaces
    // (pageGroupChildren() in pagetopology.cpp leaves them out too).
    const bool workspacesShown = m_controlSession->supportsDynamicWorkspaces();
    QSet<QString> omitted;
    if (!workspacesShown) {
        context.omitPage(QStringLiteral("workspaces"));
        omitted = subtree(declared, QStringLiteral("workspaces"));
    }

    // When the standalone `placement-snapping` module is installed alongside
    // `placement`, it owns the Snapping General and Snapping Layouts pages,
    // the Snapping enable toggle, and snapping layout search entries. Keep the
    // remaining legacy snapping pages (window behavior, overlay behavior, drag
    // selector) reachable until Phase 5d moves them to shared pages.
    const bool snappingModulePresent = m_hasStandaloneSnappingModule;
    if (snappingModulePresent) {
        for (const QString& superseded : {QStringLiteral("snapping-simple"), QStringLiteral("snapping-layouts")}) {
            context.omitPage(superseded);
            omitted.insert(superseded);
        }
    }

    // When the standalone `placement-tiling` module is installed alongside
    // `placement`, it owns Tiling General, Tiling Algorithms, the Tiling enable
    // toggle, and tiling algorithm search entries. Keep the transition page
    // (window behavior) reachable until Phase 5d moves it to shared pages.
    const bool tilingModulePresent = m_hasStandaloneTilingModule;
    if (tilingModulePresent) {
        for (const QString& superseded :
             {QStringLiteral("tiling-simple"), QStringLiteral("tiling-algorithm"), QStringLiteral("tiling-library")}) {
            context.omitPage(superseded);
            omitted.insert(superseded);
        }
    }

    // When the standalone `placement-scrolling` module is installed alongside
    // `placement`, it owns the Scrolling General, Columns, Templates, and Tabs
    // pages, the Scrolling enable toggle, and scrolling template search
    // entries. Keep the remaining legacy scrolling pages (window, strip
    // selector) reachable until Phase 5d moves them to shared pages.
    const bool scrollingModulePresent = m_hasStandaloneScrollingModule;
    if (scrollingModulePresent) {
        for (const QString& superseded : {QStringLiteral("scrolling-simple"), QStringLiteral("scrolling-columns"),
                                          QStringLiteral("scrolling-templates"), QStringLiteral("scrolling-tabs")}) {
            context.omitPage(superseded);
            omitted.insert(superseded);
        }
    }

    // The profiles controller first, so it keeps its place ahead of the
    // pages in the Save walk. It is attached to the Profiles page below, so
    // that page is dirty while a profile switch is staged.
    context.registerDomain(m_profilesPage.get());

    // Every page that the metadata declares, but for a group, which the host
    // shows itself, and an omitted page.
    for (const PhosphorControl::ModulePageMetadata& meta : declared) {
        if (meta.group || omitted.contains(meta.id)) {
            continue;
        }
        const auto slot = m_pageSlots.constFind(meta.id);
        if (slot == m_pageSlots.constEnd() || slot->controller == nullptr) {
            // The host refuses the whole registration for a declared page
            // that is missing, and says which.
            qCWarning(lcPlacementModule) << "The module builds no controller for its page" << meta.id;
            continue;
        }
        context.registerPage(meta.id, slot->controller, QUrl(qmlPrefix() + slot->qmlFile));
    }
    context.attachDomainToPage(m_profilesPage.get(), QStringLiteral("profiles"));

    // The headless domains: each controller stages a tree that several
    // pages show, and the session commits Settings on Apply.
    context.registerDomain(m_decorationPage);
    context.registerDomain(m_animationsPage);
    context.registerDomain(m_overlaysPage.get());
    context.registerDomain(new SettingsStagingDomain(m_session.get(), m_pages.get(), m_partsOwner.get()));

    // The search providers, with a notifier each that says when the entries
    // changed: a layout list, a rule and a profile change.
    QObject* const parts = m_partsOwner.get();
    m_layoutsSearch = std::make_unique<LayoutsSearchProvider>(m_layoutStore.get(), nullptr, !snappingModulePresent,
                                                              !tilingModulePresent, !scrollingModulePresent);
    auto* layoutsNotifier = new PhosphorControl::SearchProviderNotifier(parts);
    connect(m_layoutStore.get(), &LayoutStore::layoutsChanged, layoutsNotifier,
            &PhosphorControl::SearchProviderNotifier::entriesChanged);
    context.registerSearchProvider(m_layoutsSearch.get(), layoutsNotifier);

    m_rulesSearch = std::make_unique<RulesSearchProvider>(m_rulesPage);
    auto* rulesNotifier = new PhosphorControl::SearchProviderNotifier(parts);
    if (RuleModel* model = m_rulesPage->model()) {
        // A rule added or removed, and an edit in place such as a rename.
        connect(model, &RuleModel::countChanged, rulesNotifier,
                &PhosphorControl::SearchProviderNotifier::entriesChanged);
        connect(model, &RuleModel::dataChanged, rulesNotifier,
                &PhosphorControl::SearchProviderNotifier::entriesChanged);
    }
    context.registerSearchProvider(m_rulesSearch.get(), rulesNotifier);

    m_profilesSearch = std::make_unique<ProfilesSearchProvider>(m_profilesPage.get());
    auto* profilesNotifier = new PhosphorControl::SearchProviderNotifier(parts);
    if (ProfileStore* store = m_profilesPage->bridge()) {
        // One signal for a create, rename, copy, delete, import, new parent
        // and activation.
        connect(store, &ProfileStore::profilesChanged, profilesNotifier,
                &PhosphorControl::SearchProviderNotifier::entriesChanged);
    }
    context.registerSearchProvider(m_profilesSearch.get(), profilesNotifier);

    m_fallbackModeSearch =
        std::make_unique<FallbackModeSearchProvider>(!snappingModulePresent, !scrollingModulePresent);
    context.registerSearchProvider(m_fallbackModeSearch.get());

    m_workspaceShortcutsSearch = std::make_unique<WorkspaceShortcutsSearchProvider>(workspacesShown);
    context.registerSearchProvider(m_workspaceShortcutsSearch.get());

    // The chrome, and the toasts of the domain controllers and the profile
    // store, which can come while another page is shown.
    m_chrome = std::make_unique<PlacementChrome>(PlacementChrome::Sources{.settings = *m_settings,
                                                                          .dirty = *m_dirty,
                                                                          .edits = *m_edits,
                                                                          .view = *m_view,
                                                                          .configFile = *m_configFile,
                                                                          .workspaces = *m_workspaces,
                                                                          .library = *m_layoutLibrary,
                                                                          .profiles = *m_profilesPage,
                                                                          .ipc = m_controlSession->ipcClient(),
                                                                          .controlSession = m_controlSession.get()},
                                                 context.application(), parts);
    PlacementChrome* const chrome = m_chrome.get();
    const auto notify = [chrome](const QString& text) {
        chrome->notify(text);
    };
    connect(m_animationsPage, &AnimationsPageController::toastRequested, chrome, notify);
    connect(m_decorationPage, &DecorationPageController::toastRequested, chrome, notify);
    connect(m_overlaysPage.get(), &OverlaysPageController::toastRequested, chrome, notify);
    connect(m_librarySets, &LibrarySets::toastRequested, chrome, notify);
    connect(m_packRemoval, &PackRemoval::toastRequested, chrome, notify);
    if (ProfileStore* store = m_profilesPage->bridge()) {
        connect(store, &ProfileStore::toastRequested, chrome, notify);
    }
    const auto profilesSlot = m_pageSlots.constFind(QStringLiteral("profiles"));
    chrome->registerInto(context, workspacesShown,
                         QUrl(qmlPrefix() + QStringLiteral("pages/profiles/ProfileSwitcherHeader.qml")),
                         profilesSlot != m_pageSlots.constEnd() ? profilesSlot->controller : nullptr,
                         !snappingModulePresent, !tilingModulePresent, !scrollingModulePresent);

    // The active page and the mode of the module follow the application.
    if (PhosphorControl::ApplicationController* app = context.application()) {
        m_pages->setApplication(app);
        // These parts write files at once and not with a save.
        const auto announce = &PhosphorControl::ApplicationController::notifyFilesWritten;
        connect(m_session.get(), &SettingsSession::filesWritten, app, announce);
        connect(m_transfer, &SettingsTransfer::filesWritten, app, announce);
        connect(m_algorithmService.get(), &AlgorithmService::filesWritten, app, announce);
        connect(m_layoutStore.get(), &LayoutStore::filesWritten, app, announce);
        connect(m_rulesPage, &RuleController::filesWritten, app, announce);
    }
}

} // namespace PhosphorPlacementSettings
