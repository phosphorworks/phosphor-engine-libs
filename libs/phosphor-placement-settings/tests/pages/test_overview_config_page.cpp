// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_overview_config_page.cpp
 * @brief The Overview page (MonitorStatePage): a ConfigPage with no settings
 *        and the parts `scope`, `catalog` and `assignments`.
 *
 * ScreenAssignments owns the screen states and stages the assignments of the
 * page. The shaping of the strip preview and the desktop check are plain
 * functions, pinned first. The part itself is driven over a real catalog and
 * staging service on the test's private bus, where no daemon answers. The
 * last cases check that the page QML reads its parts and no longer reads
 * settingsController.
 */

#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QLocale>
#include <QMetaMethod>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTest>

#include "placementsettingsnamespace.h"
#include "helpers/IsolatedConfigGuard.h"
#include "pages/screenassignments.h"
#include "pages/settingscatalog.h"
#include "services/layoutstore.h"
#include "services/stagingservice.h"

#include <PhosphorEngineRuntime/LayoutBundleBuilder.h>
#include <PhosphorLayoutApi/LayoutSourceBundle.h>
#include <PhosphorProtocol/ServiceConstants.h>
#include <PhosphorTiles/AlgorithmRegistry.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/ScrollingTemplateStore.h>
#include <PhosphorZones/ZoneJsonKeys.h>

#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/SettingsInterfaces.h>

#include <utility>
#include "qmlsource.h"

using namespace PhosphorPlacementSettings;

namespace {

/// The services that ScreenAssignments reads, as the composition root builds
/// them, with the daemon reported as @p running.
struct Fixture
{
    PhosphorPlacementSettings::TestHelpers::IsolatedConfigGuard guard;
    Settings settings;
    StagingService staging;
    PhosphorTiles::AlgorithmRegistry algorithms{nullptr};
    PhosphorZones::ScrollingTemplateStore templates{ConfigDefaults::scrollingTemplatesSubdir()};
    PhosphorRules::RuleStore rules{ConfigDefaults::rulesFilePath()};
    PhosphorZones::LayoutRegistry layouts{&rules, ConfigDefaults::layoutsSubdir()};
    PhosphorLayout::LayoutSourceBundle sources;
    LayoutStore store{layouts, sources, templates};
    SettingsCatalog catalog{store};
    bool running = false;
    ScreenAssignments part{settings, staging, catalog, [this] {
                               return running;
                           }};

    Fixture()
    {
        PhosphorEngineRuntime::buildStandardLayoutSourceBundle(sources, &layouts, &algorithms, &templates);
    }
};

QJsonObject rect(double x, double width)
{
    return {{PhosphorZones::ZoneJsonKeys::X, x},
            {PhosphorZones::ZoneJsonKeys::Y, 0.0},
            {PhosphorZones::ZoneJsonKeys::Width, width},
            {PhosphorZones::ZoneJsonKeys::Height, 1.0}};
}

} // namespace

QString readSource(const char* relativePath)
{
    return PlacementTest::readModuleFile(QString(QLatin1String(relativePath)));
}

namespace {

bool hasMethod(const QMetaObject& meta, const QByteArray& name)
{
    for (int i = meta.methodOffset(); i < meta.methodCount(); ++i) {
        if (meta.method(i).name() == name) {
            return true;
        }
    }
    return false;
}

} // namespace

