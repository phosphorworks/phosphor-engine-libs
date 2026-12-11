// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_animations_general_config_page.cpp
 * @brief Animations > General and the simple Animations page, ConfigPages over
 *        Settings with the same data.
 *
 * These cases pin what AnimationsGeneralPage.qml, AnimationsSimplePage.qml,
 * GlobalTimingDefaultsCard.qml and AnimationWindowFilterCard.qml rely on: the
 * data has the keys of the hand-written list that it replaces (the Animations
 * tree reverts and resets these keys), the filter ranges that the controls
 * read from meta() are the old bounds, the `animationConstants` part has the
 * clamp bounds of the Profile fields, and the values read and write Settings.
 */

#include "placementsettingsnamespace.h"

#include <QFile>
#include <QJSEngine>
#include <QRegularExpression>
#include <QTest>

#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/Settings.h>
#include "helpers/IsolatedConfigGuard.h"
#include "pages/animationconstants.h"
#include "pages/configpage.h"
#include "pages/pagedata.h"
#include "pages/settingsvaluesource.h"
#include "qmlsource.h"

using namespace PhosphorPlacementSettings;
using PhosphorPlacementSettings::TestHelpers::IsolatedConfigGuard;

namespace {

} // namespace

QString readSource(const QString& path)
{
    return PlacementTest::readModuleFile(QStringLiteral("qml/") + path);
}

