// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The settings model as a host embeds it: the host names its config
// directory and extends the schema with keys of its own, and a value saved
// by one Settings is what the next one reads.

#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorEngineRuntime/ConfigBackends.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/ConfigMigrationHost.h>
#include <PhosphorEngineRuntime/PlacementSettingsHost.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/SettingsSchema.h>

#include <PhosphorConfig/Schema.h>

#include <PhosphorEngineRules/ContextRuleBridge.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/Zone.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QUuid>

#include <memory>
#include <unistd.h>

using namespace PhosphorEngineRuntime;

namespace {
QString hostGroup()
{
    return QStringLiteral("TestHost");
}
QString hostKey()
{
    return QStringLiteral("Flag");
}
void appendTestHostSchema(PhosphorConfig::Schema& schema)
{
    schema.groups[hostGroup()] = {{hostKey(), false, QMetaType::Bool, QStringLiteral("A test host's own flag.")}};
}
bool testHostMachineScoped(const QString& group, const QString& key)
{
    return group == hostGroup() && key == hostKey();
}

// The test host's config history: version 3, and a migration that counts its
// calls.
constexpr int TestSchemaVersion = 3;
int s_ensureConfigCalls = 0;
bool s_canMigrate = true;
bool s_hasStep = false;
bool migrateTestConfig()
{
    ++s_ensureConfigCalls;
    if (!s_canMigrate) {
        return false;
    }
    QFile file(ConfigDefaults::configFilePath());
    if (!s_hasStep || !file.open(QIODevice::ReadWrite)) {
        return true;
    }
    // The step moves "Old.On" to the key that turns the workspaces on.
    QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    if (root.value(ConfigDefaults::versionKey()).toInt() == TestSchemaVersion) {
        return true;
    }
    const QJsonValue on = root.take(QStringLiteral("Old")).toObject().value(QStringLiteral("On"));
    root.insert(ConfigDefaults::workspacesBehaviorGroup().section(QLatin1Char('.'), 0, 0),
                QJsonObject{{ConfigDefaults::workspacesBehaviorGroup().section(QLatin1Char('.'), 1),
                             QJsonObject{{ConfigDefaults::enabledKey(), on}}}});
    root.insert(ConfigDefaults::versionKey(), TestSchemaVersion);
    file.resize(0);
    file.seek(0);
    return file.write(QJsonDocument(root).toJson()) > 0;
}

/// Writes an old config.json that turns the workspaces on, and a host whose migration fails until s_canMigrate.
[[nodiscard]] auto writeOldConfig(const QByteArray& version = {})
{
    const QString path = ConfigDefaults::configFilePath();
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    if (file.open(QIODevice::WriteOnly)) {
        file.write("{" + version + R"("Old": {"On": true}})");
    }
    setConversionCheck([](const QJsonObject& config) {
        // The migration failed on the file without a version.
        return !s_canMigrate && !config.isEmpty() && !config.contains(ConfigDefaults::versionKey());
    });
    s_canMigrate = false;
    s_hasStep = true;
    return qScopeGuard([] {
        s_canMigrate = true;
        setConversionCheck(nullptr);
        s_hasStep = false;
    });
}

// The test host's migration of a profile delta: it stamps the version and
// records whether the profile has a parent, so a test sees what it got.
bool stampTestProfile(QJsonObject& delta, bool hasParent)
{
    delta[ConfigDefaults::versionKey()] = TestSchemaVersion;
    delta[QStringLiteral("_hasParent")] = hasParent;
    return true;
}

QJsonObject readConfigFile()
{
    QFile file(ConfigDefaults::configFilePath());
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    return QJsonDocument::fromJson(file.readAll()).object();
}
} // namespace

class TestSettingsModel : public QObject
{
    Q_OBJECT

private:
    // Each test function's own config, data, state and cache roots. The
    // functions save values and expect the defaults before they do, so they
    // need an empty config. The XDG sandbox ctest gives them lives in the
    // build directory and keeps what an earlier run saved, and run by hand
    // there is no sandbox at all.
    std::unique_ptr<QTemporaryDir> m_home;

private Q_SLOTS:
    void initTestCase()
    {
        PhosphorPaths::setAppDirectoryName(QStringLiteral("phosphor-engine-runtime-test"));
        setHostSettingsExtension({&appendTestHostSchema, &testHostMachineScoped, nullptr});
        setConfigMigrationHost({TestSchemaVersion, &migrateTestConfig});
    }

