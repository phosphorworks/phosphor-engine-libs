// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_scrolling_columns_config_page.cpp
 * @brief Scrolling > Columns, a per-monitor ConfigPage over Settings, and the
 *        scrolling overrides part (PerScreenOverrides::scrolling).
 *
 * These cases pin what ScrollingColumnsPage.qml relies on: the page owns the
 * same keys as before it became data, the pickers get the schema's choices,
 * the values follow the hand-written width setters that the page writes
 * through, every anchor of the data is an anchor of the page QML, and the
 * overrides part reads, writes, reports and clears the overrides of one
 * screen and one section.
 */

#include "placementsettingsnamespace.h"

#include <QFile>
#include <QJSEngine>
#include <QSet>
#include <QSignalSpy>
#include <QTest>

#include <PhosphorConfig/Schema.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/SettingsInterfaces.h>
#include "helpers/IsolatedConfigGuard.h"
#include "pages/choiceoptions.h"
#include "pages/configpage.h"
#include "pages/pagedata.h"
#include "pages/perscreenoverrides.h"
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

const QString kFirstScreen = QStringLiteral("DP-1");
const QString kSecondScreen = QStringLiteral("HDMI-A-1");

} // namespace

QString readSource(const QString& path)
{
    return PlacementTest::readModuleFile(QStringLiteral("qml/pages/") + path);
}

