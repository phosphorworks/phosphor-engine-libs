// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The settings side of a screen id flip (ScreenRenameHold.h). The
// hold state of each Settings object lives here, outside the object, so that
// Settings keeps its ABI on this release branch.

#include <PhosphorEngineRuntime/ScreenRenameHold.h>

#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/ConfigLogging.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngine/ScreenRename.h>
#include "config/settings/screenrenamehold_p.h"
#include "config/settings/settings_detail.h"

#include <QHash>
#include <QList>
#include <QObject>

#include <utility>

namespace PhosphorEngineRuntime {

namespace {

struct Hold
{
    int depth = 0;
    detail::HeldRenameSignals held;
    // Drops the entry when its Settings goes while a hold is still open.
    QMetaObject::Connection destroyed;
};

// Only the thread of the Settings objects reaches it, as for every other
// member of Settings.
QHash<const Settings*, Hold>& holds()
{
    static QHash<const Settings*, Hold> instance;
    return instance;
}

void emitRenameSignals(Settings& settings, const detail::HeldRenameSignals& held)
{
    // The order of reloadFromDisk: the property signal of the named
    // workspaces, the disable lists, the per-screen maps, the virtual
    // screens, settingsChanged.
    using Mode = PhosphorZones::AssignmentEntry::Mode;
    using settings_detail::canonicalDisableEntries;
    using settings_detail::DisableAxis;
    // Compared before any signal goes, so a handler that writes the lists
    // does not change what the rename announces.
    struct Moved
    {
        Mode mode;
        bool monitors;
        bool desktops;
        bool activities;
    };
    QList<Moved> moved;
    for (const Mode mode : held.disabledMonitors.isEmpty() ? QList<Mode>{} : PhosphorZones::allModes()) {
        const Moved entry{mode,
                          canonicalDisableEntries(DisableAxis::Monitor, settings.disabledMonitors(mode))
                              != held.disabledMonitors.value(mode),
                          canonicalDisableEntries(DisableAxis::Desktop, settings.disabledDesktops(mode))
                              != held.disabledDesktops.value(mode),
                          canonicalDisableEntries(DisableAxis::Activity, settings.disabledActivities(mode))
                              != held.disabledActivities.value(mode)};
        if (entry.monitors || entry.desktops || entry.activities) {
            moved.append(entry);
        }
    }
    if (held.namedEntries) {
        Q_EMIT settings.workspacesNamedEntriesChanged();
    }
    for (const Moved& entry : std::as_const(moved)) {
        if (entry.monitors) {
            Q_EMIT settings.disabledMonitorsChanged(entry.mode);
        }
        if (entry.desktops) {
            Q_EMIT settings.disabledDesktopsChanged(entry.mode);
        }
        if (entry.activities) {
            Q_EMIT settings.disabledActivitiesChanged(entry.mode);
        }
    }
    if (held.zoneSelector) {
        Q_EMIT settings.perScreenZoneSelectorSettingsChanged();
    }
    if (held.stripSelector) {
        Q_EMIT settings.perScreenScrollingZoneSelectorSettingsChanged();
    }
    if (held.autotile) {
        Q_EMIT settings.perScreenAutotileSettingsChanged();
    }
    if (held.scrolling) {
        Q_EMIT settings.perScreenScrollingSettingsChanged();
    }
    if (held.snapping) {
        Q_EMIT settings.perScreenSnappingSettingsChanged();
    }
    if (held.virtualScreens) {
        Q_EMIT settings.virtualScreenConfigsChanged();
    }
    if (held.settings || !moved.isEmpty()) {
        Q_EMIT settings.settingsChanged();
    }
}

} // namespace

detail::HeldRenameSignals* detail::heldRenameSignals(const Settings* settings)
{
    const auto it = holds().find(settings);
    return it == holds().end() ? nullptr : &it->held;
}

void ScreenRenameHold::renamePerScreenSettings(Settings& settings, const QString& oldPhysicalScreenId,
                                               const QString& newPhysicalScreenId)
{
    using PhosphorEngine::renameScreenKeys;
    // The signals go once at the end, or with the caller's end.
    begin(settings);
    // Keys in connector form follow the output by themselves. Only the
    // id form names the old spelling.
    const bool zoneSelector =
        renameScreenKeys(settings.m_perScreenZoneSelectorSettings, oldPhysicalScreenId, newPhysicalScreenId) > 0;
    const bool stripSelector =
        renameScreenKeys(settings.m_perScreenScrollingZoneSelectorSettings, oldPhysicalScreenId, newPhysicalScreenId)
        > 0;
    const QHash<QString, QVariantMap> autotileBefore = settings.m_perScreenAutotileSettings;
    const bool autotile =
        renameScreenKeys(settings.m_perScreenAutotileSettings, oldPhysicalScreenId, newPhysicalScreenId) > 0;
    const bool scrolling =
        renameScreenKeys(settings.m_perScreenScrollingSettings, oldPhysicalScreenId, newPhysicalScreenId) > 0;
    if (zoneSelector || stripSelector || autotile || scrolling) {
        qCInfo(lcConfig) << "Per-screen settings migrated:" << oldPhysicalScreenId << "→" << newPhysicalScreenId;
        detail::HeldRenameSignals* const held = detail::heldRenameSignals(&settings);
        held->zoneSelector |= zoneSelector;
        held->stripSelector |= stripSelector;
        held->autotile |= autotile;
        // The per-screen gaps live in the tiling store and drive snapping too.
        // Only a moved gap is a change for snapping, as in the setter.
        held->snapping |=
            autotile && Settings::perScreenGapDimensionsDiffer(autotileBefore, settings.m_perScreenAutotileSettings);
        held->scrolling |= scrolling;
        held->settings = true;
    }
    // A named workspace pinned to the output, or to a virtual screen of it.
    // The outermost begin read the configuration from disk, so a list that
    // another process saved is not overwritten with an old copy.
    QVariantList entries = settings.workspacesNamedEntries();
    bool pinMoved = false;
    for (QVariant& value : entries) {
        QVariantMap entry = value.toMap();
        const QString pinned = PhosphorEngine::screenIdAfterRename(
            entry.value(ConfigDefaults::namedEntryOutputField()).toString(), oldPhysicalScreenId, newPhysicalScreenId);
        if (!pinned.isEmpty()) {
            entry.insert(ConfigDefaults::namedEntryOutputField(), pinned);
            value = entry;
            pinMoved = true;
        }
    }
    if (pinMoved) {
        settings.setWorkspacesNamedEntries(entries);
    }
    end(settings);
}

void ScreenRenameHold::begin(Settings& settings)
{
    {
        Hold& hold = holds()[&settings];
        if (++hold.depth > 1) {
            return;
        }
        const Settings* const key = &settings;
        hold.destroyed = QObject::connect(&settings, &QObject::destroyed, [key]() {
            holds().remove(key);
        });
    }
    // What another process saved is read before any store moves. The layout
    // signals of that reload (settingsChanged, the per-screen, the
    // virtual-screen and the disable-list ones) wait with the others. Each
    // property's own signal goes at once.
    settings.refreshCleanBackendFromDisk();
    // The reload keeps the entry: it only reads it.
    detail::HeldRenameSignals* const held = detail::heldRenameSignals(&settings);
    if (!held) {
        return;
    }
    using settings_detail::canonicalDisableEntries;
    using settings_detail::DisableAxis;
    for (const PhosphorZones::AssignmentEntry::Mode mode : PhosphorZones::allModes()) {
        held->disabledMonitors.insert(mode,
                                      canonicalDisableEntries(DisableAxis::Monitor, settings.disabledMonitors(mode)));
        held->disabledDesktops.insert(mode,
                                      canonicalDisableEntries(DisableAxis::Desktop, settings.disabledDesktops(mode)));
        held->disabledActivities.insert(
            mode, canonicalDisableEntries(DisableAxis::Activity, settings.disabledActivities(mode)));
    }
}

void ScreenRenameHold::end(Settings& settings)
{
    const auto it = holds().find(&settings);
    if (it == holds().end() || --it->depth > 0) {
        return;
    }
    const detail::HeldRenameSignals held = it->held;
    QObject::disconnect(it->destroyed);
    holds().erase(it);
    emitRenameSignals(settings, held);
}

} // namespace PhosphorEngineRuntime
