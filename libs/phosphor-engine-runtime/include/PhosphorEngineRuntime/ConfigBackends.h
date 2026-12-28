// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

// Configuration backend factories of the placement daemon.
//
// Each factory materializes a PhosphorConfig::JsonBackend pointed at the
// relevant config file of the app, with the per-screen path resolver attached and
// the current schema version wired for fresh-install stamping.

#include "phosphorengineruntime_export.h"

#include <PhosphorConfig/IBackend.h>
#include <PhosphorConfig/JsonBackend.h>

#include <memory>
#include <optional>

namespace PhosphorEngineRuntime {

/// A config file of the app's shape at @p path: the backend of
/// createDefaultConfigBackend(), with the same per-screen path resolver, root
/// group and version stamp, for another file. A settings module opens its
/// config file through it when the host gives the path, and a test opens a
/// file in its own directory. The host migrates the file before this call
/// (ensureHostConfig()). A file of an older schema version thus counts as one
/// that cannot be read, and nothing writes it, until a migration works. This
/// does not apply while isConfigReadOnly(), which each read asks again.
PHOSPHORENGINERUNTIME_EXPORT std::unique_ptr<PhosphorConfig::IBackend> createConfigBackend(const QString& path);

/// A config file of the app's shape at @p path with an explicit schema version.
/// When @p schemaVersion is set and positive, the backend stamps and checks
/// that version rather than the process-wide configSchemaVersion(). When
/// @p schemaVersion is nullopt, it uses configSchemaVersion(). The installed
/// ConfigMigrationHost::conversionIsDue callback applies only when @p path
/// matches isMigrationHostConfigPath() and the effective version matches the
/// migration host's schema version.
PHOSPHORENGINERUNTIME_EXPORT std::unique_ptr<PhosphorConfig::IBackend>
createConfigBackend(const QString& path, std::optional<int> schemaVersion);

/// Whether the config file at @p path exists and this program cannot save it,
/// for example a link into a store that is read-only. No migration can convert
/// such a file, and no save can hide it. So its known keys apply also when its
/// version is old, and it does not hold the rules and the layouts back.
PHOSPHORENGINERUNTIME_EXPORT bool isConfigReadOnly(const QString& path);

/// Primary user config (~/.config/phosphor-works/<app>/config.json, where <app>
/// is PhosphorPaths::appDirectoryName()).
PHOSPHORENGINERUNTIME_EXPORT std::unique_ptr<PhosphorConfig::IBackend> createDefaultConfigBackend();

/// Ephemeral window-tracking session state (~/.config/phosphor-works/<app>/session.json).
/// Separate file from config.json to avoid write contention.
PHOSPHORENGINERUNTIME_EXPORT std::unique_ptr<PhosphorConfig::IBackend> createSessionBackend();

} // namespace PhosphorEngineRuntime