class TestScrollingColumnsConfigPage : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    /// The page owns the keys that its manifest listed by hand before the
    /// page became data, so its dirty mark, Reset and Discard cover the same
    /// settings.
    void data_ownsTheSameKeys()
    {
        using CD = ConfigDefaults;
        const QString group = CD::scrollingGroup();
        const KeySet keys{
            {group, CD::enabledKey()},
            {group, CD::defaultColumnWidthKindKey()},
            {group, CD::defaultColumnWidthValueKey()},
            {group, CD::defaultColumnWidthPresetIndexKey()},
            {group, CD::defaultColumnDisplayKey()},
            {group, CD::defaultWindowHeightKindKey()},
            {group, CD::defaultWindowHeightValueKey()},
            {group, CD::defaultWindowHeightPresetIndexKey()},
            {group, CD::presetColumnWidthsKey()},
            {group, CD::presetWindowHeightsKey()},
            {group, CD::defaultTemplateKey()},
        };
        QCOMPARE(keySet(scrollingColumnsPageEntries()), keys);
        QCOMPARE(scrollingColumnsPageEntries().size(), keys.size());
    }

    /// Each value is the one Settings holds for its key, a write from the page
    /// goes to Settings, and a write through the hand-written width setters,
    /// as the page does for the two width keys, reaches the values.
    void values_readAndWriteTheSettings()
    {
        using CD = ConfigDefaults;
        IsolatedConfigGuard guard;
        Settings settings;
        SettingsValueSource source(settings);
        ConfigPage page(QStringLiteral("scrolling-columns"), source, scrollingColumnsPageEntries());
        const auto value = [&page](const char* anchor) {
            return page.values()->value(QLatin1String(anchor));
        };
        QCOMPARE(value("defaultColumnDisplay").toInt(), settings.scrollingDefaultColumnDisplay());
        QCOMPARE(value("presetColumnWidths").toString(), settings.scrollingPresetColumnWidthsString());

        QJSEngine engine;
        QJSEngine::setObjectOwnership(&page, QJSEngine::CppOwnership);
        engine.globalObject().setProperty(QStringLiteral("page"), engine.newQObject(&page));
        const int index = settings.scrollingDefaultWindowHeightPresetIndex() == 1 ? 2 : 1;
        engine.evaluate(QStringLiteral("page.values.defaultWindowHeightPresetIndex = %1").arg(index));
        QCOMPARE(settings.scrollingDefaultWindowHeightPresetIndex(), index);
        const QString heights = settings.scrollingPresetWindowHeightsString();
        engine.evaluate(QStringLiteral("page.values.presetWindowHeights = \"0.5\""));
        QVERIFY(settings.scrollingPresetWindowHeightsString() != heights);
        QCOMPARE(value("presetWindowHeights").toString(), settings.scrollingPresetWindowHeightsString());

        // A kind change through its setter seeds a pixel width that fits the
        // kind, and the page sees both keys move.
        settings.setScrollingDefaultColumnWidthKind(CD::scrollingWidthKindProportion());
        settings.setScrollingDefaultColumnWidthKind(CD::scrollingWidthKindFixed());
        QCOMPARE(value("defaultColumnWidthKind").toInt(), CD::scrollingWidthKindFixed());
        QVERIFY(value("defaultColumnWidthValue").toDouble() >= CD::scrollingDefaultColumnWidthFixedMin());
        QCOMPARE(value("defaultColumnWidthValue").toDouble(), settings.scrollingDefaultColumnWidthValue());
    }

    /// The three pickers offer the schema's choices, in order.
    void options_areTheSchemaChoices_data()
    {
        QTest::addColumn<QString>("anchor");
        QTest::addColumn<QString>("key");
        using CD = ConfigDefaults;
        QTest::newRow("width kind") << QStringLiteral("defaultColumnWidthKind") << CD::defaultColumnWidthKindKey();
        QTest::newRow("display") << QStringLiteral("defaultColumnDisplay") << CD::defaultColumnDisplayKey();
        QTest::newRow("height kind") << QStringLiteral("defaultWindowHeightKind") << CD::defaultWindowHeightKindKey();
    }
    void options_areTheSchemaChoices()
    {
        QFETCH(QString, anchor);
        QFETCH(QString, key);
        IsolatedConfigGuard guard;
        Settings settings;
        SettingsValueSource source(settings);
        ConfigPage page(QStringLiteral("scrolling-columns"), source, scrollingColumnsPageEntries());
        const QString group = ConfigDefaults::scrollingGroup();
        const QVariantList options = page.options(anchor);
        QVERIFY(!options.isEmpty());
        QCOMPARE(options, choiceOptions(group, key, settings.schema().choicesFor(group, key)));
    }

    /// The scrolling overrides part keeps the overrides of each screen apart,
    /// the sizing section reports and clears only the sizing keys, and the
    /// axis section only the strip direction.
    void overrides_areKeptPerScreenAndSection()
    {
        using CD = ConfigDefaults;
        IsolatedConfigGuard guard;
        Settings settings;
        PerScreenOverrides* overrides = PerScreenOverrides::scrolling(settings, &settings);
        QSignalSpy changed(overrides, &PerScreenOverrides::changed);
        const QString display = QLatin1String(PerScreenScrollingKey::DefaultColumnDisplay);
        const QString axis = QLatin1String(PerScreenScrollingKey::StripAxis);

        overrides->setOverride(kFirstScreen, display, 1);
        QVERIFY(changed.count() > 0);
        QCOMPARE(overrides->overrides(kFirstScreen).value(display).toInt(), 1);
        QVERIFY(overrides->overrides(kSecondScreen).isEmpty());
        QVERIFY(overrides->hasOverrides(kFirstScreen, QStringLiteral("sizing")));
        QVERIFY(!overrides->hasOverrides(kFirstScreen, QStringLiteral("axis")));
        QVERIFY(!overrides->hasOverrides(kSecondScreen, QStringLiteral("sizing")));

        overrides->setOverride(kFirstScreen, axis, CD::scrollingStripAxisVertical());
        overrides->setOverride(kSecondScreen, axis, CD::scrollingStripAxisVertical());
        QVERIFY(overrides->hasOverrides(kFirstScreen, QStringLiteral("axis")));
        QVERIFY(!overrides->hasOverrides(kSecondScreen, QStringLiteral("sizing")));

        changed.clear();
        overrides->clearOverrides(kFirstScreen, QStringLiteral("sizing"));
        QVERIFY(changed.count() > 0);
        QVERIFY(!overrides->hasOverrides(kFirstScreen, QStringLiteral("sizing")));
        QVERIFY(overrides->hasOverrides(kFirstScreen, QStringLiteral("axis")));
        QVERIFY(overrides->hasOverrides(kSecondScreen, QStringLiteral("axis")));

        overrides->clearOverrides(kFirstScreen, QStringLiteral("axis"));
        QVERIFY(overrides->overrides(kFirstScreen).isEmpty());
        QVERIFY(overrides->hasOverrides(kSecondScreen, QStringLiteral("axis")));
        // The global value does not move.
        QCOMPARE(settings.scrollingDefaultColumnDisplay(), CD::scrollingDefaultColumnDisplay());
    }

    /// Every anchor of the data is bound in the page QML, and every section of
    /// the data is a card there. The keys with no row (the enable switch and
    /// the default template) have no section.
    void data_anchorsAreThePageAnchors()
    {
        const QString text = readSource(QStringLiteral("scrolling/ScrollingColumnsPage.qml"));
        QVERIFY(!text.isEmpty());
        int checked = 0;
        for (const PhosphorControl::ConfigEntry& entry : scrollingColumnsPageEntries()) {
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

QTEST_MAIN(TestScrollingColumnsConfigPage)
#include "test_scrolling_columns_config_page.moc"