class TestOverviewConfigPage : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    /// The strip axis of a screen: its own override, then the override of
    /// its physical screen for a virtual screen, then the global value. A
    /// screen that Qt does not know reads horizontal under Auto.
    void stripVertical_followsTheSettingsLadder()
    {
        Settings settings;
        const int vertical = ConfigDefaults::scrollingStripAxisVertical();
        const int horizontal = ConfigDefaults::scrollingStripAxisHorizontal();
        settings.setScrollingStripAxis(horizontal);
        QVERIFY(!stripVerticalForScreen(settings, QStringLiteral("DP-1")));
        settings.setScrollingStripAxis(vertical);
        QVERIFY(stripVerticalForScreen(settings, QStringLiteral("DP-1")));
        settings.setPerScreenScrollingSetting(QStringLiteral("DP-1"), QLatin1String(PerScreenScrollingKey::StripAxis),
                                              horizontal);
        QVERIFY(!stripVerticalForScreen(settings, QStringLiteral("DP-1")));
        QVERIFY(!stripVerticalForScreen(settings, QStringLiteral("DP-1/vs:0")));
        QVERIFY(stripVerticalForScreen(settings, QStringLiteral("HDMI-A-1")));
        settings.setScrollingStripAxis(ConfigDefaults::scrollingStripAxis());
        QVERIFY(!stripVerticalForScreen(settings, QStringLiteral("HDMI-A-1")));
    }

    /// Each object of the reply becomes a zone with its geometry. A zone
    /// with no number of its own is numbered by the tiles kept, so a skipped
    /// element leaves no hole, and its id names the screen and the number.
    void stripPreview_numbersTheKeptTiles()
    {
        QJsonObject numbered = rect(0.5, 0.5);
        numbered.insert(PhosphorZones::ZoneJsonKeys::ZoneNumber, 7);
        const QJsonArray reply{rect(0.0, 0.25), QJsonValue(42), rect(0.25, 0.25), numbered};
        const QVariantList zones = stripPreviewFromRects(QStringLiteral("DP-1"), reply);
        QCOMPARE(zones.size(), 3);
        const auto number = [&zones](int i) {
            return zones.at(i).toMap().value(PhosphorZones::ZoneJsonKeys::ZoneNumber).toInt();
        };
        QCOMPARE(number(0), 1);
        QCOMPARE(number(1), 2);
        QCOMPARE(number(2), 7);
        const QVariantMap second = zones.at(1).toMap();
        QCOMPARE(second.value(PhosphorZones::ZoneJsonKeys::Id).toString(), QStringLiteral("strip:DP-1:2"));
        const QVariantMap geometry = second.value(PhosphorZones::ZoneJsonKeys::RelativeGeometry).toMap();
        QCOMPARE(geometry.value(PhosphorZones::ZoneJsonKeys::X).toDouble(), 0.25);
        QCOMPARE(geometry.value(PhosphorZones::ZoneJsonKeys::Width).toDouble(), 0.25);
        QVERIFY(!second.contains(PhosphorProtocol::Service::StripPreviewKey::TabCount));
    }

    /// The tab count is capped, and the active tab is kept inside it.
    void stripPreview_boundsTheTabs()
    {
        QJsonObject tabbed = rect(0.0, 1.0);
        tabbed.insert(PhosphorProtocol::Service::StripPreviewKey::TabCount, 1000);
        tabbed.insert(PhosphorProtocol::Service::StripPreviewKey::ActiveTab, 5000);
        const QVariantMap zone = stripPreviewFromRects(QStringLiteral("DP-1"), QJsonArray{tabbed}).at(0).toMap();
        const int count = zone.value(PhosphorProtocol::Service::StripPreviewKey::TabCount).toInt();
        QCOMPARE(count, 64);
        QCOMPARE(zone.value(PhosphorProtocol::Service::StripPreviewKey::ActiveTab).toInt(), count - 1);
    }

    /// A negative desktop is never staged. The upper bound holds only for a
    /// count that came from the daemon: the fallback count is for display.
    void stageableDesktop_boundsOnlyADaemonCount()
    {
        DesktopState fallback;
        QVERIFY(!stageableDesktop(-1, fallback));
        QVERIFY(stageableDesktop(0, fallback));
        QVERIFY(stageableDesktop(5, fallback));

        DesktopState fromDaemon;
        fromDaemon.count = 2;
        fromDaemon.countFromDaemon = true;
        QVERIFY(!stageableDesktop(-1, fromDaemon));
        QVERIFY(stageableDesktop(0, fromDaemon));
        QVERIFY(stageableDesktop(2, fromDaemon));
        QVERIFY(!stageableDesktop(3, fromDaemon));
    }

    /// A staged entry and a staged template reach the staging service and
    /// are announced, and the staged read finds the entry of that context
    /// only. An unknown mode or a negative desktop stages nothing.
    void stage_writesTheStagingService()
    {
        Fixture f;
        QSignalSpy edited(&f.part, &ScreenAssignments::edited);

        f.part.stageEntry(QStringLiteral("DP-1"), 2, QStringLiteral("act"), 1, QString(),
                          QStringLiteral("autotile:bsp"));
        QCOMPARE(edited.count(), 1);
        QVariantMap staged = f.part.stagedAssignment(QStringLiteral("DP-1"), 2, QStringLiteral("act"));
        QCOMPARE(staged.value(QStringLiteral("mode")).toInt(), 1);
        QVERIFY(f.part.stagedAssignment(QStringLiteral("DP-1"), 1, QStringLiteral("act")).isEmpty());

        // Desktop 5 is above the fallback count of one, which does not bound.
        f.part.stageTemplate(QStringLiteral("HDMI-A-1"), 5, QString(), QStringLiteral("none"));
        QCOMPARE(edited.count(), 2);
        staged = f.part.stagedAssignment(QStringLiteral("HDMI-A-1"), 5, QString());
        QCOMPARE(staged.value(QStringLiteral("scrollingTemplateId")).toString(), QStringLiteral("none"));
        QVERIFY(!staged.contains(QStringLiteral("mode")));

        f.part.stageEntry(QStringLiteral("DP-1"), 1, QString(), 99, QString(), QString());
        f.part.stageEntry(QStringLiteral("DP-1"), -1, QString(), 0, QString(), QString());
        f.part.stageTemplate(QStringLiteral("DP-1"), -1, QString(), QString());
        QCOMPARE(edited.count(), 2);
        QVERIFY(f.part.stagedAssignment(QStringLiteral("DP-1"), 1, QString()).isEmpty());
    }

    /// Desktop 1 of 4 is removed before Apply, so desktop 3 is desktop 2 now.
    /// The edit staged for desktop 3 moves to desktop 2, the edit of the
    /// removed desktop goes, and an edit for every desktop stays.
    void stage_followsItsDesktopThroughARenumber()
    {
        Fixture f;
        const QString screen = QStringLiteral("DP-1");
        f.part.stageEntry(screen, 1, QString(), 1, QString(), QStringLiteral("autotile:bsp"));
        f.part.stageEntry(screen, 3, QString(), 0, QStringLiteral("layout-3"), QString());
        f.part.stageEntry(screen, 0, QString(), 2, QString(), QString());
        QVERIFY(QMetaObject::invokeMethod(
            &f.catalog, "onDaemonDesktopIdsChanged",
            Q_ARG(QStringList,
                  (QStringList{QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c"), QStringLiteral("d")}))));
        QSignalSpy stagingChanged(&f.part, &ScreenAssignments::stagingChanged);

        QVERIFY(QMetaObject::invokeMethod(
            &f.catalog, "onDaemonDesktopIdsChanged",
            Q_ARG(QStringList, (QStringList{QStringLiteral("b"), QStringLiteral("c"), QStringLiteral("d")}))));

        QCOMPARE(stagingChanged.count(), 1);
        QVariantMap staged = f.part.stagedAssignment(screen, 2, QString());
        QCOMPARE(staged.value(QStringLiteral("mode")).toInt(), 0);
        QCOMPARE(staged.value(QStringLiteral("layoutId")).toString(), QStringLiteral("layout-3"));
        QVERIFY(f.part.stagedAssignment(screen, 3, QString()).isEmpty());
        QVERIFY(f.part.stagedAssignment(screen, 1, QString()).isEmpty());
        QCOMPARE(f.part.stagedAssignment(screen, 0, QString()).value(QStringLiteral("mode")).toInt(), 2);
    }

    /// The last desktop goes, and no desktop takes its number. Its staged
    /// edit goes too, and the edit of a desktop that stays is kept. A kept
    /// edit could later land on a desktop that moves to that number.
    void stage_ofARemovedLastDesktopGoes()
    {
        Fixture f;
        const QString screen = QStringLiteral("DP-1");
        f.part.stageEntry(screen, 1, QString(), 0, QStringLiteral("layout-1"), QString());
        f.part.stageEntry(screen, 3, QString(), 0, QStringLiteral("layout-3"), QString());
        QVERIFY(QMetaObject::invokeMethod(
            &f.catalog, "onDaemonDesktopIdsChanged",
            Q_ARG(QStringList, (QStringList{QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c")}))));
        QSignalSpy stagingChanged(&f.part, &ScreenAssignments::stagingChanged);

        QVERIFY(QMetaObject::invokeMethod(&f.catalog, "onDaemonDesktopIdsChanged",
                                          Q_ARG(QStringList, (QStringList{QStringLiteral("a"), QStringLiteral("b")}))));

        QCOMPARE(stagingChanged.count(), 1);
        QVERIFY(f.part.stagedAssignment(screen, 3, QString()).isEmpty());
        QCOMPARE(f.part.stagedAssignment(screen, 1, QString()).value(QStringLiteral("layoutId")).toString(),
                 QStringLiteral("layout-1"));
    }

    /// While the daemon is down a refresh makes no call and the states stay
    /// as they are. The blocking reads give nothing with no daemon.
    void refresh_withNoDaemonKeepsTheStates()
    {
        Fixture f;
        QSignalSpy changed(&f.part, &ScreenAssignments::screenStatesChanged);
        QVERIFY(!f.part.daemonRunning());
        f.part.scheduleRefresh();
        QTest::qWait(ScreenAssignments::CoalesceMs * 3);
        QCOMPARE(changed.count(), 0);
        QVERIFY(f.part.screenStates().isEmpty());
        QVERIFY(f.part.readScreenStates().isEmpty());
        QVERIFY(f.part.stripPreview(QString()).isEmpty());
        QVERIFY(f.part.blueprintProgress(QString()).isEmpty());
    }

    /// The daemon's screen layout signal is announced to the page, and the
    /// strip axis read is the settings ladder.
    void part_announcesALayoutChangeAndReadsTheAxis()
    {
        Fixture f;
        f.running = true;
        QVERIFY(f.part.daemonRunning());
        QSignalSpy layout(&f.part, &ScreenAssignments::screenLayoutChanged);
        QVERIFY(QMetaObject::invokeMethod(&f.part, "onDaemonScreenLayoutChanged",
                                          Q_ARG(QString, QStringLiteral("DP-1")), Q_ARG(QString, QString()),
                                          Q_ARG(int, 1)));
        QCOMPARE(layout.count(), 1);
        f.settings.setScrollingStripAxis(ConfigDefaults::scrollingStripAxisVertical());
        QCOMPARE(f.part.stripVertical(QStringLiteral("DP-1")),
                 stripVerticalForScreen(f.settings, QStringLiteral("DP-1")));
        QVERIFY(f.part.stripVertical(QStringLiteral("DP-1")));
    }

    /// The page reads its parts from `controller`, follows the signals of
    /// each part, and no longer reads settingsController. Each invokable and
    /// signal that it uses exists on the part.
    void page_readsItsParts()
    {
        const QString text = readSource("qml/pages/screens/MonitorStatePage.qml");
        QVERIFY(!text.isEmpty());
        QVERIFY(text.contains(QStringLiteral("required property QtObject controller")));
        QVERIFY(text.contains(QStringLiteral("required property ApplicationController settingsApp")));
        for (const char* part : {"scope", "catalog", "assignments"}) {
            QVERIFY2(text.contains(QStringLiteral("root.controller.parts.") + QLatin1String(part)), part);
            QVERIFY2(text.contains(QStringLiteral("target: root.") + QLatin1String(part)), part);
        }
        QVERIFY(text.contains(QStringLiteral("appSettings: root.scope")));
        QVERIFY(!text.contains(QStringLiteral("settingsController")));

        const QMetaObject& meta = ScreenAssignments::staticMetaObject;
        for (const char* name : {"readScreenStates", "stripPreview", "blueprintProgress", "stripVertical",
                                 "stagedAssignment", "stageEntry", "stageTemplate"}) {
            QVERIFY2(text.contains(QStringLiteral("root.assignments.") + QLatin1String(name) + QLatin1Char('(')), name);
            QVERIFY2(hasMethod(meta, name), name);
        }
        const QList<std::pair<const char*, const char*>> signalHandlers{
            {"screenLayoutChanged", "function onScreenLayoutChanged()"},
            {"screenStatesChanged", "function onScreenStatesChanged()"},
            {"stagingChanged", "function onStagingChanged()"},
            {"stripAxisChanged", "function onStripAxisChanged()"},
            {"daemonRunningChanged", "function onDaemonRunningChanged()"},
            {"scrollingStripChanged", "function onScrollingStripChanged(screenId)"},
        };
        for (const auto& [name, handler] : signalHandlers) {
            QVERIFY2(text.contains(QLatin1String(handler)), handler);
            QVERIFY2(hasMethod(meta, name), name);
        }
    }

    /// The member layoutsInUse, which the Layouts page calls, gates each
    /// screen on the disable lists of the page's mode: the monitor, the
    /// current desktop and the current activity of the screen. Each list
    /// change raises disableListsRevision, so the page binding runs again.
    void layoutsInUse_skipsAScreenWherePlacementIsOff()
    {
        Fixture f;
        using Mode = PhosphorZones::AssignmentEntry::Mode;
        const QString grid = QStringLiteral("{0c9585bc-ecae-4e87-a6b8-9d34e9b791f2}");
        const QString dell = QStringLiteral("Dell Inc.:DELL U2720Q:7XYZ123");
        const QString lg = QStringLiteral("LG:27GL850:42");
        const QString hp = QStringLiteral("HP:Z27:9");
        const QString activity = QStringLiteral("5f1a2b3c-0000-4000-8000-000000000001");
        const auto state = [&grid, &activity](const QString& screenId, int desktop) {
            return QVariantMap{{QStringLiteral("screenId"), screenId},
                               {QStringLiteral("virtualDesktop"), desktop},
                               {QStringLiteral("activity"), activity},
                               {QStringLiteral("mode"), 0},
                               {QStringLiteral("layoutId"), grid}};
        };
        const QVariantList states{state(dell, 1), state(lg, 2), state(hp, 1)};
        const QLocale before;
        QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates));
        const auto restore = qScopeGuard([before] {
            QLocale::setDefault(before);
        });
        const QString key = f.part.inUseKey(grid);
        QCOMPARE(f.part.layoutsInUse(states, 0, {}).value(key).toString(),
                 QStringLiteral("%1, %2, and %3").arg(dell, lg, hp));
        // A view mode out of range has no cards.
        QVERIFY(f.part.layoutsInUse(states, 3, {}).isEmpty());
        QVERIFY(f.part.layoutsInUse(states, -1, {}).isEmpty());

        QSignalSpy revision(&f.part, &ScreenAssignments::disableListsChanged);
        f.settings.setDisabledMonitors(Mode::Snapping, {dell});
        f.settings.setDisabledDesktops(Mode::Snapping, {lg + QStringLiteral("/2")});
        f.settings.setDisabledActivities(Mode::Snapping, {hp + QLatin1Char('/') + activity});
        QCOMPARE(revision.count(), 3);
        QCOMPARE(f.part.disableListsRevision(), 3);
        QVERIFY(f.part.layoutsInUse(states, 0, {}).isEmpty());
        // The lists of another mode do not gate this page.
        f.settings.setDisabledMonitors(Mode::Snapping, {});
        f.settings.setDisabledMonitors(Mode::Autotile, {dell});
        QCOMPARE(f.part.layoutsInUse(states, 0, {}).value(key).toString(), dell);
    }
};

QTEST_MAIN(TestOverviewConfigPage)
#include "test_overview_config_page.moc"
