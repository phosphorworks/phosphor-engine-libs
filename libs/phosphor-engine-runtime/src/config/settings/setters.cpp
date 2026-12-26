// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRuntime/Settings.h>
#include "config/settings/settings_detail.h"
#include "config/settings/settingsstore.h"
#include <PhosphorEngineRuntime/ConfigLogging.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/Constants.h>
#include <PhosphorEngine/ScreenRename.h>
#include <PhosphorIdentity/VirtualScreenId.h>
#include <PhosphorTiles/AlgorithmRegistry.h>
#include <PhosphorTileEngine/AutotileConfig.h>

#include <utility>

namespace PhosphorEngineRuntime {

// Every concrete setter implementation now lives in settings.cpp and routes
// through PhosphorConfig::Store. The macro-generated boilerplate this file
// used to carry is gone; only the Virtual screen config setters below remain
// because the QHash<QString, PhosphorScreens::VirtualScreenConfig> shape doesn't fit the
// Store's scalar-key-per-setting model — they persist via a per-screen
// "VirtualScreen:<id>" group structure that saveVirtualScreenConfigs
// handles directly.

// ═══════════════════════════════════════════════════════════════════════════════
// Rendering — setter moved to settings.cpp (PhosphorConfig::Store-backed).
// ═══════════════════════════════════════════════════════════════════════════════

// ═══════════════════════════════════════════════════════════════════════════════
// Shader Effects — setters live in settings.cpp and route through
// PhosphorConfig::Store (m_store). See settingsschema.cpp for the schema
// and settings.cpp for the setter implementations.

// ═══════════════════════════════════════════════════════════════════════════════
// Shortcut setters
// ═══════════════════════════════════════════════════════════════════════════════

// ═══════════════════════════════════════════════════════════════════════════════
// Virtual screen config setters
// ═══════════════════════════════════════════════════════════════════════════════

QHash<QString, PhosphorScreens::VirtualScreenConfig> Settings::virtualScreenConfigs() const
{
    return m_virtualScreenConfigs;
}

void Settings::revertVirtualScreenConfigs(const QHash<QString, PhosphorScreens::VirtualScreenConfig>& configs)
{
    setVirtualScreenConfigs(configs);
    saveVirtualScreenConfigs(m_configBackend);
    restoreWrongScreenEntries();
}

void Settings::setVirtualScreenConfigs(const QHash<QString, PhosphorScreens::VirtualScreenConfig>& configs)
{
    // Filter out 1-screen configs: hasSubdivisions() returns false for size==1,
    // so effectiveScreenIds() would not emit virtual IDs for them, but storing them
    // causes inconsistency (settings says VS exists, PhosphorScreens::ScreenManager disagrees).
    // Also reject individually-invalid entries via PhosphorScreens::VirtualScreenConfig::isValid
    // — Settings is the source of truth, so it must apply the same admission
    // rules as the singular setVirtualScreenConfig path.
    QHash<QString, PhosphorScreens::VirtualScreenConfig> filtered;
    for (auto it = configs.constBegin(); it != configs.constEnd(); ++it) {
        if (!it.value().hasSubdivisions()) {
            continue;
        }
        QString error;
        if (!PhosphorScreens::VirtualScreenConfig::isValid(it.value(), it.key(),
                                                           ConfigDefaults::maxVirtualScreensPerPhysical(), &error)) {
            qCWarning(lcConfig) << "setVirtualScreenConfigs: dropping invalid entry for" << it.key() << "—" << error;
            continue;
        }
        filtered.insert(it.key(), it.value());
    }

    // Check exact equality to avoid dropping tiny geometry adjustments
    if (m_virtualScreenConfigs.size() != filtered.size()) {
        m_virtualScreenConfigs = filtered;
        Q_EMIT virtualScreenConfigsChanged();
        Q_EMIT settingsChanged();
        return;
    }
    for (auto it = filtered.constBegin(); it != filtered.constEnd(); ++it) {
        auto existing = m_virtualScreenConfigs.constFind(it.key());
        // approxEqual tolerates JSON round-trip float drift so a config
        // loaded from disk compares equal to the freshly-saved in-memory
        // version. Exact operator== would re-emit virtualScreenConfigsChanged
        // on every boot for every screen.
        if (existing == m_virtualScreenConfigs.constEnd() || !existing.value().approxEqual(it.value())) {
            m_virtualScreenConfigs = filtered;
            Q_EMIT virtualScreenConfigsChanged();
            Q_EMIT settingsChanged();
            return;
        }
    }
}

bool Settings::storeVirtualScreenConfig(const QString& physicalScreenId,
                                        const PhosphorScreens::VirtualScreenConfig& config, bool* changed)
{
    *changed = false;
    if (physicalScreenId.isEmpty()) {
        qCWarning(lcConfig) << "setVirtualScreenConfig: empty physicalScreenId";
        return false;
    }

    if (config.screens.isEmpty() || !config.hasSubdivisions()) {
        if (!m_virtualScreenConfigs.contains(physicalScreenId))
            return true; // already-empty removal is a successful no-op
        m_virtualScreenConfigs.remove(physicalScreenId);
    } else {
        // Validate before storing — Settings is the source of truth for VS
        // configs, so it must reject inputs that would later be refused by
        // PhosphorScreens::ScreenManager. Otherwise Settings and PhosphorScreens::ScreenManager diverge in
        // memory and the disk save persists garbage that next-load drops.
        QString error;
        if (!PhosphorScreens::VirtualScreenConfig::isValid(config, physicalScreenId,
                                                           ConfigDefaults::maxVirtualScreensPerPhysical(), &error)) {
            qCWarning(lcConfig) << "setVirtualScreenConfig: rejected invalid config for" << physicalScreenId << "—"
                                << error;
            return false;
        }
        // approxEqual: tolerance-aware skip-gate for JSON-roundtripped
        // configs. Same reasoning as the setVirtualScreenConfigs bulk path.
        if (m_virtualScreenConfigs.value(physicalScreenId).approxEqual(config))
            return true; // unchanged is a successful no-op
        m_virtualScreenConfigs.insert(physicalScreenId, config);
    }
    *changed = true;
    return true;
}

bool Settings::setVirtualScreenConfig(const QString& physicalScreenId,
                                      const PhosphorScreens::VirtualScreenConfig& config)
{
    bool changed = false;
    if (!storeVirtualScreenConfig(physicalScreenId, config, &changed)) {
        return false;
    }
    if (changed) {
        Q_EMIT virtualScreenConfigsChanged();
        Q_EMIT settingsChanged();
    }
    return true;
}

bool Settings::saveVirtualScreenConfig(const QString& physicalScreenId,
                                       const PhosphorScreens::VirtualScreenConfig& config)
{
    // save() does this too. A repaired file can bring in the configs of other
    // screens, and the revert below must keep them.
    if (configUnreadable()) {
        reloadPreservingLocalEdits();
    }
    const QHash<QString, PhosphorScreens::VirtualScreenConfig> before = m_virtualScreenConfigs;
    bool changed = false;
    if (!storeVirtualScreenConfig(physicalScreenId, config, &changed)) {
        return false;
    }
    if (!save()) {
        // Also in the document that waits in the backend (revertVirtualScreenConfigs).
        m_virtualScreenConfigs = before;
        saveVirtualScreenConfigs(m_configBackend);
        restoreWrongScreenEntries();
        return false;
    }
    if (changed) {
        Q_EMIT virtualScreenConfigsChanged();
        Q_EMIT settingsChanged();
    }
    return true;
}

PhosphorScreens::VirtualScreenConfig Settings::virtualScreenConfig(const QString& physicalScreenId) const
{
    return m_virtualScreenConfigs.value(physicalScreenId);
}

PhosphorScreens::VirtualScreenConfig Settings::splitOfRenamedScreen(PhosphorScreens::VirtualScreenConfig config,
                                                                    const QString& screen)
{
    config.physicalScreenId = screen;
    for (auto& def : config.screens) {
        def.physicalScreenId = screen;
        def.id = PhosphorIdentity::VirtualScreenId::make(screen, def.index);
    }
    return config;
}

bool Settings::renameVirtualScreenConfig(const QString& oldPhysicalScreenId, const QString& newPhysicalScreenId)
{
    if (oldPhysicalScreenId.isEmpty() || newPhysicalScreenId.isEmpty() || oldPhysicalScreenId == newPhysicalScreenId) {
        return true;
    }
    dropMistakesOfSplitRename(oldPhysicalScreenId, newPhysicalScreenId);
    m_splitRenames.append({oldPhysicalScreenId, newPhysicalScreenId});
    auto it = m_virtualScreenConfigs.constFind(oldPhysicalScreenId);
    if (it == m_virtualScreenConfigs.constEnd()) {
        return true; // nothing to migrate
    }
    // Rewrite the config so every def's physicalScreenId + id reflects the
    // new key. VirtualScreenId::make derives ids from the physical id, so
    // a bare move under the new key without this rewrite would leave stale
    // "oldId/vs:N" ids inside the persisted record.
    const PhosphorScreens::VirtualScreenConfig migrated = splitOfRenamedScreen(it.value(), newPhysicalScreenId);
    m_virtualScreenConfigs.remove(oldPhysicalScreenId);
    m_virtualScreenConfigs.insert(newPhysicalScreenId, migrated);
    qCInfo(lcConfig) << "VirtualScreen config migrated:" << oldPhysicalScreenId << "→" << newPhysicalScreenId;
    Q_EMIT virtualScreenConfigsChanged();
    if (m_screenRenameDepth > 0) {
        m_heldRenameSignals.settings = true;
    } else {
        Q_EMIT settingsChanged();
    }
    return true;
}

void Settings::renamePerScreenSettings(const QString& oldPhysicalScreenId, const QString& newPhysicalScreenId)
{
    using PhosphorEngine::renameScreenKeys;
    // The signals go once at the end, or with the caller's endScreenRename.
    beginScreenRename();
    dropMistakesOfPerScreenRename(oldPhysicalScreenId, newPhysicalScreenId);
    m_perScreenRenames.append({oldPhysicalScreenId, newPhysicalScreenId});
    // Keys in connector form follow the output by themselves. Only the
    // identifier form names the old spelling.
    const bool zoneSelector =
        renameScreenKeys(m_perScreenZoneSelectorSettings, oldPhysicalScreenId, newPhysicalScreenId) > 0;
    const bool stripSelector =
        renameScreenKeys(m_perScreenScrollingZoneSelectorSettings, oldPhysicalScreenId, newPhysicalScreenId) > 0;
    const QHash<QString, QVariantMap> autotileBefore = m_perScreenAutotileSettings;
    const bool autotile = renameScreenKeys(m_perScreenAutotileSettings, oldPhysicalScreenId, newPhysicalScreenId) > 0;
    const bool scrolling = renameScreenKeys(m_perScreenScrollingSettings, oldPhysicalScreenId, newPhysicalScreenId) > 0;
    if (zoneSelector || stripSelector || autotile || scrolling) {
        qCInfo(lcConfig) << "Per-screen settings migrated:" << oldPhysicalScreenId << "→" << newPhysicalScreenId;
        m_heldRenameSignals.zoneSelector |= zoneSelector;
        m_heldRenameSignals.stripSelector |= stripSelector;
        m_heldRenameSignals.autotile |= autotile;
        // The per-screen gaps live in the tiling store and drive snapping too.
        // Only a moved gap is a change for snapping, as in the setter.
        m_heldRenameSignals.snapping |=
            autotile && perScreenGapDimensionsDiffer(autotileBefore, m_perScreenAutotileSettings);
        m_heldRenameSignals.scrolling |= scrolling;
        m_heldRenameSignals.settings = true;
    }
    // A named workspace pinned to the output, or to a virtual screen of it.
    // The outermost beginScreenRename read the configuration from disk, so a
    // list that another process saved is not overwritten with an old copy.
    QVariantList entries = workspacesNamedEntries();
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
        setWorkspacesNamedEntries(entries);
    }
    endScreenRename();
}

