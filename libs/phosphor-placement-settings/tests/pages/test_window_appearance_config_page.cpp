// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_window_appearance_config_page.cpp
 * @brief Appearance > Decorations > General, a ConfigPage over Settings with a
 *        per-monitor Gaps card.
 *
 * These cases pin what WindowAppearancePage.qml and GapsSettingsCard.qml rely
 * on: the page owns the same keys as before it became data, the ranges that
 * the controls read from meta() are the ranges of the old controller, the
 * three "Apply to" pickers get the schema's choices, the values read and
 * write Settings, a gap override of a screen leaves the global gap alone, and
 * every anchor of the data is an anchor of the page QML or of a card it hosts.
 */

#include "placementsettingsnamespace.h"

#include <QFile>
#include <QJSEngine>
#include <QSet>
#include <QTest>

#include <PhosphorConfig/Schema.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/PlacementSettingsHost.h>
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

QString readSource(const QString& path)
{
    return PlacementTest::readModuleFile(QStringLiteral("qml/") + path);
}

class TestWindowAppearanceConfigPage : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    /// The page owns the keys that its manifest listed by hand before the
    /// page became data, so its dirty mark, Reset and Discard cover the same
    /// settings.
    void data_ownsTheSameKeys()
    {
        using CD = ConfigDefaults;
        const QString windows = CD::windowsAppearanceGroup();
        const QString performance = CD::decorationsPerformanceGroup();
        const QString filtering = CD::decorationsWindowFilteringGroup();
        const QString gaps = CD::gapsGroup();
        const KeySet keys{
            {windows, CD::showBorderKey()},
            {windows, CD::borderScopeKey()},
            {windows, CD::widthKey()},
            {windows, CD::radiusKey()},
            {windows, CD::borderColorActiveKey()},
            {windows, CD::borderColorInactiveKey()},
            {windows, CD::hideTitleBarsKey()},
            {windows, CD::titleBarScopeKey()},
            {windows, CD::focusFadeDurationKey()},
            {performance, CD::animateFocusedOnlyKey()},
            {performance, CD::pauseWhenIdleKey()},
            {performance, CD::idleTimeoutSecKey()},
            {performance, CD::suppressWhileFullscreenKey()},
            {performance, CD::blurScaleMultiplierKey()},
            {windows, CD::showOpacityTintKey()},
            {windows, CD::opacityTintScopeKey()},
            {windows, CD::opacityKey()},
            {windows, CD::tintStrengthKey()},
            {windows, CD::tintColorKey()},
            {filtering, CD::transientWindowsKey()},
            {filtering, CD::minimumWindowWidthKey()},
            {filtering, CD::minimumWindowHeightKey()},
            {gaps, CD::innerGapKey()},
            {gaps, CD::outerGapKey()},
            {gaps, CD::usePerSideOuterGapKey()},
            {gaps, CD::outerGapTopKey()},
            {gaps, CD::outerGapBottomKey()},
            {gaps, CD::outerGapLeftKey()},
            {gaps, CD::outerGapRightKey()},
        };
        QCOMPARE(keySet(windowAppearancePageEntries()), keys);
        QCOMPARE(windowAppearancePageEntries().size(), keys.size());
    }

    /// The ranges that the controls read from meta() are the ranges that the
    /// old controller gave the page.
    void meta_rangesAreTheOldBounds_data()
    {
        using CD = ConfigDefaults;
        QTest::addColumn<QString>("anchor");
        QTest::addColumn<double>("minimum");
        QTest::addColumn<double>("maximum");
        const auto row = [](const char* anchor, double minimum, double maximum) {
            QTest::newRow(anchor) << QString::fromLatin1(anchor) << minimum << maximum;
        };
        row("borderWidth", CD::windowBorderWidthMin(), CD::windowBorderWidthMax());
        row("cornerRadius", CD::windowBorderRadiusMin(), CD::windowBorderRadiusMax());
        row("focusFadeDuration", CD::focusFadeDurationMin(), CD::focusFadeDurationMax());
        row("decorationIdleTimeout", CD::decorationIdleTimeoutSecMin(), CD::decorationIdleTimeoutSecMax());
        row("windowOpacity", CD::windowOpacityMin(), CD::windowOpacityMax());
        row("tintStrength", CD::windowTintStrengthMin(), CD::windowTintStrengthMax());
        row("minimumWindowWidth", CD::decorationMinimumWindowWidthMin(), CD::decorationMinimumWindowWidthMax());
        row("minimumWindowHeight", CD::decorationMinimumWindowHeightMin(), CD::decorationMinimumWindowHeightMax());
        row("primaryGap", CD::innerGapMin(), CD::innerGapMax());
        for (const char* outer : {"outerGap", "outerGapTop", "outerGapBottom", "outerGapLeft", "outerGapRight"}) {
            row(outer, CD::outerGapMin(), CD::outerGapMax());
        }
    }
    void meta_rangesAreTheOldBounds()
    {
        QFETCH(QString, anchor);
        QFETCH(double, minimum);
        QFETCH(double, maximum);
        IsolatedConfigGuard guard;
        Settings settings;
        SettingsValueSource source(settings);
        ConfigPage page(QStringLiteral("window-appearance"), source, windowAppearancePageEntries());
        const QVariantMap meta = page.meta(anchor);
        QCOMPARE(meta.value(QStringLiteral("minimum")).toDouble(), minimum);
        QCOMPARE(meta.value(QStringLiteral("maximum")).toDouble(), maximum);
    }

    /// The three "Apply to" pickers offer the schema's choices, in order.
    void options_areTheSchemaChoices_data()
    {
        using CD = ConfigDefaults;
        QTest::addColumn<QString>("anchor");
        QTest::addColumn<QString>("key");
        QTest::newRow("border") << QStringLiteral("borderScope") << CD::borderScopeKey();
        QTest::newRow("opacity") << QStringLiteral("opacityTintScope") << CD::opacityTintScopeKey();
        QTest::newRow("title bars") << QStringLiteral("hideTitleBarsScope") << CD::titleBarScopeKey();
    }
    void options_areTheSchemaChoices()
    {
        QFETCH(QString, anchor);
        QFETCH(QString, key);
        IsolatedConfigGuard guard;
        Settings settings;
        SettingsValueSource source(settings);
        ConfigPage page(QStringLiteral("window-appearance"), source, windowAppearancePageEntries());
        const QString group = ConfigDefaults::windowsAppearanceGroup();
        const QVariantList options = page.options(anchor);
        QVERIFY(!options.isEmpty());
        QCOMPARE(options, choiceOptions(group, key, settings.schema().choicesFor(group, key)));
    }

    /// Each value is the one Settings holds for its key, and a write from the
    /// page goes to Settings. A gap override of a screen, which the Gaps card
    /// writes under a monitor scope, leaves the global gap alone.
    void values_readAndWriteTheSettings()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        SettingsValueSource source(settings);
        ConfigPage page(QStringLiteral("window-appearance"), source, windowAppearancePageEntries());
        const auto value = [&page](const char* anchor) {
            return page.values()->value(QLatin1String(anchor));
        };
        QCOMPARE(value("borders").toBool(), settings.showWindowBorder());
        QCOMPARE(value("borderScope").toString(), settings.windowBorderScope());
        QCOMPARE(value("windowOpacity").toDouble(), settings.windowOpacity());
        QCOMPARE(value("primaryGap").toInt(), settings.innerGap());

        QJSEngine engine;
        QJSEngine::setObjectOwnership(&page, QJSEngine::CppOwnership);
        engine.globalObject().setProperty(QStringLiteral("page"), engine.newQObject(&page));
        engine.evaluate(QStringLiteral("page.values.borders = %1").arg(!settings.showWindowBorder()));
        QCOMPARE(value("borders").toBool(), settings.showWindowBorder());
        engine.evaluate(QStringLiteral("page.values.tintColor = \"#FF102030\""));
        QCOMPARE(settings.windowTintColor(), QStringLiteral("#FF102030"));
        const int gap = settings.innerGap() == 7 ? 9 : 7;
        engine.evaluate(QStringLiteral("page.values.primaryGap = %1").arg(gap));
        QCOMPARE(settings.innerGap(), gap);
        engine.evaluate(QStringLiteral("page.values.decorationIdleTimeout = 120"));
        QCOMPARE(settings.decorationIdleTimeoutSec(), 120);

        const QString screen = QStringLiteral("DP-1");
        settings.setPerScreenAutotileSetting(screen, QStringLiteral("InnerGap"), gap + 4);
        QCOMPARE(settings.getPerScreenAutotileSettings(screen).value(QStringLiteral("InnerGap")).toInt(), gap + 4);
        QCOMPARE(value("primaryGap").toInt(), gap);
        QVERIFY(settings.hasPerScreenGapOverride(screen));
    }

    /// The cards that do nothing in a host with its own window decorations follow the answer of the host, and the
    /// cards that work there do not.
    void appearanceCards_followTheHost()
    {
        const QString text = readSource(QStringLiteral("pages/decoration/WindowAppearancePage.qml"));
        QVERIFY(!text.isEmpty());
        QVERIFY(PhosphorEngineRuntime::PlacementSettingsHost{}.appliesWindowAppearance);
        const QString gate = QStringLiteral("visible: root.appliesWindowAppearance");
        QVERIFY(text.contains(gate + QStringLiteral(" && advancedMode")));
        const QStringList cards = text.split(QStringLiteral("SettingsCard {"));
        QStringList gated;
        for (const QString& card : cards) {
            const qsizetype anchor = card.indexOf(QStringLiteral("searchAnchor: \""));
            if (anchor >= 0 && card.left(anchor).contains(gate)) {
                gated << card.mid(anchor + 15).section(QLatin1Char('"'), 0, 0);
            }
        }
        QCOMPARE(
            gated,
            (QStringList{QStringLiteral("borders"), QStringLiteral("opacityTint"), QStringLiteral("decorations")}));
    }

    /// Every anchor of the data is bound in the page QML or in a card that the
    /// page hosts, and every section of the data is a card there.
    void data_anchorsAreThePageAnchors()
    {
        QString text;
        for (const char* file : {"pages/decoration/WindowAppearancePage.qml", "pages/layouts/GapsSettingsCard.qml",
                                 "components/WindowFilterCard.qml"}) {
            const QString source = readSource(QLatin1String(file));
            QVERIFY2(!source.isEmpty(), file);
            text += source;
        }
        int checked = 0;
        for (const PhosphorControl::ConfigEntry& entry : windowAppearancePageEntries()) {
            QVERIFY2(PlacementTest::bindsAnchor(text, entry.anchor), qPrintable(entry.anchor));
            QVERIFY2(PlacementTest::hasSearchAnchor(text, entry.section), qPrintable(entry.section));
            ++checked;
        }
        QVERIFY(checked > 0);
    }
};

QTEST_MAIN(TestWindowAppearanceConfigPage)
#include "test_window_appearance_config_page.moc"
