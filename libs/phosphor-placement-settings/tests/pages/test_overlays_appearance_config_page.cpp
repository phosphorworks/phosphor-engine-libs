// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_overlays_appearance_config_page.cpp
 * @brief Appearance > Overlays > Appearance: a ConfigPage over Settings,
 *        bound to its page data.
 *
 * These cases pin what OverlaysAppearancePage.qml relies on: the page owns
 * the same keys as before it became data, the ranges that the controls read
 * from meta() are the bounds of the old controller, a color write from the
 * page also moves the resolved color, the font reset touches only the font
 * and the label scale, the fonts part is there, and every anchor of the data
 * is an anchor of the page QML.
 */

#include "placementsettingsnamespace.h"

#include <QFile>
#include <QJSEngine>
#include <QSet>
#include <QSignalSpy>
#include <QTest>

#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/Settings.h>
#include "helpers/IsolatedConfigGuard.h"
#include "pages/configpage.h"
#include "pages/fontstyles.h"
#include "pages/pagedata.h"
#include "pages/settingsvaluesource.h"
#include "qmlsource.h"

using namespace PhosphorPlacementSettings;
using PhosphorPlacementSettings::TestHelpers::IsolatedConfigGuard;

/// The page as the composition root builds it. Not in an anonymous namespace:
/// the test class (with external linkage) captures it.
struct OverlaysAppearancePage
{
    explicit OverlaysAppearancePage(Settings& settings)
        : source(settings)
        , page(QStringLiteral("overlays-appearance"), source, overlaysAppearancePageEntries(),
               {{QStringLiteral("fonts"), QVariant::fromValue<QObject*>(&fonts)}})
    {
    }
    QVariant meta(const char* anchor, const char* field) const
    {
        return page.meta(QLatin1String(anchor)).value(QLatin1String(field));
    }
    void write(QJSEngine& engine, const QString& script)
    {
        QJSEngine::setObjectOwnership(&page, QJSEngine::CppOwnership);
        engine.globalObject().setProperty(QStringLiteral("page"), engine.newQObject(&page));
        engine.evaluate(script);
    }

    SettingsValueSource source;
    FontStyles fonts;
    ConfigPage page;
};

