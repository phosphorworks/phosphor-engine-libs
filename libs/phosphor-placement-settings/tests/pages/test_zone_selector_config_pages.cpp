// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_zone_selector_config_pages.cpp
 * @brief Snapping > Zone Selector and Scrolling > Strip Selector, each a
 *        per-monitor ConfigPage over Settings, and the two parts of a
 *        per-monitor page: the shared scope (MonitorScope) and the overrides
 *        of the selector (PerScreenOverrides).
 *
 * These cases pin what the two pages and their shared cards rely on: each
 * page owns the same keys as before it became data, the ranges come from the
 * schema, the arrangement picker gets the schema's choices, every anchor of
 * the data is an anchor of the page QML or of a card it hosts, the overrides
 * part reads, writes, reports and clears the overrides of one screen and one
 * section, and the scope goes back to "All Monitors" when its screen goes.
 */

#include "placementsettingsnamespace.h"

#include <QFile>
#include <QJSEngine>
#include <QSet>
#include <QSignalSpy>
#include <QTest>

#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/SettingsInterfaces.h>
#include "helpers/IsolatedConfigGuard.h"
#include "pages/choiceoptions.h"
#include "pages/configpage.h"
#include "pages/monitorscope.h"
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

QVariantMap screen(const QString& name)
{
    return {{QStringLiteral("name"), name}};
}

const QString kFirstScreen = QStringLiteral("DP-1");
const QString kSecondScreen = QStringLiteral("HDMI-A-1");

} // namespace

QString readSource(const QString& path)
{
    return PlacementTest::readModuleFile(QStringLiteral("qml/pages/") + path);
}

