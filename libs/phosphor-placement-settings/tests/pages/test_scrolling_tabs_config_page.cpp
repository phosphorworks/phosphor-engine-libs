// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_scrolling_tabs_config_page.cpp
 * @brief The Scrolling > Tabs settings page: a ConfigPage over Settings,
 *        bound to its page data.
 *
 * These cases pin what ScrollingTabsPage.qml relies on: the data covers the
 * whole Scrolling.TabIndicator group, the Style and Position pickers get the
 * schema's choices through options(), the ranges and the pill sentinel are
 * the schema's, the parts are there, the font reset touches only the font,
 * and every anchor of the data is an anchor of the page QML.
 */

#include "placementsettingsnamespace.h"

#include <QFile>
#include <QJSEngine>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>
#include <QTest>

#include <PhosphorConfig/Schema.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/Settings.h>
#include "helpers/IsolatedConfigGuard.h"
#include "pages/choiceoptions.h"
#include "pages/configpage.h"
#include "pages/fontstyles.h"
#include "pages/pagedata.h"
#include "pages/scrollingconstants.h"
#include "pages/settingsvaluesource.h"
#include "qmlsource.h"

using namespace PhosphorPlacementSettings;
using PhosphorPlacementSettings::TestHelpers::IsolatedConfigGuard;

/// The Scrolling > Tabs page as the composition root builds it. Not in an
/// anonymous namespace: the test class (with external linkage) captures it.
struct ScrollingTabsPage
{
    explicit ScrollingTabsPage(Settings& settings)
        : source(settings)
        , page(QStringLiteral("scrolling-tabs"), source, scrollingTabsPageEntries(),
               {{QStringLiteral("fonts"), QVariant::fromValue<QObject*>(&fonts)},
                {QStringLiteral("scrollingConstants"), scrollingConstants()}})
    {
    }
    QVariant value(const char* anchor) const
    {
        return page.values()->value(QLatin1String(anchor));
    }
    QVariant meta(const char* anchor, const char* field) const
    {
        return page.meta(QLatin1String(anchor)).value(QLatin1String(field));
    }

    SettingsValueSource source;
    FontStyles fonts;
    ConfigPage page;
};

