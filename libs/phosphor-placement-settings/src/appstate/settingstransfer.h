// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QObject>
#include <QString>

#include "placementsettingsnamespace.h"

namespace PhosphorEngineRuntime {
class Settings;
}

namespace PhosphorPlacementSettings {

/// Export and import of all settings to and from a file: the `transfer` part
/// of the General page.
///
/// Export writes the in-memory store to the file, so it carries what the
/// user sees without a Save. Import replaces the config file after the
/// schema and rule-store checks, has the host migrate it
/// (ConfigMigrationHost::migrateImportedConfig, or convertLegacyConfig for a
/// file in an earlier format), keeps this machine's own machine-scoped keys,
/// tells the daemon to reload, and emits imported() so that the session
/// adopts the imported state. A file older than the schema is refused when
/// the host gives no migrateImportedConfig.
///
/// The live config file is the file of the config backend of the Settings
/// (Settings::configFilePath()), and the rule store is the one in the same
/// folder. A host that opens its config file in a folder other than the
/// default one gets both from there.
class SettingsTransfer : public QObject
{
    Q_OBJECT

public:
    explicit SettingsTransfer(Settings& settings, QObject* parent = nullptr);

    /// Writes all settings to @p filePath. False and failed() when it cannot.
    Q_INVOKABLE bool exportAll(const QString& filePath);
    /// Reads all settings from @p filePath. False and failed() when it cannot,
    /// or when the daemon did not reload the imported files.
    Q_INVOKABLE bool importAll(const QString& filePath);

Q_SIGNALS:
    /// The export or import gave up, or landed only in part. @p reason is
    /// the message for the user.
    void failed(const QString& reason);
    /// The imported files are on disk. Emitted before importAll() returns,
    /// also when the daemon did not reload them.
    void imported();
    /// importAll() wrote over a file of the settings, also when the import
    /// then failed. Emitted last, before importAll() returns.
    void filesWritten();

private:
    Settings& m_settings;
};

} // namespace PhosphorPlacementSettings
