// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_general_config_page.cpp
 * @brief The General page: a ConfigPage with the page data
 *        generalPageEntries() and the part `general`.
 *
 * The page data replaces the hand-written key list of the page, so these
 * cases freeze that list: Reset, Discard and the dirty mark of the page stay
 * the same. A row of the host comes from an extension of the host, so the
 * list has no key of the host. They also check that each picker of the page
 * and of its OSD card gets its options from the page.
 */

#include "placementsettingsnamespace.h"

#include <QFile>
#include <QRegularExpression>
#include <QSet>
#include <QTest>

#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/Settings.h>
#include "helpers/IsolatedConfigGuard.h"
#include "pages/configpage.h"
#include "pages/pagedata.h"
#include "pages/settingsvaluesource.h"
#include "qmlsource.h"

using namespace PhosphorPlacementSettings;
using PhosphorPlacementSettings::TestHelpers::IsolatedConfigGuard;

namespace {

using KeySet = QSet<std::pair<QString, QString>>;

/// The anchors of the pickers that take their options from the page.
const char* const kChoiceAnchors[] = {"audioChannelMode", "audioInputMethod", "osdStyle", "overlayDisplayMode"};

} // namespace

QString readQml(const char* relativePath)
{
    return PlacementTest::readModuleFile(QStringLiteral("qml/") + QLatin1String(relativePath));
}

class TestGeneralConfigPage : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    /// The keys of the data are the hand-written list that the page had.
    void data_matchesTheOldManifest()
    {
        using CD = ConfigDefaults;
        const KeySet old{
            {CD::shadersGroup(), CD::frameRateKey()},
            {CD::shadersAudioGroup(), CD::enabledKey()},
            {CD::shadersAudioGroup(), CD::barsKey()},
            {CD::shadersAudioGroup(), CD::autosensKey()},
            {CD::shadersAudioGroup(), CD::sensitivityKey()},
            {CD::shadersAudioGroup(), CD::noiseReductionKey()},
            {CD::shadersAudioGroup(), CD::lowerCutoffHzKey()},
            {CD::shadersAudioGroup(), CD::higherCutoffHzKey()},
            {CD::shadersAudioGroup(), CD::monstercatKey()},
            {CD::shadersAudioGroup(), CD::wavesKey()},
            {CD::shadersAudioGroup(), CD::channelModeKey()},
            {CD::shadersAudioGroup(), CD::reverseKey()},
            {CD::shadersAudioGroup(), CD::extraSmoothingKey()},
            {CD::shadersAudioGroup(), CD::inputMethodKey()},
            {CD::shadersAudioGroup(), CD::inputSourceKey()},
            {CD::snappingBehaviorWindowHandlingGroup(), CD::suppressDefaultLayoutAssignmentKey()},
            {CD::snappingBehaviorWindowHandlingGroup(), CD::sessionOnlyLayoutSwitchesKey()},
            {CD::snappingEffectsGroup(), CD::osdOnLayoutSwitchKey()},
            {CD::snappingEffectsGroup(), CD::osdOnDesktopSwitchKey()},
            {CD::snappingEffectsGroup(), CD::navigationOsdKey()},
            {CD::snappingEffectsGroup(), CD::osdStyleKey()},
            {CD::snappingEffectsGroup(), CD::overlayDisplayModeKey()},
            {CD::exclusionsGroup(), CD::minimumWindowWidthKey()},
            {CD::exclusionsGroup(), CD::minimumWindowHeightKey()},
        };
        KeySet keys;
        for (const auto& key : PhosphorControl::configKeys(generalPageEntries())) {
            keys.insert(key);
        }
        QCOMPARE(keys, old);
        QCOMPARE(generalPageEntries().size(), old.size());
    }

    /// Each picker gets its options from the page.
    void options_comeFromThePage()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        SettingsValueSource source(settings);
        ConfigPage page(QStringLiteral("general"), source, generalPageEntries());
        QCOMPARE(page.anchors().size(), generalPageEntries().size());
        for (const char* anchor : kChoiceAnchors) {
            QVERIFY2(!page.options(QLatin1String(anchor)).isEmpty(), anchor);
        }
    }

    /// Each anchor of the data is a row of the page, of its OSD card or of
    /// the shared window filter card.
    void anchors_areRowsOfThePage()
    {
        const QString text = readQml("GeneralPage.qml") + readQml("pages/decoration/OsdCard.qml")
            + readQml("components/WindowFilterCard.qml");
        QVERIFY(!text.isEmpty());
        for (const PhosphorControl::ConfigEntry& entry : generalPageEntries()) {
            QVERIFY2(text.contains(QStringLiteral("searchAnchor: \"") + entry.anchor + QLatin1Char('"')),
                     qPrintable(entry.anchor));
            QVERIFY2(text.contains(QStringLiteral("searchAnchor: \"") + entry.section + QLatin1Char('"')),
                     qPrintable(entry.section));
        }
    }

    /// The page reads the `general` part and the options of the page. The
    /// OSD card takes the page as `controller` and reads no
    /// settingsController. The sections of other modules come after the OSD
    /// card, through an extension slot.
    void qml_readsThePage()
    {
        const QString page = readQml("GeneralPage.qml");
        QVERIFY(page.contains(QStringLiteral("readonly property QtObject general: root.controller.parts.general")));
        const QString osd = readQml("pages/decoration/OsdCard.qml");
        QVERIFY(osd.contains(QStringLiteral("required property QtObject controller")));
        QVERIFY(page.contains(QStringLiteral("controller: root.controller")));
        QVERIFY(!osd.contains(QStringLiteral("settingsController")));
        QVERIFY(!page.contains(QStringLiteral("valueOptions")));
        QVERIFY(page.contains(QStringLiteral("pageId: \"placement:general\"")));
        QVERIFY(page.contains(QStringLiteral("slot: \"after:onScreenDisplay\"")));
        for (const char* anchor : kChoiceAnchors) {
            const QString call =
                QStringLiteral("controller.options(\"") + QLatin1String(anchor) + QStringLiteral("\")");
            QVERIFY2(page.contains(call) || osd.contains(call), anchor);
        }
        // Every other read of the page object goes through the part.
        static const QRegularExpression direct(QStringLiteral("root\\.controller\\.(?!parts\\b|options\\()"));
        QVERIFY(!direct.match(page).hasMatch());
    }
};

QTEST_MAIN(TestGeneralConfigPage)
#include "test_general_config_page.moc"
