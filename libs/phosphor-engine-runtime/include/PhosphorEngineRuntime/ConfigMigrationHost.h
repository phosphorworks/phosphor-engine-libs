// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

// The host's config history. The runtime declares the keys of the config file,
// but each host has its own history of earlier shapes of that file. The host
// keeps the migration steps (PhosphorConfig::MigrationStep, run by
// PhosphorConfig::MigrationRunner against ConfigKeys::versionKey()) and tells
// the runtime two things through this registration: the schema version that
// its config files carry now, and the function that brings an older file up
// to that version.
//
// A key at the config root whose name starts with an underscore is the host's
// migration scratch data, except the version key itself. The schema does not
// declare such a key, and Settings::purgeStaleKeys and reset() keep it. The
// host's migration removes it when it is done with it.

#include "phosphorengineruntime_export.h"

#include <QString>
#include <QStringList>
#include <QtGlobal>

QT_BEGIN_NAMESPACE
class QJsonObject;
QT_END_NAMESPACE

namespace PhosphorEngineRuntime {

struct ConfigMigrationHost
{
    /// The schema version of the host's config files now. The settings schema
    /// and the config backends stamp it on each file that they write. A host
    /// with no history keeps 1.
    int schemaVersion = 1;
    /// Brings the host's config files up to schemaVersion. The runtime calls
    /// it before it opens a config file of its own (the owning Settings
    /// constructor). Returns false when the migration failed. Null when the
    /// host has nothing to migrate.
    bool (*ensureConfig)() = nullptr;
    /// The oldest schema version of a settings profile file that
    /// migrateProfile can bring up to schemaVersion. A settings module
    /// refuses an older profile file, and a profile file newer than
    /// schemaVersion. It is between 1 and schemaVersion.
    int oldestProfileVersion = 1;
    /// Brings the config delta of one settings profile up to schemaVersion,
    /// and stamps that version on it. The delta is held in memory, in the
    /// nested shape of the config file, and holds only the keys that the
    /// profile changes. @p hasParent is true for a profile under another
    /// profile, whose delta is relative to the parent's resolved config and
    /// not to the defaults. The function reads no other file and writes
    /// nothing, so the state of this machine never enters the delta.
    ///
    /// The caller gives the whole delta of the file, old keys included, so
    /// that a step can rename them. After the call it keeps only the groups
    /// and keys of the current schema. The delta is sparse: a value that a
    /// step retires becomes the new default written explicitly, never a
    /// removed key, because a removed key reads as "not changed". Returns
    /// false when the migration failed. Null when the host has nothing to
    /// migrate.
    bool (*migrateProfile)(QJsonObject& delta, bool hasParent) = nullptr;
    /// The copies of the config file @p filePath that the host's migration
    /// moved aside because it could not read the file, oldest first. A
    /// settings module compares two answers to tell the user which copy a
    /// start of the host just made. Null when the host makes no such copy.
    QStringList (*quarantineCopies)(const QString& filePath) = nullptr;
    /// Brings the config file at @p configPath up to schemaVersion, in place.
    /// A settings module calls it after it wrote that file from an imported
    /// file, which another machine can have written at any older version. The
    /// file is the sender's, so the function brings in no file of this
    /// machine, such as the per-event files that a step imports on a start of
    /// the host. It can write the files that the host keeps beside the config
    /// file, such as the rule store, from what the imported file holds. It is
    /// called also for a file at schemaVersion, and then changes nothing.
    /// Returns false when the migration failed. Null when the host has
    /// nothing to migrate: a settings module then refuses an imported file
    /// stamped below schemaVersion, or with no stamp while schemaVersion is
    /// above 1.
    bool (*migrateImportedConfig)(const QString& configPath) = nullptr;
    /// Converts the imported file at @p sourcePath, in an earlier format of
    /// the host that is not JSON, into a config file at @p configPath at
    /// schemaVersion, with the same limits as migrateImportedConfig. Returns
    /// false when the conversion failed. Null when the host has no such
    /// format: a settings module then refuses a file that is not JSON.
    bool (*convertLegacyConfig)(const QString& sourcePath, const QString& configPath) = nullptr;
    /// The oldest schema version of an imported config file that a settings
    /// module lets replace the config file while the rule store holds rules.
    /// An older file holds data that its migration moves into a new rule
    /// store, and with a rule store on disk the migration keeps that store
    /// and drops the data. A file with no version stamp, and a file that
    /// convertLegacyConfig converts, count as version 1. 0 when the host has
    /// no such version, so every file is let in.
    int oldestImportOverRules = 0;
    /// Whether ensureConfig must still convert older settings of the user, for
    /// example a config file of an earlier format. @p config is the document of
    /// the runtime's config file, or empty when that file does not exist. While
    /// it returns true, the runtime shows the defaults and writes no config, no
    /// rules and no quick layouts, because new files would hide the old
    /// settings from the next start. The runtime checks the schema version
    /// itself. When @p config has no version, return true only when ensureConfig
    /// failed on that file. A user can also make such a file by hand while the
    /// program runs, and it applies. Null when a conversion has no other parts.
    bool (*conversionIsDue)(const QJsonObject& config) = nullptr;
    /// The config file that this migration host owns. A neutral settings host
    /// runs with its own app directory name, so ConfigDefaults::configFilePath()
    /// names the settings host's file rather than this host's file. Set this
    /// function when the migration host can run inside another process. When it
    /// is null, configMigrationHostConfigFilePath() falls back to
    /// ConfigDefaults::configFilePath(), and Settings::usesConfigMigrationHost()
    /// scopes only by schemaVersion. A host that can edit a same-version foreign
    /// host must set this function.
    QString (*configFilePath)() = nullptr;
};

/// Install the host's config history. Call once at startup, before the first
/// Settings, config backend or cachedSettingsSchema(). The cached schema keeps
/// the version that it was built with, so a host installed after something
/// read the version logs a warning.
PHOSPHORENGINERUNTIME_EXPORT void setConfigMigrationHost(const ConfigMigrationHost& host);
/// The installed history. Version 1 and no migration when the host set none.
PHOSPHORENGINERUNTIME_EXPORT const ConfigMigrationHost& configMigrationHost();
/// The schema version of the installed history.
PHOSPHORENGINERUNTIME_EXPORT int configSchemaVersion();
/// The config file path of the installed migration host. Returns
/// ConfigMigrationHost::configFilePath() when set. When that pointer is null,
/// this returns ConfigDefaults::configFilePath(), which requires
/// PhosphorPaths::setAppDirectoryName().
PHOSPHORENGINERUNTIME_EXPORT QString configMigrationHostConfigFilePath();
/// Whether @p path refers to the config file of the installed migration host.
/// Both paths resolve symbolic links component by component. Returns false when
/// @p path or the migration host's path is empty. When
/// ConfigMigrationHost::configFilePath is null, this calls
/// ConfigDefaults::configFilePath(), which requires
/// PhosphorPaths::setAppDirectoryName().
PHOSPHORENGINERUNTIME_EXPORT bool isMigrationHostConfigPath(const QString& path);
/// Whether @p path matches @p migrationHostPath after resolving symbolic links
/// component by component. Returns false when either path is empty.
PHOSPHORENGINERUNTIME_EXPORT bool isMigrationHostConfigPath(const QString& path, const QString& migrationHostPath);
/// Run the host's migration. True when there is none.
PHOSPHORENGINERUNTIME_EXPORT bool ensureHostConfig();
/// Run the host's migration of a profile delta (migrateProfile) on @p delta.
/// True, with @p delta unchanged, when the host has none.
PHOSPHORENGINERUNTIME_EXPORT bool migrateHostProfile(QJsonObject& delta, bool hasParent);
/// The host's quarantine copies of @p filePath (quarantineCopies). Empty when
/// the host has none.
PHOSPHORENGINERUNTIME_EXPORT QStringList hostQuarantineCopies(const QString& filePath);
/// Run the host's migration of an imported config file
/// (migrateImportedConfig) on the file at @p configPath. True, with the file
/// unchanged, when the host has none. A caller checks first that the file
/// needs no migration in that case.
PHOSPHORENGINERUNTIME_EXPORT bool migrateImportedHostConfig(const QString& configPath);
/// Run the host's conversion of an imported file in an earlier format
/// (convertLegacyConfig). False, with a warning and nothing written, when the
/// host has none.
PHOSPHORENGINERUNTIME_EXPORT bool convertLegacyHostConfig(const QString& sourcePath, const QString& configPath);

} // namespace PhosphorEngineRuntime