class TestAnimationsGeneralConfigPage : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    /// The data has the keys, in their order, of the list that the Animations
    /// tree used before the page became data, so the dirty mark, Reset and
    /// Discard of Animations > General and of the simple page cover the same
    /// settings.
    void data_hasTheKeysOfTheOldList()
    {
        using CD = ConfigDefaults;
        const PhosphorControl::ConfigKeyList keys{
            {CD::animationsGroup(), CD::enabledKey()},
            {CD::animationsGroup(), CD::animationProfileKey()},
            {CD::animationsWindowFilteringGroup(), CD::transientWindowsKey()},
            {CD::animationsWindowFilteringGroup(), CD::notificationsAndOsdKey()},
            {CD::animationsWindowFilteringGroup(), CD::minimumWindowWidthKey()},
            {CD::animationsWindowFilteringGroup(), CD::minimumWindowHeightKey()},
        };
        QCOMPARE(PhosphorControl::configKeys(animationsGeneralPageEntries()), keys);
    }

    /// Every key of the data is a key of the schema, so the page drops none.
    void page_keepsEveryEntry()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        SettingsValueSource source(settings);
        ConfigPage page(QStringLiteral("animations-general"), source, animationsGeneralPageEntries());
        QCOMPARE(page.anchors().size(), animationsGeneralPageEntries().size());
    }

    /// The filter ranges that the controls read from meta() are the bounds
    /// that GeneralPageController gave the card before.
    void meta_filterRangesAreTheOldBounds()
    {
        using CD = ConfigDefaults;
        IsolatedConfigGuard guard;
        Settings settings;
        SettingsValueSource source(settings);
        ConfigPage page(QStringLiteral("animations-general"), source, animationsGeneralPageEntries());
        QVariantMap meta = page.meta(QStringLiteral("minimumWindowWidth"));
        QCOMPARE(meta.value(QStringLiteral("minimum")).toInt(), CD::animationMinimumWindowWidthMin());
        QCOMPARE(meta.value(QStringLiteral("maximum")).toInt(), CD::animationMinimumWindowWidthMax());
        meta = page.meta(QStringLiteral("minimumWindowHeight"));
        QCOMPARE(meta.value(QStringLiteral("minimum")).toInt(), CD::animationMinimumWindowHeightMin());
        QCOMPARE(meta.value(QStringLiteral("maximum")).toInt(), CD::animationMinimumWindowHeightMax());
    }

    /// The part has the bounds that the setters of Settings clamp the stagger
    /// and the minimum distance to.
    void constants_areTheClampBounds()
    {
        using CD = ConfigDefaults;
        const QVariantMap constants = animationConstants();
        QCOMPARE(constants.value(QStringLiteral("staggerIntervalMin")).toInt(), CD::animationStaggerIntervalMin());
        QCOMPARE(constants.value(QStringLiteral("staggerIntervalMax")).toInt(), CD::animationStaggerIntervalMax());
        QCOMPARE(constants.value(QStringLiteral("minDistanceMin")).toInt(), CD::animationMinDistanceMin());
        QCOMPARE(constants.value(QStringLiteral("minDistanceMax")).toInt(), CD::animationMinDistanceMax());

        IsolatedConfigGuard guard;
        Settings settings;
        settings.setAnimationStaggerInterval(CD::animationStaggerIntervalMax() + 1);
        QCOMPARE(settings.animationStaggerInterval(), CD::animationStaggerIntervalMax());
        settings.setAnimationMinDistance(CD::animationMinDistanceMin() - 1);
        QCOMPARE(settings.animationMinDistance(), CD::animationMinDistanceMin());
    }

    /// Each value is the one Settings holds for its key, and a write from the
    /// page goes to Settings. A write of a Profile field through its setter
    /// keeps the other fields of the blob.
    void values_readAndWriteTheSettings()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        SettingsValueSource source(settings);
        ConfigPage page(QStringLiteral("animations-general"), source, animationsGeneralPageEntries());
        const auto value = [&page](const char* anchor) {
            return page.values()->value(QLatin1String(anchor));
        };
        QCOMPARE(value("globalAnimationDefaults").toBool(), settings.animationsEnabled());
        QCOMPARE(value("excludeTransient").toBool(), settings.animationExcludeTransientWindows());
        QCOMPARE(value("excludeNotificationsAndOsds").toBool(), settings.animationExcludeNotificationsAndOsd());
        QCOMPARE(value("minimumWindowWidth").toInt(), settings.animationMinimumWindowWidth());
        QCOMPARE(value("minimumWindowHeight").toInt(), settings.animationMinimumWindowHeight());

        QJSEngine engine;
        QJSEngine::setObjectOwnership(&page, QJSEngine::CppOwnership);
        engine.globalObject().setProperty(QStringLiteral("page"), engine.newQObject(&page));
        const bool enabled = !settings.animationsEnabled();
        engine.evaluate(QStringLiteral("page.values.globalAnimationDefaults = %1").arg(enabled));
        QCOMPARE(settings.animationsEnabled(), enabled);
        const bool transient = !settings.animationExcludeTransientWindows();
        engine.evaluate(QStringLiteral("page.values.excludeTransient = %1").arg(transient));
        QCOMPARE(settings.animationExcludeTransientWindows(), transient);
        const bool osd = !settings.animationExcludeNotificationsAndOsd();
        engine.evaluate(QStringLiteral("page.values.excludeNotificationsAndOsds = %1").arg(osd));
        QCOMPARE(settings.animationExcludeNotificationsAndOsd(), osd);
        engine.evaluate(QStringLiteral("page.values.minimumWindowWidth = 120"));
        QCOMPARE(settings.animationMinimumWindowWidth(), 120);
        engine.evaluate(QStringLiteral("page.values.minimumWindowHeight = 90"));
        QCOMPARE(settings.animationMinimumWindowHeight(), 90);

        const int duration = settings.animationDuration();
        const int sequence = settings.animationSequenceMode() == 0 ? 1 : 0;
        settings.setAnimationSequenceMode(sequence);
        QCOMPARE(settings.animationSequenceMode(), sequence);
        QCOMPARE(settings.animationDuration(), duration);
        QVERIFY(value("animationProfile").toMap().contains(QStringLiteral("sequenceMode")));
    }

    /// Every anchor of the data with a row is bound in a QML file of the
    /// pages, and every section is a card there. Both pages give their
    /// ConfigPage to both cards.
    void data_anchorsAreThePageAnchors()
    {
        QString text;
        for (const char* file :
             {"pages/animations/AnimationsGeneralPage.qml", "components/GlobalTimingDefaultsCard.qml",
              "pages/animations/AnimationWindowFilterCard.qml", "components/WindowFilterCard.qml"}) {
            const QString source = readSource(QLatin1String(file));
            QVERIFY2(!source.isEmpty(), file);
            text += source;
        }
        int checked = 0;
        for (const PhosphorControl::ConfigEntry& entry : animationsGeneralPageEntries()) {
            if (entry.section.isEmpty()) {
                continue; // the Profile blob: its fields have the rows
            }
            QVERIFY2(PlacementTest::readsValue(text, entry.anchor), qPrintable(entry.anchor));
            QVERIFY2(text.contains(QStringLiteral("searchAnchor: \"%1\"").arg(entry.section)),
                     qPrintable(entry.section));
            ++checked;
        }
        QVERIFY(checked > 0);
        for (const char* file :
             {"pages/animations/AnimationsGeneralPage.qml", "pages/animations/AnimationsSimplePage.qml"}) {
            const QString source = readSource(QLatin1String(file));
            QVERIFY2(!source.contains(QLatin1String("settingsController")), file);
            QCOMPARE(source.count(QRegularExpression(QStringLiteral("controller: \\w+\\.controller"))), 2);
        }
    }
};

QTEST_MAIN(TestAnimationsGeneralConfigPage)
#include "test_animations_general_config_page.moc"
