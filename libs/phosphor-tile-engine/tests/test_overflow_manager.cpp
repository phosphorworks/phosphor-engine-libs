// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The overflow marks of OverflowManager: the screen and the contexts of each
// mark, and how they rename, move, prune and clear.

#include <PhosphorEngine/EngineTypes.h>
#include <PhosphorTileEngine/OverflowManager.h>

#include <QSet>
#include <QString>
#include <QStringList>
#include <QTest>

using PhosphorEngine::TilingStateKey;
using PhosphorTileEngine::OverflowManager;

namespace {

const QString kWindow = QStringLiteral("app|win-1");
const QString kOther = QStringLiteral("app|win-2");
const QString kScreenA = QStringLiteral("A");
const QString kScreenB = QStringLiteral("B");

TilingStateKey key(const QString& screenId, int desktop, const QString& activity = QString())
{
    return TilingStateKey{screenId, desktop, activity};
}

} // namespace

class TestOverflowManager : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    /// A mark without a context counts for every context of its screen, and
    /// for no other screen.
    void screenMarkCountsForEveryContextOfItsScreen()
    {
        OverflowManager overflow;
        overflow.markOverflow(kWindow, kScreenA);
        QVERIFY(overflow.isOverflow(kWindow));
        QVERIFY(overflow.isOverflowIn(kWindow, key(kScreenA, 1)));
        QVERIFY(overflow.isOverflowIn(kWindow, key(kScreenA, 3, QStringLiteral("act"))));
        QVERIFY(!overflow.isOverflowIn(kWindow, key(kScreenB, 1)));
        QVERIFY(!overflow.isOverflowIn(kOther, key(kScreenA, 1)));
    }

    /// A context mark narrows a screen mark to that context, and each
    /// further context mark adds its context.
    void contextMarkNarrowsAScreenMark()
    {
        OverflowManager overflow;
        overflow.markOverflow(kWindow, kScreenA);
        overflow.markOverflow(kWindow, key(kScreenA, 1));
        QVERIFY(overflow.isOverflowIn(kWindow, key(kScreenA, 1)));
        QVERIFY(!overflow.isOverflowIn(kWindow, key(kScreenA, 2)));
        overflow.markOverflow(kWindow, key(kScreenA, 2));
        QVERIFY(overflow.isOverflowIn(kWindow, key(kScreenA, 1)));
        QVERIFY(overflow.isOverflowIn(kWindow, key(kScreenA, 2)));
    }

    /// A mark on another screen starts over: the contexts of the old screen
    /// go, with either form of the mark.
    void markOnAnotherScreenStartsOver_data()
    {
        QTest::addColumn<bool>("withContext");
        QTest::newRow("screen mark") << false;
        QTest::newRow("context mark") << true;
    }

    void markOnAnotherScreenStartsOver()
    {
        QFETCH(bool, withContext);
        OverflowManager overflow;
        overflow.markOverflow(kWindow, key(kScreenA, 1));
        if (withContext) {
            overflow.markOverflow(kWindow, key(kScreenB, 2));
        } else {
            overflow.markOverflow(kWindow, kScreenB);
        }
        QVERIFY(!overflow.isOverflowIn(kWindow, key(kScreenA, 1)));
        QVERIFY(overflow.isOverflowIn(kWindow, key(kScreenB, 2)));
        QCOMPARE(overflow.isOverflowIn(kWindow, key(kScreenB, 1)), !withContext);
    }

    /// A clear in one context keeps the marks of the other contexts. The
    /// last one clears the mark.
    void clearInOneContextKeepsTheOthers()
    {
        OverflowManager overflow;
        overflow.markOverflow(kWindow, key(kScreenA, 1));
        overflow.markOverflow(kWindow, key(kScreenA, 2));
        overflow.clearOverflowIn(kWindow, key(kScreenA, 1));
        QVERIFY(!overflow.isOverflowIn(kWindow, key(kScreenA, 1)));
        QVERIFY(overflow.isOverflowIn(kWindow, key(kScreenA, 2)));
        overflow.clearOverflowIn(kWindow, key(kScreenA, 3));
        QVERIFY(overflow.isOverflowIn(kWindow, key(kScreenA, 2)));
        overflow.clearOverflowIn(kWindow, key(kScreenA, 2));
        QVERIFY(!overflow.isOverflow(kWindow));
        QVERIFY(overflow.isEmpty());
    }

    /// A clear in a context of another screen leaves a mark alone, also a
    /// mark without a context.
    void clearOnAnotherScreenKeepsTheMark_data()
    {
        QTest::addColumn<bool>("withContext");
        QTest::newRow("screen mark") << false;
        QTest::newRow("context mark") << true;
    }

    void clearOnAnotherScreenKeepsTheMark()
    {
        QFETCH(bool, withContext);
        OverflowManager overflow;
        if (withContext) {
            overflow.markOverflow(kWindow, key(kScreenA, 1));
        } else {
            overflow.markOverflow(kWindow, kScreenA);
        }
        overflow.clearOverflowIn(kWindow, key(kScreenB, 1));
        QVERIFY(overflow.isOverflowIn(kWindow, key(kScreenA, 1)));
    }

    /// A full clear drops every context. A later screen mark counts for
    /// every context again.
    void clearDropsEveryContext()
    {
        OverflowManager overflow;
        overflow.markOverflow(kWindow, key(kScreenA, 1));
        overflow.clearOverflow(kWindow);
        QVERIFY(!overflow.isOverflow(kWindow));
        overflow.markOverflow(kWindow, kScreenA);
        QVERIFY(overflow.isOverflowIn(kWindow, key(kScreenA, 2)));
    }

    /// A screen rename moves the marks and their contexts to the new name.
    /// The marks of other screens stay.
    void renameScreenMovesTheContexts()
    {
        OverflowManager overflow;
        overflow.markOverflow(kWindow, key(kScreenA, 2, QStringLiteral("act")));
        overflow.markOverflow(kOther, key(kScreenB, 1));
        overflow.renameScreen(kScreenA, QStringLiteral("A2"));
        QVERIFY(overflow.isOverflowIn(kWindow, key(QStringLiteral("A2"), 2, QStringLiteral("act"))));
        QVERIFY(!overflow.isOverflowIn(kWindow, key(QStringLiteral("A2"), 1, QStringLiteral("act"))));
        QVERIFY(!overflow.isOverflowIn(kWindow, key(kScreenA, 2, QStringLiteral("act"))));
        QVERIFY(overflow.isOverflowIn(kOther, key(kScreenB, 1)));
        const QStringList recovered = overflow.recoverIfRoom(
            QStringLiteral("A2"), 0, 4,
            [](const QString&) {
                return true;
            },
            [](const QString&) {
                return true;
            },
            {}, key(QStringLiteral("A2"), 2, QStringLiteral("act")));
        QCOMPARE(recovered, QStringList{kWindow});
    }

    /// A context move (a renumbered desktop) moves the marks of every window
    /// in it, and only those.
    void moveContextMovesItsMarks()
    {
        OverflowManager overflow;
        overflow.markOverflow(kWindow, key(kScreenA, 3));
        overflow.markOverflow(kWindow, key(kScreenA, 1));
        overflow.markOverflow(kOther, key(kScreenA, 1));
        overflow.moveContext(key(kScreenA, 3), key(kScreenA, 2));
        QVERIFY(overflow.isOverflowIn(kWindow, key(kScreenA, 2)));
        QVERIFY(!overflow.isOverflowIn(kWindow, key(kScreenA, 3)));
        QVERIFY(overflow.isOverflowIn(kWindow, key(kScreenA, 1)));
        QVERIFY(overflow.isOverflowIn(kOther, key(kScreenA, 1)));
        QVERIFY(!overflow.isOverflowIn(kOther, key(kScreenA, 2)));
    }

    /// A prune drops the contexts it matches. A window with no context left
    /// loses its mark. A window with another context keeps it.
    void dropContextsClearsEmptiedMarks()
    {
        OverflowManager overflow;
        overflow.markOverflow(kWindow, key(kScreenA, 4));
        overflow.markOverflow(kOther, key(kScreenA, 4));
        overflow.markOverflow(kOther, key(kScreenA, 1));
        overflow.dropContexts([](const TilingStateKey& k) {
            return k.desktop == 4;
        });
        QVERIFY(!overflow.isOverflow(kWindow));
        QVERIFY(overflow.isOverflowIn(kOther, key(kScreenA, 1)));
        QVERIFY(!overflow.isOverflowIn(kOther, key(kScreenA, 4)));
    }
};

QTEST_GUILESS_MAIN(TestOverflowManager)
#include "test_overflow_manager.moc"
