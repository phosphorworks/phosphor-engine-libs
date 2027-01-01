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

/// The anchors of the pickers that take their options from the General and Shaders pages.
const char* const kGeneralChoiceAnchors[] = {"overlayDisplayMode"};
const char* const kShadersChoiceAnchors[] = {"audioChannelMode"};

} // namespace

QString readQml(const char* relativePath)
{
    return PlacementTest::readModuleFile(QStringLiteral("qml/") + QLatin1String(relativePath));
}

class TestGeneralConfigPage : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    /// The keys of the General and Shaders pages split the old combined manifest cleanly.
    void data_matchesTheOldManifest()
    {
        using CD = ConfigDefaults;
        const KeySet expectedGeneral{
            {CD::snappingBehaviorWindowHandlingGroup(), CD::suppressDefaultLayoutAssignmentKey()},
            {CD::snappingBehaviorWindowHandlingGroup(), CD::sessionOnlyLayoutSwitchesKey()},
            {CD::snappingEffectsGroup(), CD::osdOnLayoutSwitchKey()},
            {CD::snappingEffectsGroup(), CD::osdOnDesktopSwitchKey()},
            {CD::snappingEffectsGroup(), CD::navigationOsdKey()},
            {CD::snappingEffectsGroup(), CD::showOsdKey()},
            {CD::snappingEffectsGroup(), CD::overlayDisplayModeKey()},
            {CD::exclusionsGroup(), CD::minimumWindowWidthKey()},
            {CD::exclusionsGroup(), CD::minimumWindowHeightKey()},
        };
        const KeySet expectedShaders{
            {CD::shadersGroup(), CD::frameRateKey()},           {CD::shadersAudioGroup(), CD::enabledKey()},
            {CD::shadersAudioGroup(), CD::barsKey()},           {CD::shadersAudioGroup(), CD::autosensKey()},
            {CD::shadersAudioGroup(), CD::sensitivityKey()},    {CD::shadersAudioGroup(), CD::noiseReductionKey()},
            {CD::shadersAudioGroup(), CD::lowerCutoffHzKey()},  {CD::shadersAudioGroup(), CD::higherCutoffHzKey()},
            {CD::shadersAudioGroup(), CD::monstercatKey()},     {CD::shadersAudioGroup(), CD::wavesKey()},
            {CD::shadersAudioGroup(), CD::channelModeKey()},    {CD::shadersAudioGroup(), CD::reverseKey()},
            {CD::shadersAudioGroup(), CD::extraSmoothingKey()}, {CD::shadersAudioGroup(), CD::inputSourceKey()},
        };
        KeySet generalKeys;
        for (const auto& key : PhosphorControl::configKeys(generalPageEntries())) {
            generalKeys.insert(key);
        }
        QCOMPARE(generalKeys, expectedGeneral);
        QCOMPARE(generalPageEntries().size(), expectedGeneral.size());

        KeySet shadersKeys;
        for (const auto& key : PhosphorControl::configKeys(shadersPageEntries())) {
            shadersKeys.insert(key);
        }
        QCOMPARE(shadersKeys, expectedShaders);
        QCOMPARE(shadersPageEntries().size(), expectedShaders.size());
    }

    /// Each picker gets its options from its page.
    void options_comeFromThePage()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        SettingsValueSource source(settings);
        ConfigPage generalPage(QStringLiteral("general"), source, generalPageEntries());
        QCOMPARE(generalPage.anchors().size(), generalPageEntries().size());
        for (const char* anchor : kGeneralChoiceAnchors) {
            QVERIFY2(!generalPage.options(QLatin1String(anchor)).isEmpty(), anchor);
        }
        ConfigPage shadersPage(QStringLiteral("shaders"), source, shadersPageEntries());
        QCOMPARE(shadersPage.anchors().size(), shadersPageEntries().size());
        for (const char* anchor : kShadersChoiceAnchors) {
            QVERIFY2(!shadersPage.options(QLatin1String(anchor)).isEmpty(), anchor);
        }
    }

    /// Each anchor of the data is a row of its page.
    void anchors_areRowsOfThePage()
    {
        const QString generalText = readQml("GeneralPage.qml");
        QVERIFY(!generalText.isEmpty());
        for (const PhosphorControl::ConfigEntry& entry : generalPageEntries()) {
            QVERIFY2(generalText.contains(QStringLiteral("searchAnchor: \"") + entry.anchor + QLatin1Char('"')),
                     qPrintable(entry.anchor));
            QVERIFY2(generalText.contains(QStringLiteral("searchAnchor: \"") + entry.section + QLatin1Char('"')),
                     qPrintable(entry.section));
        }
        const QString shadersText = readQml("ShadersPage.qml");
        QVERIFY(!shadersText.isEmpty());
        for (const PhosphorControl::ConfigEntry& entry : shadersPageEntries()) {
            QVERIFY2(shadersText.contains(QStringLiteral("searchAnchor: \"") + entry.anchor + QLatin1Char('"')),
                     qPrintable(entry.anchor));
            QVERIFY2(shadersText.contains(QStringLiteral("searchAnchor: \"") + entry.section + QLatin1Char('"')),
                     qPrintable(entry.section));
        }
    }

    /// The pages read the `general` part and the options of the page. The
    /// OSD section takes the page as `controller` and reads no
    /// settingsController. The sections of other modules come after the OSD
    /// section, through an extension slot.
    void qml_readsThePage()
    {
        const QString page = readQml("GeneralPage.qml");
        QVERIFY(page.contains(QStringLiteral("readonly property QtObject general: root.controller.parts.general")));
        QVERIFY(page.contains(QStringLiteral("required property QtObject controller")));
        QVERIFY(page.contains(QStringLiteral("controller: root.controller")));
        QVERIFY(!page.contains(QStringLiteral("settingsController")));
        QVERIFY(!page.contains(QStringLiteral("valueOptions")));
        QVERIFY(page.contains(QStringLiteral("pageId: \"placement:general\"")));
        QVERIFY(page.contains(QStringLiteral("slot: \"after:onScreenDisplay\"")));
        for (const char* anchor : kGeneralChoiceAnchors) {
            const QString call =
                QStringLiteral("controller.options(\"") + QLatin1String(anchor) + QStringLiteral("\")");
            QVERIFY2(page.contains(call), anchor);
        }
        static const QRegularExpression direct(QStringLiteral("root\\.controller\\.(?!parts\\b|options\\()"));
        QVERIFY(!direct.match(page).hasMatch());

        const QString shaders = readQml("ShadersPage.qml");
        QVERIFY(shaders.contains(QStringLiteral("readonly property QtObject general: root.controller.parts.general")));
        QVERIFY(!shaders.contains(QStringLiteral("settingsController")));
        for (const char* anchor : kShadersChoiceAnchors) {
            const QString call =
                QStringLiteral("controller.options(\"") + QLatin1String(anchor) + QStringLiteral("\")");
            QVERIFY2(shaders.contains(call), anchor);
        }
        QVERIFY(!direct.match(shaders).hasMatch());
    }
};

QTEST_MAIN(TestGeneralConfigPage)
#include "test_general_config_page.moc"
