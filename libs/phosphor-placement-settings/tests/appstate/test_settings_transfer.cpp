// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_settings_transfer.cpp
 * @brief SettingsTransfer, the export and import of the whole config.
 *
 * The cases run against an isolated config home and a private bus with no
 * daemon. They pin the refusals and their messages, the export of the
 * in-memory store without a Save, the round trip of an import, and that an
 * import that the daemon did not reload still lands and tells the session.
 * They also pin the part of the host: the migration of an imported file, the
 * refusal of an older file when the host has no migration, the conversion of
 * a file in an earlier format, and the refusal of a file older than the rule
 * store (ConfigMigrationHost). The last case opens the config file in another
 * folder than the default one, as a host that gives a config backend does.
 */

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QUuid>

#include "appstate/settingstransfer.h"
#include "helpers/IsolatedConfigGuard.h"
#include "placementsettingsnamespace.h"

#include <PhosphorEngineRuntime/ConfigBackends.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/ConfigMigrationHost.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorRules/Rule.h>
#include <PhosphorRules/RuleSet.h>

using namespace PhosphorPlacementSettings;
using PhosphorPlacementSettings::TestHelpers::IsolatedConfigGuard;

namespace {

/// The schema version of the host of these cases. Above 1, so that an
/// imported file can be older than the config.
constexpr int kSchemaVersion = 3;

QStringList s_hostCalls;

/// The host's migration of an imported file: it stamps the current version
/// and leaves a mark, so a case can see that it ran on the config file.
bool migrateImported(const QString& configPath)
{
    s_hostCalls << QStringLiteral("migrate");
    QFile file(configPath);
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    file.close();
    root.insert(ConfigDefaults::versionKey(), kSchemaVersion);
    root.insert(QStringLiteral("_migratedFrom"), QStringLiteral("import"));
    return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(QJsonDocument(root).toJson()) > 0;
}

/// The host's conversion of a file in an earlier format: a config file at
/// the current version with a mark.
bool convertLegacy(const QString& sourcePath, const QString& configPath)
{
    s_hostCalls << QStringLiteral("convert:") + QFileInfo(sourcePath).fileName();
    QJsonObject root;
    root.insert(ConfigDefaults::versionKey(), kSchemaVersion);
    root.insert(QStringLiteral("_migratedFrom"), QStringLiteral("legacy"));
    QFile file(configPath);
    return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(QJsonDocument(root).toJson()) > 0;
}

/// Install the host of these cases, with or without the conversion of an
/// earlier format, and with or without the migration of an imported file.
void installHost(bool convertsLegacy, int oldestImportOverRules = 0, bool migratesImports = true)
{
    ConfigMigrationHost host;
    host.schemaVersion = kSchemaVersion;
    host.migrateImportedConfig = migratesImports ? &migrateImported : nullptr;
    host.convertLegacyConfig = convertsLegacy ? &convertLegacy : nullptr;
    host.oldestImportOverRules = oldestImportOverRules;
    setConfigMigrationHost(host);
    s_hostCalls.clear();
}

QByteArray readBytes(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

QJsonObject readJson(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    return QJsonDocument::fromJson(file.readAll()).object();
}

bool writeFile(const QString& path, const QByteArray& bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

/// A config document stamped @p version, or with no stamp when it is 0.
QByteArray configDocument(int version)
{
    QJsonObject root;
    if (version > 0) {
        root.insert(ConfigDefaults::versionKey(), version);
    }
    return QJsonDocument(root).toJson();
}

/// A rule store with @p rules rules at @p path, by default the one of the
/// default config folder.
bool writeRuleStore(int rules, const QString& path = ConfigDefaults::rulesFilePath())
{
    PhosphorRules::RuleSet set;
    for (int i = 0; i < rules; ++i) {
        PhosphorRules::RuleAction action;
        action.type = QStringLiteral("float");
        PhosphorRules::Rule rule;
        rule.id = QUuid::createUuid();
        rule.name = QStringLiteral("Rule");
        rule.enabled = true;
        rule.actions = {action};
        if (!set.addRule(rule)) {
            return false;
        }
    }
    QDir().mkpath(QFileInfo(path).absolutePath());
    return set.saveToFile(path) && set.count() == rules;
}

QString lastReason(const QSignalSpy& spy)
{
    return spy.isEmpty() ? QString() : spy.last().at(0).toString();
}

} // namespace

class TestSettingsTransfer : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        // Before any Settings reads the schema version.
        installHost(true);
    }