void Settings::beginScreenRename()
{
    // What another process saved is read before any store moves. The layout
    // signals of that reload (settingsChanged and the per-screen ones) wait
    // with the others. Each property's own signal goes at once.
    if (++m_screenRenameDepth == 1) {
        refreshCleanBackendFromDisk();
        using settings_detail::canonicalDisableEntries;
        using settings_detail::DisableAxis;
        for (const PhosphorZones::AssignmentEntry::Mode mode : PhosphorZones::allModes()) {
            m_heldRenameSignals.disabledMonitors.insert(
                mode, canonicalDisableEntries(DisableAxis::Monitor, disabledMonitors(mode)));
            m_heldRenameSignals.disabledDesktops.insert(
                mode, canonicalDisableEntries(DisableAxis::Desktop, disabledDesktops(mode)));
            m_heldRenameSignals.disabledActivities.insert(
                mode, canonicalDisableEntries(DisableAxis::Activity, disabledActivities(mode)));
        }
    }
}

void Settings::endScreenRename()
{
    if (m_screenRenameDepth == 0 || --m_screenRenameDepth > 0) {
        return;
    }
    const HeldRenameSignals held = std::exchange(m_heldRenameSignals, HeldRenameSignals{});
    emitRenameSignals(held);
    Q_EMIT screenRenameFinished();
}

