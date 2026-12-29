// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "namedworkspaces.h"

#include "placementsettingsnamespace.h"
#include <PhosphorEngineRuntime/PlacementSettingsHost.h>
#include <PhosphorPlacementControlCore/PlacementControlSession.h>

#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/SettingsSchema.h>
#include <PhosphorEngineRules/ActionParams.h>

#include <QUuid>

#include <utility>

namespace PhosphorPlacementSettings {

// A name the Named Workspaces page accepts is one a RouteToWorkspace rule must
// be able to carry, or the rule editor's workspace picker would offer a name
// the rule validator then refuses. The rule bound is the wider one by design,
// so the app pins the ordering here, where the picker and the page meet.
static_assert(PhosphorEngineRules::MaxWorkspaceNameLength >= ConfigDefaults::WorkspaceNameMaxLength,
              "a declared workspace name must fit the RouteToWorkspace rule bound");
// The rule's id field carries an entry id as canonicalWorkspaceEntryId spells
// it: a braced QUuid string.
static_assert(PhosphorEngineRules::MaxWorkspaceIdLength >= 38,
              "a braced QUuid string must fit the RouteToWorkspace id bound");

namespace {

QString nameVerdictToken(WorkspaceNameVerdict verdict)
{
    switch (verdict) {
    case WorkspaceNameVerdict::Accepted:
        return QStringLiteral("accepted");
    case WorkspaceNameVerdict::Empty:
        return QStringLiteral("empty");
    case WorkspaceNameVerdict::TooLong:
        return QStringLiteral("tooLong");
    case WorkspaceNameVerdict::ForbiddenCharacter:
        return QStringLiteral("forbiddenCharacter");
    }
    return QStringLiteral("empty");
}

} // namespace

QString namedEntryShortcutKey(const QVariantMap& entry, const QString& field)
{
    const QString id = canonicalWorkspaceEntryId(entry.value(ConfigDefaults::namedEntryIdField()));
    const QString key = id.isEmpty() ? entry.value(ConfigDefaults::namedEntryNameField()).toString().trimmed() : id;
    return QStringLiteral("entry:%1:%2").arg(key, field);
}

NamedWorkspaces::NamedWorkspaces(Settings& settings, std::function<bool()> atCap, int desktopCap, QObject* parent,
                                 std::optional<bool> available)
    : QObject(parent)
    , m_settings(settings)
    , m_atCap(std::move(atCap))
    , m_desktopCap(desktopCap)
    , m_available(
          available.value_or(PhosphorPlacementControlCore::PlacementControlSession::activeSupportsDynamicWorkspaces()))
{
    // The named list feeds the Workspaces pages, the rule summaries and the
    // slot pickers. Forwarded rather than re-derived so every consumer sees
    // one notification per change to the list.
    connect(&m_settings, &Settings::workspacesNamedEntriesChanged, this, &NamedWorkspaces::namedChanged);
    const PlacementSettingsHost& host = placementSettingsHost();
    if (m_available) {
        connect(&m_settings, &Settings::workspacesEnabledChanged, this, &NamedWorkspaces::refreshActive);
        // The host's prerequisite can read its own keys (a consent that the
        // user gave, for example), and it can follow a state outside the
        // settings, which the host's watch announces.
        connect(&m_settings, &Settings::hostValueChanged, this, &NamedWorkspaces::refreshActive);
        if (host.watchWorkspacesPrerequisite) {
            host.watchWorkspacesPrerequisite(this, [this] {
                refreshActive();
            });
        }
    }
    refreshActive();
}

void NamedWorkspaces::refreshActive()
{
    // Ordered so that the host's check is the last one: it costs the most.
    const PlacementSettingsHost& host = placementSettingsHost();
    const bool active = m_available && m_settings.workspacesEnabled()
        && (!host.workspacesPrerequisiteMet || host.workspacesPrerequisiteMet(m_settings));
    if (active == m_active) {
        return;
    }
    m_active = active;
    Q_EMIT activeChanged();
}

bool NamedWorkspaces::active() const
{
    return m_active;
}

bool NamedWorkspaces::atCap() const
{
    return m_atCap && m_atCap();
}

bool NamedWorkspaces::available() const
{
    return m_available;
}

int NamedWorkspaces::desktopCap() const
{
    return m_desktopCap;
}

int NamedWorkspaces::slotCount() const
{
    return ConfigDefaults::WorkspaceSlotCount;
}

int NamedWorkspaces::nameMaxLength() const
{
    return ConfigDefaults::WorkspaceNameMaxLength;
}

int NamedWorkspaces::entryMaxCount() const
{
    return ConfigDefaults::WorkspaceNamedEntryMaxCount;
}

QVariantMap NamedWorkspaces::fields() const
{
    return {
        {QStringLiteral("id"), ConfigDefaults::namedEntryIdField()},
        {QStringLiteral("name"), ConfigDefaults::namedEntryNameField()},
        {QStringLiteral("output"), ConfigDefaults::namedEntryOutputField()},
        {QStringLiteral("position"), ConfigDefaults::namedEntryPositionField()},
        {QStringLiteral("focusShortcut"), ConfigDefaults::namedEntryFocusShortcutField()},
        {QStringLiteral("moveShortcut"), ConfigDefaults::namedEntryMoveShortcutField()},
    };
}

QVariantList NamedWorkspaces::named() const
{
    // The validator (canonicalNamedEntries) runs on every store read, so each
    // name here is already canonical and unique, and each id is canonical or
    // empty.
    QVariantList out;
    const QVariantList entries = m_settings.workspacesNamedEntries();
    out.reserve(entries.size());
    for (const QVariant& value : entries) {
        const QVariantMap entry = value.toMap();
        const QString entryName = entry.value(ConfigDefaults::namedEntryNameField()).toString();
        if (entryName.isEmpty()) {
            continue;
        }
        out.append(QVariantMap{
            {ConfigDefaults::namedEntryIdField(), entry.value(ConfigDefaults::namedEntryIdField()).toString()},
            {ConfigDefaults::namedEntryNameField(), entryName},
        });
    }
    return out;
}

QString NamedWorkspaces::name(const QString& entryId) const
{
    const QString wanted = canonicalWorkspaceEntryId(entryId);
    if (wanted.isEmpty()) {
        return {};
    }
    const QVariantList entries = m_settings.workspacesNamedEntries();
    for (const QVariant& value : entries) {
        const QVariantMap entry = value.toMap();
        if (canonicalWorkspaceEntryId(entry.value(ConfigDefaults::namedEntryIdField())) == wanted) {
            return entry.value(ConfigDefaults::namedEntryNameField()).toString();
        }
    }
    return {};
}

QVariantMap NamedWorkspaces::checkName(const QString& raw) const
{
    const WorkspaceNameCheck check = checkWorkspaceName(raw);
    return {
        {QStringLiteral("accepted"), check.verdict == WorkspaceNameVerdict::Accepted},
        {QStringLiteral("verdict"), nameVerdictToken(check.verdict)},
        {QStringLiteral("name"), check.name},
    };
}

QString NamedWorkspaces::newEntryId() const
{
    return QUuid::createUuid().toString();
}

QVariantList NamedWorkspaces::withEntryIds(const QVariantList& entries) const
{
    // The validator keeps ids but never makes one, so the writer does. Only
    // an entry with no usable id gets a new one: an existing id is what slot
    // targets, rule targets and the daemon follow through a rename.
    QVariantList out;
    out.reserve(entries.size());
    for (const QVariant& value : entries) {
        QVariantMap entry = value.toMap();
        if (canonicalWorkspaceEntryId(entry.value(ConfigDefaults::namedEntryIdField())).isEmpty()) {
            entry.insert(ConfigDefaults::namedEntryIdField(), newEntryId());
        }
        out.append(entry);
    }
    return out;
}

QString NamedWorkspaces::shortcutKey(const QVariantMap& entry, const QString& field) const
{
    return namedEntryShortcutKey(entry, field);
}

} // namespace PhosphorPlacementSettings
