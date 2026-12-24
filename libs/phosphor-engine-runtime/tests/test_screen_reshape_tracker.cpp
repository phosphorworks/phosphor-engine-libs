// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRuntime/ScreenReshapeTracker.h>

#include <QHash>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QtTest/QtTest>

#include <optional>

using PhosphorEngineRuntime::ScreenReshapeTracker;

/// The records of ScreenReshapeTracker, over a snapshot that the test writes.
class TestScreenReshapeTracker : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void init()
    {
        m_snapshot = {{kScreen, {QStringLiteral("a"), QStringLiteral("wide")}}};
        m_shape = QStringLiteral("wide");
        m_layout = QStringLiteral("a");
        m_tracker.reset();
    }

    void edit_countsWhenADiffTookIt()
    {
        m_tracker.noteEdited({kScreen});
        m_snapshot[kScreen].assignmentId = QStringLiteral("b");
        QCOMPARE(m_tracker.takeVerdictChanges(), QSet<QString>{kScreen});
        QCOMPARE(m_tracker.takeVerdictChanges(), QSet<QString>());
    }

    /// The first diff of a new screen primes it.
    void edit_beforeTheFirstDiffOfAScreenIsNoRecord()
    {
        const QString added = QStringLiteral("new");
        m_tracker.noteEdited({added});
        m_snapshot[added].assignmentId = QStringLiteral("b");
        QCOMPARE(m_tracker.takeVerdictChanges(), QSet<QString>());
    }

    /// The diff compares with what the first edit gave. The windows did not
    /// move since.
    void editThereAndBack_isNoChange()
    {
        m_tracker.noteEdited({kScreen});
        m_snapshot[kScreen].assignmentId = QStringLiteral("b");
        m_tracker.noteEdited({kScreen});
        m_snapshot[kScreen].assignmentId = QStringLiteral("a");
        QCOMPARE(m_tracker.takeVerdictChanges({kScreen, QStringLiteral("other")}),
                 QSet<QString>{QStringLiteral("other")});
    }

    void reshape_keepsTheIdOfAnEdit()
    {
        m_tracker.noteEdited({kScreen});
        QVERIFY(!m_tracker.hasRecord(kScreen));
        m_snapshot[kScreen].assignmentId = QStringLiteral("b");
        m_shape = QStringLiteral("tall");
        QCOMPARE(m_tracker.noteReshaped({kScreen}), QStringList{kScreen});
        QVERIFY(m_tracker.hasRecord(kScreen));
        QCOMPARE(m_tracker.takeVerdictChanges(), QSet<QString>{kScreen});
    }

    void dropAndRename()
    {
        m_tracker.noteEdited({kScreen});
        m_tracker.dropRecords({kScreen});
        m_snapshot[kScreen].assignmentId = QStringLiteral("b");
        QCOMPARE(m_tracker.takeVerdictChanges(), QSet<QString>());

        const QString renamed = QStringLiteral("renamed");
        m_tracker.noteEdited({kScreen});
        m_tracker.renameRecords(kScreen, renamed);
        m_snapshot = {{renamed, {QStringLiteral("c"), QStringLiteral("wide")}}};
        QCOMPARE(m_tracker.takeVerdictChanges(), QSet<QString>{renamed});
    }

    /// A master switch moved the screen. It has no new layout from an edit or
    /// a new shape.
    void modeSwitch_dropsWhatNothingElseMoved()
    {
        const QString tiling = QStringLiteral("autotile:bsp");
        m_tracker.noteEdited({kScreen});
        m_snapshot[kScreen].assignmentId = tiling;
        m_tracker.dropSwitchedModes();
        QVERIFY(m_tracker.isEmpty());

        // The screen left tiling, and its record goes when its windows are back.
        m_layout = tiling;
        m_tracker.noteEdited({kScreen});
        m_snapshot[kScreen].assignmentId = QStringLiteral("a");
        m_tracker.noteLeftTiling({kScreen});
        m_tracker.dropSwitchedModes();
        QVERIFY(!m_tracker.isEmpty());
        m_tracker.noteBackOnZones({kScreen});
        m_tracker.dropSwitchedModes();
        QVERIFY(m_tracker.isEmpty());

        // The screen left tiling, and the switch put it on tiling again.
        m_layout = QStringLiteral("a");
        m_tracker.noteEdited({kScreen});
        m_tracker.noteLeftTiling({kScreen});
        m_snapshot[kScreen].assignmentId = tiling;
        m_tracker.dropSwitchedModes();
        QVERIFY(m_tracker.isEmpty());

        // The edit gave the screen another layout.
        m_layout = QStringLiteral("b");
        m_tracker.noteEdited({kScreen});
        m_snapshot[kScreen].assignmentId = m_layout;
        m_tracker.dropSwitchedModes();
        QCOMPARE(m_tracker.takeVerdictChanges(), QSet<QString>{kScreen});

        // A new default layout came with the switch.
        m_tracker.noteEdited({kScreen});
        m_snapshot[kScreen].assignmentId = QStringLiteral("c");
        m_tracker.dropSwitchedModes();
        QCOMPARE(m_tracker.takeVerdictChanges(), QSet<QString>{kScreen});

        m_layout = QStringLiteral("c");
        m_tracker.noteEdited({kScreen});
        m_shape = QStringLiteral("tall");
        m_tracker.noteReshaped({kScreen});
        m_snapshot[kScreen].assignmentId = tiling;
        m_tracker.dropSwitchedModes();
        QCOMPARE(m_tracker.takeVerdictChanges(), QSet<QString>{kScreen});
    }

    void leftTiling_isOfTheRecordedScreens()
    {
        m_tracker.noteLeftTiling({kScreen});
        QCOMPARE(m_tracker.leftTiling(), QSet<QString>());
        m_tracker.noteEdited({kScreen});
        m_tracker.noteLeftTiling({kScreen, QStringLiteral("other")});
        m_tracker.noteLeftTiling({});
        QCOMPARE(m_tracker.leftTiling(), QSet<QString>{kScreen});
        m_tracker.noteBackOnZones({kScreen});
        QCOMPARE(m_tracker.leftTiling(), QSet<QString>());
    }

    void renumber_dropsTheRecordOfARemovedDesktop()
    {
        const QString other = QStringLiteral("other");
        m_snapshot[kScreen].desktop = 1;
        m_snapshot[other] = {QStringLiteral("a"), QStringLiteral("wide"), 2};
        const auto withoutTheFirst = [](int desktop) {
            return desktop - 1;
        };
        m_tracker.noteEdited({kScreen, other});
        m_tracker.remapDesktops(withoutTheFirst);
        m_snapshot[kScreen].assignmentId = QStringLiteral("b");
        m_snapshot[other].assignmentId = QStringLiteral("b");
        QCOMPARE(m_tracker.takeVerdictChanges(), QSet<QString>{other});

        // The second removal takes the desktop that is the first one now.
        m_tracker.noteEdited({other});
        m_tracker.remapDesktops(withoutTheFirst);
        m_tracker.remapDesktops(withoutTheFirst);
        QVERIFY(m_tracker.isEmpty());
    }

private:
    const QString kScreen = QStringLiteral("screen");
    QHash<QString, ScreenReshapeTracker::SnapshotEntry> m_snapshot;
    QString m_shape;
    QString m_layout;
    ScreenReshapeTracker m_tracker{ScreenReshapeTracker::Lookups{
        .snapshot = [this](const QString& screenId) -> std::optional<ScreenReshapeTracker::SnapshotEntry> {
            const auto entry = m_snapshot.constFind(screenId);
            return entry == m_snapshot.cend() ? std::nullopt : std::optional(*entry);
        },
        .shapeToken =
            [this](const QString&) {
                return m_shape;
            },
        .assignmentId =
            [this](const QString&) {
                return m_layout;
            },
    }};
};

QTEST_GUILESS_MAIN(TestScreenReshapeTracker)
#include "test_screen_reshape_tracker.moc"
