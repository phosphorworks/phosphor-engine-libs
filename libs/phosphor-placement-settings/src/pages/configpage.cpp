// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "configpage.h"
#include "appstate/isettingssession.h"
#include "choiceoptions.h"
#include "pageids.h"
#include "pages/pagetopology.h"
#include "placementsettingsnamespace.h"
#include "services/pageregistry.h"

#include <PhosphorConfig/Schema.h>
#include <PhosphorEngineRuntime/ConfigLogging.h>

namespace PhosphorPlacementSettings {

ConfigPage::ConfigPage(const QString& id, PhosphorControl::ConfigValueSource& source,
                       const QList<PhosphorControl::ConfigEntry>& entries, QObject* parent)
    : ConfigPage(id, source, entries, QVariantMap(), parent)
{
}

ConfigPage::ConfigPage(const QString& id, PhosphorControl::ConfigValueSource& source,
                       const QList<PhosphorControl::ConfigEntry>& entries, const QVariantMap& parts, QObject* parent)
    : PhosphorControl::ConfigPageController(id, source, entries, parent)
    , m_parts(parts)
    , m_localId(localPageId(id))
{
    // isDirty() reads false until a session is set, whatever the settings
    // hold, so the last announced value starts from that answer.
    resyncDirty();
}

QVariantMap ConfigPage::parts() const
{
    return m_parts;
}

bool ConfigPage::hasStandaloneSnappingModule() const
{
    return m_hasStandaloneSnappingModule;
}

bool ConfigPage::hasStandaloneTilingModule() const
{
    return m_hasStandaloneTilingModule;
}

bool ConfigPage::hasStandaloneScrollingModule() const
{
    return m_hasStandaloneScrollingModule;
}

void ConfigPage::setStandaloneModules(bool snapping, bool tiling, bool scrolling)
{
    if (m_hasStandaloneSnappingModule == snapping && m_hasStandaloneTilingModule == tiling
        && m_hasStandaloneScrollingModule == scrolling) {
        return;
    }
    m_hasStandaloneSnappingModule = snapping;
    m_hasStandaloneTilingModule = tiling;
    m_hasStandaloneScrollingModule = scrolling;
    Q_EMIT standaloneModulesChanged();
}

QString ConfigPage::localId() const
{
    return m_localId;
}

void ConfigPage::setSession(ISettingsSession* session, const PageRegistry* pages)
{
    if (m_session != nullptr) {
        qCWarning(lcConfig) << "setSession: the page" << id() << "already follows a session";
        return;
    }
    if (session == nullptr || pages == nullptr) {
        qCWarning(lcConfig) << "setSession: the page" << id() << "was given no session or no page registry";
        return;
    }
    if (m_localId.isEmpty()) {
        qCWarning(lcConfig) << "setSession: the page" << id() << "is not a page of the module, so it stays clean";
        return;
    }
    const QObject* lifetime = session->lifetimeObject();
    if (lifetime == nullptr) {
        qCWarning(lcConfig) << "setSession: the session of the page" << id() << "has no lifetime object";
        return;
    }
    m_session = session;
    m_sessionLifetime = lifetime;
    m_pages = pages;
    // The base page refreshes the mark on each change of a value and of the
    // baseline, which covers an edit of a page that is already marked: the
    // set of marks does not change then. These cover the rest: a change of
    // the marks, a flip of the mode, which can move the dirty scope of a
    // condensed page, and the end of the session, after which the page is
    // clean.
    connect(pages, &PageRegistry::dirtyPagesChanged, this, &ConfigPage::refreshDirty);
    connect(pages, &PageRegistry::dirtyScopesChanged, this, &ConfigPage::refreshDirty);
    connect(pages, &QObject::destroyed, this, &ConfigPage::refreshDirty);
    connect(lifetime, &QObject::destroyed, this, &ConfigPage::refreshDirty);
    refreshDirty();
}

ISettingsSession* ConfigPage::session() const
{
    return m_sessionLifetime ? m_session : nullptr;
}

QString ConfigPage::dirtyScope() const
{
    return m_pages ? m_pages->dirtyScopeFor(m_localId) : m_localId;
}

QVariantList ConfigPage::options(const QString& anchor) const
{
    const QVariantMap meta = this->meta(anchor);
    if (meta.isEmpty()) {
        qCWarning(lcConfig) << "options: the page" << id() << "has no setting at the anchor" << anchor;
        return {};
    }
    const QString group = meta.value(QStringLiteral("group")).toString();
    const QString key = meta.value(QStringLiteral("key")).toString();
    const PhosphorConfig::KeyDef* def = source().keyDef(group, key);
    return choiceOptions(group, key, def ? def->choices : QVector<PhosphorConfig::ChoiceDef>());
}

bool ConfigPage::isDirty() const
{
    // The page follows no registry when it has none, or when the registry
    // is gone. Its scope is then unknown, so it reports clean.
    ISettingsSession* const current = session();
    return current != nullptr && m_pages && current->isPageDirty(dirtyScope());
}

void ConfigPage::apply()
{
    // SettingsStagingDomain saves the session, this page included, in the
    // same Apply of the application.
    Q_EMIT applyResult(true, QString());
}

void ConfigPage::discard()
{
    // SettingsStagingDomain reloads the session, this page included, in the
    // same Discard of the application.
    Q_EMIT discardResult(true, QString());
}

bool ConfigPage::coversItsGroup() const
{
    return dirtyScope() != m_localId;
}

QStringList ConfigPage::coveredPageIds() const
{
    const QString scope = dirtyScope();
    if (scope == m_localId) {
        return {};
    }
    QStringList ids;
    for (const QString& local : pageGroupChildren().value(scope)) {
        ids.append(scopedPageId(local));
    }
    ids.sort();
    return ids;
}

bool ConfigPage::supportsReset() const
{
    const ISettingsSession* const current = session();
    return current != nullptr && m_pages && current->pageSupportsReset(dirtyScope());
}

void ConfigPage::discardPage()
{
    ISettingsSession* const current = session();
    if (current == nullptr || !m_pages) {
        return;
    }
    const QString scope = dirtyScope();
    if (current->pageSupportsDiscard(scope)) {
        current->discardPage(scope);
    }
}

void ConfigPage::resetToDefaults()
{
    // The session resets the keys of the scope, from pageOwnedConfigKeys, and
    // stages the defaults until Apply. A condensed simple page resets the
    // whole feature area that it stands in for.
    ISettingsSession* const current = session();
    if (current == nullptr || !m_pages) {
        // No session to tell the user through. The host still asked for a
        // Reset, so leave a trace of the refusal.
        qCWarning(lcConfig) << "resetToDefaults: the page" << id()
                            << "follows no settings session, so nothing was reset";
        return;
    }
    const QString scope = dirtyScope();
    if (!current->pageSupportsReset(scope)) {
        // Through the session, so that the user reads why nothing changed.
        current->refuseReset(scope);
        return;
    }
    current->resetPage(scope);
}

} // namespace PhosphorPlacementSettings
