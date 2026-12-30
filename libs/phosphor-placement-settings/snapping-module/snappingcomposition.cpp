// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "snappingcomposition.h"

#include "snappinggeneralcontroller.h"
#include "snappinglayoutscontroller.h"
#include "snappingmodulelogging.h"
#include "snappingsearchprovider.h"
#include "snappingvaluesource.h"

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

namespace PhosphorPlacementSnapping {

namespace {

QString qmlPrefix()
{
    return QStringLiteral("qrc:/qt/qml/org/phosphor/placement/snapping/qml/");
}

} // namespace

SnappingComposition::SnappingComposition(PhosphorControl::ModuleContext& context,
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

    m_valueSource = std::make_unique<SnappingValueSource>(*m_settings, m_controlSession.get());
    m_generalController = std::make_unique<SnappingGeneralController>(*m_valueSource);
    m_layoutsController = std::make_unique<SnappingLayoutsController>(*m_settings, *m_controlSession);
    m_searchProvider = std::make_unique<SnappingSearchProvider>(m_layoutsController.get());

    m_controlSession->startIpc();

    context.registerPage(QStringLiteral("snapping-general"), m_generalController.get(),
                         QUrl(qmlPrefix() + QStringLiteral("SnappingGeneralPage.qml")));
    context.registerPage(QStringLiteral("snapping-layouts"), m_layoutsController.get(),
                         QUrl(qmlPrefix() + QStringLiteral("SnappingLayoutsPage.qml")));

    auto* searchNotifier = new PhosphorControl::SearchProviderNotifier(m_partsOwner.get());
    connect(m_layoutsController.get(), &SnappingLayoutsController::layoutsChanged, searchNotifier,
            &PhosphorControl::SearchProviderNotifier::entriesChanged);
    context.registerSearchProvider(m_searchProvider.get(), searchNotifier);

    m_snappingToggle = std::make_unique<PhosphorControl::PageToggle>();
    m_snappingToggle->setAccessibleName(snappingTr("Enable Snapping"));
    m_snappingToggle->setUncheckConfirmationAction(snappingTr("Discard and Disable"));
    connect(m_snappingToggle.get(), &PhosphorControl::PageToggle::checkedRequested, this,
            &SnappingComposition::onToggleRequested);
    connect(m_settings, &PhosphorEngineRuntime::Settings::snappingEnabledChanged, this,
            &SnappingComposition::refreshToggle);
    connect(m_generalController.get(), &PhosphorControl::StagingDomain::dirtyChanged, this,
            &SnappingComposition::refreshToggle);
    connect(m_controlSession.get(), &PhosphorPlacementControlCore::PlacementControlSession::settingsBaselineChanged,
            this, &SnappingComposition::refreshToggle);
    connect(m_controlSession.get(), &PhosphorPlacementControlCore::PlacementControlSession::settingsDirtyChanged, this,
            &SnappingComposition::refreshToggle);
    if (PhosphorControl::ApplicationController* app = context.application()) {
        connect(app, &PhosphorControl::ApplicationController::dirtyChanged, this, &SnappingComposition::refreshToggle);
    }
    refreshToggle();
    context.setPageToggle(QStringLiteral("snapping"), m_snappingToggle.get());

    // Coordinate the process-wide mode-module mismatch monitor on the shared
    // PlacementControlSession so whichever module loads first creates and
    // registers the notice once (including when `placement-snapping` opens
    // directly while `placement.so` is lazy-loaded or disabled).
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
        connect(m_layoutsController.get(), &SnappingLayoutsController::filesWritten, app,
                &PhosphorControl::ApplicationController::notifyFilesWritten);
    }
}

SnappingComposition::~SnappingComposition()
{
    if (m_controlSession && m_controlSession.use_count() == 1) {
        m_controlSession->stopIpc();
    }
}

bool SnappingComposition::isBound() const
{
    if (!m_app || !m_generalController) {
        return false;
    }
    return m_app->registry()->controller(scopedSnappingPageId(QStringLiteral("snapping-general")))
        == m_generalController.get();
}

void SnappingComposition::detachFrom(QObject* application)
{
    if (application == nullptr) {
        return;
    }
    if (m_controlSession) {
        m_controlSession->detachFrom(application);
    }
    for (QObject* root :
         {static_cast<QObject*>(this), static_cast<QObject*>(m_valueSource.get()),
          static_cast<QObject*>(m_generalController.get()), static_cast<QObject*>(m_layoutsController.get()),
          static_cast<QObject*>(m_searchProvider.get()), static_cast<QObject*>(m_snappingToggle.get()),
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

void SnappingComposition::refreshToggle()
{
    if (!m_snappingToggle || m_settings == nullptr) {
        return;
    }
    m_snappingToggle->setChecked(m_settings->snappingEnabled());
    const PhosphorPlacementControlCore::ISettingsSession* sharedSession =
        m_controlSession ? m_controlSession->settingsSession() : nullptr;
    const bool hasPending = (m_generalController && m_generalController->isDirty())
        || (sharedSession != nullptr && sharedSession->isPageDirty(QStringLiteral("snapping")));
    m_snappingToggle->setUncheckConfirmation(
        hasPending ? snappingTr("Disabling Snapping discards your unsaved Snapping changes. Continue?") : QString());
}

void SnappingComposition::onToggleRequested(bool checked)
{
    if (m_settings == nullptr || !m_generalController) {
        return;
    }
    if (!checked) {
        if (m_generalController->isDirty()) {
            m_generalController->discard();
        }
        if (PhosphorPlacementControlCore::ISettingsSession* sharedSession =
                m_controlSession ? m_controlSession->settingsSession() : nullptr) {
            if (sharedSession->isPageDirty(QStringLiteral("snapping"))) {
                sharedSession->discardPage(QStringLiteral("snapping"));
            }
        }
    }
    m_generalController->values()->setProperty("snappingEnabled", checked);
    refreshToggle();
}

} // namespace PhosphorPlacementSnapping
