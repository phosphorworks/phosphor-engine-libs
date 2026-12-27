// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRuntime/ConfigMigrationHost.h>

#include <PhosphorEngineRuntime/ConfigLogging.h>

#include <atomic>

namespace PhosphorEngineRuntime {

namespace {
ConfigMigrationHost& installedConfigMigrationHost()
{
    static ConfigMigrationHost host;
    return host;
}

bool (*s_conversionIsDue)(const QJsonObject& config) = nullptr;

/// Set when something read the schema version. A host installed after that
/// comes too late: a schema or a backend already took the old version.
std::atomic<bool> s_versionRead{false};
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

void setConversionCheck(bool (*isDue)(const QJsonObject& config))
{
    s_conversionIsDue = isDue;
}

bool (*conversionCheck())(const QJsonObject& config)
{
    return s_conversionIsDue;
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
    const auto copies = configMigrationHost().quarantineCopies;
    return copies ? copies(filePath) : QStringList();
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
