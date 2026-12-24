// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The settings model as a host embeds it: the host names its config
// directory and extends the schema with keys of its own, and a value saved
// by one Settings is what the next one reads.

#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorEngineRuntime/AudioSpectrumOptions.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/ConfigMigrationHost.h>
#include <PhosphorEngineRuntime/PlacementSettingsHost.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/SettingsSchema.h>

#include <PhosphorConfig/Schema.h>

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

#include <memory>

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

// The test host's config history: version 3, and a migration that only counts
// its calls.
constexpr int TestSchemaVersion = 3;
int s_ensureConfigCalls = 0;
bool countEnsureConfig()
{
    ++s_ensureConfigCalls;
    return true;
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
        setConfigMigrationHost({TestSchemaVersion, &countEnsureConfig});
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

        setConfigMigrationHost({TestSchemaVersion, &countEnsureConfig, 2, &stampTestProfile});
        const auto restoreHost = qScopeGuard([] {
            setConfigMigrationHost({TestSchemaVersion, &countEnsureConfig});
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
        ConfigMigrationHost host{TestSchemaVersion, &countEnsureConfig};
        host.quarantineCopies = [](const QString& filePath) {
            return QStringList{filePath + QStringLiteral(".broken")};
        };
        setConfigMigrationHost(host);
        const auto restoreHost = qScopeGuard([] {
            setConfigMigrationHost({TestSchemaVersion, &countEnsureConfig});
        });
        QCOMPARE(hostQuarantineCopies(QStringLiteral("/config.json")),
                 QStringList{QStringLiteral("/config.json.broken")});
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
            setConfigMigrationHost({TestSchemaVersion, &countEnsureConfig});
        });
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("oldest profile version")));
        setConfigMigrationHost({TestSchemaVersion, &countEnsureConfig, TestSchemaVersion + 1, nullptr});
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("oldest profile version")));
        setConfigMigrationHost({TestSchemaVersion, &countEnsureConfig, 0, nullptr});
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
};

QTEST_MAIN(TestSettingsModel)
#include "test_settings_model.moc"
