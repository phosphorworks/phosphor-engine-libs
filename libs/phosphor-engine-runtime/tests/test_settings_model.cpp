// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The settings model as a host embeds it: the host names its config
// directory and extends the schema with keys of its own, and a value saved
// by one Settings is what the next one reads.

#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/ConfigMigrationHost.h>
#include <PhosphorEngineRuntime/ScreenRenameHold.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/SettingsSchema.h>

#include <PhosphorConfig/Schema.h>
#include <PhosphorScreens/VirtualScreen.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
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

    /// An override that another process removes stays removed across a
    /// reload that keeps a per-screen edit of another screen, and across the
    /// next save.
    void externalPerScreenRemoval_survivesASave()
    {
        const QString key = QStringLiteral("MasterCount");
        {
            Settings first;
            first.setPerScreenAutotileSetting(QStringLiteral("DP-2"), key, 4);
            QVERIFY(first.save());
        }
        Settings settings;
        settings.setPerScreenAutotileSetting(QStringLiteral("DP-1"), key, 3);
        {
            Settings other;
            other.clearPerScreenAutotileSettings(QStringLiteral("DP-2"));
            QVERIFY(other.save());
        }
        settings.reloadPreservingLocalEdits();
        QVERIFY(!settings.hasPerScreenAutotileSettings(QStringLiteral("DP-2")));
        QCOMPARE(settings.getPerScreenAutotileSettings(QStringLiteral("DP-1")).value(key).toInt(), 3);
        QVERIFY(settings.save());
        Settings disk;
        QVERIFY(!disk.hasPerScreenAutotileSettings(QStringLiteral("DP-2")));
        QCOMPARE(disk.getPerScreenAutotileSettings(QStringLiteral("DP-1")).value(key).toInt(), 3);
    }

    /// A local removal of an override stays across a reload that adopts an
    /// external change of another screen.
    void localPerScreenRemoval_survivesAnExternalChange()
    {
        const QString key = QStringLiteral("MasterCount");
        {
            Settings first;
            first.setPerScreenAutotileSetting(QStringLiteral("DP-1"), key, 3);
            QVERIFY(first.save());
        }
        Settings settings;
        settings.clearPerScreenAutotileSettings(QStringLiteral("DP-1"));
        {
            Settings other;
            other.setPerScreenAutotileSetting(QStringLiteral("DP-2"), key, 4);
            QVERIFY(other.save());
        }
        settings.reloadPreservingLocalEdits();
        QVERIFY(!settings.hasPerScreenAutotileSettings(QStringLiteral("DP-1")));
        QCOMPARE(settings.getPerScreenAutotileSettings(QStringLiteral("DP-2")).value(key).toInt(), 4);
    }

    /// A reload that adopts a per-screen change announces it once, and a
    /// reload that adopts nothing announces nothing.
    void adoptedPerScreenChange_isAnnouncedOnce()
    {
        Settings settings;
        QSignalSpy autotile(&settings, &Settings::perScreenAutotileSettingsChanged);
        QSignalSpy any(&settings, &Settings::settingsChanged);
        settings.reloadPreservingLocalEdits();
        QCOMPARE(autotile.count(), 0);
        QCOMPARE(any.count(), 0);
        {
            Settings other;
            other.setPerScreenAutotileSetting(QStringLiteral("DP-2"), QStringLiteral("MasterCount"), 4);
            QVERIFY(other.save());
        }
        settings.reloadPreservingLocalEdits();
        QCOMPARE(autotile.count(), 1);
        QCOMPARE(any.count(), 1);
    }

    /// A reload that keeps the unsaved edits adopts the virtual screens that
    /// another process saved, and announces them.
    void adoptedVirtualScreens_areAnnounced()
    {
        Settings settings;
        QSignalSpy changed(&settings, &Settings::virtualScreenConfigsChanged);
        const QString physical = QStringLiteral("DP-3");
        PhosphorScreens::VirtualScreenConfig config;
        config.physicalScreenId = physical;
        for (int i = 0; i < 2; ++i) {
            PhosphorScreens::VirtualScreenDef def;
            def.id = physical + QStringLiteral("/vs:") + QString::number(i);
            def.physicalScreenId = physical;
            def.displayName = i == 0 ? QStringLiteral("Left") : QStringLiteral("Right");
            def.region = QRectF(i * 0.5, 0.0, 0.5, 1.0);
            def.index = i;
            config.screens.append(def);
        }
        {
            Settings other;
            QVERIFY(other.setVirtualScreenConfig(physical, config));
            QVERIFY(other.save());
        }
        settings.reloadPreservingLocalEdits();
        QCOMPARE(settings.virtualScreenConfig(physical).screens.size(), 2);
        QCOMPARE(changed.count(), 1);
        settings.reloadPreservingLocalEdits();
        QCOMPARE(changed.count(), 1);

        // During a screen rename, the announcement waits for its end.
        {
            Settings other;
            QVERIFY(other.setVirtualScreenConfig(physical, PhosphorScreens::VirtualScreenConfig{physical, {}}));
            QVERIFY(other.save());
        }
        ScreenRenameHold::begin(settings);
        settings.reloadPreservingLocalEdits();
        QVERIFY(settings.virtualScreenConfig(physical).screens.isEmpty());
        QCOMPARE(changed.count(), 1);
        ScreenRenameHold::end(settings);
        QCOMPARE(changed.count(), 2);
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
