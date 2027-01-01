// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "placementchrome.h"

#include "appstate/appstate.h"
#include "pageids.h"
#include "pages/layoutlibrary.h"
#include "pages/namedworkspaces.h"
#include "pages/profilepagecontroller.h"
#include "placementi18n.h"
#include "services/settingssession.h"
#include "stores/profilestore.h"

#include <PhosphorControl/ApplicationController.h>
#include <PhosphorControl/ModuleContext.h>
#include <PhosphorControl/ModuleMetadata.h>
#include <PhosphorControl/Notice.h>
#include <PhosphorControl/PageToggle.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorPlacementControlCore/PlacementControlSession.h>
#include <PhosphorPlacementControlCore/PlacementModeMismatch.h>

#include <QStringList>
#include <QVariantMap>

#include <algorithm>
#include <utility>

namespace PhosphorPlacementSettings {

using PhosphorControl::Notice;
using PhosphorControl::PageToggle;

PlacementChrome::PlacementChrome(const Sources& sources, PhosphorControl::ApplicationController* app, QObject* parent)
    : QObject(parent)
    , m_sources(sources)
    , m_app(app)
{
    m_configNotice = new Notice(this);
    m_configNotice->setSeverity(Notice::Severity::Warning);
    m_unsavedMessage = new Notice(this);

    // A refused Reset or Discard stages nothing, so the page stays as it
    // was. Without a word the user reads that as "there was nothing to do".
    connect(&m_sources.edits, &EditActions::resetFailed, this, &PlacementChrome::onResetFailed);
    connect(&m_sources.edits, &EditActions::discardFailed, this, [this](const QString& page, const QString&) {
        onDiscardFailed(page);
    });
    // A Save that did not write the config file leaves the values staged,
    // which on its own reads as a Save that did nothing.
    connect(&m_sources.configFile, &ConfigFileState::writeFailed, this, &PlacementChrome::onWriteFailed);
    // The service moved an unreadable config file aside when it started.
    // Nothing else says where the old file went.
    connect(&m_sources.configFile, &ConfigFileState::quarantined, this, [this](const QString& backupPath) {
        notify(PlacementI18n::tr("The placement service could not read your settings file, so it set it aside as "
                                 "%1 and started without it.")
                   .arg(backupPath));
    });
    connect(&m_sources.configFile, &ConfigFileState::applyFailed, this, &PlacementChrome::onSettingsApplyFailed);
    connect(&m_sources.configFile, &ConfigFileState::unreadableChanged, this, &PlacementChrome::refreshConfigNotice);
    // A Save from any page can fail to apply the staged assignments. A
    // layout library page that is current reports it itself.
    connect(&m_sources.library, &LayoutLibrary::layoutOperationFailed, this, &PlacementChrome::onLayoutOperationFailed);

    // The footer message names the profile that a Save applies, while the
    // staged profile switch is dirty.
    connect(&m_sources.profiles, &PhosphorControl::StagingDomain::dirtyChanged, this,
            &PlacementChrome::refreshUnsavedChangesMessage);
    if (ProfileStore* store = m_sources.profiles.bridge()) {
        connect(store, &ProfileStore::profilesChanged, this, &PlacementChrome::refreshUnsavedChangesMessage);
    }

    connect(&m_sources.dirty, &DirtyState::dirtyPagesChanged, this, &PlacementChrome::refreshToggles);

    refreshConfigNotice();
    refreshUnsavedChangesMessage();
}

PlacementChrome::~PlacementChrome() = default;

void PlacementChrome::registerInto(PhosphorControl::ModuleContext& context, bool workspacesShown,
                                   const QUrl& headerSource, QObject* headerObject, bool snappingToggleShown,
                                   bool tilingToggleShown, bool scrollingToggleShown)
{
    Settings& settings = m_sources.settings;
    const auto title = [&context](const QString& localId) {
        for (const PhosphorControl::ModulePageMetadata& page : context.metadata().pages) {
            if (page.id == localId) {
                return page.name;
            }
        }
        return localId;
    };
    if (snappingToggleShown) {
        addToggle(
            QStringLiteral("snapping"), title(QStringLiteral("snapping")),
            [&settings] {
                return settings.snappingEnabled();
            },
            [&settings](bool on) {
                settings.setSnappingEnabled(on);
            });
        connect(&settings, &Settings::snappingEnabledChanged, this, &PlacementChrome::refreshToggles);
    }
    if (tilingToggleShown) {
        addToggle(
            QStringLiteral("tiling"), title(QStringLiteral("tiling")),
            [&settings] {
                return settings.autotileEnabled();
            },
            [&settings](bool on) {
                settings.setAutotileEnabled(on);
            });
        connect(&settings, &Settings::autotileEnabledChanged, this, &PlacementChrome::refreshToggles);
    }
    if (scrollingToggleShown) {
        addToggle(
            QStringLiteral("scrolling"), title(QStringLiteral("scrolling")),
            [&settings] {
                return settings.scrollingEnabled();
            },
            [&settings](bool on) {
                settings.setScrollingEnabled(on);
            });
        connect(&settings, &Settings::scrollingEnabledChanged, this, &PlacementChrome::refreshToggles);
    }
    if (workspacesShown) {
        addToggle(
            QStringLiteral("workspaces"), title(QStringLiteral("workspaces")),
            [&settings] {
                return settings.workspacesEnabled();
            },
            [&settings](bool on) {
                settings.setWorkspacesEnabled(on);
            });
        connect(&settings, &Settings::workspacesEnabledChanged, this, &PlacementChrome::refreshToggles);
    }
    refreshToggles();

    for (const Toggle& entry : std::as_const(m_toggles)) {
        context.setPageToggle(entry.section, entry.toggle);
    }
    context.registerNotice(m_configNotice);
    if (m_sources.controlSession != nullptr) {
        bool createdMonitor = false;
        m_modeMismatchMonitor = m_sources.controlSession->ensureModeMismatchMonitor(
            context.moduleIds(), context.application() ? context.application()->registry() : nullptr, &createdMonitor);
        if (m_modeMismatchMonitor != nullptr
            && (createdMonitor
                || (context.application() != nullptr
                    && !context.application()->notices().contains(m_modeMismatchMonitor->notice())))) {
            context.registerNotice(m_modeMismatchMonitor->notice());
        }
    } else {
        m_modeMismatchMonitor = new PhosphorPlacementControlCore::PlacementModeMismatchMonitor(
            m_sources.ipc, context.moduleIds(), context.application() ? context.application()->registry() : nullptr, {},
            this);
        context.registerNotice(m_modeMismatchMonitor->notice());
    }
    context.setUnsavedChangesMessage(m_unsavedMessage);
    if (context.isPrimaryModule()) {
        context.setSidebarHeader(headerSource, headerObject);
    }
}

void PlacementChrome::notify(const QString& text) const
{
    if (m_app) {
        m_app->notify(text);
    }
}

PageToggle* PlacementChrome::toggle(const QString& localId) const
{
    for (const Toggle& entry : m_toggles) {
        if (entry.section == localId) {
            return entry.toggle;
        }
    }
    return nullptr;
}

Notice* PlacementChrome::configUnreadableNotice() const
{
    return m_configNotice;
}

Notice* PlacementChrome::modeMismatchNotice() const
{
    return m_modeMismatchMonitor != nullptr ? m_modeMismatchMonitor->notice() : nullptr;
}

Notice* PlacementChrome::unsavedChangesMessage() const
{
    return m_unsavedMessage;
}

void PlacementChrome::addToggle(const QString& section, const QString& title, std::function<bool()> read,
                                std::function<void(bool)> write)
{
    auto* toggle = new PageToggle(this);
    // "Enable Snapping", not the bare name: the row already gives the title,
    // so the switch names the action.
    toggle->setAccessibleName(PlacementI18n::tr("Enable %1").arg(title));
    toggle->setUncheckConfirmationAction(PlacementI18n::tr("Discard and Disable"));
    connect(toggle, &PageToggle::checkedRequested, this, [this, section](bool checked) {
        onToggleRequested(section, checked);
    });
    m_toggles.append({section, toggle, std::move(read), std::move(write)});
}

void PlacementChrome::onToggleRequested(const QString& section, bool checked)
{
    const auto it = std::find_if(m_toggles.cbegin(), m_toggles.cend(), [&section](const Toggle& entry) {
        return entry.section == section;
    });
    if (it == m_toggles.cend()) {
        return;
    }
    // Turning a feature off while its pages hold unsaved edits discards them
    // first. The sidebar asked the user already (uncheckConfirmation), and
    // without the discard the external edit below would carry them along.
    if (!checked && m_sources.dirty.isPageDirty(section)) {
        m_sources.edits.discardPage(section);
    }
    m_sources.edits.beginExternal(section);
    it->write(checked);
    m_sources.edits.endExternal();
    // Workspaces turned on while the host's prerequisite is not met stay
    // dormant, and the Workspaces page (Behavior tab) says why. Open it.
    if (section == QLatin1String("workspaces") && checked && !m_sources.workspaces.active()) {
        m_sources.view.navigateTo(QStringLiteral("workspaces"));
    }
    refreshToggles();
}

void PlacementChrome::refreshToggles()
{
    for (const Toggle& entry : std::as_const(m_toggles)) {
        entry.toggle->setChecked(entry.read());
        // Ask before a switch-off only when it discards something.
        QString confirmation;
        if (m_sources.dirty.isPageDirty(entry.section)) {
            if (entry.section == QLatin1String("snapping")) {
                confirmation =
                    PlacementI18n::tr("Disabling Snapping will discard your unsaved Snapping changes. Continue?");
            } else if (entry.section == QLatin1String("tiling")) {
                confirmation =
                    PlacementI18n::tr("Disabling Tiling will discard your unsaved Tiling changes. Continue?");
            } else if (entry.section == QLatin1String("scrolling")) {
                confirmation =
                    PlacementI18n::tr("Disabling Scrolling will discard your unsaved Scrolling changes. Continue?");
            } else {
                confirmation =
                    PlacementI18n::tr("Disabling Workspaces will discard your unsaved Workspaces changes. Continue?");
            }
        }
        entry.toggle->setUncheckConfirmation(confirmation);
    }
}

void PlacementChrome::refreshConfigNotice()
{
    if (!m_sources.configFile.unreadable()) {
        m_configNotice->setText(QString());
        m_configNotice->setDetail(QString());
        return;
    }
    if (m_sources.configFile.waitsForConversion()) {
        m_configNotice->setText(PlacementI18n::tr("Your old settings could not be converted"));
        m_configNotice->setDetail(
            PlacementI18n::tr("You see the defaults, and changes are not saved. Your old settings are safe. Log out "
                              "and log in again to try again."));
        return;
    }
    m_configNotice->setText(PlacementI18n::tr("The settings file cannot be read."));
    m_configNotice->setDetail(PlacementI18n::tr("%1 cannot be read, so these pages may not show your settings and "
                                                "changes kept in that file cannot be saved. Repair that file to "
                                                "continue.")
                                  .arg(m_sources.configFile.path()));
}

void PlacementChrome::refreshUnsavedChangesMessage()
{
    QString name;
    if (m_sources.profiles.isDirty()) {
        if (const ProfileStore* store = m_sources.profiles.bridge()) {
            const QVariantList rows = store->availableProfiles();
            for (const QVariant& row : rows) {
                const QVariantMap map = row.toMap();
                if (map.value(QStringLiteral("active")).toBool()) {
                    name = map.value(QStringLiteral("name")).toString();
                    break;
                }
            }
        }
    }
    // A plain "Unsaved changes" would hide that the staged edits are the
    // settings of the selected profile.
    m_unsavedMessage->setText(
        name.isEmpty() ? QString() : PlacementI18n::tr("Unsaved changes. Apply activates the profile “%1”.").arg(name));
}

void PlacementChrome::onResetFailed(const QString& page, const QString& reason)
{
    // The reason says why, because the refusals fail for unrelated causes.
    // Naming the service for any but daemon-unreachable would be a false
    // explanation.
    const QString title = titleOf(page);
    const bool named = !title.isEmpty();
    if (reason == SettingsSession::ReasonResetUnsupported) {
        notify(PlacementI18n::tr("This page cannot be reset."));
        return;
    }
    if (reason == SettingsSession::ReasonOverridesNotCleared) {
        notify(named ? PlacementI18n::tr("Some settings on %1 are still being saved, so it was left unchanged. Try "
                                         "again in a moment.")
                           .arg(title)
                     : PlacementI18n::tr("Some settings on this page are still being saved, so it was left "
                                         "unchanged. Try again in a moment."));
        return;
    }
    if (reason == SettingsSession::ReasonResetNotWritten) {
        notify(PlacementI18n::tr("Your settings could not be written, so nothing was reset."));
        return;
    }
    if (reason == SettingsSession::ReasonRulesNotWritten) {
        notify(PlacementI18n::tr("Nothing was reset because %1 cannot be read or written. Repair that file, then try "
                                 "again.")
                   .arg(m_sources.settings.rulesFilePath()));
        return;
    }
    if (reason == SettingsSession::ReasonOnlyDisableListsReset) {
        notify(
            PlacementI18n::tr("Your settings could not be written, so they were not reset. The lists of the "
                              "monitors, desktops and activities without placement were reset, and could not be "
                              "put back."));
        return;
    }
    if (reason == SettingsSession::ReasonConfigUnreadable) {
        notify(m_sources.configFile.waitsForConversion()
                   ? PlacementI18n::tr(
                         "Your old settings could not be converted yet. Log out and log in again to try again.")
                   : PlacementI18n::tr("Nothing was reset because %1 cannot be read. Repair that file, then try again.")
                         .arg(m_sources.configFile.path()));
        return;
    }
    notify(named ? PlacementI18n::tr("Could not reach the placement service, so %1 was left unchanged.").arg(title)
                 : PlacementI18n::tr("Could not reach the placement service, so this page was left unchanged."));
}

void PlacementChrome::onDiscardFailed(const QString& page)
{
    // A Discard refuses for one reason only: an override file is still
    // being written.
    const QString title = titleOf(page);
    notify(!title.isEmpty() ? PlacementI18n::tr("Some settings on %1 are still being saved, so they were left "
                                                "unchanged. Try again in a moment.")
                                  .arg(title)
                            : PlacementI18n::tr("Some settings on this page are still being saved, so they were "
                                                "left unchanged. Try again in a moment."));
}

void PlacementChrome::onWriteFailed(const QString& reason)
{
    // "Some": the parts of a Save outside the config file (assignments,
    // quick slots, rules) still go through.
    if (reason == SettingsSession::ReasonConfigUnreadable) {
        notify(m_sources.configFile.waitsForConversion()
                   ? PlacementI18n::tr(
                         "Your old settings could not be converted yet. Log out and log in again to try again.")
                   : PlacementI18n::tr("Some of your settings were not saved because %1 cannot be read. Repair that "
                                       "file, then save again.")
                         .arg(m_sources.configFile.path()));
        return;
    }
    notify(PlacementI18n::tr("Some of your settings could not be saved. Try again."));
}

void PlacementChrome::onSettingsApplyFailed(const QString& file, const QVariantList& errors)
{
    if (errors.isEmpty()) {
        return;
    }
    bool unreadable = false;
    bool hasKeyless = false;
    QStringList keys;
    for (const QVariant& value : errors) {
        const QVariantMap entry = value.toMap();
        if (entry.value(QStringLiteral("reason")).toString() == QLatin1StringView("unreadable")) {
            unreadable = true;
            break;
        }
        const QString key = entry.value(QStringLiteral("key")).toString();
        if (key.isEmpty()) {
            hasKeyless = true;
        } else if (!keys.contains(key)) {
            keys.append(key);
        }
    }
    if (unreadable) {
        // The notice tells it already, and the file has no fault.
        if (m_sources.configFile.waitsForConversion()) {
            return;
        }
        notify(PlacementI18n::tr("The placement service could not read %1.").arg(file));
        return;
    }
    if (keys.size() == 1 && errors.size() == 1) {
        notify(PlacementI18n::tr("The placement service did not apply %1 from %2.").arg(keys.first(), file));
        return;
    }
    const int count =
        (!hasKeyless && !keys.isEmpty()) ? static_cast<int>(keys.size()) : static_cast<int>(errors.size());
    if (count == 1) {
        notify(PlacementI18n::tr("The placement service did not apply a setting from %1.").arg(file));
        return;
    }
    notify(PlacementI18n::tr("The placement service did not apply %n settings from %1.", nullptr, count).arg(file));
}

void PlacementChrome::onLayoutOperationFailed(const QString& reason)
{
    // A current layout library page shows the failure itself. The two
    // cases split on the current page, so each failure is shown once.
    const QString current = m_app ? localPageId(m_app->currentPageId()) : QString();
    if (m_sources.library.isLibraryPage(current)) {
        return;
    }
    notify(reason);
}

QString PlacementChrome::titleOf(const QString& localId) const
{
    if (!m_app || localId.isEmpty()) {
        return QString();
    }
    return m_app->titlePathFor(scopedPageId(localId));
}

} // namespace PhosphorPlacementSettings
