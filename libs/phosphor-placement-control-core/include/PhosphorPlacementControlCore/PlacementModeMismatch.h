// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorplacementcontrolcore_export.h"

#include <PhosphorRegistry/PluginCatalog.h>

#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QtTypes>

#include <memory>

namespace PhosphorControl {
class Notice;
class PageRegistry;
} // namespace PhosphorControl

namespace PhosphorPlacementControlCore {

class PlacementIpcClient;

/// Summary of one runtime placement mode plugin, either reported live by the
/// placement host over IPC (`modes.list` / `placement.status`) or discovered
/// offline from the `placement-engine` plugin seam.
struct PHOSPHORPLACEMENTCONTROLCORE_EXPORT RuntimeModeEntry
{
    QString id;
    QString name;
    /// Control module id declared by the mode plugin (`SettingsModuleId`), or
    /// empty when the plugin relies on the `placement-<id>` convention.
    QString settingsModuleId;

    bool operator==(const RuntimeModeEntry&) const = default;
};

/// Result of comparing runtime placement mode plugins against installed
/// placement mode control modules.
struct PHOSPHORPLACEMENTCONTROLCORE_EXPORT ModeMismatchResult
{
    /// Runtime placement modes whose matching settings module is not installed.
    QList<RuntimeModeEntry> runtimeMissingSettings;
    /// Installed `placement-<mode>` control module ids with no matching runtime
    /// placement mode plugin.
    QStringList settingsMissingRuntime;

    [[nodiscard]] bool hasMismatch() const noexcept
    {
        return !runtimeMissingSettings.isEmpty() || !settingsMissingRuntime.isEmpty();
    }

    /// Short headline for a calm passive notice banner, or empty when matched.
    [[nodiscard]] QString noticeText() const;
    /// Supporting detail line naming the missing side and confirming that
    /// stored configuration keys stay intact, or empty when matched.
    [[nodiscard]] QString noticeDetail() const;

    bool operator==(const ModeMismatchResult&) const = default;
};

/// Computes mismatches between @p runtimeModes and @p installedControlModules
/// generically over arbitrary mode ids (never a closed list of built-in modes).
///
/// Matching rules:
/// - Each runtime mode expects `settingsModuleId` when non-empty, else
///   `placement-<id>`. It is matched when `installedControlModules` contains
///   that expected id or `placement-<id>`.
/// - Each control module id starting with `"placement-"` (excluding bare
///   `"placement"`) expects a runtime mode whose `settingsModuleId` equals that
///   module id or whose `id` equals the suffix after `"placement-"`.
[[nodiscard]] PHOSPHORPLACEMENTCONTROLCORE_EXPORT ModeMismatchResult
computeModeMismatch(const QList<RuntimeModeEntry>& runtimeModes, const QStringList& installedControlModules);

/// Scans the `placement-engine` plugin seam without loading plugin binaries and
/// returns metadata summaries of the installed runtime mode plugins.
/// When @p searchPaths is empty, uses `PlacementModePluginLoader::defaultSearchPaths()`.
[[nodiscard]] PHOSPHORPLACEMENTCONTROLCORE_EXPORT QList<RuntimeModeEntry>
scanInstalledRuntimeModes(const QList<PhosphorRegistry::PluginSearchPath>& searchPaths = {});

/// Monitors runtime placement modes against installed mode control modules and
/// updates a passive `PhosphorControl::Notice` banner whenever they diverge.
///
/// Never modifies, resets, or deletes stored configuration keys for any mode.
class PHOSPHORPLACEMENTCONTROLCORE_EXPORT PlacementModeMismatchMonitor : public QObject
{
    Q_OBJECT

public:
    /// Constructs a monitor over optional @p ipc, the control module ids known
    /// to the host at registration time (@p installedControlModules), optional
    /// @p registry (to observe dynamically registered `placement-<mode>` pages),
    /// and optional explicit @p offlineSearchPaths for offline plugin discovery
    /// (empty uses `PlacementModePluginLoader::defaultSearchPaths()`).
    explicit PlacementModeMismatchMonitor(PlacementIpcClient* ipc, QStringList installedControlModules,
                                          PhosphorControl::PageRegistry* registry = nullptr,
                                          QList<PhosphorRegistry::PluginSearchPath> offlineSearchPaths = {},
                                          QObject* parent = nullptr);
    ~PlacementModeMismatchMonitor() override;

    /// Passive notice updated automatically when mismatch state changes.
    /// Text is empty when modes and settings modules match.
    [[nodiscard]] PhosphorControl::Notice* notice() const noexcept
    {
        return m_notice;
    }

    [[nodiscard]] ModeMismatchResult currentMismatch() const
    {
        return m_current;
    }

    /// Re-queries live IPC modes when connected, or re-scans the offline seam.
    void refresh();

    /// Replaces the known control module ids and recomputes the mismatch notice.
    void setInstalledControlModules(QStringList installedControlModules);

Q_SIGNALS:
    void mismatchChanged();

private:
    void queryIpcModes();
    void queryPlacementStatusFallback(quint64 gen);
    void refreshOffline();
    void collectRegistryModules();
    void applyRuntimeModes(QList<RuntimeModeEntry> runtimeModes);
    void recompute();

    QPointer<PlacementIpcClient> m_ipc;
    QPointer<PhosphorControl::PageRegistry> m_registry;
    QStringList m_installedModules;
    QList<PhosphorRegistry::PluginSearchPath> m_offlineSearchPaths;
    QList<RuntimeModeEntry> m_runtimeModes;
    ModeMismatchResult m_current;
    PhosphorControl::Notice* m_notice = nullptr;
    int m_modesChangedSub = 0;
    quint64 m_queryGen = 0;
    bool m_hasRuntimeModes = false;
};

} // namespace PhosphorPlacementControlCore