    void init()
    {
        m_home = std::make_unique<QTemporaryDir>();
        QVERIFY(m_home->isValid());
        for (const char* variable : {"XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_STATE_HOME", "XDG_CACHE_HOME"}) {
            const QString root = m_home->filePath(QString::fromLatin1(variable));
            QVERIFY(QDir().mkpath(root));
            qputenv(variable, QFile::encodeName(root));
        }
    }

    void cleanup()
    {
        m_home.reset();
    }

    /// A profile delta goes through the host's migrateProfile when the host
    /// has one, with the parent flag, and is left as it is when it has none.
    void profileMigrationRunsTheHostFunction()
    {
        QJsonObject untouched{{ConfigDefaults::versionKey(), 1}};
        QVERIFY(migrateHostProfile(untouched, false));
        QCOMPARE(untouched, (QJsonObject{{ConfigDefaults::versionKey(), 1}}));

        setConfigMigrationHost({TestSchemaVersion, &migrateTestConfig, 2, &stampTestProfile});
        const auto restoreHost = qScopeGuard([] {
            setConfigMigrationHost({TestSchemaVersion, &migrateTestConfig});
        });
        QCOMPARE(configMigrationHost().oldestProfileVersion, 2);
        QJsonObject child{{ConfigDefaults::versionKey(), 2}};
        QVERIFY(migrateHostProfile(child, true));
        QCOMPARE(child.value(ConfigDefaults::versionKey()).toInt(), TestSchemaVersion);
        QVERIFY(child.value(QStringLiteral("_hasParent")).toBool());
    }

    /// The quarantine copies come from the host's function, and a host
    /// without one has none.
    void quarantineCopiesComeFromTheHost()
    {
        QVERIFY(hostQuarantineCopies(QStringLiteral("/config.json")).isEmpty());
        ConfigMigrationHost host{TestSchemaVersion, &migrateTestConfig};
        host.quarantineCopies = [](const QString& filePath) {
            return QStringList{filePath + QStringLiteral(".broken")};
        };
        setConfigMigrationHost(host);
        const auto restoreHost = qScopeGuard([] {
            setConfigMigrationHost({TestSchemaVersion, &migrateTestConfig});
        });
        QCOMPARE(hostQuarantineCopies(QStringLiteral("/config.json")),
                 QStringList{QStringLiteral("/config.json.broken")});
    }

