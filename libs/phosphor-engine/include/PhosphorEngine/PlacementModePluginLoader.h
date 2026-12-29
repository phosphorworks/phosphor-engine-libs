// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorengine_export.h"

#include <PhosphorEngine/IPlacementModePlugin.h>
#include <PhosphorEngine/PlacementModeDescriptor.h>
#include <PhosphorRegistry/PluginCatalog.h>

#include <QJsonObject>
#include <QLatin1StringView>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QtCore/qtclasshelpermacros.h>

#include <expected>
#include <memory>

namespace PhosphorEngine {

class PlacementModeRegistry;

/// Structured diagnostic for a placement mode plugin file that was skipped.
struct PHOSPHORENGINE_EXPORT RejectedModePlugin
{
    QString filePath;
    /// Mode id from plugin metadata, or empty when refusal happened earlier.
    QString id;
    QString reason;

    bool operator==(const RejectedModePlugin&) const = default;
};

/// Discovers, vets, and loads placement mode plugins on the `placement-engine` seam.
///
/// Built on `PhosphorRegistry::PluginCatalog`, this loader checks file trust,
/// Qt plugin IID, API version, ELF `PT_NOTE` ABI stamp, and metadata JSON
/// before `dlopen`. It also checks required host capabilities before loading.
///
/// The loader returns aliasing `std::shared_ptr<IPlacementModePlugin>` handles
/// tied to its `PluginCatalog`. Each plugin library stays mapped while any
/// registry or engine holds a handle.
class PHOSPHORENGINE_EXPORT PlacementModePluginLoader : public QObject
{
    Q_OBJECT

public:
    /// Directory name under each plugin root for this seam.
    static constexpr QLatin1StringView SeamName{"placement-engine"};
    /// Colon-separated override directories searched first for this seam.
    static constexpr const char* PluginDirVariable = "PHOSPHOR_PLACEMENT_ENGINE_PLUGIN_DIR";

    /// Seam configuration (`placement-engine`, `org.phosphor_works.PlacementMode/1`, API 1).
    [[nodiscard]] static PhosphorRegistry::PluginSeam placementEngineSeam();

    /// Default search directories in priority order, deduplicated.
    ///
    /// Order:
    ///   1. Each directory in `PHOSPHOR_PLACEMENT_ENGINE_PLUGIN_DIR`
    ///   2. Each root in `PHOSPHOR_WORKS_PLUGIN_PATH` plus `/placement-engine`
    ///   3. `$XDG_DATA_HOME/phosphor-works/plugins/placement-engine`
    ///   4. @p appPrivatePluginDir when non-empty
    ///   5. Each Qt plugin directory plus `/phosphor-works/placement-engine`
    [[nodiscard]] static QList<PhosphorRegistry::PluginSearchPath>
    defaultSearchPaths(const QString& appPrivatePluginDir = {});

    /// Validate placement-engine metadata JSON before loading the plugin binary.
    /// Returns the parsed descriptor on success or a human-readable rejection reason.
    [[nodiscard]] static std::expected<PlacementModeDescriptor, QString>
    parseAndValidateMetaData(const QJsonObject& metaData, const QStringList& hostCapabilities);

    struct Options
    {
        /// Explicit search directories, highest priority first. When empty,
        /// defaultSearchPaths(appPrivatePluginDir) is used.
        QStringList searchDirectories = {};
        /// Optional app-private plugin directory searched between user and
        /// system directories when searchDirectories is empty.
        QString appPrivatePluginDir = {};
        /// Capabilities advertised by the embedding host.
        QStringList hostCapabilities = {};
        /// Watch plugin directories for changes.
        bool liveReload = false;
    };

    explicit PlacementModePluginLoader(QObject* parent = nullptr);
    explicit PlacementModePluginLoader(Options options, QObject* parent = nullptr);
    ~PlacementModePluginLoader() override;
    Q_DISABLE_COPY_MOVE(PlacementModePluginLoader)

    /// Scan configured search directories, validate metadata before dlopen,
    /// load accepted plugins, and return them sorted by (order, id).
    [[nodiscard]] QList<std::shared_ptr<IPlacementModePlugin>> scanAndLoadPlugins();

    /// Scan, load, and register every accepted plugin into @p registry.
    /// Returns the count of plugins newly registered into @p registry.
    int scanAndLoad(PlacementModeRegistry& registry);

    /// Canonical ModeIds loaded by the last scan, in (order, id) order.
    [[nodiscard]] QStringList loadedPluginIds() const;

    /// Structured diagnostics for every plugin file skipped during the last scan,
    /// sorted by file path.
    [[nodiscard]] QList<RejectedModePlugin> rejectedPlugins() const;

    [[nodiscard]] const QStringList& hostCapabilities() const noexcept
    {
        return m_hostCapabilities;
    }

    [[nodiscard]] PhosphorRegistry::PluginCatalog& catalog();
    [[nodiscard]] const PhosphorRegistry::PluginCatalog& catalog() const;

private:
    QStringList m_hostCapabilities;
    std::shared_ptr<PhosphorRegistry::PluginCatalog> m_catalog;
    bool m_skipScan = false;
    QStringList m_loadedIds;
    QList<RejectedModePlugin> m_rejected;
};

} // namespace PhosphorEngine
