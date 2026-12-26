// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// A user edits config.json by hand and makes a mistake. A wrong value keeps the one from before, each other change
// counts, and the wrong entry stays in the file until the user corrects it or changes that setting.

#include <PhosphorConfig/IBackend.h>
#include <PhosphorEngineRuntime/ConfigBackends.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/ConfigMistakes.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/SettingsSchema.h>
#include <PhosphorIdentity/VirtualScreenId.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorScreens/VirtualScreen.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

using namespace PhosphorEngineRuntime;
using CD = ConfigDefaults;

namespace {
const QString kScreen = QStringLiteral("Acme:DisplayA:1001");
const QString kHostGroup = QStringLiteral("TestHost");
const QString kHostKey = QStringLiteral("Flag");

void appendTestHostSchema(PhosphorConfig::Schema& schema)
{
    schema.groups[kHostGroup] = {{kHostKey, false, QMetaType::Bool, QStringLiteral("A flag of the test host.")}};
}

QJsonObject readFile()
{
    QFile file(CD::configFilePath());
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

bool writeFile(const QJsonObject& root)
{
    const QString path = CD::configFilePath();
    QDir().mkpath(QFileInfo(path).path());
    const QByteArray text = QJsonDocument(root).toJson();
    QFile file(path);
    return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(text) == text.size();
}

QJsonObject gaps(const QJsonObject& values)
{
    return {{CD::gapsGroup(), values}};
}

QJsonValue gapInFile(const QString& key)
{
    return readFile().value(CD::gapsGroup()).toObject().value(key);
}

/// Two parts beside each other. The second one starts at @p start.
PhosphorScreens::VirtualScreenConfig splitAt(const QString& screen, double start)
{
    PhosphorScreens::VirtualScreenConfig config;
    config.physicalScreenId = screen;
    for (int i = 0; i < 2; ++i) {
        PhosphorScreens::VirtualScreenDef part;
        part.id = PhosphorIdentity::VirtualScreenId::make(screen, i);
        part.physicalScreenId = screen;
        part.displayName = QStringLiteral("Part %1").arg(i);
        part.region = i == 0 ? QRectF(0, 0, start, 1) : QRectF(start, 0, 1 - start, 1);
        part.index = i;
        config.screens.append(part);
    }
    return config;
}

QJsonObject onScreen(const QString& category, const QJsonValue& values)
{
    return {{QStringLiteral("PerScreen"), QJsonObject{{category, QJsonObject{{kScreen, values}}}}}};
}
} // namespace

class TestSettingsMistakes : public QObject
{
    Q_OBJECT

private:
    std::unique_ptr<QTemporaryDir> m_home;

private Q_SLOTS:
    void initTestCase()
    {
        PhosphorPaths::setAppDirectoryName(QStringLiteral("test-settings-mistakes"));
        setHostSettingsExtension({&appendTestHostSchema, nullptr, nullptr});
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

    /// What a program writes is never a mistake: each default, spelled out, is good.
    void theDefaultsHaveNoMistake()
    {
        const PhosphorConfig::Schema schema = buildSettingsSchema();
        for (auto group = schema.groups.cbegin(); group != schema.groups.cend(); ++group) {
            for (const PhosphorConfig::KeyDef& def : *group) {
                QJsonObject root{{def.key, QJsonValue::fromVariant(def.defaultValue)}};
                const QStringList names = group.key().split(QLatin1Char('.'));
                for (auto name = names.crbegin(); name != names.crend(); ++name) {
                    root = QJsonObject{{*name, root}};
                }
                const QList<ConfigMistake> mistakes = configMistakes(schema, root);
                QVERIFY2(mistakes.isEmpty(), mistakes.isEmpty() ? "" : qPrintable(mistakes.constFirst().reason));
            }
        }
    }

    void aMistakeHasAReason_data()
    {
        QTest::addColumn<QString>("group");
        QTest::addColumn<QString>("key");
        QTest::addColumn<QJsonValue>("value");
        QTest::addColumn<QString>("reason");
        const QString gapRange =
            QStringLiteral("must be a whole number from %1 to %2").arg(CD::innerGapMin()).arg(CD::innerGapMax());
        const QString gapGroup = CD::gapsGroup();
        QTest::newRow("too large") << gapGroup << CD::innerGapKey() << QJsonValue(100000) << gapRange;
        QTest::newRow("a part") << gapGroup << CD::innerGapKey() << QJsonValue(1.5) << gapRange;
        QTest::newRow("a text") << gapGroup << CD::innerGapKey() << QJsonValue(QStringLiteral("wide")) << gapRange;
        QTest::newRow("null") << gapGroup << CD::innerGapKey() << QJsonValue(QJsonValue::Null) << gapRange;
        QTest::newRow("a number as a text")
            << gapGroup << CD::innerGapKey() << QJsonValue(QStringLiteral("7")) << QString();
        QTest::newRow("not a flag") << CD::shadersAudioGroup() << CD::enabledKey() << QJsonValue(5)
                                    << QStringLiteral("must be true or false");
        QTest::newRow("a flag as a text")
            << CD::shadersAudioGroup() << CD::enabledKey() << QJsonValue(QStringLiteral("Yes")) << QString();
        QTest::newRow("not one of") << CD::snappingZoneSelectorGroup() << CD::positionKey() << QJsonValue(77)
                                    << QStringLiteral("must be one of: ");
        QTest::newRow("not a color") << CD::snappingZonesColorsGroup() << CD::highlightKey()
                                     << QJsonValue(QStringLiteral("reddish"))
                                     << QStringLiteral("has a value that is not valid");
        QTest::newRow("not text") << CD::snappingZonesColorsGroup() << CD::highlightKey() << QJsonValue(QJsonArray{3})
                                  << QStringLiteral("must be text");
        QTest::newRow("a color") << CD::snappingZonesColorsGroup() << CD::highlightKey()
                                 << QJsonValue(QStringLiteral("#FF0000")) << QString();
        QTest::newRow("a list with a bad part")
            << CD::scrollingGroup() << CD::presetColumnWidthsKey() << QJsonValue(QStringLiteral("0.5,wide"))
            << QStringLiteral("has a value that is not valid");
        QTest::newRow("a list spelled in another way")
            << CD::scrollingGroup() << CD::presetColumnWidthsKey() << QJsonValue(QStringLiteral("0.50, 0.3333333,0.5"))
            << QString();
        QTest::newRow("not a list") << CD::gesturesGroup() << CD::gesturesBindingsKey() << QJsonValue(3)
                                    << QStringLiteral("must be a list");
        QTest::newRow("a bad entry") << CD::gesturesGroup() << CD::gesturesBindingsKey() << QJsonValue(QJsonArray{3})
                                     << QStringLiteral("has an entry that is not valid");
        QTest::newRow("not an object") << CD::animationsGroup() << CD::shaderProfileTreeKey() << QJsonValue(3)
                                       << QStringLiteral("must be an object");
    }

    void aMistakeHasAReason()
    {
        QFETCH(QString, group);
        QFETCH(QString, key);
        QFETCH(QJsonValue, value);
        QFETCH(QString, reason);
        QJsonObject root{{key, value}};
        const QStringList names = group.split(QLatin1Char('.'));
        for (auto name = names.crbegin(); name != names.crend(); ++name) {
            root = QJsonObject{{*name, root}};
        }
        const QList<ConfigMistake> mistakes = configMistakes(buildSettingsSchema(), root);
        QCOMPARE(mistakes.size(), reason.isEmpty() ? 0 : 1);
        if (!reason.isEmpty()) {
            QVERIFY2(
                mistakes.constFirst().reason.startsWith(group + QLatin1Char('.') + key + QLatin1Char(' ') + reason),
                qPrintable(mistakes.constFirst().reason));
        }
    }

    /// A migration corrects what the user did not write.
    void aMigrationHasNoMistake()
    {
        const PhosphorConfig::Schema schema = buildSettingsSchema();
        const QJsonObject root{
            {CD::gapsGroup(), QJsonObject{{CD::innerGapKey(), 100000}, {CD::outerGapKey(), QStringLiteral("wide")}}},
            {CD::animationsGroup(), 5},
            {QStringLiteral("Other"), 1},
        };
        const QJsonObject corrected = withoutConfigMistakes(schema, root);
        // The user wrote the number in place of an object, and the message about it follows.
        QCOMPARE(configMistakes(schema, corrected).size(), 1);
        QCOMPARE(corrected,
                 QJsonObject({{CD::gapsGroup(), QJsonObject{{CD::innerGapKey(), CD::innerGapMax()}}},
                              {CD::animationsGroup(), 5},
                              {QStringLiteral("Other"), 1}}));
    }

    /// The settings of one screen and the splits too.
    void aMigrationHasNoMistakeOfAScreen()
    {
        const auto perScreen = [](const QJsonObject& values) {
            return QJsonObject{{QStringLiteral("Autotile"), QJsonObject{{kScreen, values}}}};
        };
        const QString split = CD::virtualScreenGroupPrefix() + QStringLiteral("Screen");
        const QJsonObject root{
            {QStringLiteral("PerScreen"),
             perScreen({{QStringLiteral("AutotileMasterCount"), 100000},
                        {QStringLiteral("AutotileInnerGap"), QStringLiteral("wide")}})},
            {split, QJsonObject{{CD::virtualScreenCountKey(), 1000}}},
            {split + QStringLiteral("2"), 5},
        };
        const QJsonObject corrected = Settings::withoutFileMistakes(buildSettingsSchema(), root);
        const Settings settings;
        QCOMPARE(settings.fileMistakes(root).size(), 4);
        // The user wrote the number in place of an object.
        QCOMPARE(settings.fileMistakes(corrected).size(), 1);
        QCOMPARE(corrected.value(split + QStringLiteral("2")), QJsonValue(5));
        QCOMPARE(corrected.value(split), QJsonValue(QJsonValue::Undefined));
        QCOMPARE(corrected.value(QStringLiteral("PerScreen")).toObject(),
                 perScreen({{QStringLiteral("AutotileMasterCount"), CD::autotileMasterCountMax()}}));
    }

    void aWrongValueKeepsTheOneFromBefore()
    {
        QVERIFY(writeFile(gaps({{CD::innerGapKey(), 11}, {CD::outerGapKey(), 12}})));
        Settings settings;
        QCOMPARE(settings.innerGap(), 11);

        QSignalSpy inner(&settings, &Settings::innerGapChanged);
        QVERIFY(writeFile(gaps({{CD::innerGapKey(), 100000}, {CD::outerGapKey(), 13}})));
        settings.reloadPreservingLocalEdits();
        QCOMPARE(settings.innerGap(), 11);
        QCOMPARE(settings.outerGap(), 13);
        QCOMPARE(inner.count(), 0);
        QVERIFY(!settings.hasModifiedKeys());
        QCOMPARE(settings.fileMistakes(readFile()).size(), 1);

        // A save for another reason leaves the entry as the user wrote it.
        settings.setOuterGap(14);
        QVERIFY(settings.save());
        QCOMPARE(gapInFile(CD::outerGapKey()), QJsonValue(14));
        QCOMPARE(gapInFile(CD::innerGapKey()), QJsonValue(100000));
        QCOMPARE(settings.takeOwnFileContent(), readFile());
        QVERIFY(settings.takeOwnFileContent().isEmpty());
        // Also after the next read, and after a full one.
        settings.reloadPreservingLocalEdits();
        QCOMPARE(settings.innerGap(), 11);
        settings.load();
        QCOMPARE(settings.innerGap(), 11);

        QVERIFY(writeFile(gaps({{CD::innerGapKey(), 15}})));
        settings.reloadPreservingLocalEdits();
        QCOMPARE(settings.innerGap(), 15);
        QCOMPARE(inner.count(), 1);
    }

    /// At the start there is no value from before.
    void aWrongValueAtTheStartGivesTheDefault()
    {
        QVERIFY(writeFile(gaps({{CD::innerGapKey(), 100000}})));
        Settings settings;
        QCOMPARE(settings.innerGap(), CD::innerGap());
        settings.setOuterGap(14);
        QVERIFY(settings.save());
        QCOMPARE(gapInFile(CD::innerGapKey()), QJsonValue(100000));
    }

    void aChangeInTheProgramReplacesTheWrongEntry_data()
    {
        QTest::addColumn<int>("value");
        QTest::newRow("another value") << 21;
        QTest::newRow("the value of the clamp") << CD::innerGapMax();
        QTest::newRow("the default") << CD::innerGap();
    }

    void aChangeInTheProgramReplacesTheWrongEntry()
    {
        QFETCH(int, value);
        QVERIFY(writeFile(gaps({{CD::innerGapKey(), 11}})));
        Settings settings;
        QVERIFY(writeFile(gaps({{CD::innerGapKey(), 100000}})));
        settings.reloadPreservingLocalEdits();

        QSignalSpy changed(&settings, &Settings::innerGapChanged);
        QSignalSpy told(&settings, &Settings::valueChanged);
        settings.setInnerGap(value);
        QCOMPARE(settings.innerGap(), value);
        QCOMPARE(changed.count(), 1);
        QVERIFY(told.contains(QVariantList({CD::gapsGroup(), CD::innerGapKey()})));
        QVERIFY(settings.isKeyModified(CD::gapsGroup(), CD::innerGapKey()));

        // A discard gives the wrong entry of the file back.
        settings.discardKeys({{CD::gapsGroup(), CD::innerGapKey()}});
        QCOMPARE(settings.innerGap(), 11);
        QVERIFY(settings.save());
        QCOMPARE(gapInFile(CD::innerGapKey()), QJsonValue(100000));

        settings.setInnerGap(value);
        QVERIFY(settings.save());
        QCOMPARE(gapInFile(CD::innerGapKey()),
                 value == CD::innerGap() ? QJsonValue(QJsonValue::Undefined) : QJsonValue(value));
        settings.reloadPreservingLocalEdits();
        QCOMPARE(settings.innerGap(), value);
    }

    void aResetTakesTheWrongEntryAway()
    {
        QVERIFY(writeFile(gaps({{CD::innerGapKey(), 11}})));
        Settings settings;
        QVERIFY(writeFile(gaps({{CD::innerGapKey(), 100000}})));
        settings.reloadPreservingLocalEdits();
        settings.resetKeys({{CD::gapsGroup(), CD::innerGapKey()}});
        QCOMPARE(settings.innerGap(), CD::innerGap());
        QVERIFY(settings.save());
        QVERIFY(gapInFile(CD::innerGapKey()).isUndefined());

        QVERIFY(writeFile(gaps({{CD::innerGapKey(), 100000}})));
        settings.reloadPreservingLocalEdits();
        QVERIFY(settings.reset());
        QCOMPARE(settings.innerGap(), CD::innerGap());
        QVERIFY(gapInFile(CD::innerGapKey()).isUndefined());
    }

    /// An import and a profile give the value also when it is what the wrong entry reads as.
    void anImportReplacesTheWrongEntry()
    {
        QVERIFY(writeFile(gaps({{CD::innerGapKey(), 11}})));
        Settings settings;
        QVERIFY(writeFile(gaps({{CD::innerGapKey(), 100000}})));
        settings.reloadPreservingLocalEdits();
        QVERIFY(settings.applyConfigOverlayStaged(gaps({{CD::innerGapKey(), CD::innerGapMax()}})));
        QCOMPARE(settings.innerGap(), CD::innerGapMax());
        QVERIFY(settings.save());
        QCOMPARE(gapInFile(CD::innerGapKey()), QJsonValue(CD::innerGapMax()));
    }

    /// A preview ends without a trace, and the kept value comes back.
    void aPreviewDoesNotTouchTheWrongEntry()
    {
        QVERIFY(writeFile(gaps({{CD::innerGapKey(), 11}})));
        Settings settings;
        QVERIFY(writeFile(gaps({{CD::innerGapKey(), 100000}})));
        settings.reloadPreservingLocalEdits();
        QVERIFY(settings.preview([&settings] {
            settings.setInnerGap(22);
            return true;
        }));
        QCOMPARE(settings.innerGap(), 22);
        settings.endPreview();
        QCOMPARE(settings.innerGap(), 11);
        int standard = -1;
        settings.readDefaults([&] {
            standard = settings.innerGap();
        });
        QCOMPARE(standard, CD::innerGap());
        QCOMPARE(settings.innerGap(), 11);
        QVERIFY(settings.save());
        QCOMPARE(gapInFile(CD::innerGapKey()), QJsonValue(100000));
    }

    /// A group that is not an object keeps all of its values, and a change of one writes the others too.
    void aWrongGroupKeepsItsValues()
    {
        QVERIFY(writeFile(gaps({{CD::innerGapKey(), 11}, {CD::outerGapKey(), 12}})));
        Settings settings;
        QVERIFY(writeFile({{CD::gapsGroup(), 5}}));
        settings.reloadPreservingLocalEdits();
        QCOMPARE(settings.fileMistakes(readFile()),
                 QStringList{CD::gapsGroup() + QStringLiteral(" must be an object")});
        QCOMPARE(settings.innerGap(), 11);
        QCOMPARE(settings.outerGap(), 12);
        QVERIFY(settings.save());
        QCOMPARE(readFile().value(CD::gapsGroup()), QJsonValue(5));

        settings.setInnerGap(21);
        QCOMPARE(settings.outerGap(), 12);
        QVERIFY(settings.save());
        settings.reloadPreservingLocalEdits();
        QCOMPARE(settings.innerGap(), 21);
        QCOMPARE(settings.outerGap(), 12);
    }

    void aDiscardGivesAWrongGroupBack()
    {
        QVERIFY(writeFile(gaps({{CD::innerGapKey(), 11}, {CD::outerGapKey(), 12}})));
        Settings settings;
        QVERIFY(writeFile({{CD::gapsGroup(), 5}}));
        settings.reloadPreservingLocalEdits();
        QSignalSpy told(&settings, &Settings::valueChanged);
        settings.setInnerGap(21);
        settings.setOuterGap(22);
        QVERIFY(!told.contains(QVariantList({CD::gapsGroup(), CD::usePerSideOuterGapKey()})));
        settings.discardKeys({{CD::gapsGroup(), CD::innerGapKey()}});
        QVERIFY(settings.save());
        QCOMPARE(gapInFile(CD::innerGapKey()), QJsonValue(11));
        QCOMPARE(gapInFile(CD::outerGapKey()), QJsonValue(22));

        QVERIFY(writeFile({{CD::gapsGroup(), 5}}));
        settings.reloadPreservingLocalEdits();
        settings.setInnerGap(21);
        settings.discardKeys({{CD::gapsGroup(), CD::innerGapKey()}});
        QCOMPARE(settings.innerGap(), 11);
        QCOMPARE(settings.outerGap(), 22);
        QVERIFY(settings.save());
        QCOMPARE(readFile().value(CD::gapsGroup()), QJsonValue(5));
    }

    /// The reset equals the baseline, and it is still a change of its own.
    void aDiscardKeepsTheResetOfAnotherKey()
    {
        QVERIFY(writeFile(gaps({{CD::outerGapKey(), 12}})));
        Settings settings;
        QVERIFY(writeFile({{CD::gapsGroup(), 5}}));
        settings.reloadPreservingLocalEdits();
        settings.resetKeys({{CD::gapsGroup(), CD::innerGapKey()}});
        settings.setOuterGap(22);
        // The file still has the same mistake after another change.
        QVERIFY(writeFile({{CD::gapsGroup(), 5}, {CD::animationsGroup(), QJsonObject()}}));
        settings.reloadPreservingLocalEdits();
        settings.discardKeys({{CD::gapsGroup(), CD::outerGapKey()}});
        QCOMPARE(settings.outerGap(), 12);
        QVERIFY(settings.hasUnsavedOwnEdits());
        QVERIFY(settings.save());
        QVERIFY(readFile().value(CD::gapsGroup()) != QJsonValue(5));
        QCOMPARE(settings.innerGap(), CD::innerGap());
        QCOMPARE(settings.outerGap(), 12);
    }

    /// A change of one key takes a wrong group away. The other keys of it are no change of the user.
    void aLaterMistakeOfAnotherKeyStays()
    {
        QVERIFY(writeFile(gaps({{CD::innerGapKey(), 11}, {CD::outerGapKey(), 12}})));
        Settings settings;
        QVERIFY(writeFile({{CD::gapsGroup(), 5}}));
        settings.reloadPreservingLocalEdits();
        settings.setInnerGap(21);
        QVERIFY(writeFile(gaps({{CD::innerGapKey(), 11}, {CD::outerGapKey(), 100000}})));
        settings.reloadPreservingLocalEdits();
        QCOMPARE(settings.innerGap(), 21);
        QCOMPARE(settings.outerGap(), 12);
        QVERIFY(settings.save());
        QCOMPARE(gapInFile(CD::innerGapKey()), QJsonValue(21));
        QCOMPARE(gapInFile(CD::outerGapKey()), QJsonValue(100000));
    }

    /// A save writes every key. When it fails, only the key of the user counts as changed.
    void aFailedSaveChangesNoOtherKey()
    {
        QVERIFY(writeFile(gaps({{CD::innerGapKey(), 11}, {CD::outerGapKey(), 12}})));
        Settings settings;
        QVERIFY(writeFile({{CD::gapsGroup(), 5}}));
        settings.reloadPreservingLocalEdits();
        settings.setInnerGap(21);
        // A folder in the place of the lock file refuses the write.
        const QString lock = CD::configFilePath() + QStringLiteral(".lock");
        QFile::remove(lock);
        QVERIFY(QDir().mkpath(lock));
        QVERIFY(!settings.save());
        QVERIFY(QDir().rmdir(lock));
        settings.discardKeys({{CD::gapsGroup(), CD::innerGapKey()}});
        QVERIFY(!settings.hasUnsavedOwnEdits());
        QVERIFY(settings.save());
        QCOMPARE(readFile().value(CD::gapsGroup()), QJsonValue(5));
    }

    /// The other key has taken the wrong group away before the reset of the tree, or before the import.
    void aLaterChangeToTheSameValueStays_data()
    {
        QTest::addColumn<bool>("isImport");
        QTest::newRow("reset") << false;
        QTest::newRow("import") << true;
    }

    void aLaterChangeToTheSameValueStays()
    {
        QFETCH(bool, isImport);
        const QString group = isImport ? CD::gapsGroup() : CD::animationsGroup();
        Settings settings;
        QVERIFY(writeFile({{group, 5}}));
        settings.reloadPreservingLocalEdits();
        if (isImport) {
            settings.setInnerGap(CD::innerGapMax());
            QVERIFY(settings.applyConfigOverlayStaged(gaps({{CD::outerGapKey(), CD::outerGap()}})));
            settings.discardKeys({{group, CD::innerGapKey()}});
        } else {
            settings.setAnimationsEnabled(!settings.animationsEnabled());
            settings.setShaderProfileTree({});
            settings.discardKeys({{group, CD::enabledKey()}});
        }
        QVERIFY(settings.hasUnsavedOwnEdits());
        QVERIFY(settings.save());
        QVERIFY(readFile().value(group) != QJsonValue(5));
    }

    /// The host stages its own keys, so they are no edit of the settings app.
    void aReplacedHostKeyIsNoOwnEdit()
    {
        QVERIFY(writeFile({{kHostGroup, QJsonObject{{kHostKey, 5}}}}));
        Settings settings;
        QCOMPARE(settings.fileMistakes(readFile()).size(), 1);
        settings.resetKeys({{kHostGroup, kHostKey}});
        QVERIFY(!settings.hasUnsavedOwnEdits());
        QVERIFY(settings.save());
        QCOMPARE(settings.fileMistakes(readFile()), QStringList());
    }

    /// A reset of the only value of a wrong group writes nothing in its place.
    void aResetTakesAWrongGroupAway()
    {
        QVERIFY(writeFile(gaps({{CD::innerGapKey(), 11}})));
        Settings settings;
        QVERIFY(writeFile({{CD::gapsGroup(), 5}}));
        settings.reloadPreservingLocalEdits();
        settings.resetKeys({{CD::gapsGroup(), CD::innerGapKey()}});
        QVERIFY(settings.save());
        QCOMPARE(settings.innerGap(), CD::innerGap());
        QVERIFY(!readFile().contains(CD::gapsGroup()));
    }

    /// The setters that write through a helper replace the wrong entry too.
    void aSetterWithAHelperReplacesTheWrongEntry()
    {
        const QString shortcut = CD::workspaceFocusSlotKey(1);
        const QStringList names = CD::shortcutsGlobalGroup().split(QLatin1Char('.'));
        QJsonObject root{{shortcut, QJsonArray{1}}};
        for (auto name = names.crbegin(); name != names.crend(); ++name) {
            root = QJsonObject{{*name, root}};
        }
        root.insert(CD::animationsGroup(), QJsonObject{{CD::animationProfileKey(), 5}});
        QVERIFY(writeFile(root));
        Settings settings;
        QCOMPARE(settings.fileMistakes(root).size(), 2);
        QVERIFY(!settings.hasExplicitAnimationProfile());
        settings.setWorkspaceFocusSlotShortcut(0, QStringLiteral("Meta+F9"));
        QCOMPARE(settings.workspaceFocusSlotShortcut(0), QStringLiteral("Meta+F9"));
        const int duration = settings.animationDuration() + 10;
        settings.setAnimationDuration(duration);
        QCOMPARE(settings.animationDuration(), duration);
        QVERIFY(settings.hasExplicitAnimationProfile());
    }

    /// A reset takes a wrong tree away, also when the program has no tree of its own.
    void aResetTakesAWrongTreeAway()
    {
        const QJsonObject wrong{
            {CD::animationsGroup(), QJsonObject{{CD::motionProfileTreeKey(), 5}, {CD::shaderProfileTreeKey(), 5}}},
            {CD::decorationsGroup(), QJsonObject{{CD::decorationProfileTreeKey(), 5}}},
            {CD::overlaysGroup(), QJsonObject{{CD::overlayShaderTreeKey(), 5}}}};
        QVERIFY(writeFile(wrong));
        Settings settings;
        QCOMPARE(settings.fileMistakes(wrong).size(), 4);
        QVERIFY(settings.save());
        QCOMPARE(settings.fileMistakes(readFile()).size(), 4);
        settings.setMotionProfileTree({});
        settings.setShaderProfileTree({});
        settings.setDecorationProfileTree({});
        settings.setOverlayShaderTree({});
        QVERIFY(settings.hasUnsavedOwnEdits());
        // Another change of the file comes first.
        QJsonObject changed = readFile();
        changed.insert(CD::gapsGroup(), QJsonObject{{CD::outerGapKey(), 13}});
        QVERIFY(writeFile(changed));
        settings.reloadPreservingLocalEdits();
        QCOMPARE(settings.outerGap(), 13);
        QVERIFY(settings.save());
        QVERIFY(!settings.hasUnsavedOwnEdits());
        QCOMPARE(settings.fileMistakes(readFile()), QStringList());
    }

    /// The same for a group inside another one, which a save could take for an old key.
    void aWrongInnerGroupStaysInTheFile()
    {
        const QString top = CD::snappingZonesColorsGroup().section(QLatin1Char('.'), 0, 0);
        const QString inner = CD::snappingZonesColorsGroup().section(QLatin1Char('.'), 1, 1);
        const QJsonObject root{{top, QJsonObject{{inner, 5}}}};
        QVERIFY(writeFile(root));
        Settings settings;
        settings.setOuterGap(14);
        QVERIFY(settings.save());
        QCOMPARE(readFile().value(top).toObject().value(inner), QJsonValue(5));
    }

    /// The width of a column belongs to its kind. A wrong kind does not cost the width that the user wrote.
    void aWrongKindOfWidthLeavesTheWidthInTheFile()
    {
        const auto columns = [](const QJsonValue& kind, double width) {
            return QJsonObject{
                {CD::scrollingGroup(),
                 QJsonObject{{CD::defaultColumnWidthKindKey(), kind}, {CD::defaultColumnWidthValueKey(), width}}}};
        };
        QVERIFY(writeFile(columns(0, 0.6)));
        Settings settings;
        QCOMPARE(settings.scrollingDefaultColumnWidthValue(), 0.6);
        const int kind = settings.scrollingDefaultColumnWidthKind();
        const QJsonObject wrong = columns(QStringLiteral("fixed"), 800);
        QVERIFY(writeFile(wrong));
        settings.reloadPreservingLocalEdits();
        QCOMPARE(settings.scrollingDefaultColumnWidthKind(), kind);
        QVERIFY(settings.scrollingDefaultColumnWidthValue() <= 1.0);
        QVERIFY(settings.save());
        QCOMPARE(readFile().value(CD::scrollingGroup()), wrong.value(CD::scrollingGroup()));
    }

    /// A removed file means the defaults. It is no mistake.
    void aRemovedFileGivesTheDefaults()
    {
        QVERIFY(writeFile(gaps({{CD::innerGapKey(), 11}})));
        Settings settings;
        QVERIFY(QFile::remove(CD::configFilePath()));
        settings.reloadPreservingLocalEdits();
        QCOMPARE(settings.innerGap(), CD::innerGap());
    }

    void aWrongValueOfOneScreenKeepsTheOneFromBefore()
    {
        const QString category = QStringLiteral("Autotile");
        const QString ratio = QStringLiteral("AutotileSplitRatio");
        const QString masters = QStringLiteral("AutotileMasterCount");
        const auto value = [](const Settings& settings, const char* key) {
            return settings.getPerScreenAutotileSettings(kScreen).value(QLatin1String(key));
        };
        QVERIFY(writeFile(onScreen(category, QJsonObject{{ratio, 0.6}, {masters, 1}})));
        Settings settings;
        QCOMPARE(value(settings, "SplitRatio").toDouble(), 0.6);

        QVERIFY(writeFile(onScreen(category, QJsonObject{{ratio, QStringLiteral("half")}, {masters, 2}})));
        settings.reloadPreservingLocalEdits();
        QCOMPARE(value(settings, "SplitRatio").toDouble(), 0.6);
        QCOMPARE(value(settings, "MasterCount").toInt(), 2);
        const QStringList reasons = settings.fileMistakes(readFile());
        QCOMPARE(reasons.size(), 1);
        QVERIFY2(reasons.constFirst().contains(QStringLiteral("AutotileSplitRatio must be a number from ")),
                 qPrintable(reasons.constFirst()));

        const auto inFile = [&](const QString& key) {
            return readFile()
                .value(QStringLiteral("PerScreen"))
                .toObject()
                .value(category)
                .toObject()
                .value(kScreen)
                .toObject()
                .value(key);
        };
        settings.setPerScreenAutotileSetting(kScreen, QStringLiteral("MasterCount"), 3);
        QVERIFY(settings.save());
        QCOMPARE(inFile(masters), QJsonValue(3));
        QCOMPARE(inFile(ratio), QJsonValue(QStringLiteral("half")));
        settings.reloadPreservingLocalEdits();
        QCOMPARE(value(settings, "SplitRatio").toDouble(), 0.6);

        settings.setPerScreenAutotileSetting(kScreen, QStringLiteral("SplitRatio"), 0.7);
        QVERIFY(settings.save());
        QCOMPARE(inFile(ratio), QJsonValue(0.7));
        // The wrong entry does not come back with the next save.
        settings.setPerScreenAutotileSetting(kScreen, QStringLiteral("MasterCount"), 2);
        QVERIFY(settings.save());
        QCOMPARE(inFile(ratio), QJsonValue(0.7));
        QCOMPARE(inFile(masters), QJsonValue(2));
    }

    void aWrongScreenKeepsItsSettings()
    {
        const QString category = QStringLiteral("Autotile");
        QVERIFY(writeFile(onScreen(category, QJsonObject{{QStringLiteral("AutotileMasterCount"), 2}})));
        Settings settings;
        const QVariantMap before = settings.getPerScreenAutotileSettings(kScreen);
        QCOMPARE(before.size(), 1);
        const QList<QJsonObject> wrong{onScreen(category, 5),
                                       {{QStringLiteral("PerScreen"), QJsonObject{{category, 5}}}},
                                       {{QStringLiteral("PerScreen"), 5}}};
        for (const QJsonObject& root : wrong) {
            QVERIFY(writeFile(root));
            settings.reloadPreservingLocalEdits();
            QCOMPARE(settings.fileMistakes(root).size(), 1);
            QCOMPARE(settings.getPerScreenAutotileSettings(kScreen), before);
            QVERIFY(settings.save());
            QCOMPARE(readFile().value(QStringLiteral("PerScreen")), root.value(QStringLiteral("PerScreen")));
        }
    }

    /// The width that the user wrote for a wrong kind stays in the file.
    void aWrongKindOfWidthOfOneScreenLeavesTheWidth()
    {
        const QString category = QStringLiteral("Scrolling");
        const QString kind = QStringLiteral("DefaultColumnWidthKind");
        const QString width = QStringLiteral("DefaultColumnWidthValue");
        QVERIFY(writeFile(onScreen(category, QJsonObject{{kind, 0}, {width, 0.6}})));
        Settings settings;
        QCOMPARE(settings.getPerScreenScrollingSettings(kScreen).size(), 2);
        const QJsonObject wrong = onScreen(category, QJsonObject{{kind, QStringLiteral("fixed")}, {width, 800}});
        QVERIFY(writeFile(wrong));
        settings.reloadPreservingLocalEdits();
        QCOMPARE(settings.fileMistakes(wrong).size(), 1);
        QCOMPARE(settings.getPerScreenScrollingSettings(kScreen).value(kind).toInt(), 0);
        QVERIFY(settings.getPerScreenScrollingSettings(kScreen).value(width).toDouble() <= 1.0);
        QVERIFY(settings.save());
        QVERIFY(settings.save());
        QCOMPARE(readFile().value(QStringLiteral("PerScreen")), wrong.value(QStringLiteral("PerScreen")));

        // The user selects what the file meant, and the width is the same one.
        settings.setPerScreenScrollingSetting(kScreen, kind, 1);
        settings.setPerScreenScrollingSetting(kScreen, width, 800);
        QVERIFY(settings.save());
        QCOMPARE(readFile().value(QStringLiteral("PerScreen")),
                 onScreen(category, QJsonObject{{kind, 1}, {width, 800}}).value(QStringLiteral("PerScreen")));
    }

    /// A wrong entry without a value from before goes when the user clears the settings of the screen.
    void aClearTakesTheWrongEntriesOfTheScreenAway()
    {
        const QString category = QStringLiteral("Autotile");
        const QString ratio = QStringLiteral("AutotileSplitRatio");
        const QString masters = QStringLiteral("AutotileMasterCount");
        const QJsonObject wrong = onScreen(
            category,
            QJsonObject{{ratio, QStringLiteral("half")}, {masters, 2}, {QStringLiteral("AutotileInnerGap"), 5}});
        for (const bool isWhole : {true, false}) {
            QVERIFY(writeFile(wrong));
            Settings settings;
            QCOMPARE(settings.getPerScreenAutotileSettings(kScreen).size(), 2);
            QVERIFY(settings.save());
            const QString top = QStringLiteral("PerScreen");
            QCOMPARE(readFile().value(top), wrong.value(top));
            // The gaps are another card.
            settings.clearPerScreenGapOverride(kScreen);
            QVERIFY(settings.save());
            QCOMPARE(readFile().value(top),
                     onScreen(category, QJsonObject{{ratio, QStringLiteral("half")}, {masters, 2}}).value(top));
            if (isWhole) {
                settings.clearPerScreenAutotileSettings(kScreen);
                // Another change of the file comes first.
                QJsonObject changed = readFile();
                changed.insert(CD::gapsGroup(), QJsonObject{{CD::outerGapKey(), 13}});
                QVERIFY(writeFile(changed));
                QVERIFY(settings.hasUnsavedOwnEdits());
                settings.reloadPreservingLocalEdits();
                QCOMPARE(settings.outerGap(), 13);
            } else {
                settings.clearPerScreenAutotileAlgorithmSettings(kScreen);
                // A new value of the same card does not bring the wrong one back.
                settings.setPerScreenAutotileSetting(kScreen, QStringLiteral("MasterCount"), 3);
            }
            QVERIFY(settings.save());
            QVERIFY(!QJsonDocument(readFile()).toJson().contains("half"));
        }
    }

    /// The backend nests the name of a screen that has a period.
    void aScreenNameWithAPeriodIsNoMistake()
    {
        const QString screen = QStringLiteral("Acme Inc.:DisplayA:1001");
        Settings settings;
        QVERIFY(settings.saveVirtualScreenConfig(screen, splitAt(screen, 0.5)));
        QCOMPARE(settings.fileMistakes(readFile()), QStringList());
        settings.reloadPreservingLocalEdits();
        QVERIFY(settings.saveVirtualScreenConfig(screen, splitAt(screen, 0.3)));
        settings.reloadPreservingLocalEdits();
        QCOMPARE(settings.virtualScreenConfig(screen).screens.size(), 2);
        QCOMPARE(settings.virtualScreenConfig(screen).screens.at(1).region.x(), 0.3);
    }

    /// A caller takes a split back. The document of the backend, which a later write brings to the file, keeps the
    /// wrong entry.
    void aRevertOfTheSplitsKeepsTheWrongEntry()
    {
        const QString group = CD::virtualScreenGroupPrefix() + kScreen;
        const auto backend = createDefaultConfigBackend();
        Settings settings(backend.get(), nullptr, nullptr, nullptr);
        QVERIFY(settings.saveVirtualScreenConfig(kScreen, splitAt(kScreen, 0.5)));
        QVERIFY(writeFile({{group, 5}}));
        settings.reloadPreservingLocalEdits();
        QCOMPARE(settings.virtualScreenConfigs().size(), 1);
        settings.revertVirtualScreenConfigs(settings.virtualScreenConfigs());
        QVERIFY(backend->sync());
        QCOMPARE(readFile().value(group), QJsonValue(5));
    }

    /// The splits of two screens are in one object, because their names start in the same way up to a period.
    void aWrongSplitLeavesTheOtherScreensOfItsObject_data()
    {
        QTest::addColumn<bool>("isWholeObject");
        QTest::newRow("one screen") << false;
        QTest::newRow("the object") << true;
    }

    void aWrongSplitLeavesTheOtherScreensOfItsObject()
    {
        QFETCH(bool, isWholeObject);
        const QString first = QStringLiteral("Acme Inc.:DisplayA:1001");
        const QString second = QStringLiteral("Acme Inc.:DisplayB:1002");
        const QString outer = CD::virtualScreenGroupPrefix() + QStringLiteral("Acme Inc");
        const QString inner = QStringLiteral(":DisplayB:1002");
        Settings settings;
        QVERIFY(settings.saveVirtualScreenConfig(first, splitAt(first, 0.5)));
        QVERIFY(settings.saveVirtualScreenConfig(second, splitAt(second, 0.4)));
        QJsonObject root = readFile();
        QJsonObject screens = root.value(outer).toObject();
        QCOMPARE(screens.size(), 2);
        screens.insert(inner, 5);
        root.insert(outer, isWholeObject ? QJsonValue(5) : QJsonValue(screens));
        QVERIFY(writeFile(root));
        settings.reloadPreservingLocalEdits();
        const QString name = isWholeObject ? outer : outer + QLatin1Char('.') + inner;
        QCOMPARE(settings.fileMistakes(root), QStringList{name + QStringLiteral(" must be an object")});
        QCOMPARE(settings.virtualScreenConfig(first).screens.size(), 2);
        QCOMPARE(settings.virtualScreenConfig(second).screens.size(), 2);
        QVERIFY(settings.save());
        QCOMPARE(readFile().value(outer), root.value(outer));

        QVERIFY(settings.saveVirtualScreenConfig(first, splitAt(first, 0.3)));
        if (!isWholeObject) {
            QCOMPARE(readFile().value(outer).toObject().value(inner), QJsonValue(5));
        }
        settings.reloadPreservingLocalEdits();
        QCOMPARE(settings.virtualScreenConfig(first).screens.at(1).region.x(), 0.3);
        QCOMPARE(settings.virtualScreenConfig(second).screens.at(1).region.x(), 0.4);
    }

    void aClearTakesAWrongScreenAway()
    {
        const QString category = QStringLiteral("Autotile");
        QVERIFY(writeFile(onScreen(category, 5)));
        Settings settings;
        settings.clearPerScreenScrollingSettings(kScreen);
        QVERIFY(settings.save());
        QVERIFY(QJsonDocument(readFile()).toJson().contains("\"Acme:DisplayA:1001\": 5"));
        settings.clearPerScreenAutotileSettings(kScreen);
        QVERIFY(settings.save());
        QVERIFY(!QJsonDocument(readFile()).toJson().contains("Acme:DisplayA:1001"));
    }

    /// A second monitor of the same model gives the screen another ID. Its wrong entries go with it.
    void aRenamedScreenKeepsItsWrongEntries()
    {
        const QString renamed = QStringLiteral("Acme:DisplayA:1001/DP-2");
        const QString top = QStringLiteral("PerScreen");
        const QString category = QStringLiteral("Autotile");
        const QString ratio = QStringLiteral("AutotileSplitRatio");
        const auto ratioOf = [&](const QString& screen) {
            return readFile().value(top).toObject().value(category).toObject().value(screen).toObject().value(ratio);
        };
        Settings settings;
        QVERIFY(settings.saveVirtualScreenConfig(kScreen, splitAt(kScreen, 0.5)));
        settings.setPerScreenAutotileSetting(kScreen, QStringLiteral("SplitRatio"), 0.6);
        QVERIFY(settings.save());
        QJsonObject wrong = onScreen(category, QJsonObject{{ratio, QStringLiteral("half")}});
        wrong.insert(CD::virtualScreenGroupPrefix() + kScreen, 5);
        QVERIFY(writeFile(wrong));
        settings.reloadPreservingLocalEdits();

        QVERIFY(settings.renameVirtualScreenConfig(kScreen, renamed));
        QVERIFY(settings.save());
        QCOMPARE(readFile().value(CD::virtualScreenGroupPrefix() + renamed), QJsonValue(5));
        QVERIFY(!readFile().contains(CD::virtualScreenGroupPrefix() + kScreen));
        QCOMPARE(ratioOf(kScreen), QJsonValue(QStringLiteral("half")));

        settings.renamePerScreenSettings(kScreen, renamed);
        settings.reloadPreservingLocalEdits();
        QVERIFY(settings.save());
        QCOMPARE(ratioOf(renamed), QJsonValue(QStringLiteral("half")));
        QVERIFY(ratioOf(kScreen).isUndefined());
        QCOMPARE(settings.getPerScreenAutotileSettings(renamed).value(QStringLiteral("SplitRatio")).toDouble(), 0.6);
        QCOMPARE(settings.virtualScreenConfig(renamed).screens.size(), 2);
        settings.setPerScreenAutotileSetting(renamed, QStringLiteral("SplitRatio"), 0.7);
        QVERIFY(settings.save());
        QCOMPARE(ratioOf(renamed), QJsonValue(0.7));
    }

    /// The file has settings under both IDs of a renamed screen, and one of them is wrong.
    void aRenameKeepsTheGoodSettings_data()
    {
        QTest::addColumn<bool>("isOldWrong");
        QTest::newRow("old") << true;
        QTest::newRow("new") << false;
    }

    void aRenameKeepsTheGoodSettings()
    {
        QFETCH(bool, isOldWrong);
        const QString renamed = QStringLiteral("Acme:DisplayA:1001/DP-2");
        const QString prefix = CD::virtualScreenGroupPrefix();
        const QJsonObject wrong{{QStringLiteral("AutotileSplitRatio"), QStringLiteral("half")}};
        const QJsonObject good{{QStringLiteral("AutotileSplitRatio"), 0.7}};
        QJsonObject root{
            {QStringLiteral("PerScreen"),
             QJsonObject{{QStringLiteral("Autotile"),
                          QJsonObject{{kScreen, isOldWrong ? wrong : good}, {renamed, isOldWrong ? good : wrong}}}}}};
        {
            Settings writer;
            QVERIFY(writer.saveVirtualScreenConfig(kScreen, splitAt(kScreen, 0.3)));
        }
        const QJsonValue split = readFile().value(prefix + kScreen);
        root.insert(prefix + kScreen, isOldWrong ? QJsonValue(5) : split);
        root.insert(prefix + renamed, isOldWrong ? split : QJsonValue(5));
        QVERIFY(writeFile(root));
        Settings settings;
        QCOMPARE(settings.fileMistakes(root).size(), 2);
        settings.renameVirtualScreenConfig(kScreen, renamed);
        settings.renamePerScreenSettings(kScreen, renamed);
        settings.reloadPreservingLocalEdits();
        QVERIFY(settings.save());
        QCOMPARE(settings.fileMistakes(readFile()), QStringList());
        settings.reloadPreservingLocalEdits();
        QCOMPARE(settings.getPerScreenAutotileSettings(renamed).value(QStringLiteral("SplitRatio")).toDouble(), 0.7);
        QCOMPARE(settings.virtualScreenConfig(renamed).screens.size(), 2);
        QVERIFY(!readFile().contains(prefix + kScreen));
    }

    /// An entry without a name is on no screen, so a rename does not take it away.
    void aRenameLeavesAnEntryWithoutAName()
    {
        const QJsonObject good{{QStringLiteral("AutotileSplitRatio"), 0.7}};
        const QJsonObject screens{{QString(), 5}, {QStringLiteral("Other:Screen:1"), good}};
        const QJsonObject root{{QStringLiteral("PerScreen"), QJsonObject{{QStringLiteral("Autotile"), screens}}}};
        QVERIFY(writeFile(root));
        Settings settings;
        QCOMPARE(settings.fileMistakes(root).size(), 1);
        settings.renamePerScreenSettings(kScreen, QStringLiteral("Acme:DisplayA:1001/DP-2"));
        settings.setInnerGap(21);
        QVERIFY(settings.save());
        QCOMPARE(settings.fileMistakes(readFile()).size(), 1);
    }

    /// The split of a screen whose name has a period has a value without the number of its part.
    void aStrayValueIsOfItsOwnSplit_data()
    {
        QTest::addColumn<bool>("isSplitGood");
        QTest::newRow("beside a good split") << true;
        QTest::newRow("in place of a value") << false;
    }

    void aStrayValueIsOfItsOwnSplit()
    {
        QFETCH(bool, isSplitGood);
        const QString screen = QStringLiteral("Dell Inc.:U2722D:115107");
        const QString outer = CD::virtualScreenGroupPrefix() + QStringLiteral("Dell Inc");
        const QString inner = QStringLiteral(":U2722D:115107");
        Settings settings;
        QVERIFY(settings.saveVirtualScreenConfig(screen, splitAt(screen, 0.5)));
        QJsonObject split = readFile().value(outer).toObject().value(inner).toObject();
        QVERIFY(!split.isEmpty());
        split.insert(CD::virtualScreenXKey(), 0.5);
        if (!isSplitGood) {
            split.remove(QStringLiteral("1/") + CD::virtualScreenXKey());
        }
        QVERIFY(writeFile({{outer, QJsonObject{{inner, split}}}}));
        settings.reloadPreservingLocalEdits();
        QCOMPARE(settings.fileMistakes(readFile()).size(), isSplitGood ? 0 : 1);
        QCOMPARE(settings.virtualScreenConfig(screen).screens.size(), 2);
        QCOMPARE(settings.virtualScreenConfig(screen).screens.at(1).region.x(), 0.5);
        QVERIFY(settings.saveVirtualScreenConfig(screen, splitAt(screen, 0.3)));
        settings.reloadPreservingLocalEdits();
        QCOMPARE(settings.virtualScreenConfig(screen).screens.at(1).region.x(), 0.3);
        QCOMPARE(settings.fileMistakes(readFile()), QStringList());
    }

    /// The last part of a name with a period can look like a part of a split.
    void aNestedNameWithANumberIsAScreen()
    {
        const QString screen = QStringLiteral("Acme:Panel 2.0/DP-1");
        const QString outer = CD::virtualScreenGroupPrefix() + QStringLiteral("Acme:Panel 2");
        Settings settings;
        QVERIFY(settings.saveVirtualScreenConfig(screen, splitAt(screen, 0.5)));
        const QJsonObject wrong{{outer, QJsonObject{{QStringLiteral("0/DP-1"), 5}}}};
        QVERIFY(writeFile(wrong));
        settings.reloadPreservingLocalEdits();
        QCOMPARE(settings.fileMistakes(wrong).size(), 1);
        QCOMPARE(settings.virtualScreenConfig(screen).screens.size(), 2);
        QVERIFY(settings.saveVirtualScreenConfig(screen, splitAt(screen, 0.3)));
        settings.reloadPreservingLocalEdits();
        QCOMPARE(settings.virtualScreenConfig(screen).screens.at(1).region.x(), 0.3);
    }

    /// A user writes the parts as objects, in place of "0/x". A new split replaces them.
    void aNewSplitReplacesPartsThatAreObjects_data()
    {
        QTest::addColumn<QString>("name");
        QTest::newRow("number") << QStringLiteral("0");
        QTest::newRow("text") << QStringLiteral("left");
    }

    void aNewSplitReplacesPartsThatAreObjects()
    {
        QFETCH(QString, name);
        const QString group = CD::virtualScreenGroupPrefix() + kScreen;
        const QJsonObject part{{CD::virtualScreenXKey(), 0}, {CD::virtualScreenWidthKey(), 0.5}};
        const QJsonObject wrong{{CD::virtualScreenCountKey(), 2}, {name, part}, {QStringLiteral("1"), part}};
        QVERIFY(writeFile({{group, wrong}}));
        Settings settings;
        QCOMPARE(settings.fileMistakes(readFile()),
                 QStringList{group + QStringLiteral(" is not a valid split of the screen")});
        QVERIFY(settings.save());
        QCOMPARE(readFile().value(group), QJsonValue(wrong));
        QVERIFY(settings.saveVirtualScreenConfig(kScreen, splitAt(kScreen, 0.5)));
        QVERIFY(!readFile().value(group).toObject().contains(name));
        QCOMPARE(settings.fileMistakes(readFile()), QStringList());
    }

    /// A value beside the splits of other screens stays, and a change of those splits stays too.
    void aValueBesideOtherSplitsLeavesThem()
    {
        const QString screen = QStringLiteral("Acme Inc.:DisplayA:1001");
        const QString outer = CD::virtualScreenGroupPrefix() + QStringLiteral("Acme Inc");
        Settings settings;
        QVERIFY(settings.saveVirtualScreenConfig(screen, splitAt(screen, 0.5)));
        QJsonObject root = readFile();
        QJsonObject screens = root.value(outer).toObject();
        screens.insert(CD::virtualScreenCountKey(), 2);
        root.insert(outer, screens);
        QVERIFY(writeFile(root));
        settings.reloadPreservingLocalEdits();
        QCOMPARE(settings.fileMistakes(root),
                 QStringList{outer + QStringLiteral(" is not a valid split of the screen")});
        for (const double start : {0.3, 0.4}) {
            QVERIFY(settings.saveVirtualScreenConfig(screen, splitAt(screen, start)));
            QCOMPARE(readFile().value(outer).toObject().value(CD::virtualScreenCountKey()), QJsonValue(2));
            settings.reloadPreservingLocalEdits();
            QCOMPARE(settings.virtualScreenConfig(screen).screens.at(1).region.x(), start);
        }
        // The split beside the value is wrong too.
        root = readFile();
        screens = root.value(outer).toObject();
        screens.insert(QStringLiteral(":DisplayA:1001"), 5);
        root.insert(outer, screens);
        QVERIFY(writeFile(root));
        settings.reloadPreservingLocalEdits();
        QCOMPARE(settings.fileMistakes(root).size(), 2);
        QCOMPARE(settings.virtualScreenConfig(screen).screens.size(), 2);
        QVERIFY(settings.save());
        QCOMPARE(readFile().value(outer), root.value(outer));
    }

    /// The program did not know a split for this screen before.
    void aNewSplitReplacesAWrongOneFromTheStart()
    {
        const QString screen = QStringLiteral("Acme Inc.:DisplayA:1001");
        const QString outer = CD::virtualScreenGroupPrefix() + QStringLiteral("Acme Inc");
        const QString inner = QStringLiteral(":DisplayA:1001");
        const QJsonObject root{{outer, QJsonObject{{inner, 5}}}};
        QVERIFY(writeFile(root));
        Settings settings;
        QCOMPARE(settings.fileMistakes(root),
                 QStringList{outer + QLatin1Char('.') + inner + QStringLiteral(" must be an object")});
        QVERIFY(settings.save());
        QCOMPARE(readFile().value(outer), root.value(outer));
        QVERIFY(settings.saveVirtualScreenConfig(screen, splitAt(screen, 0.3)));
        settings.reloadPreservingLocalEdits();
        QCOMPARE(settings.virtualScreenConfig(screen).screens.size(), 2);
        QCOMPARE(settings.fileMistakes(readFile()), QStringList());
    }

    /// A user writes the name of the screen with its period as one name.
    void aSplitUnderANameWithAPeriodIsTold()
    {
        const QString screen = QStringLiteral("Acme Inc.:DisplayA:1001");
        const QString outer = CD::virtualScreenGroupPrefix() + QStringLiteral("Acme Inc");
        const QString flat = CD::virtualScreenGroupPrefix() + screen;
        Settings settings;
        QVERIFY(settings.saveVirtualScreenConfig(screen, splitAt(screen, 0.5)));
        const QJsonObject split = readFile().value(outer).toObject().value(QStringLiteral(":DisplayA:1001")).toObject();
        QVERIFY(!split.isEmpty());
        QVERIFY(writeFile({{flat, split}}));
        settings.reloadPreservingLocalEdits();
        QCOMPARE(settings.fileMistakes(readFile()).size(), 1);
        QCOMPARE(settings.virtualScreenConfig(screen).screens.size(), 2);
        QVERIFY(settings.save());
        QCOMPARE(readFile().value(flat), QJsonValue(split));
        QVERIFY(settings.saveVirtualScreenConfig(screen, splitAt(screen, 0.3)));
        QVERIFY(!readFile().contains(flat));
        settings.reloadPreservingLocalEdits();
        QCOMPARE(settings.virtualScreenConfig(screen).screens.at(1).region.x(), 0.3);
    }

    /// A removed split and a reset take a split away that the user wrote as something else.
    void aWrongSplitGoesWithItsSplit_data()
    {
        QTest::addColumn<bool>("reset");
        QTest::newRow("removed") << false;
        QTest::newRow("reset") << true;
    }

    void aWrongSplitGoesWithItsSplit()
    {
        QFETCH(bool, reset);
        const QString group = CD::virtualScreenGroupPrefix() + kScreen;
        Settings settings;
        QVERIFY(settings.saveVirtualScreenConfig(kScreen, splitAt(kScreen, 0.5)));
        QVERIFY(writeFile({{group, 5}}));
        settings.reloadPreservingLocalEdits();
        QCOMPARE(settings.virtualScreenConfig(kScreen).screens.size(), 2);
        QVERIFY(settings.save());
        QCOMPARE(readFile().value(group), QJsonValue(5));
        if (reset) {
            QVERIFY(settings.reset());
        } else {
            QVERIFY(settings.saveVirtualScreenConfig(kScreen, {.physicalScreenId = kScreen, .screens = {}}));
        }
        QVERIFY(!readFile().contains(group));
        QVERIFY(settings.virtualScreenConfig(kScreen).screens.isEmpty());
    }

    void aWrongSplitOfAScreenKeepsTheOneFromBefore()
    {
        const auto split = [](double secondStart) {
            return QJsonObject{{CD::virtualScreenGroupPrefix() + kScreen,
                                QJsonObject{{CD::virtualScreenCountKey(), 2},
                                            {QStringLiteral("0/x"), 0.0},
                                            {QStringLiteral("0/y"), 0.0},
                                            {QStringLiteral("0/width"), 0.5},
                                            {QStringLiteral("0/height"), 1.0},
                                            {QStringLiteral("1/x"), secondStart},
                                            {QStringLiteral("1/y"), 0.0},
                                            {QStringLiteral("1/width"), 0.5},
                                            {QStringLiteral("1/height"), 1.0}}}};
        };
        QVERIFY(writeFile(split(0.5)));
        Settings settings;
        QCOMPARE(settings.fileMistakes(readFile()), QStringList());
        QCOMPARE(settings.virtualScreenConfig(kScreen).screens.size(), 2);

        const QJsonObject wrong = split(0.2);
        QVERIFY(writeFile(wrong));
        settings.reloadPreservingLocalEdits();
        QCOMPARE(settings.fileMistakes(wrong).size(), 1);
        QCOMPARE(settings.virtualScreenConfig(kScreen).screens.size(), 2);
        QCOMPARE(settings.virtualScreenConfig(kScreen).screens.at(1).region.x(), 0.5);
        QVERIFY(settings.save());
        QCOMPARE(readFile().value(wrong.constBegin().key()), wrong.constBegin().value());

        // A text reads as the default of the value, which would fit here.
        QJsonObject values = split(0.5).constBegin()->toObject();
        values.insert(QStringLiteral("0/y"), QStringLiteral("top"));
        QCOMPARE(settings.fileMistakes({{wrong.constBegin().key(), values}}),
                 QStringList{wrong.constBegin().key() + QStringLiteral(" is not a valid split of the screen")});
    }
};

QTEST_MAIN(TestSettingsMistakes)
#include "test_settings_mistakes.moc"
