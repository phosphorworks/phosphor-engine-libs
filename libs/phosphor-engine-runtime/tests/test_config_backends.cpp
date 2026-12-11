// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The config backend factories: createConfigBackend() opens a config file of
// the app's shape at a given path, with the same resolver, root group and
// version stamp as the backend of the default config file. Also the hooks of
// the host's config history for an imported config file.

#include <PhosphorEngineRuntime/ConfigBackends.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/ConfigMigrationHost.h>

#include <PhosphorConfig/JsonBackend.h>
#include <PhosphorPaths/SuiteDirectories.h>

#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTest>

using namespace PhosphorEngineRuntime;

namespace {
constexpr int kHostVersion = 7;

QStringList s_calls;

bool recordMigration(const QString& configPath)
{
    s_calls << QStringLiteral("migrate:") + configPath;
    return configPath != QLatin1String("/fail");
}

bool recordConversion(const QString& sourcePath, const QString& configPath)
{
    s_calls << QStringLiteral("convert:") + sourcePath + QLatin1Char('>') + configPath;
    return true;
}
} // namespace

class TestConfigBackends : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        // The default config file lives in the directory of the app.
        PhosphorPaths::setAppDirectoryName(QStringLiteral("phosphor-engine-runtime-test"));
        // The stamp of each backend comes from the host's history. A version
        // that is not the default shows that the factory reads it.
        ConfigMigrationHost host;
        host.schemaVersion = kHostVersion;
        setConfigMigrationHost(host);
    }

    /// The backend reads and writes the file at the given path.
    void createConfigBackend_opensTheGivenPath()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("imported.json"));

        auto backend = createConfigBackend(path);
        QVERIFY(backend);
        auto* json = dynamic_cast<PhosphorConfig::JsonBackend*>(backend.get());
        QVERIFY(json);
        QCOMPARE(json->filePath(), path);

        backend->group(QStringLiteral("Snapping"))->writeBool(QStringLiteral("Enabled"), false);
        QVERIFY(backend->sync());
        QVERIFY(QFile::exists(path));
    }

    /// The backend has the resolver, root group and version stamp of the
    /// default config backend.
    void createConfigBackend_matchesTheDefaultBackend()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        auto backend = createConfigBackend(dir.filePath(QStringLiteral("config.json")));
        auto defaultBackend = createDefaultConfigBackend();
        QVERIFY(backend);
        QVERIFY(defaultBackend);

        QVERIFY(backend->pathResolver());
        QCOMPARE(backend->pathResolver(), defaultBackend->pathResolver());

        const auto stamp = backend->versionStamp();
        QCOMPARE(stamp.first, ConfigDefaults::versionKey());
        QCOMPARE(stamp.second, kHostVersion);
        QCOMPARE(defaultBackend->versionStamp(), stamp);

        auto* json = dynamic_cast<PhosphorConfig::JsonBackend*>(backend.get());
        QVERIFY(json);
        QCOMPARE(json->rootGroupName(), ConfigDefaults::generalGroup());
    }

    /// The default backend opens the default config file.
    void createDefaultConfigBackend_opensTheDefaultPath()
    {
        auto backend = createDefaultConfigBackend();
        auto* json = dynamic_cast<PhosphorConfig::JsonBackend*>(backend.get());
        QVERIFY(json);
        QCOMPARE(json->filePath(), ConfigDefaults::configFilePath());
    }

    /// With no hooks, an imported file needs no migration and an earlier
    /// format cannot be converted.
    void importHooks_withNone()
    {
        ConfigMigrationHost host;
        host.schemaVersion = kHostVersion;
        setConfigMigrationHost(host);
        QVERIFY(migrateImportedHostConfig(QStringLiteral("/config.json")));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("no earlier format")));
        QVERIFY(!convertLegacyHostConfig(QStringLiteral("/old.ini"), QStringLiteral("/config.json")));
        QCOMPARE(configMigrationHost().oldestImportOverRules, 0);
    }

    /// The hooks of the host get the paths and give their answer.
    void importHooks_callTheHost()
    {
        ConfigMigrationHost host;
        host.schemaVersion = kHostVersion;
        host.migrateImportedConfig = &recordMigration;
        host.convertLegacyConfig = &recordConversion;
        host.oldestImportOverRules = 4;
        setConfigMigrationHost(host);
        s_calls.clear();
        QVERIFY(migrateImportedHostConfig(QStringLiteral("/config.json")));
        QVERIFY(!migrateImportedHostConfig(QStringLiteral("/fail")));
        QVERIFY(convertLegacyHostConfig(QStringLiteral("/old.ini"), QStringLiteral("/config.json")));
        QCOMPARE(s_calls,
                 (QStringList{QStringLiteral("migrate:/config.json"), QStringLiteral("migrate:/fail"),
                              QStringLiteral("convert:/old.ini>/config.json")}));
        QCOMPARE(configMigrationHost().oldestImportOverRules, 4);
    }

    /// The rule store goes in the folder of the given config file, under the
    /// name of the default rule store.
    void rulesFilePathBeside_takesTheFolderOfTheConfigFile()
    {
        const QString name = QFileInfo(ConfigDefaults::rulesFilePath()).fileName();
        QVERIFY(!name.isEmpty());
        QCOMPARE(ConfigDefaults::rulesFilePathBeside(QStringLiteral("/x/y/config.json")),
                 QStringLiteral("/x/y/") + name);
    }

    /// Without a config file there is no folder, so there is no rule store.
    void rulesFilePathBeside_isEmptyWithoutAConfigFile()
    {
        QVERIFY(ConfigDefaults::rulesFilePathBeside(QString()).isEmpty());
    }
};

QTEST_MAIN(TestConfigBackends)
#include "test_config_backends.moc"
