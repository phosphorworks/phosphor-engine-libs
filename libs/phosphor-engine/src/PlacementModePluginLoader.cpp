// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngine/PlacementModePluginLoader.h>

#include <PhosphorEngine/PlacementModeRegistry.h>
#include <PhosphorLayoutApi/ModeId.h>

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonValue>
#include <QLoggingCategory>
#include <QSet>
#include <QStandardPaths>

#include <algorithm>
#include <cmath>
#include <ranges>
#include <utility>

namespace PhosphorEngine {

namespace {

Q_LOGGING_CATEGORY(lcPlacementModeLoader, "phosphor.engine.modeloader", QtWarningMsg)

constexpr QLatin1StringView kIdKey("Id");
constexpr QLatin1StringView kApiVersionKey("ApiVersion");
constexpr QLatin1StringView kNameKey("Name");
constexpr QLatin1StringView kDescriptionKey("Description");
constexpr QLatin1StringView kIconKey("Icon");
constexpr QLatin1StringView kOrderKey("Order");
constexpr QLatin1StringView kLayoutIdPrefixKey("LayoutIdPrefix");
constexpr QLatin1StringView kLayoutSupportKey("LayoutSupport");
constexpr QLatin1StringView kDragModelKey("DragModel");
constexpr QLatin1StringView kRequiresCapsKey("RequiresHostCapabilities");
constexpr QLatin1StringView kOptionalCapsKey("OptionalHostCapabilities");
constexpr QLatin1StringView kSettingsModuleIdKey("SettingsModuleId");
constexpr QLatin1StringView kDefaultEnabledKey("DefaultEnabled");
constexpr QLatin1StringView kFallbackEligibleKey("FallbackEligible");

std::expected<QString, QString> readOptionalString(const QJsonObject& obj, QLatin1StringView key)
{
    const QJsonValue value = obj.value(key);
    if (value.isUndefined() || value.isNull()) {
        return QString();
    }
    if (!value.isString()) {
        return std::unexpected(QStringLiteral("\"%1\" must be a string").arg(key));
    }
    return value.toString();
}

std::expected<bool, QString> readOptionalBool(const QJsonObject& obj, QLatin1StringView key, bool defaultValue)
{
    const QJsonValue value = obj.value(key);
    if (value.isUndefined() || value.isNull()) {
        return defaultValue;
    }
    if (!value.isBool()) {
        return std::unexpected(QStringLiteral("\"%1\" must be a boolean").arg(key));
    }
    return value.toBool();
}

std::expected<int, QString> readOptionalInt(const QJsonObject& obj, QLatin1StringView key, int defaultValue)
{
    const QJsonValue value = obj.value(key);
    if (value.isUndefined() || value.isNull()) {
        return defaultValue;
    }
    if (!value.isDouble()) {
        return std::unexpected(QStringLiteral("\"%1\" must be an integer").arg(key));
    }
    const double number = value.toDouble();
    const int integer = value.toInt();
    if (!std::isfinite(number) || static_cast<double>(integer) != number) {
        return std::unexpected(QStringLiteral("\"%1\" must be an integer").arg(key));
    }
    return integer;
}

std::expected<QStringList, QString> readOptionalStringList(const QJsonObject& obj, QLatin1StringView key)
{
    const QJsonValue value = obj.value(key);
    if (value.isUndefined() || value.isNull()) {
        return QStringList();
    }
    if (!value.isArray()) {
        return std::unexpected(QStringLiteral("\"%1\" must be an array of strings").arg(key));
    }
    QStringList result;
    const QJsonArray array = value.toArray();
    result.reserve(array.size());
    for (const QJsonValue& item : array) {
        if (!item.isString() || item.toString().isEmpty()) {
            return std::unexpected(QStringLiteral("\"%1\" entries must be non-empty strings").arg(key));
        }
        result.append(item.toString());
    }
    return result;
}

std::expected<LayoutSupport, QString> parseLayoutSupport(const QJsonObject& obj)
{
    const QJsonValue value = obj.value(kLayoutSupportKey);
    if (value.isUndefined() || value.isNull()) {
        return LayoutSupport::None;
    }
    if (!value.isString()) {
        return std::unexpected(QStringLiteral("\"LayoutSupport\" must be a string"));
    }
    const QString text = value.toString();
    if (text == QLatin1StringView("none")) {
        return LayoutSupport::None;
    }
    if (text == QLatin1StringView("placement")) {
        return LayoutSupport::Placement;
    }
    if (text == QLatin1StringView("templates")) {
        return LayoutSupport::Templates;
    }
    return std::unexpected(QStringLiteral("unsupported \"LayoutSupport\" value: %1").arg(text));
}

std::expected<PlacementModeDragModel, QString> parseDragModel(const QJsonObject& obj)
{
    const QJsonValue value = obj.value(kDragModelKey);
    if (value.isUndefined() || value.isNull()) {
        return PlacementModeDragModel::Passthrough;
    }
    if (!value.isString()) {
        return std::unexpected(QStringLiteral("\"DragModel\" must be a string"));
    }
    const QString text = value.toString();
    if (text == QLatin1StringView("zoneOverlay")) {
        return PlacementModeDragModel::ZoneOverlay;
    }
    if (text == QLatin1StringView("engineBypass")) {
        return PlacementModeDragModel::EngineBypass;
    }
    if (text == QLatin1StringView("dragInsert")) {
        return PlacementModeDragModel::DragInsert;
    }
    if (text == QLatin1StringView("passthrough")) {
        return PlacementModeDragModel::Passthrough;
    }
    return std::unexpected(QStringLiteral("unsupported \"DragModel\" value: %1").arg(text));
}

QStringList missingCapabilities(const QStringList& required, const QStringList& advertised)
{
    QStringList missing;
    for (const QString& cap : required) {
        if (!advertised.contains(cap)) {
            missing.append(cap);
        }
    }
    return missing;
}

} // namespace

PhosphorRegistry::PluginSeam PlacementModePluginLoader::placementEngineSeam()
{
    return PhosphorRegistry::PluginSeam{
        .name = QString(SeamName),
        .iid = QStringLiteral(PhosphorEnginePlacementModePlugin_iid),
        .apiVersion = PlacementModeDescriptor::CurrentApiVersion,
    };
}

QList<PhosphorRegistry::PluginSearchPath>
PlacementModePluginLoader::defaultSearchPaths(const QString& appPrivatePluginDir)
{
    using PhosphorRegistry::PluginCatalog;
    using PhosphorRegistry::PluginOrigin;
    using PhosphorRegistry::PluginSearchPath;

    QList<PluginSearchPath> paths;
    QSet<QString> seen;
    const auto addPath = [&paths, &seen](const QString& directory, PluginOrigin origin) {
        if (directory.isEmpty()) {
            return;
        }
        if (QDir::isRelativePath(directory)) {
            qCWarning(lcPlacementModeLoader) << "Ignoring relative placement-engine plugin search path:" << directory;
            return;
        }
        const QString clean = QDir::cleanPath(directory);
        if (seen.contains(clean)) {
            return;
        }
        seen.insert(clean);
        paths.append(PluginSearchPath{.directory = clean, .origin = origin});
    };

    // 1. Direct seam environment override.
    const QString seamEnv = qEnvironmentVariable(PluginDirVariable);
    for (const QString& dir : seamEnv.split(QLatin1Char(':'), Qt::SkipEmptyParts)) {
        addPath(dir, PluginOrigin::Development);
    }

    // 2. Suite development plugin roots (PHOSPHOR_WORKS_PLUGIN_PATH).
    const QString suiteDev = qEnvironmentVariable(PluginCatalog::DevelopmentPathVariable);
    for (const QString& root : suiteDev.split(QLatin1Char(':'), Qt::SkipEmptyParts)) {
        addPath(root + QLatin1Char('/') + QString(SeamName), PluginOrigin::Development);
    }

    // 3. User XDG plugin directory.
    const QString dataHome = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    if (!dataHome.isEmpty()) {
        addPath(dataHome + QStringLiteral("/phosphor-works/plugins/") + QString(SeamName), PluginOrigin::User);
    }

    // 4. App-private plugin directory (highest-priority system location).
    if (!appPrivatePluginDir.isEmpty()) {
        addPath(appPrivatePluginDir, PluginOrigin::System);
    }

    // 5. System Qt plugin directories.
    const QString applicationDir =
        QCoreApplication::instance() ? QDir::cleanPath(QCoreApplication::applicationDirPath()) : QString();
    for (const QString& libraryPath : QCoreApplication::libraryPaths()) {
        if (!applicationDir.isEmpty() && QDir::cleanPath(libraryPath) == applicationDir) {
            continue;
        }
        addPath(libraryPath + QStringLiteral("/phosphor-works/") + QString(SeamName), PluginOrigin::System);
    }

    return paths;
}

std::expected<PlacementModeDescriptor, QString>
PlacementModePluginLoader::parseAndValidateMetaData(const QJsonObject& metaData, const QStringList& hostCapabilities)
{
    const QJsonValue idValue = metaData.value(kIdKey);
    if (!idValue.isString() || !PhosphorLayout::ModeId::isValid(idValue.toString())) {
        return std::unexpected(QStringLiteral("invalid or missing \"Id\" in placement mode metadata"));
    }

    const auto apiVersion = readOptionalInt(metaData, kApiVersionKey, -1);
    if (!apiVersion || *apiVersion != PlacementModeDescriptor::CurrentApiVersion) {
        return std::unexpected(
            QStringLiteral("unsupported \"ApiVersion\" (expected %1)").arg(PlacementModeDescriptor::CurrentApiVersion));
    }

    const auto name = readOptionalString(metaData, kNameKey);
    if (!name) {
        return std::unexpected(name.error());
    }
    if (name->isEmpty()) {
        return std::unexpected(QStringLiteral("missing non-empty \"Name\" in placement mode metadata"));
    }

    const auto description = readOptionalString(metaData, kDescriptionKey);
    if (!description) {
        return std::unexpected(description.error());
    }
    const auto icon = readOptionalString(metaData, kIconKey);
    if (!icon) {
        return std::unexpected(icon.error());
    }
    const auto order = readOptionalInt(metaData, kOrderKey, 0);
    if (!order) {
        return std::unexpected(order.error());
    }
    const auto layoutIdPrefix = readOptionalString(metaData, kLayoutIdPrefixKey);
    if (!layoutIdPrefix) {
        return std::unexpected(layoutIdPrefix.error());
    }
    const auto layoutSupport = parseLayoutSupport(metaData);
    if (!layoutSupport) {
        return std::unexpected(layoutSupport.error());
    }
    const auto dragModel = parseDragModel(metaData);
    if (!dragModel) {
        return std::unexpected(dragModel.error());
    }
    const auto requiresCaps = readOptionalStringList(metaData, kRequiresCapsKey);
    if (!requiresCaps) {
        return std::unexpected(requiresCaps.error());
    }
    const auto optionalCaps = readOptionalStringList(metaData, kOptionalCapsKey);
    if (!optionalCaps) {
        return std::unexpected(optionalCaps.error());
    }
    const auto settingsModuleId = readOptionalString(metaData, kSettingsModuleIdKey);
    if (!settingsModuleId) {
        return std::unexpected(settingsModuleId.error());
    }
    const auto defaultEnabled = readOptionalBool(metaData, kDefaultEnabledKey, true);
    if (!defaultEnabled) {
        return std::unexpected(defaultEnabled.error());
    }
    const auto fallbackEligible = readOptionalBool(metaData, kFallbackEligibleKey, false);
    if (!fallbackEligible) {
        return std::unexpected(fallbackEligible.error());
    }

    const QStringList missing = missingCapabilities(*requiresCaps, hostCapabilities);
    if (!missing.isEmpty()) {
        return std::unexpected(
            QStringLiteral("missing required host capabilities: %1").arg(missing.join(QStringLiteral(", "))));
    }

    PlacementModeDescriptor desc;
    desc.id = idValue.toString();
    desc.apiVersion = *apiVersion;
    desc.name = *name;
    desc.description = *description;
    desc.icon = *icon;
    desc.order = *order;
    desc.layoutIdPrefix = *layoutIdPrefix;
    desc.supportsLayouts = (*layoutSupport != LayoutSupport::None);
    desc.layoutSupport = *layoutSupport;
    desc.dragModel = *dragModel;
    desc.requiresHostCapabilities = *requiresCaps;
    desc.optionalHostCapabilities = *optionalCaps;
    desc.settingsModuleId = *settingsModuleId;
    desc.defaultEnabled = *defaultEnabled;
    desc.fallbackEligible = *fallbackEligible;
    return desc;
}

PlacementModePluginLoader::PlacementModePluginLoader(QObject* parent)
    : PlacementModePluginLoader(Options{}, parent)
{
}

PlacementModePluginLoader::PlacementModePluginLoader(Options options, QObject* parent)
    : QObject(parent)
    , m_hostCapabilities(std::move(options.hostCapabilities))
    , m_catalog(std::make_shared<PhosphorRegistry::PluginCatalog>(placementEngineSeam(), nullptr))
{
    m_catalog->setLiveReload(options.liveReload);

    if (!options.searchDirectories.isEmpty()) {
        QList<PhosphorRegistry::PluginSearchPath> searchPaths;
        searchPaths.reserve(options.searchDirectories.size());
        for (const QString& directory : std::as_const(options.searchDirectories)) {
            if (!directory.isEmpty()) {
                searchPaths.append(PhosphorRegistry::PluginSearchPath{
                    .directory = directory,
                    .origin = PhosphorRegistry::PluginOrigin::Development,
                });
            }
        }
        if (searchPaths.isEmpty()) {
            m_skipScan = true;
        } else {
            m_catalog->setSearchPaths(searchPaths);
        }
    } else {
        m_catalog->setSearchPaths(defaultSearchPaths(options.appPrivatePluginDir));
    }
}

PlacementModePluginLoader::~PlacementModePluginLoader() = default;

QList<std::shared_ptr<IPlacementModePlugin>> PlacementModePluginLoader::scanAndLoadPlugins()
{
    m_loadedIds.clear();
    m_rejected.clear();

    if (m_skipScan) {
        return {};
    }

    m_catalog->scan();

    const QList<PhosphorRegistry::RefusedPlugin> refusedList = m_catalog->refused();
    for (const PhosphorRegistry::RefusedPlugin& refused : refusedList) {
        m_rejected.append(RejectedModePlugin{
            .filePath = refused.filePath,
            .id = refused.id,
            .reason = refused.reason,
        });
    }

    struct LoadedEntry
    {
        PlacementModeDescriptor descriptor;
        std::shared_ptr<IPlacementModePlugin> plugin;
    };
    QList<LoadedEntry> entries;

    const QList<PhosphorRegistry::PluginMetadata> offered = m_catalog->plugins();
    for (const PhosphorRegistry::PluginMetadata& meta : offered) {
        const auto parsed = parseAndValidateMetaData(meta.metaData, m_hostCapabilities);
        if (!parsed) {
            qCWarning(lcPlacementModeLoader)
                << "Rejecting placement mode plugin" << meta.filePath << "(" << meta.id << "):" << parsed.error();
            m_rejected.append(RejectedModePlugin{
                .filePath = meta.filePath,
                .id = meta.id,
                .reason = parsed.error(),
            });
            continue;
        }

        QString loadError;
        QObject* const root = m_catalog->load(meta.id, &loadError);
        if (!root) {
            qCWarning(lcPlacementModeLoader)
                << "Failed to load placement mode plugin" << meta.filePath << ":" << loadError;
            m_rejected.append(RejectedModePlugin{
                .filePath = meta.filePath,
                .id = meta.id,
                .reason = loadError,
            });
            continue;
        }

        auto* const iface = qobject_cast<IPlacementModePlugin*>(root);
        if (!iface) {
            const QString reason = QStringLiteral("root object does not implement IPlacementModePlugin");
            qCWarning(lcPlacementModeLoader) << "Rejecting placement mode plugin" << meta.filePath << ":" << reason;
            m_rejected.append(RejectedModePlugin{
                .filePath = meta.filePath,
                .id = meta.id,
                .reason = reason,
            });
            continue;
        }

        const PlacementModeDescriptor runtimeDesc = iface->descriptor();
        if (!runtimeDesc.isValid()) {
            const QString reason = QStringLiteral("plugin descriptor is invalid");
            qCWarning(lcPlacementModeLoader) << "Rejecting placement mode plugin" << meta.filePath << ":" << reason;
            m_rejected.append(RejectedModePlugin{
                .filePath = meta.filePath,
                .id = meta.id,
                .reason = reason,
            });
            continue;
        }
        if (runtimeDesc.id != meta.id) {
            const QString reason = QStringLiteral("plugin descriptor id \"%1\" does not match metadata id \"%2\"")
                                       .arg(runtimeDesc.id, meta.id);
            qCWarning(lcPlacementModeLoader) << "Rejecting placement mode plugin" << meta.filePath << ":" << reason;
            m_rejected.append(RejectedModePlugin{
                .filePath = meta.filePath,
                .id = meta.id,
                .reason = reason,
            });
            continue;
        }

        const QStringList runtimeMissing =
            missingCapabilities(runtimeDesc.requiresHostCapabilities, m_hostCapabilities);
        if (!runtimeMissing.isEmpty()) {
            const QString reason =
                QStringLiteral("missing required host capabilities: %1").arg(runtimeMissing.join(QStringLiteral(", ")));
            qCWarning(lcPlacementModeLoader) << "Rejecting placement mode plugin" << meta.filePath << ":" << reason;
            m_rejected.append(RejectedModePlugin{
                .filePath = meta.filePath,
                .id = meta.id,
                .reason = reason,
            });
            continue;
        }

        // Aliasing shared_ptr keeps m_catalog alive as long as any registry holds
        // this plugin pointer without deleting Qt's QPluginLoader-owned root object.
        std::shared_ptr<IPlacementModePlugin> handle(m_catalog, iface);
        entries.append(LoadedEntry{.descriptor = runtimeDesc, .plugin = std::move(handle)});
    }

    std::ranges::sort(entries, [](const LoadedEntry& a, const LoadedEntry& b) {
        if (a.descriptor.order != b.descriptor.order) {
            return a.descriptor.order < b.descriptor.order;
        }
        return a.descriptor.id < b.descriptor.id;
    });

    std::ranges::sort(m_rejected, [](const RejectedModePlugin& a, const RejectedModePlugin& b) {
        if (a.filePath != b.filePath) {
            return a.filePath < b.filePath;
        }
        return a.id < b.id;
    });

    QList<std::shared_ptr<IPlacementModePlugin>> loaded;
    loaded.reserve(entries.size());
    m_loadedIds.reserve(entries.size());
    for (LoadedEntry& entry : entries) {
        m_loadedIds.append(entry.descriptor.id);
        loaded.append(std::move(entry.plugin));
    }
    return loaded;
}

int PlacementModePluginLoader::scanAndLoad(PlacementModeRegistry& registry)
{
    const QList<std::shared_ptr<IPlacementModePlugin>> plugins = scanAndLoadPlugins();
    int registeredCount = 0;
    for (const std::shared_ptr<IPlacementModePlugin>& plugin : plugins) {
        if (registry.registerSharedPlugin(plugin)) {
            ++registeredCount;
        }
    }
    return registeredCount;
}

QStringList PlacementModePluginLoader::loadedPluginIds() const
{
    return m_loadedIds;
}

QList<RejectedModePlugin> PlacementModePluginLoader::rejectedPlugins() const
{
    return m_rejected;
}

PhosphorRegistry::PluginCatalog& PlacementModePluginLoader::catalog()
{
    return *m_catalog;
}

const PhosphorRegistry::PluginCatalog& PlacementModePluginLoader::catalog() const
{
    return *m_catalog;
}

} // namespace PhosphorEngine
