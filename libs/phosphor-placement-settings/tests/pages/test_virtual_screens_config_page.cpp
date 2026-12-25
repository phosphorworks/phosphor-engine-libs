// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_virtual_screens_config_page.cpp
 * @brief The Virtual Screens page: a ConfigPage with no settings and the
 *        parts `scope` and `virtualScreens`.
 *
 * VirtualScreenStaging owns the staged splits. These cases drive it with no
 * daemon: the staging, Reset and Discard, the write into Settings that Save
 * does before the config file, the refused daemon push, and the parse of the
 * daemon answer. They also check that the page QML reads its parts.
 */

#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaMethod>
#include <QSignalSpy>
#include <QTest>

#include "placementsettingsnamespace.h"
#include "pages/virtualscreenstaging.h"

#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorScreens/VirtualScreen.h>
#include "qmlsource.h"

using namespace PhosphorPlacementSettings;

namespace {

QVariantMap column(double x, double width)
{
    return {{QStringLiteral("x"), x},
            {QStringLiteral("y"), 0.0},
            {QStringLiteral("width"), width},
            {QStringLiteral("height"), 1.0},
            {QStringLiteral("displayName"), QStringLiteral("Part")}};
}

QVariantList twoColumns()
{
    return {column(0.0, 0.5), column(0.5, 0.5)};
}

PhosphorScreens::VirtualScreenConfig configOf(const QString& id, int count)
{
    PhosphorScreens::VirtualScreenConfig config;
    config.physicalScreenId = id;
    for (int i = 0; i < count; ++i) {
        PhosphorScreens::VirtualScreenDef def;
        def.physicalScreenId = id;
        def.index = i;
        config.screens.append(def);
    }
    return config;
}

} // namespace

QString readQml()
{
    return PlacementTest::readModuleFile(QStringLiteral("qml/pages/screens/VirtualScreensPage.qml"));
}