class TestOverlaysAppearanceConfigPage : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    /// The page owns the keys that its manifest listed by hand before the
    /// page became data, so its dirty mark, Reset and Discard cover the same
    /// settings.
    void data_ownsTheSameKeys()
    {
        using CD = ConfigDefaults;
        const QString colors = CD::snappingZonesColorsGroup();
        const QString labels = CD::snappingZonesLabelsGroup();
        const QSet<std::pair<QString, QString>> keys{
            {colors, CD::highlightKey()},
            {colors, CD::inactiveKey()},
            {colors, CD::borderKey()},
            {labels, CD::fontColorKey()},
            {labels, CD::fontFamilyKey()},
            {labels, CD::fontSizeScaleKey()},
            {labels, CD::fontWeightKey()},
            {labels, CD::fontItalicKey()},
            {labels, CD::fontUnderlineKey()},
            {labels, CD::fontStrikeoutKey()},
            {CD::snappingZonesOpacityGroup(), CD::activeKey()},
            {CD::snappingZonesOpacityGroup(), CD::inactiveKey()},
            {CD::snappingZonesBorderGroup(), CD::widthKey()},
            {CD::snappingZonesBorderGroup(), CD::radiusKey()},
            {CD::snappingEffectsGroup(), CD::showNumbersKey()},
            {CD::snappingEffectsGroup(), CD::flashOnSwitchKey()},
        };
        QSet<std::pair<QString, QString>> listed;
        for (const PhosphorControl::ConfigEntry& entry : overlaysAppearancePageEntries()) {
            listed.insert({entry.group, entry.key});
        }
        QCOMPARE(listed, keys);
        QCOMPARE(overlaysAppearancePageEntries().size(), keys.size());
    }

    /// The ranges that the controls read from meta() are the bounds that the
    /// old controller (SnappingZonesController) gave the page, and the
    /// opacity sliders still run from 0 to 100 percent.
    void meta_rangesAreTheOldBounds()
    {
        using CD = ConfigDefaults;
        IsolatedConfigGuard guard;
        Settings settings;
        OverlaysAppearancePage page(settings);
        QCOMPARE(page.meta("borderWidth", "minimum").toInt(), CD::borderWidthMin());
        QCOMPARE(page.meta("borderWidth", "maximum").toInt(), CD::borderWidthMax());
        QCOMPARE(page.meta("borderRadius", "minimum").toInt(), CD::borderRadiusMin());
        QCOMPARE(page.meta("borderRadius", "maximum").toInt(), CD::borderRadiusMax());
        QCOMPARE(page.meta("labelScale", "minimum").toDouble(), CD::labelFontSizeScaleMin());
        QCOMPARE(page.meta("labelScale", "maximum").toDouble(), CD::labelFontSizeScaleMax());
        for (const char* anchor : {"activeOpacity", "inactiveOpacity"}) {
            QCOMPARE(page.meta(anchor, "minimum").toDouble(), 0.0);
            QCOMPARE(page.meta(anchor, "maximum").toDouble(), 1.0);
        }
    }

    /// A value is the one Settings holds, and a write from the page goes to
    /// Settings. A color write also announces the resolved color, which the
    /// swatch of the row previews.
    void values_readAndWriteSettings()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        OverlaysAppearancePage page(settings);
        QCOMPARE(page.page.values()->value(QStringLiteral("borderWidth")).toInt(), settings.borderWidth());
        QCOMPARE(page.page.values()->value(QStringLiteral("zoneNumbers")).toBool(), settings.showZoneNumbers());

        QSignalSpy resolved(&settings, &Settings::highlightColorChanged);
        QJSEngine engine;
        page.write(engine,
                   QStringLiteral("page.values.highlightColor = '#ff123456';"
                                  "page.values.activeOpacity = 0.35;"
                                  "page.values.flashOnLayoutSwitch = !page.values.flashOnLayoutSwitch;"));
        QCOMPARE(settings.highlightColorRaw(), QStringLiteral("#ff123456"));
        QCOMPARE(settings.highlightColor(), QColor(QStringLiteral("#ff123456")));
        QCOMPARE(resolved.count(), 1);
        QCOMPARE(settings.activeOpacity(), 0.35);

        settings.setLabelFontSizeScale(1.5);
        QCOMPARE(page.page.values()->value(QStringLiteral("labelScale")).toDouble(), 1.5);
    }

    /// The reset button of the Font row puts the five font settings and the
    /// label scale to their defaults (no family, weight 600, no effect, a
    /// scale of 1), and leaves the label color alone.
    void fontReset_touchesOnlyTheFontAndScale()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        OverlaysAppearancePage page(settings);
        settings.setLabelFontFamily(QStringLiteral("Serif"));
        settings.setLabelFontWeight(400);
        settings.setLabelFontItalic(true);
        settings.setLabelFontUnderline(true);
        settings.setLabelFontStrikeout(true);
        settings.setLabelFontSizeScale(2.0);
        settings.setLabelFontColorRaw(QStringLiteral("#ff00ff00"));

        page.page.resetAnchors({QStringLiteral("labelFontFamily"), QStringLiteral("labelFontWeight"),
                                QStringLiteral("labelFontItalic"), QStringLiteral("labelFontUnderline"),
                                QStringLiteral("labelFontStrikeout"), QStringLiteral("labelScale")});

        QCOMPARE(settings.labelFontFamily(), QString());
        QCOMPARE(settings.labelFontWeight(), 600);
        QCOMPARE(page.meta("labelFontWeight", "defaultValue").toInt(), 600);
        QVERIFY(!settings.labelFontItalic());
        QVERIFY(!settings.labelFontUnderline());
        QVERIFY(!settings.labelFontStrikeout());
        QCOMPARE(settings.labelFontSizeScale(), 1.0);
        QCOMPARE(page.meta("labelScale", "defaultValue").toDouble(), 1.0);
        QCOMPARE(settings.labelFontColorRaw(), QStringLiteral("#ff00ff00"));
    }

    /// The page gets the font queries as a part.
    void parts_areThere()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        OverlaysAppearancePage page(settings);
        QCOMPARE(page.page.parts().value(QStringLiteral("fonts")).value<QObject*>(), &page.fonts);
    }

    /// Every anchor of the data is bound in OverlaysAppearancePage.qml, and
    /// every section of the data is a card there.
    void data_anchorsAreThePageAnchors()
    {
        QFile qml(QStringLiteral(P_MODULE_QML_DIR "/pages/overlays/OverlaysAppearancePage.qml"));
        QVERIFY(qml.open(QIODevice::ReadOnly));
        const QString text = QString::fromUtf8(qml.readAll());
        QVERIFY(!text.contains(QStringLiteral("settingsController")));
        int checked = 0;
        for (const PhosphorControl::ConfigEntry& entry : overlaysAppearancePageEntries()) {
            const bool bound = PlacementTest::bindsAnchor(text, entry.anchor);
            QVERIFY2(bound, qPrintable(entry.anchor));
            QVERIFY2(PlacementTest::hasSearchAnchor(text, entry.section), qPrintable(entry.section));
            ++checked;
        }
        QVERIFY(checked > 0);
    }
};

QTEST_MAIN(TestOverlaysAppearanceConfigPage)
#include "test_overlays_appearance_config_page.moc"