    /// An empty placement settings host turns every feature off, and the
    /// installed host is what the host installed. An install after the first
    /// read is a wiring mistake, and the install says so.
    void placementSettingsHostIsWhatTheHostInstalled()
    {
        const PlacementSettingsHost empty;
        QVERIFY(!empty.supportsDynamicWorkspaces);
        QVERIFY(!empty.createMoveLattice);
        QVERIFY(!empty.workspacesPrerequisiteMet);
        QVERIFY(empty.layoutImportSources.isEmpty());

        PlacementSettingsHost host;
        host.supportsDynamicWorkspaces = true;
        LayoutImportSource source;
        source.id = QStringLiteral("other-program");
        host.layoutImportSources = {source};
        setPlacementSettingsHost(host);
        const auto restoreHost = qScopeGuard([] {
            QTest::ignoreMessage(QtWarningMsg,
                                 QRegularExpression(QStringLiteral("installed after the module read it")));
            setPlacementSettingsHost({});
        });
        QVERIFY(placementSettingsHost().supportsDynamicWorkspaces);
        QCOMPARE(placementSettingsHost().layoutImportSources.size(), 1);
        QCOMPARE(placementSettingsHost().layoutImportSources.first().id, QStringLiteral("other-program"));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("installed after the module read it")));
        setPlacementSettingsHost(host);
    }

    /// A host whose oldest profile version is above its schema version is
    /// a wiring mistake, and the install says so.
    void oldestProfileVersionOutOfRangeWarns()
    {
        const auto restoreHost = qScopeGuard([] {
            setConfigMigrationHost({TestSchemaVersion, &migrateTestConfig});
        });
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("oldest profile version")));
        setConfigMigrationHost({TestSchemaVersion, &migrateTestConfig, TestSchemaVersion + 1, nullptr});
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("oldest profile version")));
        setConfigMigrationHost({TestSchemaVersion, &migrateTestConfig, 0, nullptr});
    }

    void savedValueReadsBackInANewSettings()
    {
        {
            Settings settings;
            QVERIFY(!settings.workspacesEnabled());
            settings.setWorkspacesEnabled(true);
            QVERIFY(settings.save());
        }
        Settings again;
        QVERIFY(again.workspacesEnabled());
    }

    /// The host's config history: the owning Settings runs the host's
    /// migration before it reads config.json, and a save stamps the host's
    /// schema version.
    void hostMigrationRunsFirstAndStampsItsVersion()
    {
        QCOMPARE(configSchemaVersion(), TestSchemaVersion);
        QCOMPARE(buildSettingsSchema().version, TestSchemaVersion);
        s_ensureConfigCalls = 0;
        Settings settings;
        QCOMPARE(s_ensureConfigCalls, 1);
        settings.setWorkspacesEnabled(true);
        QVERIFY(settings.save());
        QCOMPARE(readConfigFile().value(ConfigDefaults::versionKey()).toInt(), TestSchemaVersion);
    }
    /// The host could not migrate config.json. Nothing writes the file, and a migration by another program ends this.
    void anOldConfigStaysAsItIs_data()
    {
        QTest::addColumn<QByteArray>("version");
        QTest::newRow("no version") << QByteArray();
        QTest::newRow("an old version") << QByteArray(R"("_version": 2, )");
    }
    void anOldConfigStaysAsItIs()
    {
        QFETCH(const QByteArray, version);
        const auto restore = writeOldConfig(version);
        const QJsonObject old = readConfigFile();
        {
            Settings settings;
            settings.setWindowOpacity(0.5);
        }
        QCOMPARE(readConfigFile(), old);

        Settings settings;
        QVERIFY(settings.configUnreadable() && settings.configWaitsForConversion());
        QVERIFY(!settings.workspacesEnabled());
        const bool value = !settings.showOsdOnLayoutSwitch();
        settings.setShowOsdOnLayoutSwitch(value);
        QVERIFY(!settings.save());
        QVERIFY(!settings.reset());
        QCOMPARE(readConfigFile(), old);

        // The file gets a syntax error, and then the user puts the old one back. The user needs another message then.
        const auto write = [](const QByteArray& bytes) {
            QFile file(ConfigDefaults::configFilePath());
            return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
        };
        QSignalSpy changed(&settings, &Settings::configUnreadableChanged);
        QVERIFY(write("{"));
        settings.reloadPreservingLocalEdits();
        QVERIFY(settings.configUnreadable() && !settings.configWaitsForConversion());
        QCOMPARE(changed.count(), 1);
        QVERIFY(write(QJsonDocument(old).toJson()));
        settings.reloadPreservingLocalEdits();
        QVERIFY(settings.configUnreadable() && settings.configWaitsForConversion());
        QCOMPARE(changed.count(), 2);

        s_canMigrate = true;
        QVERIFY(migrateTestConfig());
        QVERIFY(settings.save());
        QVERIFY(!settings.configUnreadable() && !settings.configWaitsForConversion());
        QVERIFY(settings.workspacesEnabled());
        QCOMPARE(settings.showOsdOnLayoutSwitch(), value);
        QCOMPARE(readConfigFile().value(ConfigDefaults::versionKey()).toInt(), TestSchemaVersion);
    }

    /// The host could not convert its file of an earlier format. A save does not hide that file.
    void anUnconvertedConfigIsNotHiddenByASave()
    {
        static QString s_old;
        const auto restore = qScopeGuard([] {
            setConversionCheck(nullptr);
        });
        setConversionCheck([](const QJsonObject&) {
            return QFile::exists(s_old);
        });
        const QString path = ConfigDefaults::configFilePath();
        QVERIFY(!QFile::exists(path));
        QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
        s_old = m_home->filePath(QStringLiteral("oldrc"));
        QFile old(s_old);
        QVERIFY(old.open(QIODevice::WriteOnly) && old.write("[A]\n") > 0);
        old.close();

        QVERIFY(!createConfigBackend(m_home->filePath(QStringLiteral("other.json")))->loadFailed());
        PhosphorRules::RuleStore store(ConfigDefaults::rulesFilePath());
        Settings settings(&store, nullptr);
        QVERIFY(settings.configUnreadable() && settings.configWaitsForConversion());
        const bool value = !settings.showOsdOnLayoutSwitch();
        settings.setShowOsdOnLayoutSwitch(value);
        QVERIFY(!settings.save());
        QVERIFY(!QFile::exists(path));
        // The rules and the quick layouts come from the conversion too.
        QVERIFY(!store.save());
        QVERIFY(!QFile::exists(ConfigDefaults::rulesFilePath()));
        {
            PhosphorZones::LayoutRegistry layouts(&store, ConfigDefaults::layoutsSubdir());
            layouts.setQuickLayoutSlot(PhosphorZones::AssignmentEntry::Snapping, 1, QUuid::createUuid().toString());
            layouts.saveAutotileOverrides(QStringLiteral("bsp"), QJsonObject{{QStringLiteral("a"), 1}});
            PhosphorZones::Layout layout(QStringLiteral("Mine"));
            layout.addZone(new PhosphorZones::Zone(QRectF(0, 0, 1, 1), &layout));
            layout.markDirty();
            layouts.saveLayout(&layout);
            QVERIFY(layout.isDirty());
        }
        QVERIFY(!QFile::exists(ConfigDefaults::quickLayoutsFilePath()));
        QVERIFY(!QFile::exists(QFileInfo(path).absolutePath() + QStringLiteral("/layout-settings.json")));
        {
            // A program that starts beside a config file with a mistake does not make rules.json either.
            QFile faulty(path);
            QVERIFY(faulty.open(QIODevice::WriteOnly) && faulty.write("{") == 1);
            faulty.close();
            PhosphorRules::RuleStore otherStore(ConfigDefaults::rulesFilePath());
            const Settings other(&otherStore, nullptr);
            QVERIFY(other.configUnreadable() && !other.configWaitsForConversion());
            QVERIFY(!otherStore.save());
            QVERIFY(faulty.remove());
        }

        // Another program converts it. The save takes the new file and keeps the change.
        QFile converted(path);
        QVERIFY(converted.open(QIODevice::WriteOnly));
        QVERIFY(converted.write(QJsonDocument(QJsonObject{{ConfigDefaults::versionKey(), configSchemaVersion()},
                                                          {QStringLiteral("Foreign"), QJsonObject{}}})
                                    .toJson())
                > 0);
        converted.close();
        QVERIFY(QFile::remove(s_old));
        QVERIFY(settings.save());
        QVERIFY(!settings.configUnreadable() && store.save());
        QCOMPARE(Settings().showOsdOnLayoutSwitch(), value);
    }

    void aReadOnlyConfigDoesNotWait_data()
    {
        QTest::addColumn<QByteArray>("version");
        QTest::newRow("no version") << QByteArray();
        QTest::newRow("an old version") << QByteArray(R"("_version": 2, )");
    }

    /// A link to a file that no program can write, as a package manager makes it. No migration can convert it, and no
    /// save can hide it. So it applies as it is, and the rules and the layouts are saved. The same file waits when it
    /// is writable.
    void aReadOnlyConfigDoesNotWait()
    {
        if (::geteuid() == 0) {
            QSKIP("Root can write a file and a folder that are read-only.");
        }
        QFETCH(QByteArray, version);
        const auto restore = writeOldConfig(version);
        const QString path = ConfigDefaults::configFilePath();
        const QString store = m_home->filePath(QStringLiteral("store"));
        const QString target = store + QStringLiteral("/config.json");
        QVERIFY(QDir().mkpath(store));
        QJsonObject old = readConfigFile();
        const QString group = ConfigDefaults::workspacesBehaviorGroup();
        old.insert(
            group.section(QLatin1Char('.'), 0, 0),
            QJsonObject{{group.section(QLatin1Char('.'), 1), QJsonObject{{ConfigDefaults::enabledKey(), true}}}});
        QFile file(target);
        QVERIFY(file.open(QIODevice::WriteOnly) && file.write(QJsonDocument(old).toJson()) > 0);
        file.close();
        QVERIFY(QFile::remove(path) && QFile::link(target, path));
        const auto writable = QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner;
        const auto unlock = qScopeGuard([&] {
            QFile::setPermissions(store, writable);
            QFile::setPermissions(target, QFile::ReadOwner | QFile::WriteOwner);
        });

        const auto rulesOf = [](PhosphorRules::RuleStore& rules) {
            return rules.setAllRules({PhosphorEngineRules::ContextRuleBridge::makeAssignmentRule(
                QStringLiteral("a"), QStringLiteral("a"), 0, QString(), QStringLiteral("snapping"),
                QUuid::createUuid().toString(), QString(), 80, QString())});
        };
        {
            PhosphorRules::RuleStore rules(ConfigDefaults::rulesFilePath());
            const Settings settings(&rules, nullptr);
            QVERIFY(settings.configWaitsForConversion() && !settings.workspacesEnabled());
            QVERIFY(!rules.maySave());
        }

        // Either the file or its folder is enough.
        for (const bool isFolder : {false, true}) {
            QVERIFY(QFile::setPermissions(target, isFolder ? QFile::ReadOwner | QFile::WriteOwner : QFile::ReadOwner));
            QVERIFY(QFile::setPermissions(store, isFolder ? QFile::ReadOwner | QFile::ExeOwner : writable));
            PhosphorRules::RuleStore rules(ConfigDefaults::rulesFilePath());
            Settings settings(&rules, nullptr);
            QVERIFY(!settings.configUnreadable() && !settings.configWaitsForConversion());
            QVERIFY(settings.workspacesEnabled());
            settings.setShowOsdOnLayoutSwitch(!settings.showOsdOnLayoutSwitch());
            QVERIFY(!settings.save());
            QVERIFY(rulesOf(rules));
            QVERIFY(QFile::exists(ConfigDefaults::rulesFilePath()));
            QCOMPARE(readConfigFile(), old);

            // Each read asks again.
            QVERIFY(QFile::setPermissions(store, writable));
            QVERIFY(QFile::setPermissions(target, QFile::ReadOwner | QFile::WriteOwner));
            settings.reloadPreservingLocalEdits();
            QVERIFY(settings.configWaitsForConversion() && !rules.maySave());
            QVERIFY(QFile::remove(ConfigDefaults::rulesFilePath()));
        }
    }

    /// Another program converts the settings. The rules that this one kept in memory are gone before a listener hears
    /// of a change, because a listener can save rules.
    void theConvertedRulesComeBeforeEachSignal()
    {
        const auto restore = writeOldConfig(R"("_version": 2, )");
        const QString path = ConfigDefaults::rulesFilePath();
        const auto rule = [](const QString& name) {
            return PhosphorEngineRules::ContextRuleBridge::makeAssignmentRule(
                name, name, 0, QString(), QStringLiteral("snapping"), QUuid::createUuid().toString(), QString(), 80,
                QString());
        };
        const PhosphorRules::Rule converted = rule(QStringLiteral("converted"));
        PhosphorRules::RuleStore store(path);
        Settings settings(&store, nullptr);
        QVERIFY(!store.addRule(rule(QStringLiteral("held"))) || !store.save());
        QCOMPARE(store.count(), 1);

        // A mistake in the file does not end the wait.
        const QByteArray old = QJsonDocument(readConfigFile()).toJson();
        const auto write = [](const QByteArray& bytes) {
            QFile file(ConfigDefaults::configFilePath());
            return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
        };
        QVERIFY(write("{"));
        settings.reloadPreservingLocalEdits();
        QVERIFY(settings.configUnreadable() && !settings.configWaitsForConversion());
        QVERIFY(!store.save());
        QVERIFY(!QFile::exists(path));
        QVERIFY(write(old));

        s_canMigrate = true;
        QVERIFY(migrateTestConfig());
        QVERIFY(PhosphorRules::RuleStore(path).setAllRules({converted}));
        QList<QUuid> seen;
        connect(&settings, &Settings::workspacesEnabledChanged, &settings, [&] {
            for (const PhosphorRules::Rule& each : store.ruleSet().rules()) {
                seen.append(each.id);
            }
        });
        // A load of the rules finds the converted settings. No event of the config file is necessary.
        store.load();
        QCOMPARE(store.count(), 1);
        QTRY_VERIFY(!settings.configUnreadable());
        QCOMPARE(seen, QList<QUuid>{converted.id});
        QVERIFY(store.save());
        QCOMPARE(PhosphorRules::RuleStore(path).ruleSet().rules().constFirst().id, converted.id);
    }

    /// A user makes a small file by hand, and it has no version. No migration failed on it, so it applies, and a save
    /// of it works. It does not matter whether the program runs then, or whether it has a file already.
    void aFileWithoutAVersionApplies()
    {
        const auto write = [](const QByteArray& bytes) {
            const QString path = ConfigDefaults::configFilePath();
            QFile file(path);
            return QDir().mkpath(QFileInfo(path).absolutePath()) && file.open(QIODevice::WriteOnly)
                && file.write(bytes) == bytes.size();
        };
        const QString group = ConfigDefaults::workspacesBehaviorGroup();
        const QByteArray byHand =
            QJsonDocument(QJsonObject{{group.section(QLatin1Char('.'), 0, 0),
                                       QJsonObject{{group.section(QLatin1Char('.'), 1),
                                                    QJsonObject{{ConfigDefaults::enabledKey(), true}}}}}})
                .toJson();
        PhosphorRules::RuleStore rules(ConfigDefaults::rulesFilePath());
        Settings running(&rules, nullptr);
        QVERIFY(!running.workspacesEnabled());
        QVERIFY(write(byHand));
        running.reloadPreservingLocalEdits();
        QVERIFY(!running.configUnreadable() && !running.configWaitsForConversion());
        QVERIFY(running.workspacesEnabled() && rules.maySave());
        const bool value = !running.showOsdOnLayoutSwitch();
        running.setShowOsdOnLayoutSwitch(value);
        QVERIFY(running.save());
        // The next start must not migrate it as version 1.
        QCOMPARE(readConfigFile().value(ConfigDefaults::versionKey()).toInt(), TestSchemaVersion);

        Settings next;
        QVERIFY(!next.configUnreadable() && next.workspacesEnabled());
        QCOMPARE(next.showOsdOnLayoutSwitch(), value);
        QVERIFY(write(byHand));
        next.reloadPreservingLocalEdits();
        QVERIFY(!next.configUnreadable() && next.workspacesEnabled());
    }

    /// Only the version key goes away after the first save of a new file. That file is not old.
    void aRemovedVersionOfASavedFileComesBack()
    {
        Settings settings;
        settings.setWorkspacesEnabled(true);
        QVERIFY(settings.save());
        QJsonObject root = readConfigFile();
        root.remove(ConfigDefaults::versionKey());
        QFile file(ConfigDefaults::configFilePath());
        QVERIFY(file.open(QIODevice::WriteOnly) && file.write(QJsonDocument(root).toJson()) > 0);
        file.close();
        settings.load();
        s_ensureConfigCalls = 0;
        settings.setShowOsdOnLayoutSwitch(!settings.showOsdOnLayoutSwitch());
        QVERIFY(settings.save());
        QCOMPARE(s_ensureConfigCalls, 0);
        QCOMPARE(readConfigFile().value(ConfigDefaults::versionKey()).toInt(), TestSchemaVersion);
    }

    /// A save deletes an undeclared root group, but keeps a root group whose
    /// name starts with an underscore: the host's migration scratch data.
    void saveKeepsTheHostMigrationScratch()
    {
        const QString path = ConfigDefaults::configFilePath();
        QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(QByteArrayLiteral(R"({"_version": 3, "_hostScratch": {"Pending": true}, "Stale": {"Key": 1}})"));
        file.close();

        Settings settings;
        settings.setWorkspacesEnabled(true);
        QVERIFY(settings.save());
        const QJsonObject root = readConfigFile();
        QCOMPARE(root.value(QStringLiteral("_hostScratch")).toObject().value(QStringLiteral("Pending")).toBool(), true);
        QVERIFY(!root.contains(QStringLiteral("Stale")));
    }

    void hostKeysAreDeclaredStoredAndAnnounced()
    {
        QVERIFY(hostSchemaKeys().contains(std::pair{hostGroup(), hostKey()}));
        QVERIFY(Settings::isMachineScopedKey(hostGroup(), hostKey()));
        QVERIFY(!Settings::isMachineScopedKey(ConfigDefaults::workspacesBehaviorGroup(), ConfigDefaults::enabledKey()));

        Settings settings;
        QSignalSpy changed(&settings, &Settings::hostValueChanged);
        QVERIFY(settings.setHostValue(hostGroup(), hostKey(), true));
        QCOMPARE(changed.count(), 1);
        QVERIFY(settings.hostValue(hostGroup(), hostKey()).toBool());
        QVERIFY(!settings.setHostValue(hostGroup(), QStringLiteral("Undeclared"), true));
        QVERIFY(settings.save());

        Settings again;
        QVERIFY(again.hostValue(hostGroup(), hostKey()).toBool());
    }

    /// setValue writes any declared key as its setter does: coerced by the
    /// schema, announced by the key's own signal and settingsChanged once,
    /// and by valueChanged. An Editor.* write does not fire the reload
    /// aggregate editorSettingsChanged, as its setter does not.
    void setValueIsTheSetter()
    {
        Settings settings;
        const QString group = ConfigDefaults::editorBackgroundGroup();
        const QString key = ConfigDefaults::opacityKey();
        QSignalSpy own(&settings, &Settings::editorBackgroundOpacityChanged);
        QSignalSpy aggregate(&settings, &Settings::settingsChanged);
        QSignalSpy editorAggregate(&settings, &Settings::editorSettingsChanged);
        QSignalSpy value(&settings, &Settings::valueChanged);

        QVERIFY(settings.setValue(group, key, 1.7));
        QCOMPARE(settings.editorBackgroundOpacity(), ConfigDefaults::editorBackgroundOpacityMax());
        QCOMPARE(settings.value(group, key).toDouble(), ConfigDefaults::editorBackgroundOpacityMax());
        QCOMPARE(own.count(), 1);
        QCOMPARE(aggregate.count(), 1);
        QCOMPARE(editorAggregate.count(), 0);
        QCOMPARE(value.count(), 1);
        QCOMPARE(value.first(), (QVariantList{group, key}));

        // The same value again moves nothing and announces nothing.
        QVERIFY(!settings.setValue(group, key, 1.7));
        QCOMPARE(own.count(), 1);
        QCOMPARE(aggregate.count(), 1);
    }

    void setValueRefusesAnUndeclaredKey()
    {
        Settings settings;
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("does not declare")));
        QVERIFY(!settings.setValue(QStringLiteral("Nope"), QStringLiteral("Missing"), 1));
        QVERIFY(!settings.value(QStringLiteral("Nope"), QStringLiteral("Missing")).isValid());
    }

    /// A host key keeps its own announcement.
    void setValueOnAHostKeyIsSetHostValue()
    {
        Settings settings;
        QSignalSpy host(&settings, &Settings::hostValueChanged);
        QVERIFY(settings.setValue(hostGroup(), hostKey(), true));
        QCOMPARE(host.count(), 1);
        QVERIFY(settings.hostValue(hostGroup(), hostKey()).toBool());
    }

    /// A reload writes no key, so it announces each key that it moved.
    void reloadAnnouncesTheKeysThatMoved()
    {
        Settings settings;
        settings.setEditorBackgroundOpacity(0.4);
        QSignalSpy value(&settings, &Settings::valueChanged);
        settings.load();
        QCOMPARE(settings.editorBackgroundOpacity(), ConfigDefaults::editorBackgroundOpacity());
        QVERIFY(value.contains(QVariantList{ConfigDefaults::editorBackgroundGroup(), ConfigDefaults::opacityKey()}));
    }

    /// The range of a clamped key is data in the schema.
    void schemaGivesTheRangeOfAKey()
    {
        Settings settings;
        const auto range =
            settings.schema().rangeFor(ConfigDefaults::editorSnappingGroup(), ConfigDefaults::intervalXKey());
        QVERIFY(range.has_value());
        QCOMPARE(range->minimum.toDouble(), ConfigDefaults::editorSnapIntervalMin());
        QCOMPARE(range->maximum.toDouble(), ConfigDefaults::editorSnapIntervalMax());
    }
};

QTEST_MAIN(TestSettingsModel)
#include "test_settings_model.moc"