class TestZoneSelectorConfigPages : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    /// Each page owns the keys that its manifest listed by hand before the
    /// page became data, so its dirty mark, Reset and Discard cover the same
    /// settings.
    void data_ownsTheSameKeys()
    {
        using CD = ConfigDefaults;
        const QString snapping = CD::snappingZoneSelectorGroup();
        const KeySet snappingKeys{
            {snapping, CD::enabledKey()},       {snapping, CD::triggerDistanceKey()},
            {snapping, CD::positionKey()},      {snapping, CD::layoutModeKey()},
            {snapping, CD::sizeModeKey()},      {snapping, CD::gridColumnsKey()},
            {snapping, CD::maxRowsKey()},       {snapping, CD::previewWidthKey()},
            {snapping, CD::previewHeightKey()}, {snapping, CD::previewLockAspectKey()},
        };
        QCOMPARE(keySet(snappingZoneSelectorPageEntries()), snappingKeys);
        QCOMPARE(snappingZoneSelectorPageEntries().size(), snappingKeys.size());

        const QString scrolling = CD::scrollingZoneSelectorGroup();
        const KeySet scrollingKeys{
            {scrolling, CD::enabledKey()},           {scrolling, CD::triggerDistanceKey()},
            {scrolling, CD::positionKey()},          {scrolling, CD::sizeModeKey()},
            {scrolling, CD::previewWidthKey()},      {scrolling, CD::previewHeightKey()},
            {scrolling, CD::previewLockAspectKey()},
        };
        QCOMPARE(keySet(scrollingZoneSelectorPageEntries()), scrollingKeys);
        QCOMPARE(scrollingZoneSelectorPageEntries().size(), scrollingKeys.size());
    }

    /// Each value is the one Settings holds for its key, and a write from the
    /// page goes to Settings.
    void values_readAndWriteTheSettings()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        SettingsValueSource source(settings);
        ConfigPage snapping(QStringLiteral("snapping-zoneselector"), source, snappingZoneSelectorPageEntries());
        ConfigPage scrolling(QStringLiteral("scrolling-zoneselector"), source, scrollingZoneSelectorPageEntries());
        QCOMPARE(snapping.values()->value(QStringLiteral("gridColumns")).toInt(), settings.zoneSelectorGridColumns());
        QCOMPARE(scrolling.values()->value(QStringLiteral("triggerDistance")).toInt(),
                 settings.scrollingZoneSelectorTriggerDistance());

        QJSEngine engine;
        QJSEngine::setObjectOwnership(&snapping, QJSEngine::CppOwnership);
        QJSEngine::setObjectOwnership(&scrolling, QJSEngine::CppOwnership);
        engine.globalObject().setProperty(QStringLiteral("snapping"), engine.newQObject(&snapping));
        engine.globalObject().setProperty(QStringLiteral("scrolling"), engine.newQObject(&scrolling));
        engine.evaluate(
            QStringLiteral("snapping.values.zoneSelectorEnabled = %1").arg(!settings.zoneSelectorEnabled()));
        QCOMPARE(snapping.values()->value(QStringLiteral("zoneSelectorEnabled")).toBool(),
                 settings.zoneSelectorEnabled());
        const int width = settings.scrollingZoneSelectorPreviewWidth() == 200 ? 210 : 200;
        engine.evaluate(QStringLiteral("scrolling.values.previewWidth = %1").arg(width));
        QCOMPARE(settings.scrollingZoneSelectorPreviewWidth(), width);

        settings.setZoneSelectorGridColumns(settings.zoneSelectorGridColumns() == 3 ? 4 : 3);
        QCOMPARE(snapping.values()->value(QStringLiteral("gridColumns")).toInt(), settings.zoneSelectorGridColumns());
    }

    /// The ranges that the cards read from meta() are the bounds that the
    /// old bounds controller gave from ConfigDefaults, on both pages.
    void meta_rangesAreTheOldBounds()
    {
        using CD = ConfigDefaults;
        IsolatedConfigGuard guard;
        Settings settings;
        SettingsValueSource source(settings);
        ConfigPage snapping(QStringLiteral("snapping-zoneselector"), source, snappingZoneSelectorPageEntries());
        ConfigPage scrolling(QStringLiteral("scrolling-zoneselector"), source, scrollingZoneSelectorPageEntries());
        const QList<std::tuple<QString, int, int>> shared{
            {QStringLiteral("triggerDistance"), CD::triggerDistanceMin(), CD::triggerDistanceMax()},
            {QStringLiteral("previewWidth"), CD::previewWidthMin(), CD::previewWidthMax()},
            {QStringLiteral("previewHeight"), CD::previewHeightMin(), CD::previewHeightMax()},
        };
        for (ConfigPage* page : {&snapping, &scrolling}) {
            for (const auto& [anchor, minimum, maximum] : shared) {
                const QVariantMap meta = page->meta(anchor);
                QCOMPARE(meta.value(QStringLiteral("minimum")).toInt(), minimum);
                QCOMPARE(meta.value(QStringLiteral("maximum")).toInt(), maximum);
            }
        }
        QCOMPARE(snapping.meta(QStringLiteral("gridColumns")).value(QStringLiteral("minimum")).toInt(),
                 CD::gridColumnsMin());
        QCOMPARE(snapping.meta(QStringLiteral("gridColumns")).value(QStringLiteral("maximum")).toInt(),
                 CD::gridColumnsMax());
        QCOMPARE(snapping.meta(QStringLiteral("maxVisibleRows")).value(QStringLiteral("minimum")).toInt(),
                 CD::maxRowsMin());
        QCOMPARE(snapping.meta(QStringLiteral("maxVisibleRows")).value(QStringLiteral("maximum")).toInt(),
                 CD::maxRowsMax());
    }

    /// The arrangement picker offers the schema's choices, in order.
    void options_arrangementIsTheSchemaChoices()
    {
        using CD = ConfigDefaults;
        IsolatedConfigGuard guard;
        Settings settings;
        SettingsValueSource source(settings);
        ConfigPage snapping(QStringLiteral("snapping-zoneselector"), source, snappingZoneSelectorPageEntries());
        const QString group = CD::snappingZoneSelectorGroup();
        const QVariantList options = snapping.options(QStringLiteral("arrangement"));
        QVERIFY(!options.isEmpty());
        QCOMPARE(options,
                 choiceOptions(group, CD::layoutModeKey(), settings.schema().choicesFor(group, CD::layoutModeKey())));
    }

    /// The overrides part keeps the overrides of each screen apart, and each
    /// section reports and clears only its own keys.
    void overrides_areKeptPerScreenAndSection()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        PerScreenOverrides* overrides = PerScreenOverrides::zoneSelector(settings, &settings);
        QSignalSpy changed(overrides, &PerScreenOverrides::changed);

        overrides->setOverride(kFirstScreen, QLatin1String(ZoneSelectorConfigKey::Position), 2);
        QVERIFY(changed.count() > 0);
        QCOMPARE(overrides->overrides(kFirstScreen).value(QLatin1String(ZoneSelectorConfigKey::Position)).toInt(), 2);
        QVERIFY(overrides->overrides(kSecondScreen).isEmpty());
        QVERIFY(overrides->hasOverrides(kFirstScreen, QStringLiteral("position")));
        QVERIFY(!overrides->hasOverrides(kFirstScreen, QStringLiteral("size")));
        QVERIFY(!overrides->hasOverrides(kFirstScreen, QStringLiteral("arrangement")));
        QVERIFY(!overrides->hasOverrides(kSecondScreen, QStringLiteral("position")));

        overrides->setOverride(kFirstScreen, QLatin1String(ZoneSelectorConfigKey::GridColumns), 3);
        QVERIFY(overrides->hasOverrides(kFirstScreen, QStringLiteral("arrangement")));

        changed.clear();
        overrides->clearOverrides(kFirstScreen, QStringLiteral("position"));
        QVERIFY(changed.count() > 0);
        QVERIFY(!overrides->hasOverrides(kFirstScreen, QStringLiteral("position")));
        QVERIFY(overrides->hasOverrides(kFirstScreen, QStringLiteral("arrangement")));
        // The global value does not move.
        QCOMPARE(static_cast<int>(settings.zoneSelectorPosition()), static_cast<int>(ConfigDefaults::position()));
    }

    /// The strip selector has its own overrides, apart from the zone
    /// selector's, and no arrangement section.
    void overrides_stripSelectorIsItsOwnDomain()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        PerScreenOverrides* zone = PerScreenOverrides::zoneSelector(settings, &settings);
        PerScreenOverrides* strip = PerScreenOverrides::scrollingZoneSelector(settings, &settings);
        QSignalSpy zoneChanged(zone, &PerScreenOverrides::changed);

        strip->setOverride(kSecondScreen, QLatin1String(ZoneSelectorConfigKey::SizeMode), 1);
        QVERIFY(strip->hasOverrides(kSecondScreen, QStringLiteral("size")));
        QVERIFY(!strip->hasOverrides(kSecondScreen, QStringLiteral("position")));
        QVERIFY(!zone->hasOverrides(kSecondScreen, QStringLiteral("size")));
        QCOMPARE(zoneChanged.count(), 0);

        QTest::ignoreMessage(QtWarningMsg, "PerScreenOverrides: no section \"arrangement\"");
        QVERIFY(!strip->hasOverrides(kSecondScreen, QStringLiteral("arrangement")));

        strip->clearOverrides(kSecondScreen, QStringLiteral("size"));
        QVERIFY(strip->overrides(kSecondScreen).isEmpty());
    }

    /// The scope stays while its screen is connected, also as a virtual
    /// screen of it, and goes back to "All Monitors" when the screen goes,
    /// before the screen list signal.
    void scope_followsTheScreenList()
    {
        QVariantList screens{screen(kFirstScreen), screen(kSecondScreen)};
        MonitorScope scope([&screens] {
            return screens;
        });
        QCOMPARE(scope.physicalScreenId(kFirstScreen + QStringLiteral("/vs:1")), kFirstScreen);

        QSignalSpy scopeChanged(&scope, &MonitorScope::scopeScreenNameChanged);
        scope.setScopeScreenName(kFirstScreen);
        scope.setScopeScreenName(kFirstScreen);
        QCOMPARE(scopeChanged.count(), 1);

        scope.refreshScreens();
        QCOMPARE(scope.scopeScreenName(), kFirstScreen);

        screens = {screen(kFirstScreen + QStringLiteral("/vs:0")), screen(kSecondScreen)};
        scope.refreshScreens();
        QCOMPARE(scope.scopeScreenName(), kFirstScreen);

        QString scopeAtScreensChanged = QStringLiteral("unset");
        connect(&scope, &MonitorScope::screensChanged, &scope, [&] {
            scopeAtScreensChanged = scope.scopeScreenName();
        });
        screens = {screen(kSecondScreen)};
        scope.refreshScreens();
        QCOMPARE(scope.scopeScreenName(), QString());
        QCOMPARE(scopeAtScreensChanged, QString());
        QCOMPARE(scope.screens(), screens);
    }

    /// Every anchor of the data is bound in the page QML or in a card that the
    /// page hosts, and every section of the data is a card or row there. The
    /// lock aspect key has no row and no section.
    void data_anchorsAreThePageAnchors()
    {
        QFETCH(bool, snapping);
        QFETCH(QStringList, files);
        QString text;
        for (const QString& file : files) {
            const QString source = readSource(file);
            QVERIFY2(!source.isEmpty(), qPrintable(file));
            text += source;
        }
        int checked = 0;
        for (const PhosphorControl::ConfigEntry& entry :
             snapping ? snappingZoneSelectorPageEntries() : scrollingZoneSelectorPageEntries()) {
            if (entry.section.isEmpty()) {
                continue;
            }
            QVERIFY2(PlacementTest::bindsAnchor(text, entry.anchor), qPrintable(entry.anchor));
            QVERIFY2(PlacementTest::hasSearchAnchor(text, entry.section), qPrintable(entry.section));
            ++checked;
        }
        QVERIFY(checked > 0);
    }

    void data_anchorsAreThePageAnchors_data()
    {
        QTest::addColumn<bool>("snapping");
        QTest::addColumn<QStringList>("files");
        const QStringList cards{QStringLiteral("screens/ZoneSelectorPositionCard.qml"),
                                QStringLiteral("screens/ZoneSelectorPreviewSizeCard.qml")};
        QTest::newRow("snapping") << true
                                  << (QStringList{QStringLiteral("snapping/SnappingZoneSelectorPage.qml"),
                                                  QStringLiteral("screens/ZoneSelectorSection.qml")}
                                      + cards);
        QTest::newRow("scrolling") << false
                                   << (QStringList{QStringLiteral("scrolling/ScrollingZoneSelectorPage.qml"),
                                                   QStringLiteral("screens/ScrollingZoneSelectorSection.qml")}
                                       + cards);
    }
};

QTEST_MAIN(TestZoneSelectorConfigPages)
#include "test_zone_selector_config_pages.moc"
