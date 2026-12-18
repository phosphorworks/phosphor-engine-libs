// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "pages/gesturebindingspart.h"
#include "pages/pagedata.h"
#include "pages/pagetopology.h"

#include <PhosphorConfig/JsonBackend.h>
#include <PhosphorConfig/Schema.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/SettingsSchema.h>

#include <QSet>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

using namespace PhosphorPlacementSettings;
using namespace PhosphorEngineRuntime;

class TestGesturesPage : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void bindingsPartEditsConflictDetectionAndReset()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        auto backend = std::make_unique<PhosphorConfig::JsonBackend>(dir.filePath(QStringLiteral("config.json")));
        Settings settings(backend.get(), nullptr, nullptr, nullptr);
        GestureBindingsPart part(settings);

        const QString group = ConfigDefaults::gesturesGroup();
        const QString bindingsKey = ConfigDefaults::gesturesBindingsKey();
        QVERIFY(!settings.gesturesEnabled());
        QVERIFY(!settings.isKeyModified(group, bindingsKey));

        // Default bindings keep only Scrolling 3-finger along-axis pan. Tiling and Snap start unbound.
        QCOMPARE(part.actionFor(QStringLiteral("scroll"), QStringLiteral("swipe"), 3, QStringLiteral("along_axis")),
                 QStringLiteral("scroll.pan_strip"));
        QCOMPARE(
            part.actionFor(QStringLiteral("scroll"), QStringLiteral("swipe"), 3, QStringLiteral("perpendicular_axis")),
            QStringLiteral("none"));
        QCOMPARE(part.actionFor(QStringLiteral("autotile"), QStringLiteral("swipe"), 3, QStringLiteral("any")),
                 QStringLiteral("none"));
        QCOMPARE(part.actionFor(QStringLiteral("snap"), QStringLiteral("swipe"), 3, QStringLiteral("any")),
                 QStringLiteral("none"));
        // The Scrolling 3-finger swipe overlaps KWin virtual desktop switching when gestures are enabled.
        QVERIFY(part.hasKwinConflict());

        QSignalSpy spy(&part, &GestureBindingsPart::bindingsChanged);
        const int revBefore = part.revision();

        // No-op re-selection must not emit bindingsChanged or dirty settings.
        part.setActionFor(QStringLiteral("scroll"), QStringLiteral("swipe"), 3, QStringLiteral("along_axis"),
                          QStringLiteral("scroll.pan_strip"));
        QCOMPARE(spy.count(), 0);
        QCOMPARE(part.revision(), revBefore);
        QVERIFY(!settings.isKeyModified(group, bindingsKey));

        // Invalid mode, finger count, or cross-mode action must be ignored.
        part.setActionFor(QStringLiteral("none"), QStringLiteral("swipe"), 3, QStringLiteral("any"),
                          QStringLiteral("scroll.pan_strip"));
        part.setActionFor(QStringLiteral("scroll"), QStringLiteral("swipe"), 1, QStringLiteral("along_axis"),
                          QStringLiteral("scroll.pan_strip"));
        part.setActionFor(QStringLiteral("snap"), QStringLiteral("swipe"), 3, QStringLiteral("any"),
                          QStringLiteral("scroll.pan_strip"));
        QCOMPARE(spy.count(), 0);
        QVERIFY(!settings.isKeyModified(group, bindingsKey));

        // Bind a 3-finger pinch out action in Scrolling mode and verify dirty reconciliation.
        part.setActionFor(QStringLiteral("scroll"), QStringLiteral("pinch"), 3, QStringLiteral("pinch_out"),
                          QStringLiteral("scroll.cycle_width_wider"));
        QCOMPARE(spy.count(), 1);
        QVERIFY(part.revision() > revBefore);
        QCOMPARE(part.actionFor(QStringLiteral("scroll"), QStringLiteral("pinch"), 3, QStringLiteral("pinch_out")),
                 QStringLiteral("scroll.cycle_width_wider"));
        QVERIFY(settings.isKeyModified(group, bindingsKey));

        // Reverting that single binding clears the dirty flag via deterministic sorting.
        part.setActionFor(QStringLiteral("scroll"), QStringLiteral("pinch"), 3, QStringLiteral("pinch_out"),
                          QStringLiteral("none"));
        QCOMPARE(part.actionFor(QStringLiteral("scroll"), QStringLiteral("pinch"), 3, QStringLiteral("pinch_out")),
                 QStringLiteral("none"));
        QVERIFY(!settings.isKeyModified(group, bindingsKey));

        // Clear the Scrolling 3-finger swipe so the conflict notice turns off.
        part.setActionFor(QStringLiteral("scroll"), QStringLiteral("swipe"), 3, QStringLiteral("along_axis"),
                          QStringLiteral("none"));
        QVERIFY(!part.hasKwinConflict());

        // 3-finger pinch overlaps KWin Zoom, while 4-finger pinch and holds do not conflict.
        part.setActionFor(QStringLiteral("scroll"), QStringLiteral("pinch"), 3, QStringLiteral("pinch_out"),
                          QStringLiteral("scroll.cycle_width_wider"));
        QVERIFY(part.hasKwinConflict());
        part.setActionFor(QStringLiteral("scroll"), QStringLiteral("pinch"), 3, QStringLiteral("pinch_out"),
                          QStringLiteral("none"));
        part.setActionFor(QStringLiteral("scroll"), QStringLiteral("pinch"), 4, QStringLiteral("pinch_out"),
                          QStringLiteral("scroll.cycle_width_wider"));
        QCOMPARE(part.actionFor(QStringLiteral("scroll"), QStringLiteral("pinch"), 4, QStringLiteral("pinch_out")),
                 QStringLiteral("scroll.cycle_width_wider"));
        QVERIFY(!part.hasKwinConflict());
        part.setActionFor(QStringLiteral("scroll"), QStringLiteral("hold"), 3, QStringLiteral("any"),
                          QStringLiteral("scroll.toggle_float"));
        QCOMPARE(part.actionFor(QStringLiteral("scroll"), QStringLiteral("hold"), 3, QStringLiteral("any")),
                 QStringLiteral("scroll.toggle_float"));
        QVERIFY(!part.hasKwinConflict());

        // Reset restores defaults and re-enables the conflict flag.
        part.resetBindingsToDefaults();
        QVERIFY(part.hasKwinConflict());
        QVERIFY(!settings.isKeyModified(group, bindingsKey));
        QCOMPARE(part.actionFor(QStringLiteral("scroll"), QStringLiteral("swipe"), 3, QStringLiteral("along_axis")),
                 QStringLiteral("scroll.pan_strip"));
        QCOMPARE(part.actionFor(QStringLiteral("scroll"), QStringLiteral("pinch"), 3, QStringLiteral("pinch_out")),
                 QStringLiteral("none"));
        QCOMPARE(part.actionFor(QStringLiteral("scroll"), QStringLiteral("pinch"), 4, QStringLiteral("pinch_out")),
                 QStringLiteral("none"));
        QCOMPARE(part.actionFor(QStringLiteral("scroll"), QStringLiteral("hold"), 3, QStringLiteral("any")),
                 QStringLiteral("none"));
    }

    void gesturesPageOwnsAllSchemaKeys()
    {
        const PhosphorConfig::Schema schema = buildSettingsSchema();
        const QString group = ConfigDefaults::gesturesGroup();
        QVERIFY(schema.groups.contains(group));

        QSet<QString> schemaKeys;
        for (const PhosphorConfig::KeyDef& def : schema.groups.value(group)) {
            schemaKeys.insert(group + QLatin1Char('/') + def.key);
        }

        const auto& owned = pageOwnedConfigKeys();
        QVERIFY(owned.contains(QStringLiteral("gestures")));
        QSet<QString> ownedSet;
        for (const auto& pair : owned.value(QStringLiteral("gestures"))) {
            ownedSet.insert(pair.first + QLatin1Char('/') + pair.second);
        }
        QCOMPARE(ownedSet, schemaKeys);
        QVERIFY(validPageNames().contains(QStringLiteral("gestures")));
        QVERIFY(pageGroupChildren().value(QStringLiteral("placement")).contains(QStringLiteral("gestures")));
    }
};

QTEST_MAIN(TestGesturesPage)
#include "test_gestures_page.moc"
