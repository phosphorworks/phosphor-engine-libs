// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRuntime/ConfigBackends.h>

#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/ConfigLogging.h>
#include <PhosphorEngineRuntime/ConfigMigrationHost.h>
#include <PhosphorEngineRuntime/PerScreenResolver.h>

#include <QFileInfo>
#include <QJsonObject>

#include <memory>

namespace PhosphorEngineRuntime {

namespace {
/// One resolver instance for each process. It has no state, and every backend
/// that the factories below create shares it.
std::shared_ptr<PerScreenPathResolver> sharedResolver()
{
    static auto r = std::make_shared<PerScreenPathResolver>();
    return r;
}

int effectiveSchemaVersion(std::optional<int> schemaVersion)
{
    if (schemaVersion.has_value()) {
        if (*schemaVersion >= 1) {
            return *schemaVersion;
        }
        qCWarning(lcConfig) << "createConfigBackend: ignoring non-positive schema version" << *schemaVersion;
    }
    return configSchemaVersion();
}

/// Build a JsonBackend at @p path with the runtime's resolver + version stamp applied.
std::unique_ptr<PhosphorConfig::JsonBackend> makeBackend(const QString& path, int version)
{
    auto backend = std::make_unique<PhosphorConfig::JsonBackend>(path);
    // Anchor the root-group name to the runtime's canonical "General" accessor so a
    // future rename in ConfigDefaults doesn't silently decouple writeRootString
    // from purgeStaleKeys' preserved-groups list. JsonBackend defaults to
    // "General" already, so this is currently a no-op but pins the invariant.
    backend->setRootGroupName(ConfigDefaults::generalGroup());
    backend->setPathResolver(sharedResolver());
    backend->setVersionStamp(ConfigDefaults::versionKey(), version);
    return backend;
}
} // namespace

std::unique_ptr<PhosphorConfig::IBackend> createConfigBackend(const QString& path)
{
    return createConfigBackend(path, std::nullopt);
}

std::unique_ptr<PhosphorConfig::IBackend> createConfigBackend(const QString& path, std::optional<int> schemaVersion)
{
    const std::optional<int> validExplicitVersion =
        (schemaVersion.has_value() && *schemaVersion >= 1) ? schemaVersion : std::nullopt;
    const int initialVersion = effectiveSchemaVersion(schemaVersion);
    auto backend = makeBackend(path, initialVersion);
    // ensureHostConfig() ran before. A file of an old version means that the migration of the host failed. A file
    // without a version can also be one that the user made by hand while the program runs, and that one applies. Only
    // the host knows whether its migration failed on such a file. It is a rule of this function, not
    // setRequiresCurrentVersion(), so that each read can leave out a file that is read-only.
    auto isDue = configMigrationHost().conversionIsDue;
    if (isDue
        && ((validExplicitVersion.has_value() && *validExplicitVersion != configMigrationHost().schemaVersion)
            || !isMigrationHostConfigPath(path))) {
        isDue = nullptr;
    }
    backend->setConversionCheck([path, isDue, validExplicitVersion](const QJsonObject& document) {
        const int current = validExplicitVersion ? *validExplicitVersion : configSchemaVersion();
        const bool isOld = document.value(ConfigDefaults::versionKey()).toInt(current) < current;
        return (isOld || (isDue && isDue(document))) && !isConfigReadOnly(path);
    });
    return backend;
}

bool isConfigReadOnly(const QString& path)
{
    const QFileInfo file(path);
    if (!file.exists()) {
        return false;
    }
    // A save replaces the target of a link, and makes a new file beside it first.
    const QFileInfo target(file.canonicalFilePath());
    return !target.isWritable() || !QFileInfo(target.absolutePath()).isWritable();
}

std::unique_ptr<PhosphorConfig::IBackend> createDefaultConfigBackend()
{
    return createConfigBackend(ConfigDefaults::configFilePath());
}

std::unique_ptr<PhosphorConfig::IBackend> createSessionBackend()
{
    auto backend = makeBackend(ConfigDefaults::sessionFilePath(), configSchemaVersion());
    // Session state is machine-written (the daemon's persistence worker,
    // which already rewrites the file wholesale through writeJsonAtomically,
    // and the config migration), and a factory reset deletes it outright. An
    // unreadable copy holds nothing a user would want kept, and refusing
    // there would only lose the daemon's shutdown save.
    backend->setOverwriteUnreadable(true);
    return backend;
}

} // namespace PhosphorEngineRuntime