void Settings::emitRenameSignals(const HeldRenameSignals& held)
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
        const Moved entry{
            mode,
            canonicalDisableEntries(DisableAxis::Monitor, disabledMonitors(mode)) != held.disabledMonitors.value(mode),
            canonicalDisableEntries(DisableAxis::Desktop, disabledDesktops(mode)) != held.disabledDesktops.value(mode),
            canonicalDisableEntries(DisableAxis::Activity, disabledActivities(mode))
                != held.disabledActivities.value(mode)};
        if (entry.monitors || entry.desktops || entry.activities) {
            moved.append(entry);
        }
    }
    if (held.namedEntries) {
        Q_EMIT workspacesNamedEntriesChanged();
    }
    for (const Moved& entry : std::as_const(moved)) {
        if (entry.monitors) {
            Q_EMIT disabledMonitorsChanged(entry.mode);
        }
        if (entry.desktops) {
            Q_EMIT disabledDesktopsChanged(entry.mode);
        }
        if (entry.activities) {
            Q_EMIT disabledActivitiesChanged(entry.mode);
        }
    }
    if (held.zoneSelector) {
        Q_EMIT perScreenZoneSelectorSettingsChanged();
    }
    if (held.stripSelector) {
        Q_EMIT perScreenScrollingZoneSelectorSettingsChanged();
    }
    if (held.autotile) {
        Q_EMIT perScreenAutotileSettingsChanged();
    }
    if (held.scrolling) {
        Q_EMIT perScreenScrollingSettingsChanged();
    }
    if (held.snapping) {
        Q_EMIT perScreenSnappingSettingsChanged();
    }
    if (held.virtualScreens) {
        Q_EMIT virtualScreenConfigsChanged();
    }
    if (held.settings || !moved.isEmpty()) {
        Q_EMIT settingsChanged();
    }
}

} // namespace PhosphorEngineRuntime
