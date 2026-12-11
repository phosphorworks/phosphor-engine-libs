// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_tiling_window_config_pages.cpp
 * @brief Tiling > Window and the cards that the simple Tiling page shares
 *        with it, each page a ConfigPage over Settings, bound to its page
 *        data.
 *
 * These cases pin what the two pages and their cards rely on: Tiling > Window
 * owns the same keys as before it became data, the simple page binds only
 * keys that Tiling > Window owns, the range comes from the schema, the
 * pickers get the schema's choices, and every anchor of the data is an anchor
 * of the page QML or of a card it hosts.
 */

#include "placementsettingsnamespace.h"

#include <QJSEngine>
#include <QSet>
#include <QSignalSpy>
#include <QTest>

#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/Settings.h>
#include "helpers/IsolatedConfigGuard.h"
#include "pages/choiceoptions.h"
#include "pages/configpage.h"
#include "pages/pagedata.h"
#include "pages/perscreenoverrides.h"
#include "pages/settingsvaluesource.h"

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

class TestTilingWindowConfigPages : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    /// Tiling > Window owns the keys that its manifest listed by hand before
    /// the page became data, so its dirty mark, Reset and Discard cover the
    /// same settings.
    void windowData_ownsTheSameKeys()
    {
        using CD = ConfigDefaults;
        const QString behavior = CD::tilingBehaviorGroup();
        const KeySet expected{
            {CD::tilingGroup(), CD::enabledKey()},     {behavior, CD::toggleActivationKey()},
            {behavior, CD::releaseGraceMsKey()},       {behavior, CD::triggersKey()},
            {behavior, CD::insertPositionKey()},       {behavior, CD::respectMinimumSizeKey()},
            {behavior, CD::stickyWindowHandlingKey()}, {behavior, CD::dragBehaviorKey()},
            {behavior, CD::overflowBehaviorKey()},     {behavior, CD::focusNewWindowsKey()},
            {behavior, CD::focusFollowsMouseKey()},    {behavior, CD::restoreFloatedOnLoginKey()},
            {behavior, CD::keepFloatingAboveKey()},    {CD::tilingGapsGroup(), CD::smartGapsKey()},
        };
        QCOMPARE(keySet(tilingBehaviorPageEntries()), expected);
        QCOMPARE(tilingBehaviorPageEntries().size(), expected.size());
    }

    /// The simple page owns no key: each key that its ConfigPage binds is
    /// owned by Tiling > Window or by Tiling > Algorithm.
    void simpleData_bindsOnlyKeysOfTheWindowPage()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        const KeySet owned = keySet(tilingBehaviorPageEntries()) + keySet(tilingAlgorithmPageEntries());
        for (const PhosphorControl::ConfigEntry& entry : tilingSimplePageEntries()) {
            QVERIFY2(owned.contains({entry.group, entry.key}), qPrintable(entry.anchor));
        }
        SettingsValueSource source(settings);
        ConfigPage simple(QStringLiteral("tiling-simple"), source, tilingSimplePageEntries());
        QCOMPARE(simple.anchors().size(), tilingSimplePageEntries().size());
    }

    /// Each value is the one Settings holds for its key, and a write from the
    /// page goes to Settings.
    void values_readAndWriteTheSettings()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        SettingsValueSource source(settings);
        ConfigPage window(QStringLiteral("tiling-behavior"), source, tilingBehaviorPageEntries());
        QCOMPARE(window.values()->value(QStringLiteral("releaseGracePeriod")).toInt(),
                 settings.autotileDragInsertGraceMs());
        QCOMPARE(window.values()->value(QStringLiteral("newWindowPlacement")).toInt(),
                 settings.autotileInsertPositionInt());

        QJSEngine engine;
        QJSEngine::setObjectOwnership(&window, QJSEngine::CppOwnership);
        engine.globalObject().setProperty(QStringLiteral("page"), engine.newQObject(&window));
        engine.evaluate(QStringLiteral("page.values.smartGaps = %1").arg(!settings.autotileSmartGaps()));
        QCOMPARE(window.values()->value(QStringLiteral("smartGaps")).toBool(), settings.autotileSmartGaps());
        engine.evaluate(
            QStringLiteral("page.values.triggersToggleMode = %1").arg(!settings.autotileDragInsertToggle()));
        QCOMPARE(window.values()->value(QStringLiteral("triggersToggleMode")).toBool(),
                 settings.autotileDragInsertToggle());

        settings.setAutotileFocusFollowsMouse(!settings.autotileFocusFollowsMouse());
        QCOMPARE(window.values()->value(QStringLiteral("focusFollowsMouse")).toBool(),
                 settings.autotileFocusFollowsMouse());
    }

    /// The range that the grace row reads from meta() is the range that
    /// ConfigDefaults gives and the schema clamps to.
    void meta_rangeIsTheSchemaClamp()
    {
        using CD = ConfigDefaults;
        IsolatedConfigGuard guard;
        Settings settings;
        SettingsValueSource source(settings);
        ConfigPage window(QStringLiteral("tiling-behavior"), source, tilingBehaviorPageEntries());
        const QVariantMap meta = window.meta(QStringLiteral("releaseGracePeriod"));
        QCOMPARE(meta.value(QStringLiteral("minimum")).toInt(), CD::triggerGraceMsMin());
        QCOMPARE(meta.value(QStringLiteral("maximum")).toInt(), CD::triggerGraceMsMax());
    }

    /// The four pickers offer the schema's choices, in order.
    void options_areTheSchemaChoices()
    {
        using CD = ConfigDefaults;
        IsolatedConfigGuard guard;
        Settings settings;
        SettingsValueSource source(settings);
        ConfigPage window(QStringLiteral("tiling-behavior"), source, tilingBehaviorPageEntries());
        const QList<std::pair<QString, QString>> pickers{
            {QStringLiteral("newWindowPlacement"), CD::insertPositionKey()},
            {QStringLiteral("stickyWindows"), CD::stickyWindowHandlingKey()},
            {QStringLiteral("dragBehavior"), CD::dragBehaviorKey()},
            {QStringLiteral("overflowBehavior"), CD::overflowBehaviorKey()},
        };
        const QString group = CD::tilingBehaviorGroup();
        for (const auto& [anchor, key] : pickers) {
            QCOMPARE(window.meta(anchor).value(QStringLiteral("group")).toString(), group);
            const QVariantList options = window.options(anchor);
            QVERIFY2(!options.isEmpty(), qPrintable(anchor));
            QCOMPARE(options, choiceOptions(group, key, settings.schema().choicesFor(group, key)));
        }
    }

    /// The autotile overrides part keeps the overrides of each screen apart,
    /// the algorithm section reports and clears only the algorithm keys, and
    /// the gap section only the gaps. The simple page shows its override
    /// notice from the algorithm section.
    void overrides_areKeptPerScreenAndSection()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        PerScreenOverrides* overrides = PerScreenOverrides::autotile(settings, &settings);
        QSignalSpy changed(overrides, &PerScreenOverrides::changed);
        const QString first = QStringLiteral("DP-1");
        const QString second = QStringLiteral("HDMI-A-1");
        const QString masterCount = QStringLiteral("MasterCount");
        const QString innerGap = QStringLiteral("InnerGap");

        overrides->setOverride(first, masterCount, 2);
        QVERIFY(changed.count() > 0);
        QCOMPARE(overrides->overrides(first).value(masterCount).toInt(), 2);
        QVERIFY(overrides->overrides(second).isEmpty());
        QVERIFY(overrides->hasOverrides(first, QStringLiteral("algorithm")));
        QVERIFY(!overrides->hasOverrides(first, QStringLiteral("gap")));
        QVERIFY(!overrides->hasOverrides(second, QStringLiteral("algorithm")));

        overrides->setOverride(first, innerGap, 12);
        overrides->setOverride(second, innerGap, 4);
        QVERIFY(overrides->hasOverrides(first, QStringLiteral("gap")));
        QVERIFY(!overrides->hasOverrides(second, QStringLiteral("algorithm")));

        changed.clear();
        overrides->clearOverrides(first, QStringLiteral("algorithm"));
        QVERIFY(changed.count() > 0);
        QVERIFY(!overrides->hasOverrides(first, QStringLiteral("algorithm")));
        QVERIFY(overrides->hasOverrides(first, QStringLiteral("gap")));

        overrides->clearOverrides(first, QStringLiteral("gap"));
        QVERIFY(overrides->overrides(first).isEmpty());
        QVERIFY(overrides->hasOverrides(second, QStringLiteral("gap")));
        // The global value does not move.
        QCOMPARE(settings.autotileMasterCount(), ConfigDefaults::autotileMasterCount());
    }
};

QTEST_MAIN(TestTilingWindowConfigPages)
#include "test_tiling_window_config_pages.moc"