    /// An empty path is a URL that is not a local file, and a path with
    /// traversal that stays after cleaning is refused. Each says why.
    void refusesPathsItCannotUse()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        SettingsTransfer transfer(settings);
        QSignalSpy failed(&transfer, &SettingsTransfer::failed);
        QSignalSpy imported(&transfer, &SettingsTransfer::imported);

        QVERIFY(!transfer.exportAll(QString()));
        QCOMPARE(lastReason(failed), QStringLiteral("Settings can only be exported to a local file."));
        QVERIFY(!transfer.exportAll(QStringLiteral("../etc/x.json")));
        QCOMPARE(lastReason(failed), QStringLiteral("That export path is not allowed."));
        QVERIFY(!transfer.importAll(QString()));
        QCOMPARE(lastReason(failed), QStringLiteral("Settings can only be imported from a local file."));
        QVERIFY(!transfer.importAll(QStringLiteral("../etc/x.json")));
        QCOMPARE(lastReason(failed), QStringLiteral("That file path is not allowed."));
        QCOMPARE(imported.count(), 0);
    }

    /// Export onto the live config file is refused.
    void export_refusesTheLiveConfig()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        QVERIFY(settings.save());
        SettingsTransfer transfer(settings);
        QSignalSpy failed(&transfer, &SettingsTransfer::failed);
        QVERIFY(!transfer.exportAll(ConfigDefaults::configFilePath()));
        QCOMPARE(lastReason(failed),
                 QStringLiteral("That is the settings file this app is using. Export to a different file."));
    }

    /// Export writes the in-memory values, an unsaved edit included, and
    /// does not save the live config.
    void export_writesTheUnsavedStore()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        QVERIFY(settings.save());
        const QByteArray liveBefore = readBytes(ConfigDefaults::configFilePath());
        settings.setSnappingLayoutOrder({QStringLiteral("unsaved")});
        SettingsTransfer transfer(settings);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString out = dir.filePath(QStringLiteral("export.json"));
        QVERIFY(transfer.exportAll(out));
        QVERIFY(readBytes(out).contains("unsaved"));
        QCOMPARE(readBytes(ConfigDefaults::configFilePath()), liveBefore);
    }

    /// A file that is gone, not JSON, or from a newer schema is refused,
    /// and the live config stays as it was.
    void import_refusesWhatItCannotRead()
    {
        IsolatedConfigGuard guard;
        installHost(true);
        Settings settings;
        QVERIFY(settings.save());
        const QJsonObject liveBefore = readJson(ConfigDefaults::configFilePath());
        SettingsTransfer transfer(settings);
        QSignalSpy failed(&transfer, &SettingsTransfer::failed);
        QSignalSpy imported(&transfer, &SettingsTransfer::imported);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        QSignalSpy written(&transfer, &SettingsTransfer::filesWritten);
        QVERIFY(!transfer.importAll(dir.filePath(QStringLiteral("missing.json"))));
        QCOMPARE(written.count(), 0);
        QCOMPARE(lastReason(failed), QStringLiteral("That settings file is no longer there."));

        const QString garbage = dir.filePath(QStringLiteral("garbage.json"));
        QVERIFY(writeFile(garbage, "{ not json"));
        const qsizetype beforeGarbage = failed.count();
        QVERIFY(!transfer.importAll(garbage));
        QCOMPARE(failed.count(), beforeGarbage + 1);
        QVERIFY(!lastReason(failed).isEmpty());

        const QString newer = dir.filePath(QStringLiteral("newer.json"));
        QVERIFY(writeFile(newer, configDocument(kSchemaVersion + 1)));
        QVERIFY(!transfer.importAll(newer));
        QCOMPARE(lastReason(failed), QStringLiteral("That settings file is from a newer version of this app."));

        // A stamp that is not a whole number, or is out of range, is damaged.
        for (const QByteArray& stamp : {QByteArrayLiteral("2.5"), QByteArrayLiteral("1e10")}) {
            const QString damaged = dir.filePath(QStringLiteral("damaged.json"));
            QVERIFY(writeFile(damaged, "{\"" + ConfigDefaults::versionKey().toUtf8() + "\": " + stamp + "}"));
            const qsizetype before = failed.count();
            QVERIFY(!transfer.importAll(damaged));
            QCOMPARE(failed.count(), before + 1);
            QVERIFY2(lastReason(failed).contains(QLatin1String("version")), qPrintable(lastReason(failed)));
            QVERIFY(lastReason(failed) != QStringLiteral("That settings file is from a newer version of this app."));
        }

        QCOMPARE(imported.count(), 0);
        QVERIFY(s_hostCalls.isEmpty());
        QCOMPARE(readJson(ConfigDefaults::configFilePath()), liveBefore);
    }

    /// An exported file imports back: the live config takes its values, the
    /// host migrates it, and imported() tells the session. Succeeds cleanly
    /// with no daemon because the daemon watches the files on disk.
    void import_roundTripsAnExport()
    {
        IsolatedConfigGuard guard;
        installHost(true);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString file = dir.filePath(QStringLiteral("export.json"));
        {
            Settings source;
            source.setSnappingLayoutOrder({QStringLiteral("from-export")});
            SettingsTransfer exporter(source);
            QVERIFY(exporter.exportAll(file));
        }
        Settings settings;
        QVERIFY(settings.save());
        SettingsTransfer transfer(settings);
        QSignalSpy failed(&transfer, &SettingsTransfer::failed);
        QSignalSpy imported(&transfer, &SettingsTransfer::imported);
        QVERIFY(transfer.importAll(file));
        QCOMPARE(imported.count(), 1);
        QCOMPARE(failed.count(), 0);
        QVERIFY(readBytes(ConfigDefaults::configFilePath()).contains("from-export"));
        QCOMPARE(s_hostCalls, QStringList{QStringLiteral("migrate")});
        QCOMPARE(readJson(ConfigDefaults::configFilePath()).value(QStringLiteral("_migratedFrom")).toString(),
                 QStringLiteral("import"));
        QVERIFY(!QFile::exists(ConfigDefaults::configFilePath() + QStringLiteral(".bak")));
    }

    /// An older file is migrated by the host to the current version.
    void import_migratesAnOlderFile()
    {
        IsolatedConfigGuard guard;
        installHost(true);
        Settings settings;
        QVERIFY(settings.save());
        SettingsTransfer transfer(settings);
        QSignalSpy imported(&transfer, &SettingsTransfer::imported);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString older = dir.filePath(QStringLiteral("older.json"));
        QVERIFY(writeFile(older, configDocument(kSchemaVersion - 1)));
        transfer.importAll(older);
        QCOMPARE(imported.count(), 1);
        QCOMPARE(s_hostCalls, QStringList{QStringLiteral("migrate")});
        const QJsonObject live = readJson(ConfigDefaults::configFilePath());
        QCOMPARE(live.value(ConfigDefaults::versionKey()).toInt(), kSchemaVersion);
        QCOMPARE(live.value(QStringLiteral("_migratedFrom")).toString(), QStringLiteral("import"));
    }

    /// A file in an earlier format goes to the conversion of the host. With
    /// no conversion, it is refused and nothing changes.
    void import_convertsAnEarlierFormatThroughTheHost()
    {
        IsolatedConfigGuard guard;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString legacy = dir.filePath(QStringLiteral("old.conf"));
        QVERIFY(writeFile(legacy, "[General]\nEnabled=true\n"));

        installHost(false);
        {
            Settings settings;
            QVERIFY(settings.save());
            const QByteArray liveBefore = readBytes(ConfigDefaults::configFilePath());
            SettingsTransfer transfer(settings);
            QSignalSpy failed(&transfer, &SettingsTransfer::failed);
            QSignalSpy imported(&transfer, &SettingsTransfer::imported);
            QVERIFY(!transfer.importAll(legacy));
            QCOMPARE(lastReason(failed), QStringLiteral("That is not a settings file this app can read."));
            QCOMPARE(imported.count(), 0);
            QVERIFY(s_hostCalls.isEmpty());
            QCOMPARE(readBytes(ConfigDefaults::configFilePath()), liveBefore);
        }

        installHost(true);
        Settings settings;
        SettingsTransfer transfer(settings);
        QSignalSpy imported(&transfer, &SettingsTransfer::imported);
        transfer.importAll(legacy);
        QCOMPARE(imported.count(), 1);
        QCOMPARE(s_hostCalls, QStringList{QStringLiteral("convert:old.conf")});
        QCOMPARE(readJson(ConfigDefaults::configFilePath()).value(QStringLiteral("_migratedFrom")).toString(),
                 QStringLiteral("legacy"));
    }

    /// While the rule store holds rules, a file older than the version of
    /// the host's rule store is refused. A file with no stamp counts as
    /// version 1. With an empty rule store the same file imports.
    void import_refusesAFileOlderThanTheRuleStore()
    {
        IsolatedConfigGuard guard;
        installHost(true, kSchemaVersion);
        Settings settings;
        QVERIFY(settings.save());
        QVERIFY(writeRuleStore(1));
        const QByteArray liveBefore = readBytes(ConfigDefaults::configFilePath());
        SettingsTransfer transfer(settings);
        QSignalSpy failed(&transfer, &SettingsTransfer::failed);
        QSignalSpy imported(&transfer, &SettingsTransfer::imported);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        const QString older = dir.filePath(QStringLiteral("older.json"));
        QVERIFY(writeFile(older, configDocument(kSchemaVersion - 1)));
        const qsizetype before_older = failed.count();
        QVERIFY(!transfer.importAll(older));
        QCOMPARE(failed.count(), before_older + 1);
        QVERIFY(lastReason(failed).startsWith(QStringLiteral("That settings file is older than the window rules")));
        const QString unstamped = dir.filePath(QStringLiteral("unstamped.json"));
        QVERIFY(writeFile(unstamped, configDocument(0)));
        const qsizetype before_unstamped = failed.count();
        QVERIFY(!transfer.importAll(unstamped));
        QCOMPARE(failed.count(), before_unstamped + 1);
        QVERIFY(lastReason(failed).startsWith(QStringLiteral("That settings file is older than the window rules")));
        const QString legacy = dir.filePath(QStringLiteral("old.conf"));
        QVERIFY(writeFile(legacy, "[General]\nEnabled=true\n"));
        const qsizetype before_legacy = failed.count();
        QVERIFY(!transfer.importAll(legacy));
        QCOMPARE(failed.count(), before_legacy + 1);
        QVERIFY(lastReason(failed).startsWith(QStringLiteral("That settings file is older than the window rules")));
        QCOMPARE(imported.count(), 0);
        QVERIFY(s_hostCalls.isEmpty());
        QCOMPARE(readBytes(ConfigDefaults::configFilePath()), liveBefore);

        // A file at the version of the rule store imports.
        const QString current = dir.filePath(QStringLiteral("current.json"));
        QVERIFY(writeFile(current, configDocument(kSchemaVersion)));
        transfer.importAll(current);
        QCOMPARE(imported.count(), 1);

        // With no rule in the store, the older file imports too.
        QVERIFY(writeRuleStore(0));
        transfer.importAll(older);
        QCOMPARE(imported.count(), 2);
    }

    /// The migration of the host does not write over a rule store that does not load. The user reads which file to
    /// repair, and nothing changes.
    void import_namesAFaultyRuleStore_data()
    {
        QTest::addColumn<QByteArray>("rules");
        QTest::addColumn<QString>("reason");
        QTest::newRow("a comma is missing") << QByteArray("{\n\"_version\": 4\n\"rules\": []}")
                                            << QStringLiteral("rules.json, line 2: a comma is missing");
        QTest::newRow("empty") << QByteArray() << QStringLiteral("rules.json: the file is empty");
        const int version = PhosphorRules::RuleSet::SchemaVersion;
        QTest::newRow("another version") << QByteArray(R"({"_version": 9999, "rules": [1]})")
                                         << QStringLiteral("rules.json: _version must be %1").arg(version);
        QTest::newRow("no list")
            << QByteArray(R"({"_version": %1, "rules": {}})").replace("%1", QByteArray::number(version))
            << QStringLiteral("rules.json: rules must be a list");
        // The size counts first, also when there is another mistake.
        QTest::newRow("too large") << QByteArray(8 * 1024 * 1024 + 1, '{')
                                   << QStringLiteral("rules.json: the file is too large");
    }

    void import_namesAFaultyRuleStore()
    {
        QFETCH(QByteArray, rules);
        QFETCH(QString, reason);
        IsolatedConfigGuard guard;
        installHost(true, kSchemaVersion);
        const QByteArray live = configDocument(kSchemaVersion);
        const QString configPath = ConfigDefaults::configFilePath();
        QVERIFY(QDir().mkpath(QFileInfo(configPath).absolutePath()));
        QVERIFY(writeFile(configPath, live));
        QVERIFY(writeFile(ConfigDefaults::rulesFilePath(), rules));
        Settings settings;
        SettingsTransfer transfer(settings);
        QSignalSpy failed(&transfer, &SettingsTransfer::failed);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        for (const int version : {kSchemaVersion - 1, kSchemaVersion}) {
            const QString source = dir.filePath(QStringLiteral("source.json"));
            QVERIFY(writeFile(source, configDocument(version)));
            QVERIFY(!transfer.importAll(source));
            QCOMPARE(lastReason(failed), reason + QStringLiteral(". Keeping the current settings."));
            QCOMPARE(readBytes(configPath), live);
            QCOMPARE(readBytes(ConfigDefaults::rulesFilePath()), rules);
            QVERIFY(!QFile::exists(configPath + QStringLiteral(".bak")));
        }
        QCOMPARE(failed.count(), 2);
        // A file in an earlier format too, also when the host upgrades no other import.
        installHost(true, 0, false);
        const QString legacy = dir.filePath(QStringLiteral("legacy.conf"));
        QVERIFY(writeFile(legacy, "[General]\nold=1\n"));
        QVERIFY(!transfer.importAll(legacy));
        QCOMPARE(lastReason(failed), reason + QStringLiteral(". Keeping the current settings."));
        QCOMPARE(readBytes(configPath), live);
        QCOMPARE(s_hostCalls, QStringList());
    }

    /// With no migration of an imported file from the host, a file older
    /// than the schema is refused before anything is written: nothing would
    /// lift it. A file with no stamp counts as version 1. A file at the
    /// schema imports.
    void import_refusesAnOlderFileWhenTheHostHasNoMigration()
    {
        IsolatedConfigGuard guard;
        installHost(true, 0, false);
        Settings settings;
        QVERIFY(settings.save());
        const QByteArray liveBefore = readBytes(ConfigDefaults::configFilePath());
        SettingsTransfer transfer(settings);
        QSignalSpy failed(&transfer, &SettingsTransfer::failed);
        QSignalSpy imported(&transfer, &SettingsTransfer::imported);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString reason = QStringLiteral(
            "That settings file is from an older version of this app, "
            "which this version cannot upgrade.");

        const QString older = dir.filePath(QStringLiteral("older.json"));
        QVERIFY(writeFile(older, configDocument(kSchemaVersion - 1)));
        QVERIFY(!transfer.importAll(older));
        QCOMPARE(lastReason(failed), reason);
        const QString unstamped = dir.filePath(QStringLiteral("unstamped.json"));
        QVERIFY(writeFile(unstamped, configDocument(0)));
        const qsizetype beforeUnstamped = failed.count();
        QVERIFY(!transfer.importAll(unstamped));
        QCOMPARE(failed.count(), beforeUnstamped + 1);
        QCOMPARE(lastReason(failed), reason);
        QCOMPARE(imported.count(), 0);
        QCOMPARE(readBytes(ConfigDefaults::configFilePath()), liveBefore);
        QVERIFY(!QFile::exists(ConfigDefaults::configFilePath() + QStringLiteral(".bak")));

        const QString current = dir.filePath(QStringLiteral("current.json"));
        QVERIFY(writeFile(current, configDocument(kSchemaVersion)));
        // No migration touches the rule store, so a faulty one does not stop the import.
        QVERIFY(writeFile(ConfigDefaults::rulesFilePath(), "{"));
        transfer.importAll(current);
        QCOMPARE(imported.count(), 1);
        QCOMPARE(readBytes(ConfigDefaults::rulesFilePath()), QByteArray("{"));
        QVERIFY(s_hostCalls.isEmpty());
        installHost(true);
    }

    /// A host can open the config file in a folder other than the default
    /// one. The export and the import then compare against that file, write
    /// that file, and read the rule store beside it. The files of the default
    /// folder stay as they are.
    void transfer_followsTheConfigFileOfTheBackend()
    {
        IsolatedConfigGuard guard;
        installHost(true, kSchemaVersion);
        QTemporaryDir home;
        QVERIFY(home.isValid());
        const QString configPath = home.filePath(QStringLiteral("config.json"));
        const QString rulesPath = home.filePath(QFileInfo(ConfigDefaults::rulesFilePath()).fileName());
        QVERIFY(QFileInfo(configPath).absolutePath() != QFileInfo(ConfigDefaults::configFilePath()).absolutePath());
        // A save of default settings writes no file, so the live file is
        // written here.
        QVERIFY(writeFile(configPath, configDocument(kSchemaVersion)));
        const auto backend = createConfigBackend(configPath);
        Settings settings(backend.get(), nullptr, nullptr, nullptr);
        QCOMPARE(settings.configFilePath(), configPath);
        SettingsTransfer transfer(settings);
        QSignalSpy failed(&transfer, &SettingsTransfer::failed);
        QSignalSpy imported(&transfer, &SettingsTransfer::imported);

        // The file of the backend is the live config.
        QVERIFY(!transfer.exportAll(configPath));
        QCOMPARE(lastReason(failed),
                 QStringLiteral("That is the settings file this app is using. Export to a different file."));
        QVERIFY(!transfer.importAll(configPath));
        QCOMPARE(lastReason(failed),
                 QStringLiteral("Those are the settings this app is already using. Pick a different file to import."));

        // The rule store beside it refuses an older file. The default folder
        // holds no rules.
        QVERIFY(writeRuleStore(1, rulesPath));
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString older = dir.filePath(QStringLiteral("older.json"));
        QVERIFY(writeFile(older, configDocument(kSchemaVersion - 1)));
        QVERIFY(!transfer.importAll(older));
        QVERIFY(lastReason(failed).startsWith(QStringLiteral("That settings file is older than the window rules")));
        QCOMPARE(imported.count(), 0);

        // With that store empty, the file imports into the file of the
        // backend, and the default folder gets no config.
        QVERIFY(writeRuleStore(0, rulesPath));
        transfer.importAll(older);
        QCOMPARE(imported.count(), 1);
        QCOMPARE(s_hostCalls, QStringList{QStringLiteral("migrate")});
        QCOMPARE(readJson(configPath).value(QStringLiteral("_migratedFrom")).toString(), QStringLiteral("import"));
        QVERIFY(!QFile::exists(configPath + QStringLiteral(".bak")));
        QVERIFY(!QFile::exists(ConfigDefaults::configFilePath()));
        installHost(true);
    }

    /// An imported settings document carrying a quickLayouts block writes it
    /// directly to quicklayouts.json beside config.json and strips it from
    /// config.json without any D-Bus reload calls.
    void import_writesEmbeddedQuickLayoutsToSidecar()
    {
        IsolatedConfigGuard guard;
        installHost(true);
        Settings settings;
        QVERIFY(settings.save());

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString importFile = dir.filePath(QStringLiteral("with-quick.json"));
        QJsonObject doc = QJsonDocument::fromJson(configDocument(kSchemaVersion)).object();
        doc.insert(QStringLiteral("quickLayouts"),
                   QJsonObject{
                       {QStringLiteral("snapping"), QJsonObject{}},
                       {QStringLiteral("autotile"), QJsonObject{{QStringLiteral("1"), QStringLiteral("bsp")}}},
                       {QStringLiteral("scrolling"), QJsonObject{}},
                   });
        QVERIFY(writeFile(importFile, QJsonDocument(doc).toJson(QJsonDocument::Indented)));

        SettingsTransfer transfer(settings);
        QSignalSpy failed(&transfer, &SettingsTransfer::failed);
        QSignalSpy imported(&transfer, &SettingsTransfer::imported);
        QVERIFY(transfer.importAll(importFile));
        QCOMPARE(imported.count(), 1);
        QCOMPARE(failed.count(), 0);

        const QJsonObject liveConfig = readJson(ConfigDefaults::configFilePath());
        QVERIFY(!liveConfig.contains(QStringLiteral("quickLayouts")));
        const QString quickPath =
            QFileInfo(ConfigDefaults::configFilePath()).absolutePath() + QStringLiteral("/quicklayouts.json");
        const QJsonObject quickObj = readJson(quickPath);
        QCOMPARE(quickObj.value(QStringLiteral("autotile")).toObject().value(QStringLiteral("1")).toString(),
                 QStringLiteral("bsp"));
    }

    /// Malformed quickLayouts sections are rejected before touching config.json
    /// or quicklayouts.json on disk.
    void import_rejectsMalformedQuickLayoutsWithoutTouchingDisk()
    {
        IsolatedConfigGuard guard;
        installHost(true);
        Settings settings;
        QVERIFY(settings.save());

        const QString configPath = ConfigDefaults::configFilePath();
        const QString quickPath = QFileInfo(configPath).absolutePath() + QStringLiteral("/quicklayouts.json");
        const QByteArray initialQuick = QByteArrayLiteral("{\"autotile\":{\"1\":\"master-stack\"}}");
        QVERIFY(writeFile(quickPath, initialQuick));
        const QByteArray liveConfigBefore = readBytes(configPath);

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QList<QJsonValue> badValues{
            QJsonValue(QJsonObject{{QStringLiteral("snapping"), 123}}),
            QJsonValue(QStringLiteral("not-an-object")),
            QJsonValue(
                QJsonObject{{QStringLiteral("snapping"), QJsonObject{{QStringLiteral("99"), QStringLiteral("x")}}}}),
            QJsonValue(QJsonObject{{QStringLiteral("autotile"), QJsonObject{{QStringLiteral("1"), 42}}}}),
        };

        SettingsTransfer transfer(settings);
        QSignalSpy failed(&transfer, &SettingsTransfer::failed);
        QSignalSpy imported(&transfer, &SettingsTransfer::imported);

        for (int i = 0; i < badValues.size(); ++i) {
            QJsonObject doc = QJsonDocument::fromJson(configDocument(kSchemaVersion)).object();
            doc.insert(QStringLiteral("quickLayouts"), badValues.at(i));
            const QString importFile = dir.filePath(QStringLiteral("bad-quick-%1.json").arg(i));
            QVERIFY(writeFile(importFile, QJsonDocument(doc).toJson(QJsonDocument::Indented)));
            QVERIFY(!transfer.importAll(importFile));
        }

        QCOMPARE(imported.count(), 0);
        QCOMPARE(failed.count(), badValues.size());
        QCOMPARE(readBytes(configPath), liveConfigBefore);
        QCOMPARE(readBytes(quickPath), initialQuick);
    }

    /// When carryMachineScopedKeys() fails after writing config.json, importAll
    /// rolls back config.json and leaves any existing quicklayouts.json untouched.
    void import_rollbackOnCarryMachineScopedFailureLeavesQuickLayoutsUntouched()
    {
        IsolatedConfigGuard guard;
        ConfigMigrationHost host;
        host.schemaVersion = kSchemaVersion;
        // Write non-JSON bytes during migration so carryMachineScopedKeys() fails
        // when re-reading config.json.
        host.migrateImportedConfig = [](const QString& path) {
            return writeFile(path, QByteArrayLiteral("{corrupt-after-migrate"));
        };
        setConfigMigrationHost(host);
        const auto restoreHost = qScopeGuard([]() {
            installHost(true);
        });

        Settings settings;
        QVERIFY(settings.save());
        const QString configPath = ConfigDefaults::configFilePath();
        const QString quickPath = QFileInfo(configPath).absolutePath() + QStringLiteral("/quicklayouts.json");
        const QByteArray initialQuick = QByteArrayLiteral("{\"autotile\":{\"1\":\"master-stack\"}}");
        QVERIFY(writeFile(quickPath, initialQuick));
        const QByteArray liveConfigBefore = readBytes(configPath);

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString importFile = dir.filePath(QStringLiteral("older-with-quick.json"));
        QJsonObject doc = QJsonDocument::fromJson(configDocument(kSchemaVersion - 1)).object();
        doc.insert(QStringLiteral("quickLayouts"),
                   QJsonObject{
                       {QStringLiteral("snapping"), QJsonObject{}},
                       {QStringLiteral("autotile"), QJsonObject{{QStringLiteral("1"), QStringLiteral("bsp")}}},
                       {QStringLiteral("scrolling"), QJsonObject{}},
                   });
        QVERIFY(writeFile(importFile, QJsonDocument(doc).toJson(QJsonDocument::Indented)));

        SettingsTransfer transfer(settings);
        QSignalSpy failed(&transfer, &SettingsTransfer::failed);
        QSignalSpy imported(&transfer, &SettingsTransfer::imported);
        // The config was replaced and put back, so it was written.
        QSignalSpy written(&transfer, &SettingsTransfer::filesWritten);
        QVERIFY(!transfer.importAll(importFile));
        QCOMPARE(written.count(), 1);
        QCOMPARE(imported.count(), 0);
        QCOMPARE(failed.count(), 1);
        QCOMPARE(readBytes(configPath), liveConfigBefore);
        QCOMPARE(readBytes(quickPath), initialQuick);
    }

    /// A foreign version-1 host imports version-1 files directly. It skips the
    /// migration host's import hooks, legacy converter, and rule-store gate.
    void import_foreignVersionOneHostSkipsInstalledMigrationHostHooks()
    {
        IsolatedConfigGuard guard;
        installHost(true, kSchemaVersion, true);
        const auto restoreHost = qScopeGuard([] {
            installHost(true);
        });
        QTemporaryDir home;
        QVERIFY(home.isValid());
        const QString configPath = home.filePath(QStringLiteral("config.json"));
        const QString rulesPath = ConfigDefaults::rulesFilePathBeside(configPath);
        QVERIFY(writeFile(configPath, configDocument(1)));
        QVERIFY(writeRuleStore(1, rulesPath));

        const auto backend = createConfigBackend(configPath, 1);
        Settings settings(backend.get(), nullptr, nullptr, nullptr);
        QCOMPARE(settings.configSchemaVersion(), 1);
        QVERIFY(!settings.usesConfigMigrationHost());
        QCOMPARE(settings.showOsd(), true);

        SettingsTransfer transfer(settings);
        QSignalSpy failed(&transfer, &SettingsTransfer::failed);
        QSignalSpy imported(&transfer, &SettingsTransfer::imported);

        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        // A version-2 file is rejected as newer than this host's schema version 1.
        const QString newerFile = dir.filePath(QStringLiteral("v2.json"));
        QVERIFY(writeFile(newerFile, configDocument(2)));
        QVERIFY(!transfer.importAll(newerFile));
        QCOMPARE(lastReason(failed), QStringLiteral("That settings file is from a newer version of this app."));
        QVERIFY(s_hostCalls.isEmpty());

        // A legacy non-JSON file is refused without calling the other host's converter.
        const QString legacyFile = dir.filePath(QStringLiteral("legacy.ini"));
        QVERIFY(writeFile(legacyFile, QByteArrayLiteral("[General]\nFoo=1\n")));
        QVERIFY(!transfer.importAll(legacyFile));
        QVERIFY(s_hostCalls.isEmpty());

        // A version-1 JSON file with a non-default setting imports cleanly,
        // skips migrateImportedConfig and oldestImportOverRules, and reloads.
        const QString v1File = dir.filePath(QStringLiteral("v1.json"));
        const QJsonObject v1Doc{
            {ConfigDefaults::versionKey(), 1},
            {QStringLiteral("Snapping"),
             QJsonObject{{QStringLiteral("Effects"), QJsonObject{{QStringLiteral("ShowOsd"), false}}}}},
        };
        QVERIFY(writeFile(v1File, QJsonDocument(v1Doc).toJson(QJsonDocument::Indented)));
        QVERIFY(transfer.importAll(v1File));
        QCOMPARE(imported.count(), 1);
        QVERIFY(s_hostCalls.isEmpty());
        const QJsonObject written = readJson(configPath);
        QCOMPARE(written.value(ConfigDefaults::versionKey()).toInt(), 1);
        QCOMPARE(written.value(QStringLiteral("Snapping"))
                     .toObject()
                     .value(QStringLiteral("Effects"))
                     .toObject()
                     .value(QStringLiteral("ShowOsd"))
                     .toBool(true),
                 false);
        settings.load();
        QCOMPARE(settings.showOsd(), false);
    }
};

QTEST_MAIN(TestSettingsTransfer)
#include "test_settings_transfer.moc"
