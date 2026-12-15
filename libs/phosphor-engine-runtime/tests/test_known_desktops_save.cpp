// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The saved desktop ids and the saved state keyed by desktop number. The next
// start renumbers only what differs between the saved ids and its live list.
// So a list that moves a number writes the scroll strips and the placement
// records again, in the same numbering as the ids. A buffered resnap row of a
// removed desktop follows the window to the desktop that KWin moves it to.

#include <PhosphorEngine/DesktopRemap.h>
#include <PhosphorEngine/EngineTypes.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/WindowTracker.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorPlacement/WindowTrackingService.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorSnapEngine/SnapState.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/Zone.h>
#include <PhosphorZones/ZoneDetector.h>

#include <QHash>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

using D = PhosphorPlacement::WindowTrackingService;

class TestKnownDesktopsSave : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        PhosphorPaths::setAppDirectoryName(QStringLiteral("test-known-desktops-save"));
        QStandardPaths::setTestModeEnabled(true);
    }

    void renumberingListMarksTheNumberedStateDirty()
    {
        QTemporaryDir tmpDir;
        QVERIFY(tmpDir.isValid());
        PhosphorRules::RuleStore ruleStore(tmpDir.filePath(QStringLiteral("rules.json")));
        PhosphorZones::LayoutRegistry layoutRegistry(&ruleStore, QStringLiteral("layouts"));
        PhosphorZones::ZoneDetector zoneDetector;
        PhosphorEngineRuntime::Settings settings;
        PhosphorEngineRuntime::WindowTracker tracker(&layoutRegistry, &zoneDetector, nullptr, &settings, nullptr,
                                                     nullptr);
        D* const service = tracker.service();
        QVERIFY(service);
        const QString a = QStringLiteral("a");
        const QString b = QStringLiteral("b");
        const QString c = QStringLiteral("c");

        // The first list moves no number.
        service->clearDirty();
        tracker.setKnownDesktopIds({a, b, c});
        QCOMPARE(service->peekDirty(), D::DirtyMask(D::DirtyKnownDesktops));

        // A desktop added after the last one moves no number either.
        service->clearDirty();
        tracker.setKnownDesktopIds({a, b, c, QStringLiteral("d")});
        QCOMPARE(service->peekDirty(), D::DirtyMask(D::DirtyKnownDesktops));

        // The first desktop goes: every other desktop moves down one.
        service->clearDirty();
        tracker.setKnownDesktopIds({b, c, QStringLiteral("d")});
        QCOMPARE(service->peekDirty(),
                 D::DirtyMask(D::DirtyKnownDesktops | D::DirtyScrollStrips | D::DirtyWindowPlacements));

        // The same list again marks nothing.
        service->clearDirty();
        tracker.setKnownDesktopIds({b, c, QStringLiteral("d")});
        QCOMPARE(service->peekDirty(), D::DirtyMask(D::DirtyNone));
    }

    /// A buffered resnap row of a removed desktop goes with the window to the
    /// desktop that KWin moves it to. A 0 would resnap it on whatever desktop
    /// its screen shows.
    void resnapRowOfRemovedDesktopTakesItsSuccessor()
    {
        QTemporaryDir tmpDir;
        QVERIFY(tmpDir.isValid());
        PhosphorRules::RuleStore ruleStore(tmpDir.filePath(QStringLiteral("rules.json")));
        PhosphorZones::LayoutRegistry layoutRegistry(&ruleStore, QStringLiteral("layouts"));
        auto* layout = new PhosphorZones::Layout(QStringLiteral("Columns"));
        QStringList zones;
        for (int i = 0; i < 2; ++i) {
            auto* zone = new PhosphorZones::Zone(layout);
            zone->setZoneNumber(i + 1);
            zone->setRelativeGeometry(QRectF(0.5 * i, 0.0, 0.5, 1.0));
            layout->addZone(zone);
            zones.append(zone->id().toString());
        }
        layoutRegistry.addLayout(layout);
        D wts(&layoutRegistry, nullptr, nullptr);
        const QString screen = QStringLiteral("DP-1");
        PhosphorSnapEngine::SnapState state(screen);
        wts.setSnapState(&state);
        const QString onFirst = QStringLiteral("app|on-first");
        const QString onLast = QStringLiteral("app|on-last");
        const auto populate = [&state, &zones, &screen, &onFirst, &onLast, &wts]() {
            state.assignWindowToZone(onFirst, zones[0], screen, 1);
            state.assignWindowToZone(onLast, zones[1], screen, 3);
            wts.populateResnapBufferForAllScreens();
        };
        const auto desktopsOf = [&wts]() {
            QHash<QString, int> desktops;
            for (const PhosphorEngine::ResnapEntry& entry : wts.takeResnapBuffer()) {
                desktops.insert(entry.windowId, entry.virtualDesktop);
            }
            return desktops;
        };

        // Desktop 1 of 3 goes: desktop 2 takes its number.
        populate();
        wts.remapDesktopZones(PhosphorEngine::DesktopRemap::removal(1, 3));
        QHash<QString, int> desktops = desktopsOf();
        QCOMPARE(desktops.size(), 2);
        QCOMPARE(desktops.value(onFirst, -1), 1);
        QCOMPARE(desktops.value(onLast, -1), 2);

        // The single-removal form moves the rows the same way.
        populate();
        wts.renumberDesktopZones(1);
        desktops = desktopsOf();
        QCOMPARE(desktops.value(onFirst, -1), 1);
        QCOMPARE(desktops.value(onLast, -1), 2);

        // The last desktop goes: the one before it is the successor.
        populate();
        wts.remapDesktopZones(PhosphorEngine::DesktopRemap::removal(3, 3));
        desktops = desktopsOf();
        QCOMPARE(desktops.value(onFirst, -1), 1);
        QCOMPARE(desktops.value(onLast, -1), 2);
        wts.setSnapState(nullptr);
    }
};

QTEST_MAIN(TestKnownDesktopsSave)
#include "test_known_desktops_save.moc"
