// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_tiling_algorithm_config_page.cpp
 * @brief Tiling > Algorithm, a per-monitor ConfigPage over Settings, and the
 *        rows of the algorithm that the simple Tiling page shares with it.
 *
 * These cases pin what TilingAlgorithmPage.qml and TilingSimplePage.qml rely
 * on: the page owns the same keys as before it became data, the simple page
 * binds the same keys with the same anchors, the ranges of the sliders are
 * the ranges of ConfigDefaults, the shape picker gets the schema's choices,
 * the values read and write Settings, and every anchor of the data is an
 * anchor of the page QML.
 */

#include "placementsettingsnamespace.h"

#include <QFile>
#include <QJSEngine>
#include <QSet>
#include <QTest>

#include <PhosphorConfig/Schema.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/Settings.h>
#include "helpers/IsolatedConfigGuard.h"
#include "pages/choiceoptions.h"
#include "pages/configpage.h"
#include "pages/pagedata.h"
#include "pages/settingsvaluesource.h"
#include "qmlsource.h"

using namespace PhosphorPlacementSettings;
using PhosphorPlacementSettings::TestHelpers::IsolatedConfigGuard;

namespace {

using KeySet = QSet<std::pair<QString, QString>>;

KeySet keySet(const QList<PhosphorControl::ConfigEntry>& entries)
{
    KeySet out;
    for (const PhosphorControl::ConfigEntry& entry : entries) {
        out.insert({entry.group, entry.key});
    }
    return out;
}

} // namespace

QString readSource(const QString& fileName)
{
    return PlacementTest::readModuleFile(QStringLiteral("qml/pages/tiling/") + fileName);
}

