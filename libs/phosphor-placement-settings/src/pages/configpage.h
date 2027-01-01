// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorControl/ConfigPageController.h>

#include <QPointer>
#include <QVariantList>
#include <QVariantMap>

namespace PhosphorPlacementControlCore {
class ISettingsSession;
} // namespace PhosphorPlacementControlCore

namespace PhosphorPlacementSettings {

using PhosphorPlacementControlCore::ISettingsSession;
class PageRegistry;

/// A page of the module whose settings are data (pagedata.h).
///
/// Its id is the scoped id of the page (pageids.h), which its creator gives.
///
/// The module stages the whole config file in one domain,
/// SettingsStagingDomain, and keeps the dirty mark, Reset and Discard of each
/// page in SettingsSession, from the same data (pageOwnedConfigKeys). This
/// page reports the dirty mark of its dirty scope in the session, and its
/// Reset resets that scope through the session (setSession). The dirty scope
/// is the local id of the page, except for a condensed simple page, whose
/// scope is the group that it stands in for (PageRegistry::dirtyScopeFor).
/// The Reset of the host then clears the whole feature area, as the Reset of
/// the module does. Its apply and discard only answer: the staging domain
/// saves and reloads the session as a whole, in the same Apply and Discard
/// of the application. The values, the schema data and the section resets
/// are those of ConfigPageController.
///
/// Two things are added for the pages of this module:
/// - options(anchor): the options of the picker of a setting with choices.
/// - parts: the page logic that is not config, by name. The page reads it as
///   `controller.parts.<name>`. A part is an object (for example FontStyles)
///   or a value (for example the scrollingConstants() map).
class ConfigPage : public PhosphorControl::ConfigPageController
{
    Q_OBJECT

    /// The page logic that is not config, by name. Set at construction.
    Q_PROPERTY(QVariantMap parts READ parts CONSTANT)
    /// Whether the sibling standalone mode modules are installed in the host.
    /// Legacy pages hide fallback rows and cards that an installed standalone
    /// mode module already shows, and keep them visible when it is absent.
    Q_PROPERTY(bool hasStandaloneSnappingModule READ hasStandaloneSnappingModule NOTIFY standaloneModulesChanged FINAL)
    Q_PROPERTY(bool hasStandaloneTilingModule READ hasStandaloneTilingModule NOTIFY standaloneModulesChanged FINAL)
    Q_PROPERTY(
        bool hasStandaloneScrollingModule READ hasStandaloneScrollingModule NOTIFY standaloneModulesChanged FINAL)

public:
    ConfigPage(const QString& id, PhosphorControl::ConfigValueSource& source,
               const QList<PhosphorControl::ConfigEntry>& entries, QObject* parent = nullptr);
    ConfigPage(const QString& id, PhosphorControl::ConfigValueSource& source,
               const QList<PhosphorControl::ConfigEntry>& entries, const QVariantMap& parts, QObject* parent = nullptr);

    QVariantMap parts() const;

    bool hasStandaloneSnappingModule() const;
    bool hasStandaloneTilingModule() const;
    bool hasStandaloneScrollingModule() const;
    void setStandaloneModules(bool snapping, bool tiling, bool scrolling);

    /// The local id of the page: the id without the scope of the module.
    /// Empty when the id is not a scoped id of this module.
    QString localId() const;

    /// Follow the dirty mark of the dirty scope of this page in @p session,
    /// which changes when @p pages announces dirtyPagesChanged or a change of
    /// the mode, and when a value of the page moves. Reset then resets the
    /// scope through @p session. Until the call, the page reports clean and
    /// its Reset is refused with a warning. When @p session or @p pages is
    /// destroyed before the page, the page reports clean from then on. Call
    /// it once.
    void setSession(ISettingsSession* session, const PageRegistry* pages);

    /// The id whose dirty mark this page reports and whose Reset it runs:
    /// PageRegistry::dirtyScopeFor of the local id. The local id while the
    /// page follows no registry.
    QString dirtyScope() const;

    /// True when the page stands in for its whole group (dirtyScope() is not
    /// the local id), as a condensed simple page does. Its Reset and Discard
    /// then reach the pages of the group that are hidden now. A host says so
    /// in its prompts.
    Q_INVOKABLE bool coversItsGroup() const;

    /// The options of the picker of the setting at @p anchor, as
    /// `[{ text, value }, ...]`: a WideComboBox model with textRole "text"
    /// and valueRole "value". See choiceOptions(). An empty list, with a
    /// warning, for an unknown anchor or a key with no choices.
    Q_INVOKABLE QVariantList options(const QString& anchor) const;

    bool isDirty() const override;
    void apply() override;
    void discard() override;
    void resetToDefaults() override;
    /// True when the session can reset the scope of the page
    /// (ISettingsSession::pageSupportsReset). False while the page follows no
    /// session.
    bool supportsReset() const override;
    /// Discards the staged edits of the scope of the page through the
    /// session (ISettingsSession::discardPage), for the Discard of this page
    /// only. discard() leaves the work to the Discard of the application.
    void discardPage() override;
    /// The scoped ids of the pages of the group while coversItsGroup(), so
    /// that the sections that other modules add to those pages share the
    /// dirty mark, the Reset and the Discard of this page. Empty otherwise.
    QStringList coveredPageIds() const override;

Q_SIGNALS:
    void standaloneModulesChanged();

private:
    /// The session, or null when the page follows none or the session is
    /// gone.
    ISettingsSession* session() const;

    QVariantMap m_parts;
    QString m_localId;
    ISettingsSession* m_session = nullptr;
    /// The QObject behind m_session. Null once the session is destroyed, so
    /// that the page never calls a session that is gone.
    QPointer<const QObject> m_sessionLifetime;
    QPointer<const PageRegistry> m_pages;
    bool m_hasStandaloneSnappingModule = false;
    bool m_hasStandaloneTilingModule = false;
    bool m_hasStandaloneScrollingModule = false;
};

} // namespace PhosphorPlacementSettings
