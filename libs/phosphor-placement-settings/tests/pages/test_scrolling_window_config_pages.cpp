// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_scrolling_window_config_pages.cpp
 * @brief Scrolling > Window and the cards that the simple Scrolling page
 *        shares with it, each page a ConfigPage over Settings, bound to its
 *        page data.
 *
 * These cases pin what the two pages and their cards rely on: Scrolling >
 * Window owns the same keys as before it became data, the simple page binds
 * only keys that Scrolling > Window owns, the ranges come from the schema,
 * the pickers get the schema's choices, and every anchor of the data is an
 * anchor of the page QML or of a card it hosts.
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

QString readSource(const QString& fileName)
{
    return PlacementTest::readModuleFile(QStringLiteral("qml/pages/scrolling/") + fileName);
}

class TestScrollingWindowConfigPages : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    /// Scrolling > Window owns the keys that its manifest listed by hand
    /// before the page became data, so its dirty mark, Reset and Discard cover
    /// the same settings.
    void windowData_ownsTheSameKeys()
    {
        using CD = ConfigDefaults;
        const QString scrolling = CD::scrollingGroup();
        const QString behavior = CD::scrollingBehaviorGroup();
        const QString dragScroll = CD::scrollingDragScrollGroup();
        const QString drop = CD::scrollingDropIndicatorGroup();
        const KeySet expected{
            {scrolling, CD::stripAxisKey()},
            {scrolling, CD::centerFocusedColumnKey()},
            {scrolling, CD::alwaysCenterSingleColumnKey()},
            {scrolling, CD::cropStraddlersKey()},
            {scrolling, CD::wheelFocusEnabledKey()},
            {scrolling, CD::wheelFocusInvertedKey()},
            {CD::scrollingWheelFocusGroup(), CD::triggersKey()},
            {CD::scrollingWheelViewGroup(), CD::triggersKey()},
            {behavior, CD::insertPositionKey()},
            {behavior, CD::smartGapsKey()},
            {behavior, CD::focusNewWindowsKey()},
            {behavior, CD::groupSameAppAsTabsKey()},
            {behavior, CD::focusFollowsMouseKey()},
            {behavior, CD::focusFollowsMouseMaxScrollKey()},
            {behavior, CD::stickyWindowHandlingKey()},
            {behavior, CD::respectMinimumSizeKey()},
            {behavior, CD::centerShortColumnsKey()},
            {behavior, CD::restoreOnLoginKey()},
            {behavior, CD::restoreFloatedOnLoginKey()},
            {behavior, CD::keepFloatingAboveKey()},
            {behavior, CD::columnWidthStepPercentKey()},
            {behavior, CD::windowHeightStepPercentKey()},
            {behavior, CD::viewScrollStepPercentKey()},
            {behavior, CD::triggersKey()},
            {behavior, CD::toggleActivationKey()},
            {behavior, CD::releaseGraceMsKey()},
            {behavior, CD::dropSideLinksKey()},
            {dragScroll, CD::enabledKey()},
            {dragScroll, CD::triggerWidthKey()},
            {dragScroll, CD::delayMsKey()},
            {dragScroll, CD::maxSpeedKey()},
            {drop, CD::enabledKey()},
            {drop, CD::colorKey()},
            {drop, CD::borderColorKey()},
            {drop, CD::opacityKey()},
            {drop, CD::widthKey()},
            {drop, CD::radiusKey()},
        };
        QCOMPARE(keySet(scrollingWindowPageEntries()), expected);
        QCOMPARE(scrollingWindowPageEntries().size(), expected.size());
    }

    /// The simple page owns no key: each key that its ConfigPage binds is
    /// owned by Scrolling > Window, Columns or Tabs.
    void simpleData_bindsOnlyKeysOfTheAdvancedPages()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        const KeySet owned = keySet(scrollingWindowPageEntries()) + keySet(scrollingColumnsPageEntries())
            + keySet(scrollingTabsPageEntries());
        for (const PhosphorControl::ConfigEntry& entry : scrollingSimplePageEntries()) {
            QVERIFY2(owned.contains({entry.group, entry.key}), qPrintable(entry.anchor));
        }
        SettingsValueSource source(settings);
        ConfigPage simple(QStringLiteral("scrolling-simple"), source, scrollingSimplePageEntries());
        QCOMPARE(simple.anchors().size(), scrollingSimplePageEntries().size());
    }

    /// Each value is the one Settings holds for its key, and a write from the
    /// page goes to Settings.
    void values_readAndWriteTheSettings()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        SettingsValueSource source(settings);
        ConfigPage window(QStringLiteral("scrolling-window"), source, scrollingWindowPageEntries());
        QCOMPARE(window.values()->value(QStringLiteral("scrollingDropIndicatorColor")).toString(),
                 settings.scrollingDropIndicatorColorRaw());
        QCOMPARE(window.values()->value(QStringLiteral("scrollingViewScrollStep")).toInt(),
                 settings.scrollingViewScrollStepPercent());

        QJSEngine engine;
        QJSEngine::setObjectOwnership(&window, QJSEngine::CppOwnership);
        engine.globalObject().setProperty(QStringLiteral("page"), engine.newQObject(&window));
        engine.evaluate(QStringLiteral("page.values.scrollingDropIndicatorBorderColor = '#ff112233'"));
        QCOMPARE(settings.scrollingDropIndicatorBorderColorRaw().toLower(), QStringLiteral("#ff112233"));
        engine.evaluate(
            QStringLiteral("page.values.scrollingDragScroll = %1").arg(!settings.scrollingDragScrollEnabled()));
        QCOMPARE(window.values()->value(QStringLiteral("scrollingDragScroll")).toBool(),
                 settings.scrollingDragScrollEnabled());

        settings.setScrollingCropStraddlers(!settings.scrollingCropStraddlers());
        QCOMPARE(window.values()->value(QStringLiteral("cropStraddlers")).toBool(), settings.scrollingCropStraddlers());
    }

    /// The ranges that the controls read from meta() are the ranges that
    /// ConfigDefaults gives and the schema clamps to.
    void meta_rangesAreTheSchemaClamp()
    {
        using CD = ConfigDefaults;
        IsolatedConfigGuard guard;
        Settings settings;
        SettingsValueSource source(settings);
        ConfigPage window(QStringLiteral("scrolling-window"), source, scrollingWindowPageEntries());
        const auto range = [&window](const char* anchor) {
            const QVariantMap meta = window.meta(QLatin1String(anchor));
            return std::pair<double, double>{meta.value(QStringLiteral("minimum")).toDouble(),
                                             meta.value(QStringLiteral("maximum")).toDouble()};
        };
        using Range = std::pair<double, double>;
        QCOMPARE(range("scrollingReleaseGracePeriod"), Range(CD::triggerGraceMsMin(), CD::triggerGraceMsMax()));
        for (const char* step : {"scrollingColumnWidthStep", "scrollingWindowHeightStep", "scrollingViewScrollStep"}) {
            QCOMPARE(range(step), Range(CD::scrollingStepPercentMin(), CD::scrollingStepPercentMax()));
        }
        QCOMPARE(range("scrollingFocusFollowsMouseMaxScroll"),
                 Range(CD::scrollingFocusFollowsMouseMaxScrollMin(), CD::scrollingFocusFollowsMouseMaxScrollMax()));
        QCOMPARE(range("scrollingDragScrollTriggerWidth"),
                 Range(CD::scrollingDragScrollTriggerWidthMin(), CD::scrollingDragScrollTriggerWidthMax()));
        QCOMPARE(range("scrollingDragScrollDelayMs"),
                 Range(CD::scrollingDragScrollDelayMsMin(), CD::scrollingDragScrollDelayMsMax()));
        QCOMPARE(range("scrollingDragScrollMaxSpeed"),
                 Range(CD::scrollingDragScrollMaxSpeedMin(), CD::scrollingDragScrollMaxSpeedMax()));
        QCOMPARE(range("scrollingDropIndicatorOpacity"),
                 Range(CD::scrollingDropIndicatorOpacityMin(), CD::scrollingDropIndicatorOpacityMax()));
        QCOMPARE(range("scrollingDropIndicatorBorderWidth"),
                 Range(CD::scrollingDropIndicatorBorderWidthMin(), CD::scrollingDropIndicatorBorderWidthMax()));
        QCOMPARE(range("scrollingDropIndicatorBorderRadius"),
                 Range(CD::scrollingDropIndicatorBorderRadiusMin(), CD::scrollingDropIndicatorBorderRadiusMax()));
    }

    /// The four pickers offer the schema's choices, in order.
    void options_areTheSchemaChoices()
    {
        using CD = ConfigDefaults;
        IsolatedConfigGuard guard;
        Settings settings;
        SettingsValueSource source(settings);
        ConfigPage window(QStringLiteral("scrolling-window"), source, scrollingWindowPageEntries());
        const QList<std::pair<QString, QString>> pickers{
            {QStringLiteral("scrollingNewWindowPlacement"), CD::insertPositionKey()},
            {QStringLiteral("scrollingStickyWindows"), CD::stickyWindowHandlingKey()},
            {QStringLiteral("centerFocusedColumn"), CD::centerFocusedColumnKey()},
            {QStringLiteral("stripAxis"), CD::stripAxisKey()},
        };
        for (const auto& [anchor, key] : pickers) {
            const QString group = window.meta(anchor).value(QStringLiteral("group")).toString();
            const QVariantList options = window.options(anchor);
            QVERIFY2(!options.isEmpty(), qPrintable(anchor));
            QCOMPARE(options, choiceOptions(group, key, settings.schema().choicesFor(group, key)));
        }
    }

    /// Every anchor of the data is bound in the page QML or in a card that the
    /// page hosts, and every section of the data is a card there.
    void data_anchorsAreThePageAnchors()
    {
        QFETCH(bool, window);
        QFETCH(QStringList, files);
        QString text;
        for (const QString& file : files) {
            const QString source = readSource(file);
            QVERIFY2(!source.isEmpty(), qPrintable(file));
            text += source;
        }
        int checked = 0;
        for (const PhosphorControl::ConfigEntry& entry :
             window ? scrollingWindowPageEntries() : scrollingSimplePageEntries()) {
            // A key with no row (the preset list that the simple page only
            // reads) has no section.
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
        QTest::addColumn<bool>("window");
        QTest::addColumn<QStringList>("files");
        const QStringList shared{QStringLiteral("ScrollingWindowHandlingCard.qml"),
                                 QStringLiteral("ScrollingFocusCard.qml")};
        QTest::newRow("window") << true
                                << (QStringList{QStringLiteral("ScrollingWindowPage.qml"),
                                                QStringLiteral("ScrollingDragInsertCard.qml"),
                                                QStringLiteral("ScrollingEdgeScrollCard.qml"),
                                                QStringLiteral("ScrollingDropIndicatorCard.qml"),
                                                QStringLiteral("ScrollingStripDirectionCard.qml")}
                                    + shared);
        QTest::newRow("simple") << false
                                << (QStringList{QStringLiteral("ScrollingSimplePage.qml"),
                                                QStringLiteral("ScrollingStripDirectionCard.qml")}
                                    + shared);
    }
};

QTEST_MAIN(TestScrollingWindowConfigPages)
#include "test_scrolling_window_config_pages.moc"
