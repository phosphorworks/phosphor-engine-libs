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
/// Run the host's migration. True when there is none.
PHOSPHORENGINERUNTIME_EXPORT bool ensureHostConfig();
/// Run the host's migration of a profile delta (migrateProfile) on @p delta.
/// True, with @p delta unchanged, when the host has none.
PHOSPHORENGINERUNTIME_EXPORT bool migrateHostProfile(QJsonObject& delta, bool hasParent);
/// The host's quarantine copies of @p filePath (quarantineCopies). Empty when
/// the host has none.
PHOSPHORENGINERUNTIME_EXPORT QStringList hostQuarantineCopies(const QString& filePath);

} // namespace PhosphorEngineRuntime
