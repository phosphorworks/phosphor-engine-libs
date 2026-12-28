// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRuntime/ConfigMigrationHost.h>

#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/ConfigLogging.h>

#include <QDir>
#include <QFileInfo>

#include <atomic>

namespace PhosphorEngineRuntime {

namespace {
ConfigMigrationHost& installedConfigMigrationHost()
{
    static ConfigMigrationHost host;
    return host;
}

/// Set when something read the schema version. A host installed after that
/// comes too late: a schema or a backend already took the old version.
std::atomic<bool> s_versionRead{false};

/// Normalize @p path by resolving symbolic links component by component.
/// Follows links up to 40 hops, resolves `.` and `..` after each link target,
/// and keeps nonexistent trailing segments verbatim.
QString normalizedConfigPath(const QString& path)
{
    constexpr int MaxLinksFollowed = 40;
    const auto namesIn = [](const QString& part) {
        return part.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    };
    // Avoid QFileInfo::absoluteFilePath(), which collapses `..` lexically before
    // symlink resolution (turning `link/..` into the link's parent instead of
    // the link target's parent).
    const QString absolute = QDir::isAbsolutePath(path) ? path : QDir::currentPath() + QLatin1Char('/') + path;
    QStringList pending = namesIn(absolute);
    QStringList resolved;
    int linksFollowed = 0;
    while (!pending.isEmpty()) {
        const QString name = pending.takeFirst();
        if (name == QLatin1String(".")) {
            continue;
        }
        if (name == QLatin1String("..")) {
            if (!resolved.isEmpty()) {
                resolved.removeLast();
            }
            continue;
        }
        const QFileInfo entry(QLatin1Char('/') + (resolved + QStringList{name}).join(QLatin1Char('/')));
        const QString target =
            entry.isSymbolicLink() && linksFollowed < MaxLinksFollowed ? entry.readSymLink() : QString();
        if (target.isEmpty()) {
            resolved.append(name);
            continue;
        }
        ++linksFollowed;
        if (target.startsWith(QLatin1Char('/'))) {
            resolved.clear();
        }
        pending = namesIn(target) + pending;
    }
    return QLatin1Char('/') + resolved.join(QLatin1Char('/'));
}
} // namespace

void setConfigMigrationHost(const ConfigMigrationHost& host)
{
    if (s_versionRead.load(std::memory_order_acquire) && host.schemaVersion != configMigrationHost().schemaVersion) {
        qCWarning(lcConfig) << "setConfigMigrationHost: installed after the schema version" << configSchemaVersion()
                            << "was read. Install it at the start of main().";
    }
    if (host.oldestProfileVersion < 1 || host.oldestProfileVersion > host.schemaVersion) {
        qCWarning(lcConfig) << "setConfigMigrationHost: the oldest profile version" << host.oldestProfileVersion
                            << "is not between 1 and the schema version" << host.schemaVersion;
    }
    if (host.oldestImportOverRules < 0 || host.oldestImportOverRules > host.schemaVersion) {
        qCWarning(lcConfig) << "setConfigMigrationHost: the oldest import over rules" << host.oldestImportOverRules
                            << "is not between 0 and the schema version" << host.schemaVersion;
    }
    installedConfigMigrationHost() = host;
}

const ConfigMigrationHost& configMigrationHost()
{
    return installedConfigMigrationHost();
}

int configSchemaVersion()
{
    s_versionRead.store(true, std::memory_order_release);
    return configMigrationHost().schemaVersion;
}

QString configMigrationHostConfigFilePath()
{
    const auto pathFn = configMigrationHost().configFilePath;
    return pathFn ? pathFn() : ConfigDefaults::configFilePath();
}

bool isMigrationHostConfigPath(const QString& path)
{
    if (path.isEmpty()) {
        return false;
    }
    return isMigrationHostConfigPath(path, configMigrationHostConfigFilePath());
}

bool isMigrationHostConfigPath(const QString& path, const QString& migrationHostPath)
{
    if (path.isEmpty() || migrationHostPath.isEmpty()) {
        return false;
    }
    return normalizedConfigPath(path) == normalizedConfigPath(migrationHostPath);
}

bool ensureHostConfig()
{
    const auto ensure = configMigrationHost().ensureConfig;
    return ensure ? ensure() : true;
}

bool migrateHostProfile(QJsonObject& delta, bool hasParent)
{
    const auto migrate = configMigrationHost().migrateProfile;
    return migrate ? migrate(delta, hasParent) : true;
}

QStringList hostQuarantineCopies(const QString& filePath)
{
    const ConfigMigrationHost& host = configMigrationHost();
    if (!host.quarantineCopies) {
        return {};
    }
    if (host.configFilePath != nullptr && !isMigrationHostConfigPath(filePath)) {
        return {};
    }
    return host.quarantineCopies(filePath);
}

bool migrateImportedHostConfig(const QString& configPath)
{
    const auto migrate = configMigrationHost().migrateImportedConfig;
    return migrate ? migrate(configPath) : true;
}

bool convertLegacyHostConfig(const QString& sourcePath, const QString& configPath)
{
    const auto convert = configMigrationHost().convertLegacyConfig;
    if (!convert) {
        qCWarning(lcConfig) << "convertLegacyHostConfig: the host has no earlier format to convert" << sourcePath;
        return false;
    }
    return convert(sourcePath, configPath);
}

} // namespace PhosphorEngineRuntime
