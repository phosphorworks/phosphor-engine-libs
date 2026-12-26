// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The saved desktop ids and the saved state keyed by desktop number. The next
// start renumbers only what differs between the saved ids and its live list.
// So a list that moves a number writes the scroll strips and the placement
// records again, in the same numbering as the ids.

#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/WindowTracker.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorPlacement/WindowTrackingService.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/ZoneDetector.h>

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

        // The last activity is saved too, and an empty one is no answer.
        service->clearDirty();
        tracker.setKnownActivity(a);
        QCOMPARE(service->peekDirty(), D::DirtyMask(D::DirtyKnownDesktops));
        service->clearDirty();
        tracker.setKnownActivity(a);
        tracker.setKnownActivity(QString());
        QCOMPARE(service->peekDirty(), D::DirtyMask(D::DirtyNone));
        QCOMPARE(tracker.knownActivity(), a);

        // The same list again marks nothing.
        service->clearDirty();
        tracker.setKnownDesktopIds({b, c, QStringLiteral("d")});
        QCOMPARE(service->peekDirty(), D::DirtyMask(D::DirtyNone));
    }
};

QTEST_MAIN(TestKnownDesktopsSave)
#include "test_known_desktops_save.moc"