class TestVirtualScreensConfigPage : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    /// A staged edit and a staged removal stay for that screen only, and
    /// each tells the page registry that the user edited.
    void stage_keepsTheEditForTheScreen()
    {
        VirtualScreenStaging part;
        QSignalSpy edited(&part, &VirtualScreenStaging::edited);
        QVERIFY(!part.hasStaged());

        part.stage(QStringLiteral("DP-1"), twoColumns());
        QVERIFY(part.hasStagedConfig(QStringLiteral("DP-1")));
        QCOMPARE(part.stagedConfig(QStringLiteral("DP-1")), twoColumns());
        QVERIFY(!part.hasStagedConfig(QStringLiteral("HDMI-A-1")));
        QVERIFY(part.hasStaged());

        part.stageRemoval(QStringLiteral("HDMI-A-1"));
        QVERIFY(part.hasStagedConfig(QStringLiteral("HDMI-A-1")));
        QVERIFY(part.stagedConfig(QStringLiteral("HDMI-A-1")).isEmpty());
        QCOMPARE(edited.count(), 2);

        part.clear();
        QVERIFY(!part.hasStaged());
        QVERIFY(!part.hasStagedConfig(QStringLiteral("DP-1")));
        QCOMPARE(edited.count(), 2);
    }

    /// Reset stages a removal for each split screen only, in place of the
    /// edits staged before.
    void stageUnsplitAll_removesEachSplit()
    {
        VirtualScreenStaging part;
        QSignalSpy edited(&part, &VirtualScreenStaging::edited);
        part.stage(QStringLiteral("eDP-1"), twoColumns());
        QHash<QString, PhosphorScreens::VirtualScreenConfig> saved;
        saved.insert(QStringLiteral("DP-1"), configOf(QStringLiteral("DP-1"), 2));
        saved.insert(QStringLiteral("HDMI-A-1"), configOf(QStringLiteral("HDMI-A-1"), 1));
        saved.insert(QString(), configOf(QString(), 2));
        part.stageUnsplitAll(saved);
        QVERIFY(part.hasStagedConfig(QStringLiteral("DP-1")));
        QVERIFY(part.stagedConfig(QStringLiteral("DP-1")).isEmpty());
        QVERIFY(!part.hasStagedConfig(QStringLiteral("HDMI-A-1")));
        QVERIFY(!part.hasStagedConfig(QString()));
        QVERIFY(!part.hasStagedConfig(QStringLiteral("eDP-1")));
        QCOMPARE(edited.count(), 1);
        part.stageUnsplitAll({});
        QVERIFY(!part.hasStaged());
    }

    /// Save writes a staged split and a staged removal into Settings. A
    /// split with no valid def is not written, and the verdict is false. The
    /// staged edits stay for the daemon push.
    void flushToSettings_writesTheValidEdits()
    {
        Settings settings;
        VirtualScreenStaging part;
        part.stage(QStringLiteral("DP-1"), twoColumns());
        QVERIFY(part.flushToSettings(settings));
        QCOMPARE(settings.virtualScreenConfig(QStringLiteral("DP-1")).screens.size(), 2);
        QVERIFY(part.hasStagedConfig(QStringLiteral("DP-1")));

        part.clear();
        part.stageRemoval(QStringLiteral("DP-1"));
        QVERIFY(part.flushToSettings(settings));
        QVERIFY(!settings.virtualScreenConfigs().contains(QStringLiteral("DP-1")));

        part.clear();
        part.stage(QStringLiteral("DP-1"), twoColumns());
        QVERIFY(part.flushToSettings(settings));
        part.clear();
        part.stage(QStringLiteral("DP-1"), {column(0.0, 0.0), column(0.5, 2.0)});
        QVERIFY(!part.flushToSettings(settings));
        QCOMPARE(settings.virtualScreenConfig(QStringLiteral("DP-1")).screens.size(), 2);
        QVERIFY(part.hasStagedConfig(QStringLiteral("DP-1")));
    }

    /// The answer of the daemon becomes one map for each screen.
    void configFromJson_readsTheScreens()
    {
        const QJsonObject region{{QStringLiteral("x"), 0.5},
                                 {QStringLiteral("y"), 0.0},
                                 {QStringLiteral("width"), 0.5},
                                 {QStringLiteral("height"), 1.0}};
        const QJsonObject screen{{QStringLiteral("displayName"), QStringLiteral("Right")},
                                 {QStringLiteral("index"), 1},
                                 {QStringLiteral("region"), region}};
        const QJsonObject root{{QStringLiteral("physicalScreenId"), QStringLiteral("DP-1")},
                               {QStringLiteral("screens"), QJsonArray{screen}}};
        const QVariantList screens =
            virtualScreenConfigFromJson(QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Compact)));
        QCOMPARE(screens.size(), 1);
        const QVariantMap map = screens.first().toMap();
        QCOMPARE(map.value(QStringLiteral("displayName")).toString(), QStringLiteral("Right"));
        QCOMPARE(map.value(QStringLiteral("x")).toDouble(), 0.5);
        QCOMPARE(map.value(QStringLiteral("width")).toDouble(), 0.5);
        QCOMPARE(map.value(QStringLiteral("height")).toDouble(), 1.0);
        QCOMPARE(map.value(QStringLiteral("index")).toInt(), 1);
        QVERIFY(virtualScreenConfigFromJson(QStringLiteral("[]")).isEmpty());
        QVERIFY(virtualScreenConfigFromJson(QStringLiteral("not json")).isEmpty());

        PhosphorScreens::VirtualScreenConfig saved = configOf(QStringLiteral("DP-1"), 2);
        saved.screens[0].id = QStringLiteral("DP-1/vs:0");
        saved.screens[0].displayName = QStringLiteral("Left");
        saved.screens[0].region = QRectF(0.0, 0.0, 0.5, 1.0);
        saved.screens[1].id = QStringLiteral("DP-1/vs:1");
        saved.screens[1].displayName = QStringLiteral("Right");
        saved.screens[1].region = QRectF(0.5, 0.0, 0.5, 1.0);
        const QVariantList fromModel = virtualScreenConfigFromModel(saved);
        QCOMPARE(fromModel.size(), 2);
        QCOMPARE(fromModel.at(1).toMap().value(QStringLiteral("displayName")).toString(), QStringLiteral("Right"));
        QCOMPARE(fromModel.at(1).toMap().value(QStringLiteral("x")).toDouble(), 0.5);
        QCOMPARE(fromModel.at(1).toMap().value(QStringLiteral("index")).toInt(), 1);
        QVERIFY(virtualScreenConfigFromModel(configOf(QStringLiteral("DP-1"), 1)).isEmpty());

        // savedConfig() reads Settings directly and emits stagingChanged() when
        // Settings updates (such as after Apply or external config reload).
        Settings settings;
        VirtualScreenStaging part(&settings);
        QSignalSpy stagingChanged(&part, &VirtualScreenStaging::stagingChanged);
        QVERIFY(part.savedConfig(QStringLiteral("DP-1")).isEmpty());

        settings.setVirtualScreenConfig(QStringLiteral("DP-1"), saved);
        QCOMPARE(stagingChanged.count(), 1);
        const QVariantList liveSaved = part.savedConfig(QStringLiteral("DP-1"));
        QCOMPARE(liveSaved.size(), 2);
        QCOMPARE(liveSaved.at(0).toMap().value(QStringLiteral("x")).toDouble(), 0.0);
        QCOMPARE(liveSaved.at(1).toMap().value(QStringLiteral("x")).toDouble(), 0.5);

        // Connector-name -> canonical-ID fallback: when Settings keys splits by
        // canonical EDID screen ID and QML passes the connector name (such as
        // while offline), savedConfig() resolves to the canonical entry.
        PhosphorScreens::VirtualScreenConfig canonicalSaved = configOf(QStringLiteral("Dell:U27:1"), 2);
        canonicalSaved.screens[0].id = QStringLiteral("Dell:U27:1/vs:0");
        canonicalSaved.screens[0].displayName = QStringLiteral("Top");
        canonicalSaved.screens[0].region = QRectF(0.0, 0.0, 1.0, 0.5);
        canonicalSaved.screens[1].id = QStringLiteral("Dell:U27:1/vs:1");
        canonicalSaved.screens[1].displayName = QStringLiteral("Bottom");
        canonicalSaved.screens[1].region = QRectF(0.0, 0.5, 1.0, 0.5);
        settings.setVirtualScreenConfig(QStringLiteral("Dell:U27:1"), canonicalSaved);

        VirtualScreenStaging resolvedPart(&settings, nullptr, [](const QString& name) {
            return name == QStringLiteral("DP-2") ? QStringLiteral("Dell:U27:1") : name;
        });
        const QVariantList byConnector = resolvedPart.savedConfig(QStringLiteral("DP-2"));
        QCOMPARE(byConnector.size(), 2);
        QCOMPARE(byConnector.at(0).toMap().value(QStringLiteral("displayName")).toString(), QStringLiteral("Top"));
        QCOMPARE(byConnector.at(1).toMap().value(QStringLiteral("displayName")).toString(), QStringLiteral("Bottom"));
        QCOMPARE(byConnector.at(1).toMap().value(QStringLiteral("y")).toDouble(), 0.5);
    }

    /// The page reads its parts from `controller`, follows stagingChanged,
    /// and no longer reads settingsController.
    void page_readsItsParts()
    {
        const QString text = readQml();
        QVERIFY(!text.isEmpty());
        QVERIFY(text.contains(QStringLiteral("required property QtObject controller")));
        QVERIFY(text.contains(QStringLiteral("required property ApplicationController settingsApp")));
        QVERIFY(text.contains(QStringLiteral("root.controller.parts.scope")));
        QVERIFY(text.contains(QStringLiteral("root.controller.parts.virtualScreens")));
        QVERIFY(text.contains(QStringLiteral("function onStagingChanged()")));
        QVERIFY(!text.contains(QStringLiteral("settingsController")));
        // Each invokable that the page calls on the part exists.
        const QMetaObject& meta = VirtualScreenStaging::staticMetaObject;
        for (const char* name : {"savedConfig", "stagedConfig", "hasStagedConfig", "stage", "stageRemoval"}) {
            QVERIFY2(text.contains(QStringLiteral("root.virtualScreens.") + QLatin1String(name) + QLatin1Char('(')),
                     name);
            bool found = false;
            for (int i = meta.methodOffset(); i < meta.methodCount() && !found; ++i) {
                found = meta.method(i).name() == name;
            }
            QVERIFY2(found, name);
        }
    }
};

QTEST_MAIN(TestVirtualScreensConfigPage)
#include "test_virtual_screens_config_page.moc"
