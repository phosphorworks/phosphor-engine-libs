// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_snapping_behavior_config_pages.cpp
 * @brief The Snapping pages that share the trigger lists: Overlay, Window and
 *        the simple Snapping page, each a ConfigPage over Settings, bound to
 *        its page data.
 *
 * These cases pin what the three pages and their shared cards rely on: the
 * Overlay and Window pages own the same keys as before they became data, the
 * simple page shows only keys that those two pages own, the ranges come from
 * the schema, the Sticky windows picker gets the schema's choices, and every
 * anchor of the data is an anchor of the page QML or of a card it hosts.
 */

#include "placementsettingsnamespace.h"

#include <QFile>
#include <QJSEngine>
#include <QSet>
#include <QTest>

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

QString readSource(const QString& relativePath)
{
    return PlacementTest::readModuleFile(QStringLiteral("qml/pages/snapping/") + relativePath);
}

class TestSnappingBehaviorConfigPages : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    /// The Overlay page owns the keys that its manifest listed by hand before
    /// the page became data, so its dirty mark, Reset and Discard cover the
    /// same settings.
    void overlayData_ownsTheSameKeys()
    {
        using CD = ConfigDefaults;
        const KeySet expected{
            {CD::snappingGroup(), CD::enabledKey()},
            {CD::snappingBehaviorGroup(), CD::toggleActivationKey()},
            {CD::snappingBehaviorGroup(), CD::releaseGraceMsKey()},
            {CD::snappingBehaviorGroup(), CD::triggersKey()},
            {CD::snappingBehaviorZoneSpanGroup(), CD::enabledKey()},
            {CD::snappingBehaviorZoneSpanGroup(), CD::toggleActivationKey()},
            {CD::snappingBehaviorZoneSpanGroup(), CD::releaseGraceMsKey()},
            {CD::snappingBehaviorZoneSpanGroup(), CD::triggersKey()},
            {CD::snappingGapsGroup(), CD::adjacentThresholdKey()},
            {CD::snappingBehaviorDisplayGroup(), CD::showOnAllMonitorsKey()},
            {CD::snappingBehaviorDisplayGroup(), CD::filterByAspectRatioKey()},
        };
        QCOMPARE(keySet(snappingOverlayBehaviorPageEntries()), expected);
        QCOMPARE(snappingOverlayBehaviorPageEntries().size(), expected.size());
    }

    /// The same for the Window page.
    void windowData_ownsTheSameKeys()
    {
        using CD = ConfigDefaults;
        const QString handling = CD::snappingBehaviorWindowHandlingGroup();
        const KeySet expected{
            {CD::snappingBehaviorSnapAssistGroup(), CD::featureEnabledKey()},
            {CD::snappingBehaviorSnapAssistGroup(), CD::enabledKey()},
            {CD::snappingBehaviorSnapAssistGroup(), CD::triggersKey()},
            {CD::snappingBehaviorSnapAssistGroup(), CD::releaseGraceMsKey()},
            {handling, CD::keepOnResolutionChangeKey()},
            {handling, CD::moveNewToLastZoneKey()},
            {handling, CD::autoAssignAllLayoutsKey()},
            {handling, CD::overflowBehaviorKey()},
            {handling, CD::overflowFollowWindowKey()},
            {handling, CD::restoreOnUnsnapKey()},
            {handling, CD::restoreOnLoginKey()},
            {handling, CD::restoreFloatedOnLoginKey()},
            {handling, CD::keepFloatingAboveKey()},
            {handling, CD::unfloatFallbackToZoneKey()},
            {handling, CD::stickyWindowHandlingKey()},
            {handling, CD::defaultLayoutIdKey()},
            {CD::snappingBehaviorGroup(), CD::focusNewWindowsKey()},
            {CD::snappingBehaviorGroup(), CD::focusFollowsMouseKey()},
        };
        QCOMPARE(keySet(snappingWindowBehaviorPageEntries()), expected);
        QCOMPARE(snappingWindowBehaviorPageEntries().size(), expected.size());
    }

    /// The simple page owns no key. Each key that it shows is owned by the
    /// Overlay or the Window page, its backing pages, and every key is
    /// declared by the schema.
    void simpleData_showsOnlyKeysOfItsBackingPages()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        const KeySet owned = keySet(snappingOverlayBehaviorPageEntries()) + keySet(snappingWindowBehaviorPageEntries());
        for (const PhosphorControl::ConfigEntry& entry : snappingSimplePageEntries()) {
            QVERIFY2(owned.contains({entry.group, entry.key}), qPrintable(entry.anchor));
        }
        SettingsValueSource source(settings);
        ConfigPage simple(QStringLiteral("snapping-simple"), source, snappingSimplePageEntries());
        QCOMPARE(simple.anchors().size(), snappingSimplePageEntries().size());
    }

    /// Each value is the one Settings holds for its key, and a write from the
    /// page goes to Settings.
    void values_readAndWriteTheSettings()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        SettingsValueSource source(settings);
        ConfigPage overlay(QStringLiteral("snapping-overlay-behavior"), source, snappingOverlayBehaviorPageEntries());
        QCOMPARE(overlay.values()->value(QStringLiteral("zoneSpan")).toBool(), settings.zoneSpanEnabled());
        QCOMPARE(overlay.values()->value(QStringLiteral("edgeThreshold")).toInt(), settings.adjacentThreshold());

        QJSEngine engine;
        QJSEngine::setObjectOwnership(&overlay, QJSEngine::CppOwnership);
        engine.globalObject().setProperty(QStringLiteral("page"), engine.newQObject(&overlay));
        engine.evaluate(QStringLiteral("page.values.zoneSpan = %1").arg(!settings.zoneSpanEnabled()));
        QCOMPARE(overlay.values()->value(QStringLiteral("zoneSpan")).toBool(), settings.zoneSpanEnabled());
        engine.evaluate(QStringLiteral("page.values.releaseGracePeriod = 120"));
        QCOMPARE(settings.dragActivationGraceMs(), 120);

        settings.setShowZonesOnAllMonitors(!settings.showZonesOnAllMonitors());
        QCOMPARE(overlay.values()->value(QStringLiteral("showZonesOnAllMonitors")).toBool(),
                 settings.showZonesOnAllMonitors());
    }

    /// The spin box ranges that the pages read from meta() are the ranges the
    /// schema clamps to.
    void meta_rangesAreTheSchemaClamp()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        SettingsValueSource source(settings);
        ConfigPage overlay(QStringLiteral("snapping-overlay-behavior"), source, snappingOverlayBehaviorPageEntries());
        ConfigPage window(QStringLiteral("snapping-window-behavior"), source, snappingWindowBehaviorPageEntries());
        ConfigPage simple(QStringLiteral("snapping-simple"), source, snappingSimplePageEntries());
        const auto checkRange = [](const ConfigPage& page, const QString& anchor, int minimum, int maximum) {
            const QVariantMap meta = page.meta(anchor);
            QCOMPARE(meta.value(QStringLiteral("minimum")).toInt(), minimum);
            QCOMPARE(meta.value(QStringLiteral("maximum")).toInt(), maximum);
        };
        const int graceMin = ConfigDefaults::triggerGraceMsMin();
        const int graceMax = ConfigDefaults::triggerGraceMsMax();
        checkRange(overlay, QStringLiteral("releaseGracePeriod"), graceMin, graceMax);
        checkRange(overlay, QStringLiteral("zoneSpanReleaseGracePeriod"), graceMin, graceMax);
        checkRange(window, QStringLiteral("snapAssistReleaseGracePeriod"), graceMin, graceMax);
        checkRange(simple, QStringLiteral("simpleReleaseGracePeriod"), graceMin, graceMax);
        for (const ConfigPage* page : {&overlay, &simple}) {
            checkRange(*page, QStringLiteral("edgeThreshold"), ConfigDefaults::adjacentThresholdMin(),
                       ConfigDefaults::adjacentThresholdMax());
        }
    }

    /// The Sticky windows picker offers the schema's choices, in order.
    void options_stickyWindowsAreTheSchemaChoices()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        SettingsValueSource source(settings);
        ConfigPage window(QStringLiteral("snapping-window-behavior"), source, snappingWindowBehaviorPageEntries());
        const QString group = ConfigDefaults::snappingBehaviorWindowHandlingGroup();
        const QString key = ConfigDefaults::stickyWindowHandlingKey();
        const QVariantList options = window.options(QStringLiteral("stickyWindows"));
        QVERIFY(!options.isEmpty());
        QCOMPARE(options, choiceOptions(group, key, settings.schema().choicesFor(group, key)));

        const QString overflowKey = ConfigDefaults::overflowBehaviorKey();
        const QVariantList overflowOptions = window.options(QStringLiteral("snappingOverflowBehavior"));
        QVERIFY(!overflowOptions.isEmpty());
        QCOMPARE(overflowOptions, choiceOptions(group, overflowKey, settings.schema().choicesFor(group, overflowKey)));
    }

    /// Every anchor of the data is bound in the page QML or in a card that the
    /// page hosts, and every section of the data is a card there. Two entries
    /// have no row: the enable switch of the mode and the default layout.
    void data_anchorsAreThePageAnchors()
    {
        QFETCH(QString, page);
        QFETCH(QStringList, files);
        const QList<PhosphorControl::ConfigEntry>& entries = page == QLatin1String("overlay")
            ? snappingOverlayBehaviorPageEntries()
            : page == QLatin1String("window") ? snappingWindowBehaviorPageEntries()
                                              : snappingSimplePageEntries();
        QString text;
        for (const QString& file : files) {
            const QString source = readSource(file);
            QVERIFY2(!source.isEmpty(), qPrintable(file));
            text += source;
        }
        const QSet<QString> noRow{QStringLiteral("snappingEnabled"), QStringLiteral("snappingDefaultLayout")};
        int checked = 0;
        for (const PhosphorControl::ConfigEntry& entry : entries) {
            if (noRow.contains(entry.anchor)) {
                QVERIFY2(entry.section.isEmpty(), qPrintable(entry.anchor));
                continue;
            }
            const bool bound = PlacementTest::bindsAnchor(text, entry.anchor);
            QVERIFY2(bound, qPrintable(entry.anchor));
            QVERIFY2(PlacementTest::hasSearchAnchor(text, entry.section), qPrintable(entry.section));
            ++checked;
        }
        QVERIFY(checked > 0);
    }

    void data_anchorsAreThePageAnchors_data()
    {
        QTest::addColumn<QString>("page");
        QTest::addColumn<QStringList>("files");
        const QStringList zoneSpan{QStringLiteral("SnappingZoneSpanCard.qml"),
                                   QStringLiteral("SnappingDragTriggerRow.qml")};
        const QStringList windowCards{QStringLiteral("SnappingWindowHandlingCard.qml"),
                                      QStringLiteral("SnappingFocusCard.qml")};
        QTest::newRow("overlay") << QStringLiteral("overlay")
                                 << (QStringList{QStringLiteral("SnappingOverlayBehaviorPage.qml")} + zoneSpan);
        QTest::newRow("window") << QStringLiteral("window")
                                << (QStringList{QStringLiteral("SnappingWindowBehaviorPage.qml")} + windowCards);
        QTest::newRow("simple") << QStringLiteral("simple")
                                << (QStringList{QStringLiteral("SnappingSimplePage.qml")} + zoneSpan + windowCards);
    }
};

QTEST_MAIN(TestSnappingBehaviorConfigPages)
#include "test_snapping_behavior_config_pages.moc"