class TestScrollingTabsConfigPage : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    /// The data is the whole Scrolling.TabIndicator group, and every key of it
    /// is declared, so the page's Reset and Discard cover the whole indicator.
    void data_isTheWholeTabIndicatorGroup()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        ScrollingTabsPage tabs(settings);
        QCOMPARE(tabs.page.anchors().size(), scrollingTabsPageEntries().size());

        const QString group = ConfigDefaults::scrollingTabIndicatorGroup();
        QSet<QString> declared;
        for (const PhosphorConfig::KeyDef& def : settings.schema().groups.value(group)) {
            declared.insert(def.key);
        }
        QSet<QString> listed;
        for (const PhosphorControl::ConfigEntry& entry : scrollingTabsPageEntries()) {
            QCOMPARE(entry.group, group);
            listed.insert(entry.key);
        }
        QCOMPARE(listed, declared);
    }

    /// Each value is the one Settings holds for its key, and a write from the
    /// page goes to Settings.
    void values_readAndWriteTheTabIndicatorSettings()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        ScrollingTabsPage tabs(settings);
        QCOMPARE(tabs.value("tabIndicatorEnabled").toBool(), settings.scrollingTabIndicatorEnabled());
        QCOMPARE(tabs.value("tabIndicatorLength").toDouble(), settings.scrollingTabIndicatorLengthProportion());
        QCOMPARE(tabs.value("tabIndicatorActiveColor").toString(), settings.scrollingTabIndicatorActiveColor());

        QJSEngine engine;
        QJSEngine::setObjectOwnership(&tabs.page, QJSEngine::CppOwnership);
        engine.globalObject().setProperty(QStringLiteral("page"), engine.newQObject(&tabs.page));
        engine.evaluate(QStringLiteral("page.values.tabIndicatorGap = 6"));
        QCOMPARE(settings.scrollingTabIndicatorGap(), 6);

        settings.setScrollingTabIndicatorWidth(9);
        QCOMPARE(tabs.value("tabIndicatorWidth").toInt(), 9);
    }

    /// The Style and Position pickers offer the schema's choices, in order.
    void options_areTheSchemaChoices()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        ScrollingTabsPage tabs(settings);
        const QString group = ConfigDefaults::scrollingTabIndicatorGroup();
        for (const QString& key : {ConfigDefaults::styleKey(), ConfigDefaults::positionKey()}) {
            const QString anchor = key == ConfigDefaults::styleKey() ? QStringLiteral("tabIndicatorStyle")
                                                                     : QStringLiteral("tabIndicatorPosition");
            const QVariantList options = tabs.page.options(anchor);
            QVERIFY2(!options.isEmpty(), qPrintable(anchor));
            QCOMPARE(options, choiceOptions(group, key, settings.schema().choicesFor(group, key)));
        }
    }

    /// An anchor that the page does not have gives no options, with a warning.
    void options_unknownAnchorIsEmpty()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        ScrollingTabsPage tabs(settings);
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("options: the page")));
        QVERIFY(tabs.page.options(QStringLiteral("noSuchAnchor")).isEmpty());
    }

    /// The spin box and slider ranges that the page reads from meta() are the
    /// ranges the schema clamps to, and the floor of the corner radius is the
    /// pill sentinel that the "Fully rounded tabs" switch writes.
    void meta_rangesAreTheSchemaClamp()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        ScrollingTabsPage tabs(settings);
        QCOMPARE(tabs.meta("tabIndicatorGap", "minimum").toInt(), ConfigDefaults::scrollingTabIndicatorGapMin());
        QCOMPARE(tabs.meta("tabIndicatorGap", "maximum").toInt(), ConfigDefaults::scrollingTabIndicatorGapMax());
        QCOMPARE(tabs.meta("tabIndicatorWidth", "minimum").toInt(), ConfigDefaults::scrollingTabIndicatorWidthMin());
        QCOMPARE(tabs.meta("tabIndicatorWidth", "maximum").toInt(), ConfigDefaults::scrollingTabIndicatorWidthMax());
        QCOMPARE(tabs.meta("tabIndicatorLength", "minimum").toDouble(),
                 ConfigDefaults::scrollingTabIndicatorLengthProportionMin());
        QCOMPARE(tabs.meta("tabIndicatorLength", "maximum").toDouble(),
                 ConfigDefaults::scrollingTabIndicatorLengthProportionMax());
        QCOMPARE(tabs.meta("tabIndicatorGapsBetweenTabs", "minimum").toInt(),
                 ConfigDefaults::scrollingTabIndicatorGapsBetweenTabsMin());
        QCOMPARE(tabs.meta("tabIndicatorGapsBetweenTabs", "maximum").toInt(),
                 ConfigDefaults::scrollingTabIndicatorGapsBetweenTabsMax());
        QCOMPARE(tabs.meta("tabIndicatorCornerRadius", "maximum").toInt(),
                 ConfigDefaults::scrollingTabIndicatorCornerRadiusMax());
        QCOMPARE(tabs.meta("tabIndicatorCornerRadius", "minimum").toInt(),
                 ConfigDefaults::scrollingTabIndicatorCornerRadiusPill());
    }

    /// The page gets the font queries and the scrolling constants as parts.
    void parts_areThere()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        ScrollingTabsPage tabs(settings);
        const QVariantMap parts = tabs.page.parts();
        QCOMPARE(parts.value(QStringLiteral("fonts")).value<QObject*>(), &tabs.fonts);
        const QVariantMap constants = parts.value(QStringLiteral("scrollingConstants")).toMap();
        QCOMPARE(constants.value(QStringLiteral("tabLengthStep")).toDouble(),
                 ConfigDefaults::scrollingTabIndicatorLengthProportionStep());
        QCOMPARE(constants.value(QStringLiteral("tabCornerRadiusPill")).toInt(),
                 ConfigDefaults::scrollingTabIndicatorCornerRadiusPill());
    }

    /// The reset of the Font row puts the five font settings to their
    /// defaults (no family, weight 600, no effect) and leaves the rest alone.
    void fontReset_touchesOnlyTheFont()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        ScrollingTabsPage tabs(settings);
        settings.setScrollingTabIndicatorFontFamily(QStringLiteral("Serif"));
        settings.setScrollingTabIndicatorFontWeight(400);
        settings.setScrollingTabIndicatorFontItalic(true);
        settings.setScrollingTabIndicatorFontUnderline(true);
        settings.setScrollingTabIndicatorFontStrikeout(true);
        settings.setScrollingTabIndicatorWidth(9);

        tabs.page.resetAnchors({QStringLiteral("tabIndicatorFontFamily"), QStringLiteral("tabIndicatorFontWeight"),
                                QStringLiteral("tabIndicatorFontItalic"), QStringLiteral("tabIndicatorFontUnderline"),
                                QStringLiteral("tabIndicatorFontStrikeout")});

        QCOMPARE(settings.scrollingTabIndicatorFontFamily(), QString());
        QCOMPARE(settings.scrollingTabIndicatorFontWeight(), 600);
        QCOMPARE(tabs.meta("tabIndicatorFontWeight", "defaultValue").toInt(), 600);
        QVERIFY(!settings.scrollingTabIndicatorFontItalic());
        QVERIFY(!settings.scrollingTabIndicatorFontUnderline());
        QVERIFY(!settings.scrollingTabIndicatorFontStrikeout());
        QCOMPARE(settings.scrollingTabIndicatorWidth(), 9);
    }

    /// A page writes the style through the setter of Settings, because that
    /// one also drops a stored thickness or radius of the other style. A write
    /// through `values` does not.
    void style_goesThroughTheSetter_data()
    {
        QTest::addColumn<QString>("file");
        QTest::newRow("tabs page") << QStringLiteral("ScrollingTabsPage.qml");
        QTest::newRow("simple page") << QStringLiteral("ScrollingSimplePage.qml");
    }
    void style_goesThroughTheSetter()
    {
        QFETCH(QString, file);
        QFile qml(QStringLiteral(P_MODULE_QML_DIR "/pages/scrolling/") + file);
        QVERIFY(qml.open(QIODevice::ReadOnly));
        const QString text = QString::fromUtf8(qml.readAll());
        static const QRegularExpression bound(
            QStringLiteral("anchor: \"tabIndicatorStyle\"\\s+setter: root\\.setTabIndicatorStyle\\b"));
        QVERIFY(bound.match(text).hasMatch());
        static const QRegularExpression setter(
            QStringLiteral("function setTabIndicatorStyle\\(v(?::\\s*int)?\\)(?::\\s*void)?\\s*\\{\\s+"
                           "PlacementContext\\.settings\\.scrollingTabIndicatorStyle = v;"));
        QVERIFY(setter.match(text).hasMatch());
    }

    /// The page shows the thickness and the radius of the style after each way
    /// in which the style can change.
    void values_followTheStyle()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        ScrollingTabsPage tabs(settings);
        const QString group = ConfigDefaults::scrollingTabIndicatorGroup();
        const QString style = ConfigDefaults::styleKey();
        const int chips = ConfigDefaults::scrollingTabIndicatorStyleChips();
        const auto shown = [&tabs] {
            return QList<int>{tabs.value("tabIndicatorWidth").toInt(), tabs.value("tabIndicatorCornerRadius").toInt()};
        };
        const QList<int> ofBar{4, 2};
        const QList<int> ofChips{28, 6};
        const QJsonObject barProfile = settings.exportConfigToJson();
        QCOMPARE(shown(), ofBar);

        settings.setScrollingTabIndicatorStyle(chips);
        QCOMPARE(shown(), ofChips);
        settings.discardKeys({{group, style}});
        QCOMPARE(shown(), ofBar);
        QVERIFY(settings.setValue(group, style, chips));
        QCOMPARE(shown(), ofChips);
        settings.resetKeys({{group, style}});
        QCOMPARE(shown(), ofBar);

        QVERIFY(settings.setValue(group, style, chips));
        const QJsonObject chipsProfile = settings.exportConfigToJson();
        QVERIFY(settings.applyConfigOverlayStaged(barProfile));
        QCOMPARE(shown(), ofBar);
        QVERIFY(settings.applyConfigOverlayStaged(chipsProfile));
        QCOMPARE(shown(), ofChips);
        QCOMPARE(settings.scrollingTabIndicatorWidth(), 28);
        QVERIFY(settings.reset());
        QCOMPARE(shown(), ofBar);
    }

    /// The "Fully rounded tabs" switch, turned on and off, leaves the radius of
    /// the style. It is the default, so nothing is left to save, and the radius
    /// goes on to follow the style.
    void fullyRounded_offIsTheRadiusOfTheStyle()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        ScrollingTabsPage tabs(settings);
        const QVariantMap constants = tabs.page.parts().value(QStringLiteral("scrollingConstants")).toMap();
        const QString group = ConfigDefaults::scrollingTabIndicatorGroup();
        const QString radius = ConfigDefaults::cornerRadiusKey();
        QVERIFY(settings.setValue(group, radius, constants.value(QStringLiteral("tabCornerRadiusPill"))));
        QCOMPARE(tabs.value("tabIndicatorCornerRadius").toInt(), -1);
        QVERIFY(constants.contains(QStringLiteral("tabCornerRadiusOfStyle")));
        QVERIFY(settings.setValue(group, radius, constants.value(QStringLiteral("tabCornerRadiusOfStyle"))));
        QCOMPARE(tabs.value("tabIndicatorCornerRadius").toInt(), 2);
        QVERIFY(!settings.isKeyModified(group, radius));
        QVERIFY(settings.setValue(group, ConfigDefaults::styleKey(), 0));
        QCOMPARE(tabs.value("tabIndicatorCornerRadius").toInt(), 6);
    }

    /// Every anchor of the data is bound in ScrollingTabsPage.qml, and every
    /// section of the data is a card there.
    void data_anchorsAreThePageAnchors()
    {
        QFile qml(QStringLiteral(P_MODULE_QML_DIR "/pages/scrolling/ScrollingTabsPage.qml"));
        QVERIFY(qml.open(QIODevice::ReadOnly));
        const QString text = QString::fromUtf8(qml.readAll());
        int checked = 0;
        for (const PhosphorControl::ConfigEntry& entry : scrollingTabsPageEntries()) {
            const bool bound = PlacementTest::bindsAnchor(text, entry.anchor);
            QVERIFY2(bound, qPrintable(entry.anchor));
            QVERIFY2(PlacementTest::hasSearchAnchor(text, entry.section), qPrintable(entry.section));
            ++checked;
        }
        QVERIFY(checked > 0);
    }
};

QTEST_MAIN(TestScrollingTabsConfigPage)
#include "test_scrolling_tabs_config_page.moc"
