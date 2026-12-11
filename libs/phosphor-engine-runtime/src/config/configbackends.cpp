// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRuntime/ConfigBackends.h>

#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/ConfigMigrationHost.h>
#include <PhosphorEngineRuntime/PerScreenResolver.h>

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

/// Build a JsonBackend at @p path with the runtime's resolver + version stamp applied.
std::unique_ptr<PhosphorConfig::JsonBackend> makeBackend(const QString& path)
{
    auto backend = std::make_unique<PhosphorConfig::JsonBackend>(path);
    // Anchor the root-group name to the runtime's canonical "General" accessor so a
    // future rename in ConfigDefaults doesn't silently decouple writeRootString
    // from purgeStaleKeys' preserved-groups list. JsonBackend defaults to
    // "General" already, so this is currently a no-op but pins the invariant.
    backend->setRootGroupName(ConfigDefaults::generalGroup());
    backend->setPathResolver(sharedResolver());
    backend->setVersionStamp(ConfigDefaults::versionKey(), configSchemaVersion());
    return backend;
}
} // namespace

std::unique_ptr<PhosphorConfig::IBackend> createConfigBackend(const QString& path)
{
    return makeBackend(path);
}

std::unique_ptr<PhosphorConfig::IBackend> createDefaultConfigBackend()
{
    return createConfigBackend(ConfigDefaults::configFilePath());
}

std::unique_ptr<PhosphorConfig::IBackend> createSessionBackend()
{
    auto backend = makeBackend(ConfigDefaults::sessionFilePath());
    // Session state is machine-written (the daemon's persistence worker,
    // which already rewrites the file wholesale through writeJsonAtomically,
    // and the config migration), and a factory reset deletes it outright. An
    // unreadable copy holds nothing a user would want kept, and refusing
    // there would only lose the daemon's shutdown save.
    backend->setOverwriteUnreadable(true);
    return backend;
}

} // namespace PhosphorEngineRuntime
