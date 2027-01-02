// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_animation_controller_pages.cpp
 * @brief The animation event pages, ConfigPages with the animations controller
 *        as their `shaders` part.
 *
 * The composition root makes one ConfigPage for each id of
 * animationControllerPageIds() and registers each one by its id. These cases
 * pin the list and the config keys that each page acts on.
 */

#include "placementsettingsnamespace.h"

#include <QFile>
#include <QSet>
#include <QTest>

#include <algorithm>

#include "pages/pagekeys.h"
#include "helpers/TestHost.h"
#include "pages/pagedata.h"

#include <PhosphorConfig/Schema.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/SettingsSchema.h>
#include "qmlsource.h"

using namespace PhosphorPlacementSettings;

namespace {

} // namespace

QString readSource(const QString& path)
{
    return PlacementTest::readModuleFile(path);
}

class TestAnimationControllerPages : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    /// Each id is a leaf of the Animations tree, so the tree keeps its dirty
    /// mark, Reset and Discard. The leaves that the constructor makes in
    /// another way, such as Animations > General and the condensed page, are
    /// not in the list.
    void ids_areAnimationLeaves()
    {
        const QStringList& ids = animationControllerPageIds();
        QCOMPARE(ids.size(), 2);
        QCOMPARE(QSet<QString>(ids.cbegin(), ids.cend()).size(), ids.size());
        for (const QString& id : ids) {
            QVERIFY2(isAnimationPage(id), qPrintable(id));
        }
        for (const char* other : {"animations-general", "animations-simple", "library"}) {
            QVERIFY2(!ids.contains(QLatin1String(other)), other);
        }
    }

    /// The config keys that the dirty mark, Reset and Discard of each page act
    /// on. Transitions has no key of its own: the row that a host adds to it
    /// comes from an extension of the host, with its own domain. General and
    /// the simple page own the General keys, and Motion owns none.
    void pageConfigKeys_eachPageOwnsItsKeys()
    {
        QVERIFY(animationPageConfigKeys(QStringLiteral("animations-transitions")).isEmpty());
        for (const char* page : {"animations-general", "animations-simple"}) {
            QCOMPARE(animationPageConfigKeys(QLatin1String(page)), animationGeneralConfigKeys());
        }
        for (const QString& id : animationControllerPageIds()) {
            QVERIFY2(animationPageConfigKeys(id).isEmpty(), qPrintable(id));
        }
    }

    /// Every key that the engine declares in the two Animations schema groups
    /// is an animation config key, and no key that the host adds there is:
    /// the host's extension stages it in its own domain. The animation pages are not in
    /// pageOwnedConfigKeys, so test_page_owned_config_keys does not sweep these
    /// groups. A key that is neither a General key nor one of the two trees of
    /// the events (animationPageScope()) gets no dirty mark, no Reset and no
    /// Discard on any page, and nothing else fails.
    void everyAnimationsSchemaKeyIsOwned()
    {
        const PhosphorConfig::Schema schema = buildSettingsSchema();
        Settings::ConfigKeyList owned = animationGeneralConfigKeys();
        owned.append({ConfigDefaults::animationsGroup(), ConfigDefaults::shaderProfileTreeKey()});
        owned.append({ConfigDefaults::animationsGroup(), ConfigDefaults::motionProfileTreeKey()});
        // The keys that the host adds, from its extension.
        PhosphorConfig::Schema hostSchema;
        PhosphorEngineRuntime::hostSettingsExtension().appendSchema(hostSchema);
        QStringList unowned;
        int checked = 0;
        for (const QString& group :
             {ConfigDefaults::animationsGroup(), ConfigDefaults::animationsWindowFilteringGroup()}) {
            const auto it = schema.groups.constFind(group);
            QVERIFY2(it != schema.groups.constEnd(), qPrintable(group));
            for (const PhosphorConfig::KeyDef& def : *it) {
                const QList<PhosphorConfig::KeyDef> hostDefs = hostSchema.groups.value(group);
                const bool hostKey = std::any_of(hostDefs.cbegin(), hostDefs.cend(), [&def](const auto& hostDef) {
                    return hostDef.key == def.key;
                });
                if (hostKey) {
                    QVERIFY(!owned.contains({group, def.key}));
                    continue;
                }
                ++checked;
                if (!owned.contains({group, def.key})) {
                    unowned.append(group + QLatin1Char('/') + def.key);
                }
            }
        }
        QVERIFY2(unowned.isEmpty(), qPrintable(unowned.join(QLatin1String("; "))));
        // The host key must be in the schema, or the sweep would not check
        // that the pages leave it alone.
        const auto animations = schema.groups.constFind(ConfigDefaults::animationsGroup());
        QVERIFY(std::any_of(animations->cbegin(), animations->cend(), [](const PhosphorConfig::KeyDef& def) {
            return def.key == TestHost::focusedModeKey();
        }));
        QVERIFY(checked > 0);
    }

    /// The components of the event cards reach the controller
    /// through the ConfigPage, not through settingsController.
    void qml_componentsReadTheParts()
    {
        QStringList files;
        for (const char* component :
             {"AnimationEventCardColumn.qml", "AnimationEventCardList.qml", "AnimationEventCard.qml",
              "AnimationEventState.qml", "AnimationEventTab.qml", "AnimationEventRow.qml", "AnimationEventRows.qml",
              "AnimationEventCardWriters.qml", "AnimationEventCardShaderIo.qml", "AnimationEventCardBanners.qml",
              "AnimationsTransitionsPage.qml", "AnimationsMotionPage.qml", "AnimationsSimplePage.qml",
              "AnimationProfileEditor.qml", "CurveEditorDialog.qml"}) {
            files << QStringLiteral("qml/pages/animations/") + QLatin1String(component);
        }
        for (const QString& file : files) {
            const QString text = readSource(file);
            QVERIFY2(!text.isEmpty(), qPrintable(file));
            QVERIFY2(!text.contains(QLatin1String("settingsController")), qPrintable(file));
        }
        const QString col = readSource(QStringLiteral("qml/pages/animations/AnimationEventCardColumn.qml"));
        QVERIFY(col.contains(QLatin1String("shaders: col.controller.parts.shaders")));
        QVERIFY(col.contains(QLatin1String("presets: col.controller.parts.presets")));
        const QString tab = readSource(QStringLiteral("qml/pages/animations/AnimationEventTab.qml"));
        QCOMPARE(tab.count(QLatin1String("shaders: root.controller.parts.shaders")), 2);
        QCOMPARE(tab.count(QLatin1String("presets: root.controller.parts.presets")), 2);
        // The profile editor and its curve dialog take the animations
        // controller from their host, and the timing card gives it from the
        // `shaders` part of its page.
        const QString card = readSource(QStringLiteral("qml/pages/animations/AnimationEventCard.qml"));
        QVERIFY(card.contains(QLatin1String("animations: root.shaders")));
        const QString timing = readSource(QStringLiteral("qml/components/GlobalTimingDefaultsCard.qml"));
        QVERIFY(timing.contains(QLatin1String("animations: card.controller.parts.shaders")));
        QVERIFY(!timing.contains(QLatin1String("settingsController")));
    }
};

QTEST_MAIN(TestAnimationControllerPages)
#include "test_animation_controller_pages.moc"
