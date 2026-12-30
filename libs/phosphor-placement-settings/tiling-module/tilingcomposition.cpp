// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "tilingcomposition.h"

#include "tilingalgorithmscontroller.h"
#include "tilinggeneralcontroller.h"
#include "tilingmodulelogging.h"
#include "tilingsearchprovider.h"
#include "tilingvaluesource.h"

#include <PhosphorControl/ApplicationController.h>
#include <PhosphorControl/ISearchProvider.h>
#include <PhosphorControl/ModuleContext.h>
#include <PhosphorControl/Notice.h>
#include <PhosphorControl/PageRegistry.h>
#include <PhosphorControl/PageToggle.h>
#include <PhosphorEngineRuntime/Constants.h>
#include <PhosphorEngineRuntime/ScreenIdResolver.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorPlacementControlCore/PlacementModeMismatch.h>
#include <PhosphorTiles/AlgorithmRegistry.h>
#include <PhosphorTiles/ScriptedAlgorithmLoader.h>

#include <QQmlPropertyMap>
#include <QUrl>

#include <utility>

namespace PhosphorPlacementTiling {

namespace {

QString qmlPrefix()
{
    return QStringLiteral("qrc:/qt/qml/org/phosphor/placement/tiling/qml/");
}

} // namespace

TilingComposition::TilingComposition(PhosphorControl::ModuleContext& context,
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

    m_algorithmRegistry = std::make_unique<PhosphorTiles::AlgorithmRegistry>(nullptr);
    m_scriptLoader = std::make_unique<PhosphorTiles::ScriptedAlgorithmLoader>(
        PhosphorEngineRuntime::scriptedAlgorithmSubdir(), m_algorithmRegistry.get());
    m_scriptLoader->scanAndRegister();

    m_valueSource = std::make_unique<TilingValueSource>(*m_settings, m_controlSession.get());
    m_generalController = std::make_unique<TilingGeneralController>(*m_valueSource, *m_settings, *m_controlSession,
                                                                    *m_algorithmRegistry, *m_scriptLoader);
    m_algorithmsController = std::make_unique<TilingAlgorithmsController>(*m_settings, *m_controlSession,
                                                                          *m_algorithmRegistry, *m_scriptLoader);
    m_searchProvider = std::make_unique<TilingSearchProvider>(m_algorithmsController.get());

    m_controlSession->startIpc();

    context.registerPage(QStringLiteral("tiling-general"), m_generalController.get(),
                         QUrl(qmlPrefix() + QStringLiteral("TilingGeneralPage.qml")));
    context.registerPage(QStringLiteral("tiling-algorithms"), m_algorithmsController.get(),
                         QUrl(qmlPrefix() + QStringLiteral("TilingAlgorithmsPage.qml")));

    auto* searchNotifier = new PhosphorControl::SearchProviderNotifier(m_partsOwner.get());
    connect(m_algorithmsController.get(), &TilingAlgorithmsController::algorithmsChanged, searchNotifier,
            &PhosphorControl::SearchProviderNotifier::entriesChanged);
    context.registerSearchProvider(m_searchProvider.get(), searchNotifier);

    m_tilingToggle = std::make_unique<PhosphorControl::PageToggle>();
    m_tilingToggle->setAccessibleName(tilingTr("Enable Tiling"));
    m_tilingToggle->setUncheckConfirmationAction(tilingTr("Discard and Disable"));
    connect(m_tilingToggle.get(), &PhosphorControl::PageToggle::checkedRequested, this,
            &TilingComposition::onToggleRequested);
    connect(m_settings, &PhosphorEngineRuntime::Settings::autotileEnabledChanged, this,
            &TilingComposition::refreshToggle);
    connect(m_generalController.get(), &PhosphorControl::StagingDomain::dirtyChanged, this,
            &TilingComposition::refreshToggle);
    connect(m_controlSession.get(), &PhosphorPlacementControlCore::PlacementControlSession::settingsBaselineChanged,
            this, &TilingComposition::refreshToggle);
    connect(m_controlSession.get(), &PhosphorPlacementControlCore::PlacementControlSession::settingsDirtyChanged, this,
            &TilingComposition::refreshToggle);
    if (PhosphorControl::ApplicationController* app = context.application()) {
        connect(app, &PhosphorControl::ApplicationController::dirtyChanged, this, &TilingComposition::refreshToggle);
    }
    refreshToggle();
    context.setPageToggle(QStringLiteral("tiling"), m_tilingToggle.get());

    // Coordinate the process-wide mode-module mismatch monitor on the shared
    // PlacementControlSession so whichever module loads first creates and
    // registers the notice once (including when `placement-tiling` opens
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
        connect(m_algorithmsController.get(), &TilingAlgorithmsController::filesWritten, app,
                &PhosphorControl::ApplicationController::notifyFilesWritten);
    }
}

TilingComposition::~TilingComposition()
{
    if (m_controlSession && m_controlSession.use_count() == 1) {
        m_controlSession->stopIpc();
    }
}

bool TilingComposition::isBound() const
{
    if (!m_app || !m_generalController) {
        return false;
    }
    return m_app->registry()->controller(scopedTilingPageId(QStringLiteral("tiling-general")))
        == m_generalController.get();
}

void TilingComposition::detachFrom(QObject* application)
{
    if (application == nullptr) {
        return;
    }
    if (m_controlSession) {
        m_controlSession->detachFrom(application);
    }
    for (QObject* root :
         {static_cast<QObject*>(this), static_cast<QObject*>(m_algorithmRegistry.get()),
          static_cast<QObject*>(m_scriptLoader.get()), static_cast<QObject*>(m_valueSource.get()),
          static_cast<QObject*>(m_generalController.get()), static_cast<QObject*>(m_algorithmsController.get()),
          static_cast<QObject*>(m_searchProvider.get()), static_cast<QObject*>(m_tilingToggle.get()),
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

void TilingComposition::refreshToggle()
{
    if (!m_tilingToggle || m_settings == nullptr) {
        return;
    }
    m_tilingToggle->setChecked(m_settings->autotileEnabled());
    const PhosphorPlacementControlCore::ISettingsSession* sharedSession =
        m_controlSession ? m_controlSession->settingsSession() : nullptr;
    const bool hasPending = (m_generalController && m_generalController->isDirty())
        || (sharedSession != nullptr && sharedSession->isPageDirty(QStringLiteral("tiling")));
    m_tilingToggle->setUncheckConfirmation(
        hasPending ? tilingTr("Disabling Tiling discards your unsaved Tiling changes. Continue?") : QString());
}

void TilingComposition::onToggleRequested(bool checked)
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
            if (sharedSession->isPageDirty(QStringLiteral("tiling"))) {
                sharedSession->discardPage(QStringLiteral("tiling"));
            }
        }
    }
    m_generalController->values()->setProperty("tilingEnabled", checked);
    refreshToggle();
}

} // namespace PhosphorPlacementTiling