class TestTilingAlgorithmConfigPage : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    /// The page owns the keys that its manifest listed by hand before the
    /// page became data, so its dirty mark, Reset and Discard cover the same
    /// settings.
    void data_ownsTheSameKeys()
    {
        using CD = ConfigDefaults;
        const QString group = CD::tilingAlgorithmGroup();
        const KeySet keys{
            {group, CD::defaultKey()},
            {group, CD::splitRatioKey()},
            {group, CD::splitRatioStepKey()},
            {group, CD::masterCountKey()},
            {group, CD::maxWindowsKey()},
            {group, CD::perAlgorithmSettingsKey()},
            {group, CD::singleWindowAspectKey()},
        };
        QCOMPARE(keySet(tilingAlgorithmPageEntries()), keys);
        QCOMPARE(tilingAlgorithmPageEntries().size(), keys.size());
    }

    /// Each key of the algorithm that the simple page binds has the anchor
    /// that Tiling > Algorithm gives it, so both pages bind it by one name.
    void simpleData_usesTheAnchorsOfTheAlgorithmPage()
    {
        const QString group = ConfigDefaults::tilingAlgorithmGroup();
        QHash<QString, QString> anchorOfKey;
        for (const PhosphorControl::ConfigEntry& entry : tilingAlgorithmPageEntries()) {
            anchorOfKey.insert(entry.key, entry.anchor);
        }
        int shared = 0;
        for (const PhosphorControl::ConfigEntry& entry : tilingSimplePageEntries()) {
            if (entry.group != group) {
                continue;
            }
            QCOMPARE(entry.anchor, anchorOfKey.value(entry.key));
            ++shared;
        }
        QCOMPARE(shared, 4);
    }

    /// The ranges that the sliders read from meta() are the ranges that
    /// ConfigDefaults gives and that the tuning part clamps to.
    void meta_rangesAreTheConfigDefaults()
    {
        using CD = ConfigDefaults;
        IsolatedConfigGuard guard;
        Settings settings;
        SettingsValueSource source(settings);
        ConfigPage page(QStringLiteral("tiling-algorithm"), source, tilingAlgorithmPageEntries());
        const auto checkRange = [&page](const char* anchor, double minimum, double maximum) {
            const QVariantMap meta = page.meta(QLatin1String(anchor));
            QCOMPARE(meta.value(QStringLiteral("minimum")).toDouble(), minimum);
            QCOMPARE(meta.value(QStringLiteral("maximum")).toDouble(), maximum);
        };
        checkRange("maxWindows", CD::autotileMaxWindowsMin(), CD::autotileMaxWindowsMax());
        checkRange("masterCount", CD::autotileMasterCountMin(), CD::autotileMasterCountMax());
        checkRange("masterRatio", CD::autotileSplitRatioMin(), CD::autotileSplitRatioMax());
        checkRange("ratioStepSize", CD::autotileSplitRatioStepMin(), CD::autotileSplitRatioStepMax());
    }

    /// The shape picker offers the schema's choices, in order.
    void options_areTheSchemaChoices()
    {
        using CD = ConfigDefaults;
        IsolatedConfigGuard guard;
        Settings settings;
        SettingsValueSource source(settings);
        ConfigPage page(QStringLiteral("tiling-algorithm"), source, tilingAlgorithmPageEntries());
        const QString group = CD::tilingAlgorithmGroup();
        const QString key = CD::singleWindowAspectKey();
        const QVariantList options = page.options(QStringLiteral("singleWindowShape"));
        QVERIFY(!options.isEmpty());
        QCOMPARE(options, choiceOptions(group, key, settings.schema().choicesFor(group, key)));
    }

    /// Each value is the one Settings holds for its key, and a write from the
    /// page goes to Settings. The global tuning keys are only read: the page
    /// writes the tuning through the setters of the `tuning` part.
    void values_readAndWriteTheSettings()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        SettingsValueSource source(settings);
        ConfigPage page(QStringLiteral("tiling-algorithm"), source, tilingAlgorithmPageEntries());
        const auto value = [&page](const char* anchor) {
            return page.values()->value(QLatin1String(anchor));
        };
        QCOMPARE(value("defaultAlgorithm").toString(), settings.defaultAutotileAlgorithm());
        QCOMPARE(value("masterRatio").toDouble(), settings.autotileSplitRatio());
        QCOMPARE(value("maxWindows").toInt(), settings.autotileMaxWindows());
        QCOMPARE(value("masterCount").toInt(), settings.autotileMasterCount());

        QJSEngine engine;
        QJSEngine::setObjectOwnership(&page, QJSEngine::CppOwnership);
        engine.globalObject().setProperty(QStringLiteral("page"), engine.newQObject(&page));
        engine.evaluate(QStringLiteral("page.values.defaultAlgorithm = \"grid\""));
        QCOMPARE(settings.defaultAutotileAlgorithm(), QStringLiteral("grid"));
        engine.evaluate(QStringLiteral("page.values.ratioStepSize = 0.1"));
        QCOMPARE(settings.autotileSplitRatioStep(), 0.1);
        const int shape = settings.autotileSingleWindowAspectInt() == 1 ? 2 : 1;
        engine.evaluate(QStringLiteral("page.values.singleWindowShape = %1").arg(shape));
        QCOMPARE(settings.autotileSingleWindowAspectInt(), shape);

        settings.setDefaultAutotileAlgorithm(QStringLiteral("bsp"));
        QCOMPARE(value("defaultAlgorithm").toString(), QStringLiteral("bsp"));
    }

    /// Every anchor of the data is bound in the page QML, and every section of
    /// the data is a card there. The per-algorithm map has no row: the
    /// `tuning` part reads and writes it.
    void data_anchorsAreThePageAnchors()
    {
        const QString text = readSource(QStringLiteral("TilingAlgorithmPage.qml"));
        QVERIFY(!text.isEmpty());
        int checked = 0;
        for (const PhosphorControl::ConfigEntry& entry : tilingAlgorithmPageEntries()) {
            if (entry.section.isEmpty()) {
                continue;
            }
            QVERIFY2(PlacementTest::bindsAnchor(text, entry.anchor), qPrintable(entry.anchor));
            QVERIFY2(PlacementTest::hasSearchAnchor(text, entry.section), qPrintable(entry.section));
            ++checked;
        }
        QVERIFY(checked > 0);
    }
};

QTEST_MAIN(TestTilingAlgorithmConfigPage)
#include "test_tiling_algorithm_config_page.moc"
