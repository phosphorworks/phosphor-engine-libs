// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "appstate.h"

#include "appstate/settingstransfer.h"
#include "services/pageregistry.h"
#include "services/settingssession.h"

namespace PhosphorPlacementSettings {

// DirtyState

DirtyState::DirtyState(const PageRegistry& pages, const ISettingsSession& session, QObject* parent)
    : QObject(parent)
    , m_pages(pages)
    , m_session(session)
{
    connect(&pages, &PageRegistry::dirtyPagesChanged, this, &DirtyState::dirtyPagesChanged);
    connect(&pages, &PageRegistry::activeDirtyScopeChanged, this, &DirtyState::activeScopeChanged);
}

bool DirtyState::needsSave() const
{
    return m_pages.hasDirtyPages();
}

QStringList DirtyState::dirtyPages() const
{
    return m_pages.dirtyPages();
}

QString DirtyState::activeScope() const
{
    return m_pages.activeDirtyScope();
}

bool DirtyState::isPageDirty(const QString& page) const
{
    return m_session.isPageDirty(page);
}

QString DirtyState::scopeFor(const QString& page) const
{
    return m_pages.dirtyScopeFor(page);
}

bool DirtyState::supportsReset(const QString& page) const
{
    return m_session.pageSupportsReset(page);
}

bool DirtyState::supportsDiscard(const QString& page) const
{
    return m_session.pageSupportsDiscard(page);
}

// EditActions

EditActions::EditActions(PageRegistry& pages, ISettingsSession& session, QObject* parent)
    : QObject(parent)
    , m_pages(pages)
    , m_session(session)
{
}

void EditActions::beginExternal(const QString& page)
{
    m_pages.beginExternalEdit(page);
}

void EditActions::endExternal()
{
    m_pages.endExternalEdit();
}

void EditActions::resetPage(const QString& page)
{
    m_session.resetPage(page);
}

void EditActions::discardPage(const QString& page)
{
    m_session.discardPage(page);
}

void EditActions::resetAll()
{
    m_session.defaults();
}

// ViewState

ViewState::ViewState(PageRegistry& pages, QObject* parent)
    : QObject(parent)
    , m_pages(pages)
{
    connect(&pages, &PageRegistry::advancedModeChanged, this, &ViewState::advancedModeChanged);
}

bool ViewState::advancedMode() const
{
    return m_pages.advancedMode();
}

void ViewState::navigateTo(const QString& address)
{
    m_pages.navigateTo(address);
}

// ConfigFileState

ConfigFileState::ConfigFileState(const ISettingsSession& session, QObject* parent)
    : QObject(parent)
    , m_session(session)
{
}

QString ConfigFileState::path() const
{
    return m_session.configFilePath();
}

bool ConfigFileState::waitsForConversion() const
{
    return m_session.configWaitsForConversion();
}

bool ConfigFileState::unreadable() const
{
    return m_session.configUnreadable();
}

void forwardSessionSignals(SettingsSession& session, EditActions& edits, ConfigFileState& configFile,
                           SettingsTransfer* transfer)
{
    QObject::connect(&session, &SettingsSession::pageResetFailed, &edits, &EditActions::resetFailed);
    QObject::connect(&session, &SettingsSession::pageDiscardFailed, &edits, &EditActions::discardFailed);
    QObject::connect(&session, &SettingsSession::configUnreadableChanged, &configFile,
                     &ConfigFileState::unreadableChanged);
    QObject::connect(&session, &SettingsSession::configWriteFailed, &configFile, &ConfigFileState::writeFailed);
    QObject::connect(&session, &SettingsSession::configQuarantined, &configFile, &ConfigFileState::quarantined);
    QObject::connect(&session, &SettingsSession::settingsApplyFailed, &configFile, &ConfigFileState::applyFailed);
    if (transfer != nullptr) {
        QObject::connect(transfer, &SettingsTransfer::imported, &session, &SettingsSession::adoptImportedFiles);
    }
}

} // namespace PhosphorPlacementSettings
