// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "scrollingcomposition.h"

#include "scrollingcolumnscontroller.h"
#include "scrollinggeneralcontroller.h"
#include "scrollingmodulelogging.h"
#include "scrollingsearchprovider.h"
#include "scrollingtabscontroller.h"
#include "scrollingtemplatescontroller.h"
#include "scrollingvaluesource.h"

#include <PhosphorControl/ApplicationController.h>
#include <PhosphorControl/ISearchProvider.h>
#include <PhosphorControl/ModuleContext.h>
#include <PhosphorControl/Notice.h>
#include <PhosphorControl/PageRegistry.h>
#include <PhosphorControl/PageToggle.h>
#include <PhosphorEngineRuntime/ScreenIdResolver.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorPlacementControlCore/PlacementModeMismatch.h>

#include <QQmlPropertyMap>
#include <QUrl>

#include <utility>

namespace PhosphorPlacementScrolling {

namespace {

QString qmlPrefix()
{
    return QStringLiteral("qrc:/qt/qml/Phosphor/Placement/Scrolling/qml/");
}

} // namespace

ScrollingComposition::ScrollingComposition(PhosphorControl::ModuleContext& context,
                                           PhosphorPlacementControlCore::ResolvedPlacementHost host, QObject* parent)
    : QObject(parent)
    , m_app(context.application())
    , m_partsOwner(std::make_unique<QObject>())
{
    PhosphorEngineRuntime::ensureScreenIdResolver();

    m_controlSession = PhosphorPlacementControlCore::PlacementControlSession::acquire(context, std::move(host));
    if (!m_controlSession) {
        return;
    }

    m_settings = m_controlSession->ensureSettings();
    if (m_settings == nullptr) {
        return;
    }

    m_valueSource = std::make_unique<ScrollingValueSource>(*m_settings, m_controlSession.get());
    m_generalController = std::make_unique<ScrollingGeneralController>(*m_valueSource, *m_settings, *m_controlSession);
    m_columnsController = std::make_unique<ScrollingColumnsController>(*m_valueSource, *m_settings, *m_controlSession);
    m_templatesController = std::make_unique<ScrollingTemplatesController>(*m_settings, *m_controlSession);
    m_tabsController = std::make_unique<ScrollingTabsController>(*m_valueSource);
    m_searchProvider = std::make_unique<ScrollingSearchProvider>(m_templatesController.get());

    m_controlSession->startIpc();

    context.registerPage(QStringLiteral("scrolling-general"), m_generalController.get(),
                         QUrl(qmlPrefix() + QStringLiteral("ScrollingGeneralPage.qml")));
    context.registerPage(QStringLiteral("scrolling-columns"), m_columnsController.get(),
                         QUrl(qmlPrefix() + QStringLiteral("ScrollingColumnsPage.qml")));
    context.registerPage(QStringLiteral("scrolling-templates"), m_templatesController.get(),
                         QUrl(qmlPrefix() + QStringLiteral("ScrollingTemplatesPage.qml")));
    context.registerPage(QStringLiteral("scrolling-tabs"), m_tabsController.get(),
                         QUrl(qmlPrefix() + QStringLiteral("ScrollingTabsPage.qml")));

    auto* searchNotifier = new PhosphorControl::SearchProviderNotifier(m_partsOwner.get());
    connect(m_templatesController.get(), &ScrollingTemplatesController::templatesChanged, searchNotifier,
            &PhosphorControl::SearchProviderNotifier::entriesChanged);
    context.registerSearchProvider(m_searchProvider.get(), searchNotifier);

    m_scrollingToggle = std::make_unique<PhosphorControl::PageToggle>();
    m_scrollingToggle->setAccessibleName(scrollingTr("Enable Scrolling"));
    m_scrollingToggle->setUncheckConfirmationAction(scrollingTr("Discard and Disable"));
    connect(m_scrollingToggle.get(), &PhosphorControl::PageToggle::checkedRequested, this,
            &ScrollingComposition::onToggleRequested);
    connect(m_settings, &PhosphorEngineRuntime::Settings::scrollingEnabledChanged, this,
            &ScrollingComposition::refreshToggle);
    connect(m_generalController.get(), &PhosphorControl::StagingDomain::dirtyChanged, this,
            &ScrollingComposition::refreshToggle);
    connect(m_columnsController.get(), &PhosphorControl::StagingDomain::dirtyChanged, this,
            &ScrollingComposition::refreshToggle);
    connect(m_tabsController.get(), &PhosphorControl::StagingDomain::dirtyChanged, this,
            &ScrollingComposition::refreshToggle);
    connect(m_controlSession.get(), &PhosphorPlacementControlCore::PlacementControlSession::settingsBaselineChanged,
            this, &ScrollingComposition::refreshToggle);
    connect(m_controlSession.get(), &PhosphorPlacementControlCore::PlacementControlSession::settingsDirtyChanged, this,
            &ScrollingComposition::refreshToggle);
    if (PhosphorControl::ApplicationController* app = context.application()) {
        connect(app, &PhosphorControl::ApplicationController::dirtyChanged, this, &ScrollingComposition::refreshToggle);
    }
    refreshToggle();
    context.setPageToggle(QStringLiteral("scrolling"), m_scrollingToggle.get());

    // Coordinate the process-wide mode-module mismatch monitor on the shared
    // PlacementControlSession so whichever module loads first creates and
    // registers the passive notice once while preserving stored config keys.
    bool createdMonitor = false;
    if (auto* monitor = m_controlSession->ensureModeMismatchMonitor(
            context.moduleIds(), context.application() ? context.application()->registry() : nullptr,
            &createdMonitor)) {
        if (createdMonitor
            || (context.application() != nullptr && !context.application()->notices().contains(monitor->notice()))) {
            context.registerNotice(monitor->notice());
        }
    }

    if (PhosphorControl::ApplicationController* app = context.application()) {
        connect(m_templatesController.get(), &ScrollingTemplatesController::filesWritten, app,
                &PhosphorControl::ApplicationController::notifyFilesWritten);
    }
}

ScrollingComposition::~ScrollingComposition()
{
    if (m_controlSession && m_controlSession.use_count() == 1) {
        m_controlSession->stopIpc();
    }
}

bool ScrollingComposition::isBound() const
{
    if (!m_app || !m_generalController) {
        return false;
    }
    return m_app->registry()->controller(scopedScrollingPageId(QStringLiteral("scrolling-general")))
        == m_generalController.get();
}

void ScrollingComposition::detachFrom(QObject* application)
{
    if (application == nullptr) {
        return;
    }
    if (m_controlSession) {
        m_controlSession->detachFrom(application);
    }
    for (QObject* root :
         {static_cast<QObject*>(this), static_cast<QObject*>(m_valueSource.get()),
          static_cast<QObject*>(m_generalController.get()), static_cast<QObject*>(m_columnsController.get()),
          static_cast<QObject*>(m_templatesController.get()), static_cast<QObject*>(m_tabsController.get()),
          static_cast<QObject*>(m_searchProvider.get()), static_cast<QObject*>(m_scrollingToggle.get()),
          m_partsOwner.get()}) {
        if (root == nullptr) {
            continue;
        }
        QObject::disconnect(root, nullptr, application, nullptr);
        const QList<QObject*> children = root->findChildren<QObject*>();
        for (QObject* child : children) {
            QObject::disconnect(child, nullptr, application, nullptr);
        }
    }
}

void ScrollingComposition::refreshToggle()
{
    if (!m_scrollingToggle || m_settings == nullptr) {
        return;
    }
    m_scrollingToggle->setChecked(m_settings->scrollingEnabled());
    const PhosphorPlacementControlCore::ISettingsSession* sharedSession =
        m_controlSession ? m_controlSession->settingsSession() : nullptr;
    const bool hasPending = (m_generalController && m_generalController->isDirty())
        || (m_columnsController && m_columnsController->isDirty()) || (m_tabsController && m_tabsController->isDirty())
        || (sharedSession != nullptr && sharedSession->isPageDirty(QStringLiteral("scrolling")));
    m_scrollingToggle->setUncheckConfirmation(
        hasPending ? scrollingTr("Disabling Scrolling discards your unsaved Scrolling changes. Continue?") : QString());
}

void ScrollingComposition::onToggleRequested(bool checked)
{
    if (m_settings == nullptr || !m_generalController) {
        return;
    }
    if (!checked) {
        if (m_generalController->isDirty()) {
            m_generalController->discard();
        }
        if (m_columnsController && m_columnsController->isDirty()) {
            m_columnsController->discard();
        }
        if (m_tabsController && m_tabsController->isDirty()) {
            m_tabsController->discard();
        }
        if (PhosphorPlacementControlCore::ISettingsSession* sharedSession =
                m_controlSession ? m_controlSession->settingsSession() : nullptr) {
            if (sharedSession->isPageDirty(QStringLiteral("scrolling"))) {
                sharedSession->discardPage(QStringLiteral("scrolling"));
            }
        }
    }
    m_generalController->values()->setProperty("scrollingEnabled", checked);
    refreshToggle();
}

} // namespace PhosphorPlacementScrolling
