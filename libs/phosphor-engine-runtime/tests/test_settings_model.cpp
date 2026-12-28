// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The settings model as a host embeds it: the host names its config
// directory and extends the schema with keys of its own, and a value saved
// by one Settings is what the next one reads.

#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorEngineRuntime/AudioSpectrumOptions.h>
#include <PhosphorEngineRuntime/ConfigBackends.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/ConfigMigrationHost.h>
#include <PhosphorEngineRuntime/PlacementSettingsHost.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/SettingsSchema.h>
#include <PhosphorEngineRuntime/SettingsService.h>

#include <PhosphorConfig/IBackend.h>
#include <PhosphorConfig/Schema.h>
#include <PhosphorEngineRules/ActionParams.h>
#include <PhosphorEngineRules/ActionTypes.h>
#include <PhosphorEngineRules/ContextRuleBridge.h>
#include <PhosphorIdentity/VirtualScreenId.h>
#include <PhosphorRules/Rule.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorRules/RuleSet.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorScreens/VirtualScreen.h>
#include <PhosphorZones/AssignmentEntry.h>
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

#include <algorithm>
#include <array>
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
PhosphorScreens::VirtualScreenConfig splitOf(const QString& monitor)
{
    PhosphorScreens::VirtualScreenConfig config;
    config.physicalScreenId = monitor;
    for (int i = 0; i < 2; ++i) {
        PhosphorScreens::VirtualScreenDef def;
        def.id = PhosphorIdentity::VirtualScreenId::make(monitor, i);
        def.physicalScreenId = monitor;
        def.displayName = QStringLiteral("Part %1").arg(i);
        def.region = QRectF(i * 0.5, 0, 0.5, 1);
        def.index = i;
        config.screens.append(def);
    }
    return config;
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
    const ConfigMigrationHost host = configMigrationHost();
    ConfigMigrationHost failing = host;
    failing.conversionIsDue = [](const QJsonObject& config) {
        // The migration failed on the file without a version.
        return !s_canMigrate && !config.isEmpty() && !config.contains(ConfigDefaults::versionKey());
    };
    setConfigMigrationHost(failing);
    s_canMigrate = false;
    s_hasStep = true;
    return qScopeGuard([host] {
        s_canMigrate = true;
        setConfigMigrationHost(host);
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

constexpr auto kMode = PhosphorZones::AssignmentEntry::Snapping;
const QString kMonitor = QStringLiteral("Acme:DisplayA:1001");

/// One value of config.json and one of rules.json that are not the defaults.
bool changeAndSave(Settings& settings)
{
    settings.setShowOsd(false);
    settings.setDisabledMonitors(kMode, {kMonitor});
    return settings.save() && !settings.showOsd() && settings.disabledMonitors(kMode) == QStringList{kMonitor};
}

bool breakFile(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write("{ broken user edit") > 0;
}

QJsonObject readConfigFile()
{
    QFile file(ConfigDefaults::configFilePath());
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    return QJsonDocument::fromJson(file.readAll()).object();
}

/// Writes a config file that has only @p tabs in the group of the tab indicator.
void writeTabs(const QJsonObject& tabs)
{
    const QString path = ConfigDefaults::configFilePath();
    QVERIFY(QDir().mkpath(QFileInfo(path).path()));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    const QJsonObject root{
        {ConfigDefaults::versionKey(), TestSchemaVersion},
        {QStringLiteral("Scrolling"), QJsonObject{{QStringLiteral("TabIndicator"), tabs}}},
    };
    file.write(QJsonDocument(root).toJson());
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

    /// A split that is saved after a repair of the file keeps the splits of the
    /// repaired file, also when the write fails.
    void splitAfterARepairKeepsTheOthers_data()
    {
        QTest::addColumn<bool>("writable");
        QTest::newRow("written") << true;
        QTest::newRow("not written") << false;
    }

    void splitAfterARepairKeepsTheOthers()
    {
        QFETCH(bool, writable);
        const QString one = QStringLiteral("Acme:DisplayA:1001");
        const QString other = QStringLiteral("Acme:DisplayB:2002");
        const QString path = ConfigDefaults::configFilePath();
        {
            Settings settings;
            QVERIFY(settings.saveVirtualScreenConfig(other, splitOf(other)));
        }
        const auto write = [&path](const QByteArray& text) {
            QFile file(path);
            return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(text) == text.size();
        };
        const QByteArray good = QJsonDocument(readConfigFile()).toJson();
        QVERIFY(write("{ broken"));
        Settings settings;
        QVERIFY(settings.configUnreadable());
        QVERIFY(settings.virtualScreenConfigs().isEmpty());
        QVERIFY(write(good));

        const QString folder = QFileInfo(path).absolutePath();
        const auto restore = qScopeGuard([&folder] {
            QFile::setPermissions(folder, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        });
        if (!writable) {
            QVERIFY(QFile::setPermissions(folder, QFile::ReadOwner | QFile::ExeOwner));
            if (QFileInfo(folder).isWritable()) {
                QSKIP("this user can write to each folder");
            }
        }
        bool toldAboutOne = false;
        connect(&settings, &Settings::virtualScreenConfigsChanged, &settings, [&settings, &one, &toldAboutOne] {
            toldAboutOne = toldAboutOne || settings.virtualScreenConfigs().contains(one);
        });
        QCOMPARE(settings.saveVirtualScreenConfig(one, splitOf(one)), writable);
        QCOMPARE(toldAboutOne, writable);
        QCOMPARE(settings.virtualScreenConfigs().contains(one), writable);
        QVERIFY(settings.virtualScreenConfigs().contains(other));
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

    /// A factory reset takes the disable lists with it.
    void resetTakesEverything()
    {
        Settings settings;
        QVERIFY(changeAndSave(settings));
        QVERIFY(settings.reset());
        QCOMPARE(settings.resetProblem(), Settings::ResetProblem::None);
        QVERIFY(settings.showOsd());
        QVERIFY(settings.disabledMonitors(kMode).isEmpty());
        const Settings again;
        QVERIFY(again.showOsd());
        QVERIFY(again.disabledMonitors(kMode).isEmpty());
    }

    /// With rules.json broken, a factory reset changes nothing: not in memory,
    /// not in config.json, and no listener hears of a change.
    void resetWithBrokenRulesChangesNothing()
    {
        Settings settings;
        QVERIFY(changeAndSave(settings));
        const QJsonObject before = readConfigFile();
        QVERIFY(breakFile(settings.rulesFilePath()));
        QSignalSpy changed(&settings, &Settings::settingsChanged);
        // The first call finds the broken file while it writes, and the second
        // one before it starts.
        for (int i = 0; i < 2; ++i) {
            QVERIFY(!settings.reset());
            QCOMPARE(settings.resetProblem(), Settings::ResetProblem::RulesNotWritten);
            QVERIFY(!settings.showOsd());
            QCOMPARE(settings.disabledMonitors(kMode), QStringList{kMonitor});
            QCOMPARE(readConfigFile(), before);
        }
        QCOMPARE(changed.count(), 0);
        // After the repair, the same reset works.
        QVERIFY(QFile::remove(settings.rulesFilePath()));
        QVERIFY(settings.reset());
        QVERIFY(settings.showOsd());
        QVERIFY(settings.disabledMonitors(kMode).isEmpty());
    }

    /// With config.json broken, the disable lists come back, in memory and in
    /// the file.
    void resetWithBrokenConfigPutsTheRulesBack()
    {
        PhosphorRules::RuleStore store(ConfigDefaults::rulesFilePath());
        Settings settings(&store, nullptr);
        QVERIFY(changeAndSave(settings));
        QVERIFY(breakFile(ConfigDefaults::configFilePath()));
        // Each time that a listener hears of the rules, the settings have their
        // old values, not the ones of the reset that failed.
        QList<bool> showOsd;
        connect(&store, &PhosphorRules::RuleStore::rulesChanged, &store, [&] {
            showOsd.append(settings.showOsd());
        });
        QVERIFY(!settings.reset());
        QCOMPARE(showOsd, QList<bool>({false, false}));
        QCOMPARE(settings.resetProblem(), Settings::ResetProblem::ConfigNotWritten);
        QVERIFY(!settings.showOsd());
        QCOMPARE(settings.disabledMonitors(kMode), QStringList{kMonitor});
        const PhosphorRules::RuleStore stored(settings.rulesFilePath());
        QCOMPARE(stored.count(), 1);
    }

    /// A value that another process just wrote does not survive the reset.
    void resetTakesAConfigValueOfAnotherProcess()
    {
        Settings settings;
        const int threshold = settings.adjacentThreshold();
        QVERIFY(changeAndSave(settings));
        {
            Settings other;
            other.setAdjacentThreshold(threshold + 5);
            QVERIFY(other.save());
        }
        QVERIFY(settings.reset());
        QCOMPARE(settings.adjacentThreshold(), threshold);
        const Settings again;
        QCOMPARE(again.adjacentThreshold(), threshold);
        QVERIFY(again.showOsd());
    }

    /// A reset that fails takes the value of another process from the file, and
    /// tells each kind of listener.
    void failedResetAnnouncesAValueOfAnotherProcess()
    {
        Settings settings;
        const int threshold = settings.adjacentThreshold();
        QVERIFY(changeAndSave(settings));
        {
            Settings other;
            other.setAdjacentThreshold(threshold + 5);
            QVERIFY(other.setHostValue(hostGroup(), hostKey(), true));
            QVERIFY(other.save());
        }
        // A directory in the place of the lock file refuses the write.
        const QString lock = ConfigDefaults::configFilePath() + QStringLiteral(".lock");
        QFile::remove(lock);
        QVERIFY(QDir().mkpath(lock));
        const QSignalSpy thresholds(&settings, &Settings::adjacentThresholdChanged);
        const QSignalSpy values(&settings, &Settings::valueChanged);
        const QSignalSpy hostValues(&settings, &Settings::hostValueChanged);
        const QSignalSpy changed(&settings, &Settings::settingsChanged);
        QVERIFY(!settings.reset());
        QCOMPARE(settings.resetProblem(), Settings::ResetProblem::ConfigNotWritten);
        QCOMPARE(settings.adjacentThreshold(), threshold + 5);
        QCOMPARE(thresholds.count(), 1);
        QCOMPARE(values.count(), 2);
        QCOMPARE(hostValues.count(), 1);
        QCOMPARE(changed.count(), 1);
        QVERIFY(QDir().rmdir(lock));
        QVERIFY(settings.reset());
        QCOMPARE(settings.adjacentThreshold(), threshold);
    }

    /// A reset that fails takes a per-screen value of another process, and the
    /// listener that hears of it finds the unsaved edits in their place.
    void failedResetAnnouncesWithTheEditsBack()
    {
        Settings settings;
        QVERIFY(changeAndSave(settings));
        const int edited = settings.shaderFrameRate() == 45 ? 60 : 45;
        settings.setShaderFrameRate(edited);
        {
            Settings other;
            other.setPerScreenAutotileSetting(kMonitor, QStringLiteral("InnerGap"), 17);
            QVERIFY(other.save());
        }
        const QString lock = ConfigDefaults::configFilePath() + QStringLiteral(".lock");
        QFile::remove(lock);
        QVERIFY(QDir().mkpath(lock));
        QList<int> heard;
        connect(&settings, &Settings::settingsChanged, &settings, [&] {
            heard.append(settings.shaderFrameRate());
        });
        QVERIFY(!settings.reset());
        QCOMPARE(settings.getPerScreenAutotileSettings(kMonitor).value(QStringLiteral("InnerGap")).toInt(), 17);
        QCOMPARE(heard, QList<int>{edited});
        QCOMPARE(settings.shaderFrameRate(), edited);
        QVERIFY(QDir().rmdir(lock));
    }

    /// The per-screen value of the other process and the disable lists that
    /// cannot come back make one settingsChanged. A listener of the rules that
    /// reloads the settings hears of the per-screen value from the reset only.
    void failedResetAnnouncesEachChangeOnce_data()
    {
        QTest::addColumn<bool>("listsLost");
        QTest::newRow("the lists come back") << false;
        QTest::newRow("the lists stay reset") << true;
    }

    void failedResetAnnouncesEachChangeOnce()
    {
        QFETCH(bool, listsLost);
        PhosphorRules::RuleStore store(ConfigDefaults::rulesFilePath());
        Settings settings(&store, nullptr);
        QVERIFY(changeAndSave(settings));
        const QString lock = ConfigDefaults::configFilePath() + QStringLiteral(".lock");
        int calls = 0;
        QList<int> gapsWhenTheRulesAreBack;
        const auto gap = [&settings] {
            return settings.getPerScreenAutotileSettings(kMonitor).value(QStringLiteral("InnerGap")).toInt();
        };
        connect(&store, &PhosphorRules::RuleStore::rulesChanged, &store, [&] {
            if (++calls == 1) {
                Settings other;
                other.setPerScreenAutotileSetting(kMonitor, QStringLiteral("InnerGap"), 17);
                QVERIFY(other.save());
                QFile::remove(lock);
                QVERIFY(QDir().mkpath(lock));
                if (listsLost) {
                    QVERIFY(breakFile(store.filePath()));
                }
                return;
            }
            gapsWhenTheRulesAreBack.append(gap());
            settings.reloadPreservingLocalEdits();
        });
        const QSignalSpy perScreen(&settings, &Settings::perScreenAutotileSettingsChanged);
        const QSignalSpy changed(&settings, &Settings::settingsChanged);
        QVERIFY(!settings.reset());
        QCOMPARE(settings.resetProblem(),
                 listsLost ? Settings::ResetProblem::OnlyDisableLists : Settings::ResetProblem::ConfigNotWritten);
        QCOMPARE(gapsWhenTheRulesAreBack, listsLost ? QList<int>() : QList<int>{17});
        QCOMPARE(gap(), 17);
        QCOMPARE(perScreen.count(), 1);
        QCOMPARE(changed.count(), 1);
        QVERIFY(QDir().rmdir(lock));
    }

    void failedResetPutsTheTabsBack_data()
    {
        QTest::addColumn<bool>("unsaved");
        QTest::newRow("a saved style") << false;
        QTest::newRow("an unsaved style, and another process removes the thickness") << true;
    }

    /// A reset that fails puts the style of the tabs back with its thickness and
    /// its radius, and tells each value that moved once.
    void failedResetPutsTheTabsBack()
    {
        QFETCH(bool, unsaved);
        const int chips = ConfigDefaults::scrollingTabIndicatorStyleChips();
        const int bar = ConfigDefaults::scrollingTabIndicatorStyleBar();
        const QString group = ConfigDefaults::scrollingTabIndicatorGroup();
        writeTabs(unsaved ? QJsonObject{{QStringLiteral("Style"), bar}, {QStringLiteral("Width"), 40}}
                          : QJsonObject{{QStringLiteral("Style"), chips}});
        Settings settings;
        if (unsaved) {
            settings.setScrollingTabIndicatorStyle(chips);
            QCOMPARE(settings.scrollingTabIndicatorWidth(), 40);
            writeTabs({{QStringLiteral("Style"), bar}});
        }
        const QString lock = ConfigDefaults::configFilePath() + QStringLiteral(".lock");
        QFile::remove(lock);
        QVERIFY(QDir().mkpath(lock));
        const QSignalSpy style(&settings, &Settings::scrollingTabIndicatorStyleChanged);
        const QSignalSpy width(&settings, &Settings::scrollingTabIndicatorWidthChanged);
        const QSignalSpy radius(&settings, &Settings::scrollingTabIndicatorCornerRadiusChanged);
        const QSignalSpy changed(&settings, &Settings::settingsChanged);
        QStringList told;
        connect(&settings, &Settings::valueChanged, &settings, [&](const QString& inGroup, const QString& key) {
            QCOMPARE(inGroup, group);
            // Each listener finds the style, the thickness and the radius of the end.
            QCOMPARE(settings.scrollingTabIndicatorStyle(), chips);
            QCOMPARE(settings.scrollingTabIndicatorWidth(), 28);
            QCOMPARE(settings.scrollingTabIndicatorCornerRadius(), 6);
            told.append(key);
        });
        QVERIFY(!settings.reset());
        QVERIFY(QDir().rmdir(lock));
        QCOMPARE(settings.resetProblem(), Settings::ResetProblem::ConfigNotWritten);
        QCOMPARE(settings.scrollingTabIndicatorStyle(), chips);
        QCOMPARE(settings.scrollingTabIndicatorWidth(), 28);
        QCOMPARE(settings.scrollingTabIndicatorCornerRadius(), 6);
        const int moved = unsaved ? 1 : 0;
        QCOMPARE(style.count(), 0);
        QCOMPARE(width.count(), moved);
        QCOMPARE(radius.count(), 0);
        QCOMPARE(changed.count(), moved);
        QCOMPARE(told, unsaved ? QStringList{ConfigDefaults::widthKey()} : QStringList());
    }

    void reloadDuringAResetKeepsTheTabsTogether_data()
    {
        QTest::addColumn<bool>("refused");
        QTest::newRow("the reset works") << false;
        QTest::newRow("the reset fails") << true;
    }

    /// Another process changes the style between the two files of the reset, and
    /// a listener of the rules reloads. Each listener of the thickness finds the
    /// style and the radius that belong to it.
    void reloadDuringAResetKeepsTheTabsTogether()
    {
        QFETCH(bool, refused);
        const int chips = ConfigDefaults::scrollingTabIndicatorStyleChips();
        const int bar = ConfigDefaults::scrollingTabIndicatorStyleBar();
        PhosphorRules::RuleStore store(ConfigDefaults::rulesFilePath());
        Settings settings(&store, nullptr);
        QVERIFY(changeAndSave(settings));
        QCOMPARE(settings.scrollingTabIndicatorWidth(), 4);
        const QString lock = ConfigDefaults::configFilePath() + QStringLiteral(".lock");
        int calls = 0;
        connect(&store, &PhosphorRules::RuleStore::rulesChanged, &store, [&] {
            if (++calls == 1) {
                writeTabs({{QStringLiteral("Style"), chips}});
                if (refused) {
                    QFile::remove(lock);
                    QVERIFY(QDir().mkpath(lock));
                }
            }
            settings.reloadPreservingLocalEdits();
        });
        using Tabs = std::array<int, 3>;
        const auto tabs = [&settings] {
            return Tabs{settings.scrollingTabIndicatorStyle(), settings.scrollingTabIndicatorWidth(),
                        settings.scrollingTabIndicatorCornerRadius()};
        };
        const Tabs ofChips{chips, 28, 6};
        const Tabs ofBar{bar, 4, 2};
        QList<Tabs> heard;
        connect(&settings, &Settings::scrollingTabIndicatorWidthChanged, &settings, [&] {
            heard.append(tabs());
        });
        const QSignalSpy radius(&settings, &Settings::scrollingTabIndicatorCornerRadiusChanged);
        QCOMPARE(settings.reset(), !refused);
        if (refused) {
            QVERIFY(QDir().rmdir(lock));
        }
        QCOMPARE(tabs(), refused ? ofChips : ofBar);
        QCOMPARE(heard, refused ? QList<Tabs>{ofChips} : (QList<Tabs>{ofChips, ofBar}));
        QCOMPARE(radius.count(), heard.size());
    }

    /// The file has a proportion with the kind of a fixed width, and an unsaved
    /// edit makes the same value right. A reset that fails keeps the edit.
    void failedResetKeepsAColumnWidth()
    {
        constexpr double Width = 0.7;
        {
            Settings seed;
            seed.setScrollingDefaultColumnWidthKind(ConfigDefaults::scrollingWidthKindFixed());
            seed.setScrollingDefaultColumnWidthValue(800);
            QVERIFY(seed.save());
        }
        QJsonObject root = readConfigFile();
        QJsonObject group = root.value(ConfigDefaults::scrollingGroup()).toObject();
        QVERIFY(group.contains(ConfigDefaults::defaultColumnWidthValueKey()));
        group.insert(ConfigDefaults::defaultColumnWidthValueKey(), Width);
        root.insert(ConfigDefaults::scrollingGroup(), group);
        QFile file(ConfigDefaults::configFilePath());
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QVERIFY(file.write(QJsonDocument(root).toJson()) > 0);
        file.close();

        Settings settings;
        QCOMPARE_GT(settings.scrollingDefaultColumnWidthValue(), 1.0);
        settings.setScrollingDefaultColumnWidthKind(ConfigDefaults::scrollingWidthKindProportion());
        settings.setScrollingDefaultColumnWidthValue(Width);
        const QString lock = ConfigDefaults::configFilePath() + QStringLiteral(".lock");
        QFile::remove(lock);
        QVERIFY(QDir().mkpath(lock));
        QVERIFY(!settings.reset());
        QVERIFY(QDir().rmdir(lock));
        QCOMPARE(settings.scrollingDefaultColumnWidthKind(), ConfigDefaults::scrollingWidthKindProportion());
        QCOMPARE(settings.scrollingDefaultColumnWidthValue(), Width);
    }

    void anUnsavedColumnWidthStaysInAPage_data()
    {
        QTest::addColumn<bool>("reset");
        QTest::newRow("a reload") << false;
        QTest::newRow("a reset that fails") << true;
    }

    /// The file has the kind of a fixed width with no width, so each read
    /// repairs the width. A page keeps the last value that it heard, and that
    /// is the unsaved one. No value moved, so nobody hears a thing.
    void anUnsavedColumnWidthStaysInAPage()
    {
        QFETCH(bool, reset);
        const QString path = ConfigDefaults::configFilePath();
        QVERIFY(QDir().mkpath(QFileInfo(path).path()));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        const QJsonObject root{
            {ConfigDefaults::versionKey(), TestSchemaVersion},
            {ConfigDefaults::scrollingGroup(),
             QJsonObject{{ConfigDefaults::defaultColumnWidthKindKey(), ConfigDefaults::scrollingWidthKindFixed()}}},
        };
        QVERIFY(file.write(QJsonDocument(root).toJson()) > 0);
        file.close();

        Settings settings;
        QCOMPARE_GT(settings.scrollingDefaultColumnWidthValue(), 1.0);
        const QString group = ConfigDefaults::scrollingGroup();
        const QString key = ConfigDefaults::defaultColumnWidthValueKey();
        double page = 0.0;
        connect(&settings, &Settings::valueChanged, &settings, [&](const QString& ofGroup, const QString& ofKey) {
            if (ofGroup == group && ofKey == key) {
                page = settings.value(group, key).toDouble();
            }
        });
        settings.setScrollingDefaultColumnWidthValue(900);
        QCOMPARE(page, 900.0);
        const QSignalSpy values(&settings, &Settings::valueChanged);
        if (reset) {
            const QString lock = path + QStringLiteral(".lock");
            QFile::remove(lock);
            QVERIFY(QDir().mkpath(lock));
            QVERIFY(!settings.reset());
            QVERIFY(QDir().rmdir(lock));
        } else {
            settings.reloadPreservingLocalEdits();
        }
        QCOMPARE(settings.scrollingDefaultColumnWidthValue(), 900.0);
        QCOMPARE(page, 900.0);
        QCOMPARE(values.count(), 0);
    }

    /// The user types the number that the style has. The number on the page
    /// stays, but it is an edit now. A client that writes back the numbers that
    /// it read makes no edit.
    void theNumberOfTheStyleIsAnEdit()
    {
        const QString group = ConfigDefaults::scrollingTabIndicatorGroup();
        const QString key = ConfigDefaults::widthKey();
        writeTabs({{QStringLiteral("Style"), ConfigDefaults::scrollingTabIndicatorStyleChips()}});
        Settings settings;
        {
            SettingsService service(&settings);
            const QString property = QStringLiteral("scrollingTabIndicatorWidth");
            QVERIFY(service.setSettings({{property, 28}}));
            QVERIFY(!settings.isKeyModified(group, key));
            QVERIFY(service.setSettings({{property, 30}}));
            QCOMPARE(settings.scrollingTabIndicatorWidth(), 30);
            settings.resetKeys({{group, key}});
            QVERIFY(settings.save());
        }
        const QSignalSpy changed(&settings, &Settings::settingsChanged);
        QVERIFY(settings.setValue(group, key, 28));
        QVERIFY(settings.isKeyModified(group, key));
        QCOMPARE(changed.count(), 1);
        settings.resetKeys({{group, key}});
        QVERIFY(!settings.isKeyModified(group, key));
        QCOMPARE(changed.count(), 2);
        // A discard of the whole file tells it too.
        QVERIFY(settings.setValue(group, key, 28));
        settings.load();
        QCOMPARE(changed.count(), 4);
    }

    /// A batch with a style and its numbers. The numbers are the ones of the
    /// client, also when they are those of the old style, and a client that
    /// writes back what it read leaves them to the style.
    void aBatchKeepsItsNumbersWithANewStyle_data()
    {
        QTest::addColumn<int>("from");
        QTest::addColumn<int>("to");
        QTest::newRow("bar to chips") << ConfigDefaults::scrollingTabIndicatorStyleBar()
                                      << ConfigDefaults::scrollingTabIndicatorStyleChips();
        QTest::newRow("chips to bar") << ConfigDefaults::scrollingTabIndicatorStyleChips()
                                      << ConfigDefaults::scrollingTabIndicatorStyleBar();
    }
    void aBatchKeepsItsNumbersWithANewStyle()
    {
        QFETCH(int, from);
        QFETCH(int, to);
        const QString group = ConfigDefaults::scrollingTabIndicatorGroup();
        const QString style = QStringLiteral("scrollingTabIndicatorStyle");
        const QString width = QStringLiteral("scrollingTabIndicatorWidth");
        const QString radius = QStringLiteral("scrollingTabIndicatorCornerRadius");
        writeTabs({{QStringLiteral("Style"), from}});
        Settings settings;
        SettingsService service(&settings);
        const int oldWidth = settings.scrollingTabIndicatorWidth();
        const int oldRadius = settings.scrollingTabIndicatorCornerRadius();
        const QVariantMap before{{style, from}, {width, oldWidth}, {radius, oldRadius}};

        QVERIFY(service.setSettings({{style, to}}));
        QVERIFY(settings.scrollingTabIndicatorWidth() != oldWidth);
        QVERIFY(settings.scrollingTabIndicatorCornerRadius() != oldRadius);
        QVERIFY(service.setSettings(before));
        const QJsonObject stored = readConfigFile()
                                       .value(QStringLiteral("Scrolling"))
                                       .toObject()
                                       .value(QStringLiteral("TabIndicator"))
                                       .toObject();
        // A save leaves out a value that is the default.
        QCOMPARE(stored.value(QStringLiteral("Style")).toInt(ConfigDefaults::scrollingTabIndicatorStyle()), from);
        QCOMPARE(stored.value(QStringLiteral("Width")).toInt(0), 0);
        QCOMPARE(stored.value(QStringLiteral("CornerRadius")).toInt(-2), -2);
        QCOMPARE(settings.scrollingTabIndicatorWidth(), oldWidth);
        QCOMPARE(settings.scrollingTabIndicatorCornerRadius(), oldRadius);
        QCOMPARE(settings.value(group, ConfigDefaults::styleKey()).toInt(), from);
        QVERIFY(service.setSettings({{style, to}}));
        QVERIFY2(settings.scrollingTabIndicatorWidth() != oldWidth, "the numbers follow the style again");
        QVERIFY(service.setSettings({{style, from}}));

        QVERIFY(service.setSettings({{style, to}, {width, oldWidth}, {radius, oldRadius}}));
        QCOMPARE(settings.scrollingTabIndicatorStyle(), to);
        QCOMPARE(settings.scrollingTabIndicatorWidth(), oldWidth);
        QCOMPARE(settings.scrollingTabIndicatorCornerRadius(), oldRadius);
    }

    /// A listener of any value finds the style with its own thickness.
    void aNewStyleComesWithItsNumbers()
    {
        const int chips = ConfigDefaults::scrollingTabIndicatorStyleChips();
        writeTabs(
            {{QStringLiteral("Style"), chips}, {QStringLiteral("Width"), 28}, {QStringLiteral("CornerRadius"), 6}});
        Settings settings;
        QStringList told;
        connect(&settings, &Settings::valueChanged, &settings, [&](const QString&, const QString& key) {
            QCOMPARE(settings.scrollingTabIndicatorWidth(), 4);
            QCOMPARE(settings.scrollingTabIndicatorCornerRadius(), 2);
            told.append(key);
        });
        settings.setScrollingTabIndicatorStyle(ConfigDefaults::scrollingTabIndicatorStyleBar());
        QCOMPARE(
            told,
            (QStringList{ConfigDefaults::styleKey(), ConfigDefaults::widthKey(), ConfigDefaults::cornerRadiusKey()}));
    }

    void resetWithAReloadInTheMiddle_data()
    {
        QTest::addColumn<bool>("reloaded");
        QTest::addColumn<bool>("broken");
        QTest::newRow("no reload") << false << false;
        QTest::newRow("a reload") << true << false;
        QTest::newRow("a reload, then config.json breaks") << true << true;
    }

    /// Another process writes config.json between the two files of the reset.
    /// The reset takes that value too. The rows with a reload by a listener of
    /// the rules guard the place where the reset reads the file again: it still
    /// does everything or nothing, and keeps the unsaved edits when it fails.
    void resetWithAReloadInTheMiddle()
    {
        QFETCH(bool, reloaded);
        QFETCH(bool, broken);
        PhosphorRules::RuleStore store(ConfigDefaults::rulesFilePath());
        Settings settings(&store, nullptr);
        const int threshold = settings.adjacentThreshold();
        const int rate = settings.shaderFrameRate();
        QVERIFY(changeAndSave(settings));
        const int edited = rate == 45 ? 60 : 45;
        settings.setShaderFrameRate(edited);
        int calls = 0;
        connect(&store, &PhosphorRules::RuleStore::rulesChanged, &store, [&] {
            if (++calls == 1) {
                Settings other;
                other.setAdjacentThreshold(threshold + 5);
                QVERIFY(other.save());
                if (reloaded) {
                    settings.reloadPreservingLocalEdits();
                    QCOMPARE(settings.adjacentThreshold(), threshold + 5);
                }
                if (broken) {
                    QVERIFY(breakFile(ConfigDefaults::configFilePath()));
                }
                return;
            }
            settings.reloadPreservingLocalEdits();
        });
        // Each listener hears of the value of the other process, and that it is
        // gone again.
        const QSignalSpy thresholds(&settings, &Settings::adjacentThresholdChanged);
        QCOMPARE(settings.reset(), !broken);
        QCOMPARE(calls, broken ? 2 : 1);
        QCOMPARE(thresholds.count(), broken ? 1 : (reloaded ? 2 : 0));
        if (broken) {
            QCOMPARE(settings.resetProblem(), Settings::ResetProblem::ConfigNotWritten);
            QVERIFY(!settings.showOsd());
            QCOMPARE(settings.shaderFrameRate(), edited);
            QCOMPARE(settings.adjacentThreshold(), threshold + 5);
            QCOMPARE(settings.disabledMonitors(kMode), QStringList{kMonitor});
            return;
        }
        for (const bool fresh : {false, true}) {
            const Settings again;
            const Settings& checked = fresh ? again : settings;
            QVERIFY(checked.showOsd());
            QCOMPARE(checked.adjacentThreshold(), threshold);
            QCOMPARE(checked.shaderFrameRate(), rate);
            QVERIFY(checked.disabledMonitors(kMode).isEmpty());
        }
    }

    /// When the disable lists cannot come back either, the result says so and
    /// the listeners hear of the lists.
    void resetThatCannotPutTheRulesBackSaysSo()
    {
        PhosphorRules::RuleStore store(ConfigDefaults::rulesFilePath());
        Settings settings(&store, nullptr);
        QVERIFY(changeAndSave(settings));
        QVERIFY(breakFile(ConfigDefaults::configFilePath()));
        QMetaObject::Connection connection;
        connection = connect(&store, &PhosphorRules::RuleStore::rulesChanged, &store, [&] {
            disconnect(connection);
            QVERIFY(breakFile(store.filePath()));
        });
        QSignalSpy lists(&settings, &Settings::disabledMonitorsChanged);
        const QSignalSpy changed(&settings, &Settings::settingsChanged);
        QVERIFY(!settings.reset());
        QCOMPARE(changed.count(), 1);
        QCOMPARE(settings.resetProblem(), Settings::ResetProblem::OnlyDisableLists);
        QVERIFY(!settings.showOsd());
        QVERIFY(settings.disabledMonitors(kMode).isEmpty());
        QCOMPARE(lists.count(), 1);
    }

    /// A disable list that cannot be written stays as it was.
    void disableListWithBrokenRulesStays()
    {
        Settings settings;
        QVERIFY(changeAndSave(settings));
        QVERIFY(breakFile(settings.rulesFilePath()));
        QSignalSpy lists(&settings, &Settings::disabledMonitorsChanged);
        QVERIFY(!settings.setDisabledMonitors(kMode, {}));
        QVERIFY(!settings.setDisabledDesktops(kMode, {kMonitor + QStringLiteral("/2")}));
        QVERIFY(!settings.setDisabledActivities(kMode, {kMonitor + QStringLiteral("/work")}));
        QCOMPARE(settings.disabledMonitors(kMode), QStringList{kMonitor});
        QVERIFY(settings.disabledDesktops(kMode).isEmpty());
        QVERIFY(settings.disabledActivities(kMode).isEmpty());
        QCOMPARE(lists.count(), 0);

        // A client of the service gets the same answer.
        SettingsService service(&settings);
        const QString key = QStringLiteral("snappingDisabledMonitors");
        QVERIFY(!service.setSetting(key, QStringList()));
        QVERIFY(QFile::remove(settings.rulesFilePath()));
        settings.load();
        QVERIFY(service.setSetting(key, QStringList()));
        QVERIFY(settings.disabledMonitors(kMode).isEmpty());
    }

    /// Nothing reads the repaired file here, as in a host that holds the reload. The next list must still be written.
    void disableListAfterARepairIsWritten()
    {
        const QString desktop = kMonitor + QStringLiteral("/2");
        Settings settings;
        QVERIFY(changeAndSave(settings));
        QFile file(settings.rulesFilePath());
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray good = file.readAll();
        file.close();
        const auto repair = [&](const QByteArray& text) {
            return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(text) == text.size()
                && (file.close(), true);
        };
        QVERIFY(breakFile(settings.rulesFilePath()));
        QVERIFY(!settings.setDisabledDesktops(kMode, {desktop}));
        QVERIFY(repair(good));
        QVERIFY(settings.setDisabledDesktops(kMode, {desktop}));
        QCOMPARE(settings.disabledDesktops(kMode), QStringList{desktop});
        QCOMPARE(settings.disabledMonitors(kMode), QStringList{kMonitor});
        QCOMPARE(Settings().disabledDesktops(kMode), QStringList{desktop});

        // The repaired file has no list of monitors any more. The listeners hear of that too.
        QVERIFY(breakFile(settings.rulesFilePath()));
        QVERIFY(!settings.setDisabledDesktops(kMode, {}));
        QVERIFY(PhosphorRules::RuleSet().saveToFile(settings.rulesFilePath()));
        const QSignalSpy monitors(&settings, &Settings::disabledMonitorsChanged);
        const QSignalSpy desktops(&settings, &Settings::disabledDesktopsChanged);
        QVERIFY(settings.setDisabledDesktops(kMode, {}));
        QVERIFY(settings.disabledMonitors(kMode).isEmpty());
        QVERIFY(settings.disabledDesktops(kMode).isEmpty());
        QCOMPARE(monitors.count(), 1);
        QCOMPARE(desktops.count(), 1);
    }

    /// The user changes the list while repairing the file. The next change of the runtime must keep that.
    void disableListAfterARepairKeepsTheEditsOfTheFile()
    {
        const auto desktop = [](int number) {
            return kMonitor + QLatin1Char('/') + QString::number(number);
        };
        Settings settings;
        QVERIFY(settings.setDisabledDesktops(kMode, {desktop(1), desktop(2)}));
        QVERIFY(breakFile(settings.rulesFilePath()));
        QVERIFY(!settings.setDisabledDesktops(kMode, {}));
        QVERIFY(QFile::remove(settings.rulesFilePath()));
        {
            // The file loses entry 1 and gets entry 3.
            Settings other;
            QVERIFY(other.setDisabledDesktops(kMode, {desktop(2), desktop(3)}));
        }
        QStringList list = settings.disabledDesktops(kMode);
        QCOMPARE(list.size(), 2);
        list.append(desktop(4));
        QVERIFY(settings.setDisabledDesktops(kMode, list));
        QStringList result = Settings().disabledDesktops(kMode);
        result.sort();
        QCOMPARE(result, (QStringList{desktop(2), desktop(3), desktop(4)}));
    }

    /// A screen rename moves the rules in memory. A write in that time must not load the file with the old screen.
    void disableListDuringAScreenRenameDoesNotLoad()
    {
        Settings settings;
        QVERIFY(changeAndSave(settings));
        QVERIFY(breakFile(settings.rulesFilePath()));
        QVERIFY(!settings.setDisabledMonitors(kMode, {}));
        QVERIFY(PhosphorRules::RuleSet().saveToFile(settings.rulesFilePath()));
        QSignalSpy changed(&settings, &Settings::settingsChanged);
        settings.beginScreenRename();
        QVERIFY(!settings.setDisabledDesktops(kMode, {kMonitor + QStringLiteral("/2")}));
        QCOMPARE(settings.disabledMonitors(kMode), QStringList{kMonitor});
        QCOMPARE(changed.count(), 0);
        settings.endScreenRename();
        QVERIFY(settings.setDisabledDesktops(kMode, {kMonitor + QStringLiteral("/2")}));
        QVERIFY(settings.disabledMonitors(kMode).isEmpty());
    }

    /// The broken file stops the reset also when no disable rule is in memory.
    void resetWithBrokenRulesAndNoListChangesNothing()
    {
        Settings settings;
        settings.setShowOsd(false);
        QVERIFY(settings.save());
        QVERIFY(breakFile(settings.rulesFilePath()));
        QVERIFY(!settings.reset());
        QCOMPARE(settings.resetProblem(), Settings::ResetProblem::RulesNotWritten);
        QVERIFY(!settings.showOsd());
    }

    /// Another process wrote a list, and this one did not read it yet.
    void resetTakesAListOfAnotherProcess()
    {
        PhosphorRules::RuleStore store(ConfigDefaults::rulesFilePath());
        Settings settings(&store, nullptr);
        {
            Settings other;
            QVERIFY(changeAndSave(other));
        }
        QVERIFY(settings.disabledMonitors(kMode).isEmpty());
        QVERIFY(settings.reset());
        QVERIFY(settings.disabledMonitors(kMode).isEmpty());
        const Settings again;
        QVERIFY(again.disabledMonitors(kMode).isEmpty());
    }

    /// A rule whose save was refused, for a file that can be read, is still in
    /// memory only. The reset reads the file again and must not lose the rule.
    void resetKeepsARuleOfARefusedSave()
    {
        PhosphorRules::RuleStore store(ConfigDefaults::rulesFilePath());
        Settings settings(&store, nullptr);
        QVERIFY(changeAndSave(settings));
        PhosphorRules::Rule rule;
        rule.id = QUuid::createUuid();
        rule.name = QStringLiteral("Keep me");
        PhosphorRules::RuleAction action;
        action.type = QString(PhosphorEngineRules::ActionType::LockContext);
        action.params.insert(QString(PhosphorEngineRules::ActionParam::Value), true);
        rule.actions.append(action);
        // A directory in the place of the lock file refuses each save.
        const QString lock = store.filePath() + QStringLiteral(".lock");
        QFile::remove(lock);
        QVERIFY(QDir().mkpath(lock));
        QVERIFY(!store.addRule(rule));
        QVERIFY(store.contains(rule.id));
        QVERIFY(!store.loadFailed());
        QVERIFY(QDir().rmdir(lock));

        QVERIFY(settings.reset());
        QVERIFY(settings.disabledMonitors(kMode).isEmpty());
        const PhosphorRules::RuleStore stored(store.filePath());
        QCOMPARE(stored.count(), 1);
        QVERIFY(stored.contains(rule.id));
    }

    /// The reset loads the repaired file first. Its lists are news too.
    void resetAfterARepairAnnouncesTheLists()
    {
        Settings settings;
        QVERIFY(changeAndSave(settings));
        QVERIFY(breakFile(settings.rulesFilePath()));
        QVERIFY(!settings.reset());
        PhosphorRules::RuleSet empty;
        QVERIFY(empty.saveToFile(settings.rulesFilePath()));
        QSignalSpy lists(&settings, &Settings::disabledMonitorsChanged);
        QVERIFY(settings.reset());
        QVERIFY(settings.disabledMonitors(kMode).isEmpty());
        QCOMPARE(lists.count(), 1);
    }

    /// The switch for the displays is on by default. The model does not read the
    /// removed style of the displays, which the migration of a host moves to the
    /// switch.
    void theSwitchForTheDisplaysIsSaved()
    {
        QDir().mkpath(QFileInfo(ConfigDefaults::configFilePath()).path());
        QFile file(ConfigDefaults::configFilePath());
        QVERIFY(file.open(QIODevice::WriteOnly));
        const QJsonObject effects{{QStringLiteral("OsdStyle"), 0}};
        file.write(
            QJsonDocument(QJsonObject{{ConfigDefaults::versionKey(), TestSchemaVersion},
                                      {QStringLiteral("Snapping"), QJsonObject{{QStringLiteral("Effects"), effects}}}})
                .toJson());
        file.close();

        {
            Settings settings;
            QVERIFY(settings.showOsd());
            QSignalSpy changed(&settings, &Settings::showOsdChanged);
            settings.setShowOsd(false);
            QCOMPARE(changed.count(), 1);
            settings.save();
        }
        QVERIFY(!Settings().showOsd());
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

    /// The shipped tabs are those of the design system: 4 px between them, and
    /// round ends on a bar that is 4 px thick.
    void tabIndicatorDefaultsAreThoseOfTheDesignSystem()
    {
        Settings settings;
        QCOMPARE(settings.scrollingTabIndicatorStyle(), ConfigDefaults::scrollingTabIndicatorStyleBar());
        QCOMPARE(settings.scrollingTabIndicatorWidth(), 4);
        QCOMPARE(settings.scrollingTabIndicatorGapsBetweenTabs(), 4);
        QCOMPARE(settings.scrollingTabIndicatorCornerRadius(), 2);
    }

    /// The radius follows the style as the thickness does, and a listener gets
    /// one settingsChanged with every value in place.
    void tabIndicatorStyleMovesTheRadiusOfTheOtherStyle()
    {
        Settings settings;
        QSignalSpy all(&settings, &Settings::settingsChanged);
        QSignalSpy radius(&settings, &Settings::scrollingTabIndicatorCornerRadiusChanged);
        QSignalSpy width(&settings, &Settings::scrollingTabIndicatorWidthChanged);
        int radiusAtStyle = -2;
        int widthAtStyle = -2;
        connect(&settings, &Settings::scrollingTabIndicatorStyleChanged, this, [&] {
            radiusAtStyle = settings.scrollingTabIndicatorCornerRadius();
            widthAtStyle = settings.scrollingTabIndicatorWidth();
        });

        settings.setScrollingTabIndicatorStyle(ConfigDefaults::scrollingTabIndicatorStyleChips());
        QCOMPARE(settings.scrollingTabIndicatorCornerRadius(), 6);
        QCOMPARE(settings.scrollingTabIndicatorWidth(), 28);
        QCOMPARE(settings.scrollingTabIndicatorGapsBetweenTabs(), 4);
        QCOMPARE(radiusAtStyle, 6);
        QCOMPARE(widthAtStyle, 28);
        QCOMPARE(radius.count(), 1);
        QCOMPARE(width.count(), 1);
        QCOMPARE(all.count(), 1);

        settings.setScrollingTabIndicatorStyle(ConfigDefaults::scrollingTabIndicatorStyleBar());
        QCOMPARE(settings.scrollingTabIndicatorCornerRadius(), 2);
        QCOMPARE(settings.scrollingTabIndicatorWidth(), 4);
        QCOMPARE(all.count(), 2);
    }

    /// A config file with only a style gets the thickness and the radius of that
    /// style, at the start and when a program reloads the file.
    void aStyleInTheFileBringsItsThicknessAndRadius()
    {
        const QString group = ConfigDefaults::scrollingTabIndicatorGroup();
        writeTabs({{QStringLiteral("Style"), 0}});
        Settings settings;
        QCOMPARE(settings.scrollingTabIndicatorWidth(), 28);
        QCOMPARE(settings.scrollingTabIndicatorCornerRadius(), 6);
        // The pages read the same numbers.
        QCOMPARE(settings.value(group, ConfigDefaults::widthKey()).toInt(), 28);
        QCOMPARE(settings.value(group, ConfigDefaults::cornerRadiusKey()).toInt(), 6);

        QSignalSpy width(&settings, &Settings::scrollingTabIndicatorWidthChanged);
        QSignalSpy radius(&settings, &Settings::scrollingTabIndicatorCornerRadiusChanged);
        QSignalSpy values(&settings, &Settings::valueChanged);
        const auto told = [&](const QString& key) {
            return std::count_if(values.cbegin(), values.cend(), [&](const QList<QVariant>& args) {
                return args.at(0).toString() == group && args.at(1).toString() == key;
            });
        };
        writeTabs({{QStringLiteral("Style"), 1}});
        settings.load();
        QCOMPARE(settings.scrollingTabIndicatorWidth(), 4);
        QCOMPARE(settings.scrollingTabIndicatorCornerRadius(), 2);
        QCOMPARE(width.count(), 1);
        QCOMPARE(radius.count(), 1);
        QCOMPARE(told(ConfigDefaults::widthKey()), 1);
        QCOMPARE(told(ConfigDefaults::cornerRadiusKey()), 1);

        // The numbers of the file win, also those of the other style.
        writeTabs({{QStringLiteral("Style"), 0}, {QStringLiteral("Width"), 4}, {QStringLiteral("CornerRadius"), 2}});
        settings.load();
        QCOMPARE(settings.scrollingTabIndicatorWidth(), 4);
        QCOMPARE(settings.scrollingTabIndicatorCornerRadius(), 2);
        QVERIFY(settings.save());
        Settings again;
        QCOMPARE(again.scrollingTabIndicatorWidth(), 4);
        QCOMPARE(again.scrollingTabIndicatorCornerRadius(), 2);
    }

    /// The runtime reloads the file while the user edits. The numbers follow the
    /// style that counts: the one of the file, or the one that the user did not
    /// save yet.
    void aReloadBesideEditsKeepsTheNumbersOfTheStyle()
    {
        const int chips = ConfigDefaults::scrollingTabIndicatorStyleChips();
        const int bar = ConfigDefaults::scrollingTabIndicatorStyleBar();
        writeTabs({{QStringLiteral("Style"), bar}});
        Settings settings;
        QCOMPARE(settings.scrollingTabIndicatorWidth(), 4);

        QSignalSpy width(&settings, &Settings::scrollingTabIndicatorWidthChanged);
        writeTabs({{QStringLiteral("Style"), chips}});
        settings.reloadPreservingLocalEdits();
        QCOMPARE(settings.scrollingTabIndicatorWidth(), 28);
        QCOMPARE(settings.scrollingTabIndicatorCornerRadius(), 6);
        QCOMPARE(width.count(), 1);

        writeTabs({{QStringLiteral("Style"), bar}});
        QVERIFY(settings.adoptExternalChanges());
        QCOMPARE(settings.scrollingTabIndicatorWidth(), 4);
        QCOMPARE(settings.scrollingTabIndicatorCornerRadius(), 2);
        QCOMPARE(width.count(), 2);

        // The style that the user did not save wins over the file, and the gap of the file comes in.
        settings.setScrollingTabIndicatorStyle(chips);
        writeTabs({{QStringLiteral("Style"), bar}, {QStringLiteral("GapsBetweenTabs"), 9}});
        settings.reloadPreservingLocalEdits();
        QCOMPARE(settings.scrollingTabIndicatorGapsBetweenTabs(), 9);
        QCOMPARE(settings.scrollingTabIndicatorStyle(), chips);
        QCOMPARE(settings.scrollingTabIndicatorWidth(), 28);
        QCOMPARE(settings.scrollingTabIndicatorCornerRadius(), 6);
    }

    /// An older version stored the numbers of the chips with the style. A file
    /// cannot tell them from numbers that the user chose, so they stay until a
    /// reset, or until the user leaves chips in the settings.
    void theStoredNumbersOfAnOlderVersionStay()
    {
        const int bar = ConfigDefaults::scrollingTabIndicatorStyleBar();
        const QJsonObject old{{QStringLiteral("Style"), bar},
                              {QStringLiteral("Width"), 28},
                              {QStringLiteral("CornerRadius"), 6}};
        const QString group = ConfigDefaults::scrollingTabIndicatorGroup();
        writeTabs(old);
        Settings settings;
        QCOMPARE(settings.scrollingTabIndicatorWidth(), 28);
        settings.setScrollingTabIndicatorStyle(ConfigDefaults::scrollingTabIndicatorStyleChips());
        QVERIFY(settings.isKeyModified(group, ConfigDefaults::styleKey()));
        QVERIFY(!settings.isKeyModified(group, ConfigDefaults::widthKey()));
        settings.setScrollingTabIndicatorStyle(bar);
        QCOMPARE(settings.scrollingTabIndicatorWidth(), 4);
        QCOMPARE(settings.scrollingTabIndicatorCornerRadius(), 2);
        settings.load();
        QCOMPARE(settings.scrollingTabIndicatorWidth(), 28);
        settings.resetKeys({{group, ConfigDefaults::widthKey()}, {group, ConfigDefaults::cornerRadiusKey()}});
        QCOMPARE(settings.scrollingTabIndicatorWidth(), 4);
        QCOMPARE(settings.scrollingTabIndicatorCornerRadius(), 2);
    }

    /// The user selects chips in the settings and saves. The next start has the
    /// thickness and the radius of chips, and so does a reset of the two.
    void aStyleOfTheSettingsBringsItsThicknessAndRadius()
    {
        {
            Settings settings;
            settings.setScrollingTabIndicatorStyle(ConfigDefaults::scrollingTabIndicatorStyleChips());
            QVERIFY(settings.save());
        }
        Settings settings;
        QCOMPARE(settings.scrollingTabIndicatorWidth(), 28);
        QCOMPARE(settings.scrollingTabIndicatorCornerRadius(), 6);
        const QString group = ConfigDefaults::scrollingTabIndicatorGroup();

        QSignalSpy width(&settings, &Settings::scrollingTabIndicatorWidthChanged);
        settings.setScrollingTabIndicatorWidth(28);
        QCOMPARE(width.count(), 0);
        settings.setScrollingTabIndicatorWidth(40);
        settings.setScrollingTabIndicatorCornerRadius(2);
        QCOMPARE(width.count(), 1);
        settings.resetKeys({{group, ConfigDefaults::widthKey()}, {group, ConfigDefaults::cornerRadiusKey()}});
        QCOMPARE(width.count(), 2);
        QCOMPARE(settings.scrollingTabIndicatorWidth(), 28);
        QCOMPARE(settings.scrollingTabIndicatorCornerRadius(), 6);

        // A write of the style by its key brings them too.
        QVERIFY(settings.setValue(group, ConfigDefaults::styleKey(), ConfigDefaults::scrollingTabIndicatorStyleBar()));
        QCOMPARE(settings.scrollingTabIndicatorWidth(), 4);
        QCOMPARE(width.count(), 3);

        // A property has no value for "of the style".
        settings.setScrollingTabIndicatorWidth(0);
        QCOMPARE(settings.scrollingTabIndicatorWidth(), 1);
        settings.setScrollingTabIndicatorCornerRadius(-9);
        QCOMPARE(settings.scrollingTabIndicatorCornerRadius(), ConfigDefaults::scrollingTabIndicatorCornerRadiusPill());
    }

    /// A value that the user saved stays, through a new start and through a
    /// change of the style. 0 is the old default, which a user can choose now.
    void savedTabIndicatorValuesStay_data()
    {
        QTest::addColumn<int>("gap");
        QTest::addColumn<int>("radius");
        QTest::newRow("square and joined") << 0 << 0;
        QTest::newRow("fully rounded") << 9 << ConfigDefaults::scrollingTabIndicatorCornerRadiusPill();
        QTest::newRow("own radius") << 1 << 11;
    }
    void savedTabIndicatorValuesStay()
    {
        QFETCH(int, gap);
        QFETCH(int, radius);
        {
            Settings settings;
            settings.setScrollingTabIndicatorGapsBetweenTabs(gap);
            settings.setScrollingTabIndicatorCornerRadius(radius);
            settings.save();
        }
        Settings settings;
        QCOMPARE(settings.scrollingTabIndicatorGapsBetweenTabs(), gap);
        QCOMPARE(settings.scrollingTabIndicatorCornerRadius(), radius);
        for (const int style :
             {ConfigDefaults::scrollingTabIndicatorStyleChips(), ConfigDefaults::scrollingTabIndicatorStyleBar()}) {
            settings.setScrollingTabIndicatorStyle(style);
            QCOMPARE(settings.scrollingTabIndicatorGapsBetweenTabs(), gap);
            QCOMPARE(settings.scrollingTabIndicatorCornerRadius(), radius);
        }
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
        const bool value = !settings.showOsd();
        settings.setShowOsd(value);
        QVERIFY(!settings.save());
        QVERIFY(!settings.reset());
        const QString monitor = QStringLiteral("Acme:DisplayA:1001");
        QVERIFY(!settings.saveVirtualScreenConfig(monitor, splitOf(monitor)));
        QVERIFY(settings.changeTogether(
                    [] {
                        return true;
                    },
                    [] {
                        return true;
                    },
                    {})
                == Settings::ChangeResult::NotWritten);
        QCOMPARE(readConfigFile(), old);

        // The entries of the old version are no mistakes of the user. No message about mistakes comes while it waits.
        const auto mistakes = [&settings](int fileVersion) {
            return settings
                .wrongFileEntries(QJsonObject{{ConfigDefaults::versionKey(), fileVersion},
                                              {ConfigDefaults::shadersGroup(), QStringLiteral("text")}})
                .size();
        };
        QCOMPARE(mistakes(TestSchemaVersion - 1), 0);
        QCOMPARE(mistakes(TestSchemaVersion), 0);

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
        QCOMPARE(settings.showOsd(), value);
        QCOMPARE(readConfigFile().value(ConfigDefaults::versionKey()).toInt(), TestSchemaVersion);
        QCOMPARE(mistakes(TestSchemaVersion - 1), 0);
        QCOMPARE(mistakes(TestSchemaVersion), 1);
    }

    /// The host could not convert its file of an earlier format. A save does not hide that file.
    void anUnconvertedConfigIsNotHiddenByASave()
    {
        static QString s_old;
        const auto host = configMigrationHost();
        const auto restore = qScopeGuard([host] {
            setConfigMigrationHost(host);
        });
        auto changed = host;
        changed.conversionIsDue = [](const QJsonObject&) {
            return QFile::exists(s_old);
        };
        setConfigMigrationHost(changed);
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
        const bool value = !settings.showOsd();
        settings.setShowOsd(value);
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
        QCOMPARE(Settings().showOsd(), value);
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
        const bool value = !running.showOsd();
        running.setShowOsd(value);
        QVERIFY(running.save());
        // The next start must not migrate it as version 1.
        QCOMPARE(readConfigFile().value(ConfigDefaults::versionKey()).toInt(), TestSchemaVersion);

        Settings next;
        QVERIFY(!next.configUnreadable() && next.workspacesEnabled());
        QCOMPARE(next.showOsd(), value);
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
        settings.setShowOsd(!settings.showOsd());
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

    /// A legacy InputMethod key under Shaders.Audio is ignored on load and
    /// staged import, evicted on save, and audioSpectrumOptionsFromSettings
    /// maps all DSP settings cleanly.
    void legacyAudioInputMethodIsIgnoredAndAudioOptionsMap()
    {
        QCOMPARE(audioSpectrumOptionsFromSettings(nullptr), PhosphorAudio::SpectrumOptions{});

        const QString configPath = ConfigDefaults::configFilePath();
        QVERIFY(QDir().mkpath(QFileInfo(configPath).absolutePath()));
        QFile file(configPath);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        const QJsonObject shadersAudio{
            {QStringLiteral("Enabled"), true},
            {QStringLiteral("Bars"), 48},
            {QStringLiteral("Autosens"), false},
            {QStringLiteral("Sensitivity"), 150},
            {QStringLiteral("NoiseReduction"), 60},
            {QStringLiteral("LowerCutoffHz"), 80},
            {QStringLiteral("HigherCutoffHz"), 12000},
            {QStringLiteral("Monstercat"), true},
            {QStringLiteral("Waves"), true},
            {QStringLiteral("ChannelMode"), QStringLiteral("mono-average")},
            {QStringLiteral("Reverse"), true},
            {QStringLiteral("ExtraSmoothing"), 25},
            {QStringLiteral("InputMethod"), QStringLiteral("pipewire")},
            {QStringLiteral("InputSource"), QStringLiteral("my-sink.monitor")},
        };
        const QJsonObject shaders{
            {QStringLiteral("FrameRate"), 90},
            {QStringLiteral("Audio"), shadersAudio},
        };
        const QJsonObject root{
            {ConfigDefaults::versionKey(), TestSchemaVersion},
            {QStringLiteral("Shaders"), shaders},
        };
        file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
        file.close();

        Settings settings;
        QVERIFY(settings.enableAudioVisualizer());
        const PhosphorAudio::SpectrumOptions opts = audioSpectrumOptionsFromSettings(&settings);
        QCOMPARE(opts.barCount, 48);
        QCOMPARE(opts.framerate, 90);
        QCOMPARE(opts.autosens, false);
        QCOMPARE(opts.sensitivity, 150);
        QCOMPARE(opts.noiseReduction, 60);
        QCOMPARE(opts.lowerCutoffHz, 80);
        QCOMPARE(opts.higherCutoffHz, 12000);
        QCOMPARE(opts.monstercat, true);
        QCOMPARE(opts.waves, true);
        QCOMPARE(opts.channelMode, PhosphorAudio::ChannelMode::MonoAverage);
        QCOMPARE(opts.reverse, true);
        QCOMPARE(opts.extraSmoothing, 0.25);
        QCOMPARE(opts.inputSource, QStringLiteral("my-sink.monitor"));

        // Staged JSON import accepts a legacy InputMethod key and ignores it.
        const QJsonObject stagedSnapshot{
            {ConfigDefaults::versionKey(), TestSchemaVersion},
            {QStringLiteral("Shaders.Audio"),
             QJsonObject{
                 {QStringLiteral("InputMethod"), QStringLiteral("pulse")},
                 {QStringLiteral("Bars"), 96},
             }},
        };
        QVERIFY(settings.applyConfigOverlayStaged(stagedSnapshot));
        QCOMPARE(settings.audioSpectrumBarCount(), 96);

        // Saving evicts the retired InputMethod key from config.json on disk.
        QVERIFY(settings.save());
        const QJsonObject saved = readConfigFile();
        const QJsonObject savedAudio =
            saved.value(QStringLiteral("Shaders")).toObject().value(QStringLiteral("Audio")).toObject();
        QVERIFY(!savedAudio.contains(QStringLiteral("InputMethod")));
        QCOMPARE(savedAudio.value(QStringLiteral("Bars")).toInt(), 96);
    }

    /// A Settings constructed with an injected JsonBackend and no RuleStore
    /// creates its owned rule store beside that backend's config file rather
    /// than in ConfigDefaults::rulesFilePath().
    void injectedJsonBackend_derivesOwnedRuleStoreBesideConfigFile()
    {
        QTemporaryDir customDir;
        QVERIFY(customDir.isValid());
        const QString customConfig = customDir.filePath(QStringLiteral("other-host/config.json"));
        QVERIFY(QDir().mkpath(QFileInfo(customConfig).absolutePath()));

        std::unique_ptr<PhosphorConfig::IBackend> backend = createConfigBackend(customConfig);
        QVERIFY(backend != nullptr);

        Settings settings(backend.get(), nullptr, nullptr, nullptr);
        QCOMPARE(settings.configFilePath(), customConfig);
        QCOMPARE(settings.rulesFilePath(), ConfigDefaults::rulesFilePathBeside(customConfig));
        QVERIFY(settings.rulesFilePath() != ConfigDefaults::rulesFilePath());
    }

    /// A version-1 foreign host config works in both write orders while a
    /// higher-version ConfigMigrationHost with conversionIsDue is installed.
    void explicitSchemaVersion_supportsForeignHostInBothWriteOrders()
    {
        static QString s_alphaPath;
        const auto savedHost = configMigrationHost();
        const auto restoreHost = qScopeGuard([savedHost] {
            if (configMigrationHost().schemaVersion != savedHost.schemaVersion) {
                QTest::ignoreMessage(QtWarningMsg,
                                     QRegularExpression(QStringLiteral("installed after the schema version")));
            }
            setConfigMigrationHost(savedHost);
        });

        QTemporaryDir root;
        QVERIFY(root.isValid());
        s_alphaPath = root.filePath(QStringLiteral("alpha/config.json"));
        const QString foreignPath = root.filePath(QStringLiteral("beta/config.json"));
        QVERIFY(QDir().mkpath(QFileInfo(s_alphaPath).absolutePath()));
        QVERIFY(QDir().mkpath(QFileInfo(foreignPath).absolutePath()));

        constexpr int kHostVersion = 12;
        (void)configSchemaVersion();
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("installed after the schema version")));
        ConfigMigrationHost host = savedHost;
        host.schemaVersion = kHostVersion;
        host.configFilePath = []() {
            return s_alphaPath;
        };
        host.conversionIsDue = [](const QJsonObject&) {
            return true;
        };
        setConfigMigrationHost(host);

        const auto readJsonFile = [](const QString& path) -> QJsonObject {
            QFile file(path);
            if (!file.open(QIODevice::ReadOnly)) {
                return {};
            }
            return QJsonDocument::fromJson(file.readAll()).object();
        };

        // Order A: foreign host writes first with version 1 and a non-default value.
        {
            const QJsonObject hostDoc{
                {ConfigDefaults::versionKey(), 1},
                {QStringLiteral("Snapping"),
                 QJsonObject{{QStringLiteral("Effects"), QJsonObject{{QStringLiteral("ShowOsd"), false}}}}},
            };
            QFile file(foreignPath);
            QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
            QVERIFY(file.write(QJsonDocument(hostDoc).toJson()) > 0);
            file.close();

            const auto backend = createConfigBackend(foreignPath, 1);
            Settings settings(backend.get(), nullptr, nullptr, nullptr);
            QVERIFY(!settings.configUnreadable());
            QVERIFY(!settings.configWaitsForConversion());
            QCOMPARE(settings.configSchemaVersion(), 1);
            QVERIFY(!settings.usesConfigMigrationHost());
            QCOMPARE(settings.showOsd(), false);

            // A mistake in a v1 document is still reported rather than skipped as an older schema.
            const QJsonObject badV1{
                {ConfigDefaults::versionKey(), 1},
                {QStringLiteral("Snapping"),
                 QJsonObject{
                     {QStringLiteral("Effects"), QJsonObject{{QStringLiteral("ShowOsd"), QStringLiteral("x")}}}}},
            };
            QVERIFY(!settings.fileMistakes(badV1).isEmpty());

            settings.setShowOsdOnLayoutSwitch(false);
            QVERIFY(settings.save());

            const QJsonObject saved = readJsonFile(foreignPath);
            QCOMPARE(saved.value(ConfigDefaults::versionKey()).toInt(), 1);
            QCOMPARE(saved.value(QStringLiteral("Snapping"))
                         .toObject()
                         .value(QStringLiteral("Effects"))
                         .toObject()
                         .value(QStringLiteral("ShowOsd"))
                         .toBool(true),
                     false);
            QCOMPARE(saved.value(QStringLiteral("Snapping"))
                         .toObject()
                         .value(QStringLiteral("Effects"))
                         .toObject()
                         .value(QStringLiteral("OsdOnLayoutSwitch"))
                         .toBool(true),
                     false);
        }

        // Order B: settings writes first when foreignPath does not exist yet.
        QVERIFY(QFile::remove(foreignPath));
        {
            const auto backend = createConfigBackend(foreignPath, 1);
            Settings settings(backend.get(), nullptr, nullptr, nullptr);
            QVERIFY(!settings.configUnreadable());
            QVERIFY(!settings.configWaitsForConversion());
            QCOMPARE(settings.configSchemaVersion(), 1);
            QVERIFY(!settings.usesConfigMigrationHost());

            settings.setShowOsd(false);
            QVERIFY(settings.save());

            const QJsonObject saved = readJsonFile(foreignPath);
            QCOMPARE(saved.value(ConfigDefaults::versionKey()).toInt(), 1);
        }

        // A version-1 reader opens what settings wrote without conversion failure.
        {
            const auto readerBackend = createConfigBackend(foreignPath, 1);
            Settings reader(readerBackend.get(), nullptr, nullptr, nullptr);
            QVERIFY(!reader.configUnreadable());
            QVERIFY(!reader.configWaitsForConversion());
            QCOMPARE(reader.showOsd(), false);
        }
    }

    /// In a neutral host whose appDirectoryName() differs from the migration
    /// host's config path, ConfigMigrationHost::configFilePath directs
    /// conversionIsDue to the migration host's config file and leaves other
    /// hosts untouched.
    void neutralHost_conversionIsDueMatchesMigrationHostConfigFilePath()
    {
        static QString s_alphaPath;
        static int s_quarantineCalls = 0;
        const auto savedHost = configMigrationHost();
        const QString savedAppDir = PhosphorPaths::appDirectoryName();
        const auto restore = qScopeGuard([savedHost, savedAppDir] {
            PhosphorPaths::setAppDirectoryName(savedAppDir);
            if (configMigrationHost().schemaVersion != savedHost.schemaVersion) {
                QTest::ignoreMessage(QtWarningMsg,
                                     QRegularExpression(QStringLiteral("installed after the schema version")));
            }
            setConfigMigrationHost(savedHost);
        });

        QTemporaryDir root;
        QVERIFY(root.isValid());
        s_alphaPath = root.filePath(QStringLiteral("real/nested/alpha/config.json"));
        const QString foreignPath = root.filePath(QStringLiteral("real/nested/beta/config.json"));
        QVERIFY(QDir().mkpath(QFileInfo(s_alphaPath).absolutePath()));
        QVERIFY(QDir().mkpath(QFileInfo(foreignPath).absolutePath()));

        PhosphorPaths::setAppDirectoryName(QStringLiteral("neutral-settings-host"));
        QVERIFY(QDir::cleanPath(ConfigDefaults::configFilePath()) != QDir::cleanPath(s_alphaPath));

        constexpr int kHostVersion = 12;
        s_quarantineCalls = 0;
        (void)configSchemaVersion();
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("installed after the schema version")));
        ConfigMigrationHost host = savedHost;
        host.schemaVersion = kHostVersion;
        host.configFilePath = []() {
            return s_alphaPath;
        };
        host.conversionIsDue = [](const QJsonObject&) {
            return true;
        };
        host.quarantineCopies = [](const QString& path) {
            ++s_quarantineCalls;
            return QStringList{path + QStringLiteral(".bak")};
        };
        setConfigMigrationHost(host);

        QCOMPARE(configMigrationHostConfigFilePath(), s_alphaPath);
        QVERIFY(isMigrationHostConfigPath(s_alphaPath));
        QVERIFY(!isMigrationHostConfigPath(foreignPath));
        QVERIFY(!isMigrationHostConfigPath(ConfigDefaults::configFilePath()));
        QVERIFY(!isMigrationHostConfigPath(QString()));

        // Symlink and `..`-after-symlink paths resolve component by component,
        // matching both existing and nonexistent target files.
        const QString linkedDir = root.filePath(QStringLiteral("alpha-link"));
        QVERIFY(QFile::link(QFileInfo(s_alphaPath).absolutePath(), linkedDir));
        QVERIFY(isMigrationHostConfigPath(linkedDir + QStringLiteral("/config.json")));
        // `..` after a symlink leaves the link target (real/nested), not root.
        QVERIFY(isMigrationHostConfigPath(linkedDir + QStringLiteral("/../alpha/config.json")));
        QVERIFY(!isMigrationHostConfigPath(linkedDir + QStringLiteral("/../beta/config.json")));
        // A direct symlink to a nonexistent target file still resolves to that target.
        const QString linkedFile = root.filePath(QStringLiteral("direct-config-link.json"));
        QVERIFY(QFile::link(s_alphaPath, linkedFile));
        QVERIFY(!QFile::exists(s_alphaPath));
        QVERIFY(isMigrationHostConfigPath(linkedFile));

        // hostQuarantineCopies() runs for the migration host's path (including symlinks)
        // and returns empty without invoking the callback for a foreign path.
        QVERIFY(hostQuarantineCopies(foreignPath).isEmpty());
        QCOMPARE(s_quarantineCalls, 0);
        QCOMPARE(hostQuarantineCopies(linkedDir + QStringLiteral("/config.json")),
                 QStringList{linkedDir + QStringLiteral("/config.json.bak")});
        QCOMPARE(s_quarantineCalls, 1);

        // The migration host's own config path waits for conversion and refuses writes.
        {
            const auto alphaBackend = createConfigBackend(s_alphaPath, kHostVersion);
            PhosphorRules::RuleStore alphaRules(ConfigDefaults::rulesFilePathBeside(s_alphaPath));
            Settings alphaSettings(alphaBackend.get(), nullptr, &alphaRules, nullptr);
            QVERIFY(alphaSettings.configUnreadable());
            QVERIFY(alphaSettings.configWaitsForConversion());
            QVERIFY(alphaSettings.usesConfigMigrationHost());
            alphaSettings.setShowOsd(false);
            QVERIFY(!alphaSettings.save());
            QVERIFY(!QFile::exists(s_alphaPath));
            QVERIFY(!alphaRules.save());
            QVERIFY(!QFile::exists(ConfigDefaults::rulesFilePathBeside(s_alphaPath)));
        }

        // A faulty (non-JSON) migration-host config file still holds rules via followConversion().
        {
            QFile broken(s_alphaPath);
            QVERIFY(broken.open(QIODevice::WriteOnly | QIODevice::Truncate) && broken.write("{") == 1);
            broken.close();
            const auto alphaBackend = createConfigBackend(s_alphaPath, kHostVersion);
            PhosphorRules::RuleStore alphaRules(ConfigDefaults::rulesFilePathBeside(s_alphaPath));
            Settings alphaSettings(alphaBackend.get(), nullptr, &alphaRules, nullptr);
            QVERIFY(alphaSettings.configUnreadable());
            QVERIFY(!alphaSettings.configWaitsForConversion());
            QVERIFY(!alphaRules.save());
            QVERIFY(QFile::remove(s_alphaPath));
        }

        // A foreign host config path does not trigger conversionIsDue and saves cleanly.
        {
            const auto foreignBackend = createConfigBackend(foreignPath, 1);
            PhosphorRules::RuleStore foreignRules(ConfigDefaults::rulesFilePathBeside(foreignPath));
            Settings foreignSettings(foreignBackend.get(), nullptr, &foreignRules, nullptr);
            QVERIFY(!foreignSettings.configUnreadable());
            QVERIFY(!foreignSettings.configWaitsForConversion());
            QVERIFY(!foreignSettings.usesConfigMigrationHost());
            foreignSettings.setShowOsd(false);
            QVERIFY(foreignSettings.save());
            QVERIFY(QFile::exists(foreignPath));
            QVERIFY(foreignRules.save());
        }
    }
};

QTEST_MAIN(TestSettingsModel)
#include "test_settings_model.moc"
