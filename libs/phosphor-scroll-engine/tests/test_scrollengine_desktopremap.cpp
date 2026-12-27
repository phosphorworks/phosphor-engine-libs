// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The scroll engine's desktop renumber (F763, F787): every strip, stash and
// per-context override keyed by a desktop NUMBER follows a change of KWin's
// desktop list through the one old-to-new position map, a removal, an insert
// in the middle or a reorder alike. One window per desktop on S1, so the
// strip a desktop shows names the context it came from.

#include <PhosphorEngine/DesktopRemap.h>
#include <PhosphorEngine/WindowRegistry.h>
#include <PhosphorScrollEngine/ScrollEngine.h>

#include "scrollstriptestutils.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QSignalSpy>
#include <QtTest>

#include <utility>

using namespace PhosphorScrollEngine;
using PhosphorEngine::DesktopRemap;

using ScrollTestUtils::makeProviderEngine;
namespace Ax = ScrollTestUtils::Ax;

namespace {

const QString kS1 = QStringLiteral("S1");
const QString kS2 = QStringLiteral("S2");

QStringList ids(std::initializer_list<const char*> names)
{
    QStringList out;
    for (const char* name : names) {
        out.append(QString::fromLatin1(name));
    }
    return out;
}

} // namespace

class TestScrollEngineDesktopRemap : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        AX_GUARD_SUITE();
    }

    // A desktop inserted at position 2 renumbers 2 and 3 up one.
    void insertMidListMovesTheStripsAbove()
    {
        QObject owner;
        ScrollEngine* engine = oneWindowPerDesktop(&owner, 3);
        engine->setCurrentDesktopForScreen(kS1, 1);

        engine->remapDesktops(DesktopRemap::fromIds(ids({"d1", "d2", "d3"}), ids({"d1", "new", "d2", "d3"})));

        QCOMPARE(windowsOn(engine, 1), QStringList{QStringLiteral("app|w1")});
        QVERIFY(windowsOn(engine, 2).isEmpty());
        QCOMPARE(windowsOn(engine, 3), QStringList{QStringLiteral("app|w2")});
        QCOMPARE(windowsOn(engine, 4), QStringList{QStringLiteral("app|w3")});
    }

    // Desktops 2 and 3 swap. Moved straight to its new number, each strip
    // would land on the other before it moved.
    void reorderSwapExchangesTwoStrips()
    {
        QObject owner;
        ScrollEngine* engine = oneWindowPerDesktop(&owner, 3);
        engine->setCurrentDesktopForScreen(kS1, 1);

        engine->remapDesktops(DesktopRemap::fromIds(ids({"d1", "d2", "d3"}), ids({"d1", "d3", "d2"})));

        QCOMPARE(windowsOn(engine, 1), QStringList{QStringLiteral("app|w1")});
        QCOMPARE(windowsOn(engine, 2), QStringList{QStringLiteral("app|w3")});
        QCOMPARE(windowsOn(engine, 3), QStringList{QStringLiteral("app|w2")});
        for (const char* window : {"app|w1", "app|w2", "app|w3"}) {
            QVERIFY(engine->isWindowTracked(QString::fromLatin1(window)));
        }
    }

    // Desktop 2 of 4 removed while S1 shows desktop 4: the per-removal pair
    // (pruneStatesForDesktop, then renumberDesktopsAfterRemoval) and the map
    // the daemon drives give the same result, the removed strip pruned, the
    // ones above shifted down, the screen on the desktop it showed.
    void removalMatchesTheShift_data()
    {
        QTest::addColumn<bool>("viaMap");
        QTest::newRow("the per-removal pair") << false;
        QTest::newRow("the desktop map") << true;
    }

    void removalMatchesTheShift()
    {
        QFETCH(bool, viaMap);
        QObject owner;
        ScrollEngine* engine = oneWindowPerDesktop(&owner, 4);
        QCOMPARE(engine->managedWindowOrder(kS1), QStringList{QStringLiteral("app|w4")});
        if (viaMap) {
            engine->remapDesktops(DesktopRemap::removal(2, 4));
        } else {
            engine->pruneStatesForDesktop(2);
            engine->renumberDesktopsAfterRemoval(2);
        }
        QCOMPARE(engine->managedWindowOrder(kS1), QStringList{QStringLiteral("app|w4")});
        QVERIFY(!engine->isWindowTracked(QStringLiteral("app|w2")));
        QCOMPARE(windowsOn(engine, 1), QStringList{QStringLiteral("app|w1")});
        QCOMPARE(windowsOn(engine, 2), QStringList{QStringLiteral("app|w3")});
        QCOMPARE(windowsOn(engine, 3), QStringList{QStringLiteral("app|w4")});
    }

    // The user floats a window on desktop 3, and then desktop 3 leaves scrolling. The float follows the desktop to its
    // new number.
    void removalMovesTheFloatOfTheUser()
    {
        QObject owner;
        const QString wid = QStringLiteral("app|w1");
        ScrollEngine* engine = floatedOn(&owner, 3);
        QVERIFY(isFloatingOn(engine, 3, wid));
        engine->setCurrentDesktopForScreen(kS1, 1);
        QVERIFY(engine->isModeSpecificFloated(wid));
        engine->releaseHiddenContext({kS1, 3, QString()});
        QVERIFY(!engine->stateForContext(kS1, 3, QString()));
        // The window floats on no desktop of the engine now.
        QVERIFY(!engine->isModeSpecificFloated(wid));

        engine->pruneStatesForDesktop(2);
        engine->renumberDesktopsAfterRemoval(2);
        engine->setCurrentDesktopForScreen(kS1, 2);
        engine->reconcileWindowMemberships(wid, onDesktops({1, 2}));
        QVERIFY(isFloatingOn(engine, 2, wid));
        QVERIFY(!isFloatingOn(engine, 1, wid));
    }

    // Desktop 2 leaves scrolling while the user floats a window there. All windows are sticky, but desktop 1 does not
    // stand for desktop 2.
    void floatOfTheUserKeepsTheScreenUnpinned()
    {
        QObject owner;
        const QString wid = QStringLiteral("app|w1");
        ScrollEngine* engine = floatedOn(&owner, 2);
        engine->setCurrentDesktopForScreen(kS1, 1);
        engine->releaseHiddenContext({kS1, 2, QString()});
        const PhosphorEngine::StickyPredicate allSticky = [](const QString&) {
            return true;
        };
        engine->updateStickyScreenPins(allSticky, PhosphorEngine::StickyPinPhase::Acquire);
        engine->setCurrentDesktopForScreen(kS1, 2);
        engine->updateStickyScreenPins(allSticky, PhosphorEngine::StickyPinPhase::Release);
        engine->reconcileWindowMemberships(wid, onDesktops({1, 2}));
        QVERIFY(isFloatingOn(engine, 2, wid));
        QVERIFY(!isFloatingOn(engine, 1, wid));
    }

    // Desktop 2 leaves scrolling while the user floats a window there. A window that the user then drags to another
    // screen and back is a new arrival. A drag that the user cancels changes nothing.
    void floatOfTheUserEndsWithAMoveToAnotherScreen_data()
    {
        QTest::addColumn<bool>("isCancelled");
        QTest::addRow("drag") << false;
        QTest::addRow("cancelled drag") << true;
    }

    void floatOfTheUserEndsWithAMoveToAnotherScreen()
    {
        QFETCH(bool, isCancelled);
        QObject owner;
        const QString wid = QStringLiteral("app|w1");
        ScrollEngine* engine = floatedOn(&owner, 2);
        engine->setCurrentDesktopForScreen(kS1, 1);
        engine->releaseHiddenContext({kS1, 2, QString()});
        QVERIFY(engine->beginDragInsertPreview(wid, kS2));
        if (isCancelled) {
            engine->cancelDragInsertPreview(false);
        } else {
            engine->commitDragInsertPreview();
            QCoreApplication::processEvents();
            QCOMPARE(engine->screenForTrackedWindow(wid), kS2);
            QVERIFY(engine->beginDragInsertPreview(wid, kS1));
            engine->commitDragInsertPreview();
        }
        QCoreApplication::processEvents();
        QCOMPARE(windowsOn(engine, 1), QStringList{wid});
        engine->setCurrentDesktopForScreen(kS1, 2);
        engine->reconcileWindowMemberships(wid, onDesktops({1, 2}));
        QCOMPARE(isFloatingOn(engine, 2, wid), isCancelled);
    }

    // The float of the user on desktop 2 is kept, and the user drops the window into the columns of desktop 2. That
    // ends the float, so the window has a column when desktop 2 leaves scrolling and comes back. Desktop 3 holds the
    // window during the drag, so the float is still kept at the drop.
    void dropEndsTheKeptFloatOfItsDesktop()
    {
        QObject owner;
        const QString wid = QStringLiteral("app|w1");
        const auto span = onDesktops({1, 2, 3});
        ScrollEngine* engine = makeProviderEngine(&owner, {kS1});
        engine->setCurrentDesktopForScreen(kS1, 1);
        engine->windowOpened(wid, kS1, 0, 0);
        for (const int desktop : {3, 2}) {
            engine->setCurrentDesktopForScreen(kS1, desktop);
            engine->reconcileWindowMemberships(wid, span);
        }
        engine->setWindowFloat(wid, true, kS1);
        QVERIFY(isFloatingOn(engine, 2, wid));
        engine->setCurrentDesktopForScreen(kS1, 1);
        engine->releaseHiddenContext({kS1, 2, QString()});
        engine->setCurrentDesktopForScreen(kS1, 2);
        QVERIFY(engine->beginDragInsertPreview(wid, kS1));
        engine->commitDragInsertPreview();
        QCoreApplication::processEvents();
        QCOMPARE(windowsOn(engine, 2), QStringList{wid});
        engine->setCurrentDesktopForScreen(kS1, 1);
        engine->reconcileWindowMemberships(wid, span);
        QCOMPARE(windowsOn(engine, 1), QStringList{wid});
        engine->releaseHiddenContext({kS1, 2, QString()});
        engine->setCurrentDesktopForScreen(kS1, 2);
        engine->reconcileWindowMemberships(wid, span);
        QCOMPARE(windowsOn(engine, 2), QStringList{wid});
        QVERIFY(!isFloatingOn(engine, 2, wid));
    }

    // The window is on two desktops and has a column on desktop 1 only. The user drags it on desktop 2. A host can
    // announce the window there during the drag.
    void dragOnADesktopWithoutAColumn_data()
    {
        QTest::addColumn<bool>("isAnnounced");
        QTest::addRow("drag") << false;
        QTest::addRow("announced during the drag") << true;
    }

    void dragOnADesktopWithoutAColumn()
    {
        QFETCH(bool, isAnnounced);
        // The registry outlives the engine that reads it.
        PhosphorEngine::WindowRegistry windows;
        QObject owner;
        const QString wid = QStringLiteral("app|w1");
        ScrollEngine* engine = shownWithoutAPlace(&owner, &windows, /*isFloat=*/false);
        QCOMPARE(windowsOn(engine, 1), QStringList{wid});
        QCOMPARE(windowsOn(engine, 2), QStringList{});
        QVERIFY(engine->beginDragInsertPreview(wid, kS1));
        if (isAnnounced) {
            engine->windowOpened(wid, kS1, 700, 300);
        }
        engine->commitDragInsertPreview();
        QCoreApplication::processEvents();
        QCOMPARE(windowsOn(engine, 1), QStringList{wid});
        QCOMPARE(windowsOn(engine, 2), QStringList{wid});
        QVERIFY(!isFloatingOn(engine, 2, wid));
        QCOMPARE(engine->windowMinimumSize(wid), QSize(700, 300));
        engine->setCurrentDesktopForScreen(kS1, 1);
        QCOMPARE(engine->windowMinimumSize(wid), QSize(700, 300));
    }

    // The window floats on desktop 1, where it left the first column. On desktop 2 a drop floats it too. Each float
    // ends on its own, and only desktop 1 gives the first column back.
    void droppedFloatLeavesTheSlotOfAnotherDesktop_data()
    {
        QTest::addColumn<int>("firstEnded");
        QTest::addColumn<bool>("isDrag");
        QTest::addRow("shortcut on desktop 2 first") << 2 << false;
        QTest::addRow("drag on desktop 2 first") << 2 << true;
        QTest::addRow("shortcut on desktop 1 first") << 1 << false;
    }

    void droppedFloatLeavesTheSlotOfAnotherDesktop()
    {
        QFETCH(int, firstEnded);
        QFETCH(bool, isDrag);
        // The registry outlives the engine that reads it.
        PhosphorEngine::WindowRegistry windows;
        QObject owner;
        const QString wid = QStringLiteral("app|w1");
        ScrollEngine* engine = shownWithoutAPlace(&owner, &windows, /*isFloat=*/true);
        engine->setCurrentDesktopForScreen(kS1, 1);
        engine->windowOpened(QStringLiteral("app|w2"), kS1, 0, 0);
        engine->windowOpened(QStringLiteral("app|w3"), kS1, 0, 0);
        engine->setCurrentDesktopForScreen(kS1, 2);
        engine->setWindowFloat(wid, true, kS1);
        QVERIFY(isFloatingOn(engine, 1, wid));
        QVERIFY(isFloatingOn(engine, 2, wid));
        for (const int desktop : {firstEnded, 3 - firstEnded}) {
            engine->setCurrentDesktopForScreen(kS1, desktop);
            if (desktop == 2 && isDrag) {
                // A drag that ends without a drop changes nothing.
                QVERIFY(engine->beginDragInsertPreview(wid, kS1));
                engine->cancelDragInsertPreview();
                QVERIFY(isFloatingOn(engine, 2, wid));
                QVERIFY(engine->beginDragInsertPreview(wid, kS1));
                engine->commitDragInsertPreview();
            } else {
                engine->toggleWindowFloat(wid, kS1);
            }
            QCoreApplication::processEvents();
            QVERIFY(!isFloatingOn(engine, desktop, wid));
            QCOMPARE(engine->windowMinimumSize(wid), QSize(700, 300));
            const bool floatsStill = desktop == firstEnded;
            QCOMPARE(engine->isModeSpecificFloated(wid), floatsStill);
            if (floatsStill) {
                engine->setCurrentDesktopForScreen(kS1, 3 - desktop);
                QVERIFY(isFloatingOn(engine, 3 - desktop, wid));
                QCOMPARE(engine->windowMinimumSize(wid), QSize(700, 300));
            }
        }
        QCOMPARE(windowsOn(engine, 1), (QStringList{wid, QStringLiteral("app|w2"), QStringLiteral("app|w3")}));
        QCOMPARE(windowsOn(engine, 2), QStringList{wid});
    }

    // The window floats on desktops 1 and 2 of S1, and it left the first column of desktop 1. A drop gives it a column
    // on desktop 1 of S2. The end of a minimize on desktop 2 of S2 then does not use the column of S1.
    void dropOnAnotherOutputForgetsTheColumnOfAFloat()
    {
        // The registry outlives the engine that reads it.
        PhosphorEngine::WindowRegistry windows;
        QObject owner;
        const QString wid = QStringLiteral("app|w1");
        ScrollEngine* engine = shownWithoutAPlace(&owner, &windows, /*isFloat=*/true);
        engine->setActiveScreens({kS1, kS2});
        engine->setWindowFloat(wid, true, kS1);
        QVERIFY(isFloatingOn(engine, 1, wid) && isFloatingOn(engine, 2, wid));
        engine->setCurrentDesktopForScreen(kS2, 1);
        QVERIFY(engine->beginDragInsertPreview(wid, kS2));
        engine->commitDragInsertPreview();
        QCOMPARE(engine->managedWindowOrder(kS2), QStringList{wid});
        QVERIFY(!isFloatingOn(engine, 1, wid) && !isFloatingOn(engine, 2, wid));

        engine->setCurrentDesktopForScreen(kS2, 2);
        engine->windowOpened(QStringLiteral("app|w2"), kS2, 0, 0);
        engine->windowOpened(QStringLiteral("app|w3"), kS2, 0, 0);
        PhosphorEngine::WindowMetadata metadata;
        metadata.virtualDesktop = 1;
        metadata.virtualDesktops = {1, 2};
        metadata.isMinimized = true;
        windows.upsert(QStringLiteral("w1"), metadata);
        engine->reconcileWindowMemberships(wid, onDesktops({1, 2}));
        const PhosphorEngine::IPlacementState* const second = engine->stateForContext(kS2, 2, QString());
        QVERIFY(second && second->isFloating(wid));
        metadata.isMinimized = false;
        windows.upsert(QStringLiteral("w1"), metadata);
        engine->setWindowFloat(wid, false, kS2);
        QCOMPARE(engine->managedWindowOrder(kS2),
                 (QStringList{QStringLiteral("app|w2"), QStringLiteral("app|w3"), wid}));
    }

    // Desktop 1 knows its last rect of the window after a drop or a drag on desktop 2.
    void dropKeepsTheRectOfAnotherDesktop_data()
    {
        QTest::addColumn<bool>("isReorder");
        QTest::addRow("drop") << false;
        QTest::addRow("reorder") << true;
    }

    void dropKeepsTheRectOfAnotherDesktop()
    {
        QFETCH(bool, isReorder);
        // The registry outlives the engine that reads it.
        PhosphorEngine::WindowRegistry windows;
        QObject owner;
        const QString wid = QStringLiteral("app|w1");
        ScrollEngine* engine = shownWithoutAPlace(&owner, &windows, /*isFloat=*/false);
        const auto show = [engine](int desktop) {
            engine->setCurrentDesktopForScreen(kS1, desktop);
            engine->retile(kS1);
            QCoreApplication::processEvents();
        };
        engine->windowOpened(QStringLiteral("app|w2"), kS1, 0, 0);
        show(1);
        const QRect first = engine->lastManagedRect(wid);
        QVERIFY(first.isValid());
        show(2);
        if (isReorder) {
            QVERIFY(engine->beginDragInsertPreview(wid, kS1));
            engine->commitDragInsertPreview();
            show(2);
            QVERIFY(engine->lastManagedRect(wid) != first);
            show(1);
            QCOMPARE(engine->lastManagedRect(wid), first);
            show(2);
            QVERIFY(engine->beginDragInsertPreview(wid, kS1));
            engine->commitDragInsertPreview();
        } else {
            engine->setWindowFloat(wid, true, kS1);
        }
        QCoreApplication::processEvents();
        // Before the layout of desktop 1 runs again.
        engine->setCurrentDesktopForScreen(kS1, 1);
        QCOMPARE(engine->lastManagedRect(wid), first);
    }

    // The user drags the window with the focus. The switch between floats and tiles then goes to a tile. Without the
    // focus, it goes to the window.
    void droppedFloatHasTheFocus_data()
    {
        QTest::addColumn<bool>("isFocused");
        QTest::addRow("focused") << true;
        QTest::addRow("another window has the focus") << false;
    }

    void droppedFloatHasTheFocus()
    {
        QFETCH(bool, isFocused);
        // The registry outlives the engine that reads it.
        PhosphorEngine::WindowRegistry windows;
        QObject owner;
        const QString wid = QStringLiteral("app|w1");
        ScrollEngine* engine = shownWithoutAPlace(&owner, &windows, /*isFloat=*/false);
        engine->windowOpened(QStringLiteral("app|w2"), kS1, 0, 0);
        engine->windowFocused(wid, kS1);
        if (!isFocused) {
            engine->windowFocused(QStringLiteral("app|w2"), kS1);
        }
        engine->setWindowFloat(wid, true, kS1);
        QSignalSpy activated(engine, &ScrollEngine::activateWindowRequested);
        engine->switchFocusBetweenFloatingAndTiling(kS1);
        QCOMPARE(activated.size(), 1);
        QCOMPARE(activated.constFirst().constFirst().toString(), isFocused ? QStringLiteral("app|w2") : wid);
    }

    // A minimize floats the place that the window has, and gives it none on the desktop in view.
    void minimizeFloatsThePlaceOfAnotherDesktop()
    {
        // The registry outlives the engine that reads it.
        PhosphorEngine::WindowRegistry windows;
        QObject owner;
        const QString wid = QStringLiteral("app|w1");
        ScrollEngine* engine = shownWithoutAPlace(&owner, &windows, /*isFloat=*/false);
        PhosphorEngine::WindowMetadata metadata;
        metadata.virtualDesktop = 1;
        metadata.virtualDesktops = {1, 2};
        metadata.isMinimized = true;
        windows.upsert(QStringLiteral("w1"), metadata);
        engine->setWindowFloat(wid, true, kS1);
        QVERIFY(isFloatingOn(engine, 1, wid));
        QVERIFY(!isFloatingOn(engine, 2, wid));
    }

    // The float shortcut acts on the desktop in view, so a window without a place there keeps the one on desktop 1.
    void floatShortcutKeepsThePlaceOfAnotherDesktop_data()
    {
        QTest::addColumn<bool>("isFloat");
        QTest::addRow("column") << false;
        QTest::addRow("float") << true;
    }

    void floatShortcutKeepsThePlaceOfAnotherDesktop()
    {
        QFETCH(bool, isFloat);
        // The registry outlives the engine that reads it.
        PhosphorEngine::WindowRegistry windows;
        QObject owner;
        const QString wid = QStringLiteral("app|w1");
        ScrollEngine* engine = shownWithoutAPlace(&owner, &windows, isFloat);
        QSignalSpy feedback(engine, &ScrollEngine::navigationFeedback);
        engine->restoreFocusedWindow({wid, kS1});
        engine->toggleWindowFloat(wid, kS1);
        QCoreApplication::processEvents();
        QCOMPARE(isFloatingOn(engine, 1, wid), isFloat);
        QVERIFY(engine->stateForContext(kS1, 1, QString())->containsWindow(wid));
        const PhosphorEngine::IPlacementState* const second = engine->stateForContext(kS1, 2, QString());
        QVERIFY(!second || !second->containsWindow(wid));
        QCOMPARE(feedback.size(), 2);
        QCOMPARE(feedback.constFirst().at(1).toString(), QStringLiteral("restore"));
        QCOMPARE(feedback.constFirst().at(2).toString(), QStringLiteral("not_managed"));
        QCOMPARE(feedback.constLast().at(1).toString(), QStringLiteral("float"));
        QCOMPARE(feedback.constLast().at(2).toString(), QStringLiteral("not_managed"));
    }

    // A strip stashed by a mode change and the context's overrides have no
    // live state, and still follow their desktop's new number.
    void stashAndOverridesFollowTheirContext()
    {
        QObject owner;
        ScrollEngine* engine = makeProviderEngine(&owner, {kS1});
        engine->setCurrentDesktopForScreen(kS1, 2);
        engine->windowOpened(QStringLiteral("app|a"), kS1, 0, 0);
        engine->windowOpened(QStringLiteral("app|b"), kS1, 0, 0);
        engine->windowFocused(QStringLiteral("app|b"), kS1);
        engine->adjustColumnWidth(10.0, kS1);
        QCOMPARE(Ax::mainLen(engine->lastManagedRect(QStringLiteral("app|b"))), 720);
        const QVariantMap overrides{{QStringLiteral("probe"), 2}};
        engine->applyPerScreenConfig(kS1, overrides);
        engine->setActiveScreens({});
        engine->setCurrentDesktopForScreen(kS1, 1);

        engine->remapDesktops(DesktopRemap::fromIds(ids({"d1", "d2"}), ids({"new", "d1", "d2"})));

        engine->setCurrentDesktopForScreen(kS1, 2);
        QVERIFY(engine->perScreenOverrides(kS1).isEmpty());
        engine->setCurrentDesktopForScreen(kS1, 3);
        QCOMPARE(engine->perScreenOverrides(kS1), overrides);
        engine->setActiveScreens({kS1});
        engine->windowOpened(QStringLiteral("app|a"), kS1, 0, 0);
        engine->windowOpened(QStringLiteral("app|b"), kS1, 0, 0);
        QCOMPARE(Ax::mainLen(engine->lastManagedRect(QStringLiteral("app|b"))), 720);
    }

    // The start-up renumber of a desktop list that came late (F1045), here
    // desktops 2, 3 and 4 rotating while the daemon was down. The strip the
    // engine built for app|w2 since is in the live numbering and stays put;
    // the strip staged from the last session's desktop 3 moves to 4.
    void restoredOnlyRemapMovesTheStagedStripsAndNoLiveOne()
    {
        QObject owner;
        ScrollEngine* engine = makeProviderEngine(&owner, {kS1});
        engine->restoreStripState(lastSession(&owner, {{3, "old|r3"}}));
        engine->setCurrentDesktopForScreen(kS1, 2);
        engine->windowOpened(QStringLiteral("app|w2"), kS1, 0, 0);

        engine->remapRestoredStripStash(rotation());

        const QJsonObject saved = engine->serializeStripState();
        QVERIFY(stagedOn(saved, 3).isEmpty());
        QCOMPARE(stagedOn(saved, 4), QStringList{QStringLiteral("old|r3")});
        QCOMPARE(windowsOn(engine, 2), QStringList{QStringLiteral("app|w2")});
    }

    // A strip stashed this session, when its screen left scrolling, is in the
    // live numbering too.
    void restoredOnlyRemapLeavesAnInSessionStash()
    {
        QObject owner;
        ScrollEngine* engine = makeProviderEngine(&owner, {kS1});
        engine->restoreStripState(lastSession(&owner, {{3, "old|r3"}}));
        engine->setCurrentDesktopForScreen(kS1, 2);
        engine->windowOpened(QStringLiteral("app|w2"), kS1, 0, 0);
        engine->setActiveScreens({});

        engine->remapRestoredStripStash(rotation());

        const QJsonObject saved = engine->serializeStripState();
        QCOMPARE(stagedOn(saved, 2), QStringList{QStringLiteral("app|w2")});
        QVERIFY(stagedOn(saved, 3).isEmpty());
        QCOMPARE(stagedOn(saved, 4), QStringList{QStringLiteral("old|r3")});
    }

    // A staged strip whose context has adopted windows since is seen live and
    // keeps its key. One whose new key holds an adopted strip goes rather than
    // being staged over it, which is restoreStripState's own rule.
    void restoredOnlyRemapNeverMovesOffOrOntoAnAdoptedStrip()
    {
        QObject owner;
        ScrollEngine* engine = makeProviderEngine(&owner, {kS1});
        engine->restoreStripState(lastSession(&owner, {{3, "old|r3"}, {4, "old|r4"}}));
        engine->setCurrentDesktopForScreen(kS1, 2);
        engine->windowOpened(QStringLiteral("app|w2"), kS1, 0, 0);
        engine->setCurrentDesktopForScreen(kS1, 3);
        engine->windowOpened(QStringLiteral("app|w3"), kS1, 0, 0);

        engine->remapRestoredStripStash(rotation());

        const QJsonObject saved = engine->serializeStripState();
        QCOMPARE(stagedOn(saved, 2), QStringList{QStringLiteral("app|w2")});
        QVERIFY(stagedOn(saved, 3).contains(QStringLiteral("old|r3")));
        QVERIFY(stagedOn(saved, 4).isEmpty());
    }

    // A staged strip of a desktop removed while the daemon was down goes; the
    // one above it takes its number.
    void restoredOnlyRemapDropsARemovedDesktopsStagedStrip()
    {
        QObject owner;
        ScrollEngine* engine = makeProviderEngine(&owner, {kS1});
        engine->restoreStripState(lastSession(&owner, {{2, "old|r2"}, {3, "old|r3"}}));

        engine->remapRestoredStripStash(DesktopRemap::removal(2, 3));

        const QJsonObject saved = engine->serializeStripState();
        QVERIFY(stagedOn(saved, 0).isEmpty());
        QCOMPARE(stagedOn(saved, 2), QStringList{QStringLiteral("old|r3")});
        QVERIFY(stagedOn(saved, 3).isEmpty());
    }

private:
    static PhosphorEngine::DesktopSpanQuery onDesktops(const QSet<int>& desktops)
    {
        return [desktops](const QString&) {
            PhosphorEngine::DesktopSpan span;
            span.known = true;
            span.desktops = desktops;
            return span;
        };
    }

    static bool isFloatingOn(const ScrollEngine* engine, int desktop, const QString& windowId)
    {
        const PhosphorEngine::IPlacementState* const state = engine->stateForContext(kS1, desktop, QString());
        return state && state->isFloating(windowId);
    }

    /// app|w1 has a column on desktop 1 of S1, and the user floats it on @p desktop, which S1 shows.
    static ScrollEngine* floatedOn(QObject* owner, int desktop)
    {
        const QString windowId = QStringLiteral("app|w1");
        ScrollEngine* engine = makeProviderEngine(owner, {kS1, kS2});
        engine->setCurrentDesktopForScreen(kS1, 1);
        engine->windowOpened(windowId, kS1, 0, 0);
        engine->setCurrentDesktopForScreen(kS1, desktop);
        engine->reconcileWindowMemberships(windowId, onDesktops({1, desktop}));
        engine->setWindowFloat(windowId, true, kS1);
        return engine;
    }

    /// app|w1 is on desktops 1 and 2 of S1, which shows desktop 2. The window has a place on desktop 1 only.
    static ScrollEngine* shownWithoutAPlace(QObject* owner, PhosphorEngine::WindowRegistry* windows, bool isFloat)
    {
        const QString windowId = QStringLiteral("app|w1");
        ScrollEngine* engine = makeProviderEngine(owner, {kS1});
        engine->setCurrentDesktopForScreen(kS1, 1);
        engine->windowOpened(windowId, kS1, 700, 300);
        if (isFloat) {
            engine->setWindowFloat(windowId, true, kS1);
        }
        PhosphorEngine::WindowMetadata metadata;
        metadata.virtualDesktop = 1;
        metadata.virtualDesktops = {1, 2};
        windows->upsert(QStringLiteral("w1"), metadata);
        engine->setWindowRegistry(windows);
        engine->setCurrentDesktopForScreen(kS1, 2);
        return engine;
    }

    /// Desktops 2, 3 and 4 rotate: 2 -> 3, 3 -> 4, 4 -> 2.
    static DesktopRemap rotation()
    {
        return DesktopRemap::fromIds(ids({"d1", "d2", "d3", "d4"}), ids({"d1", "d4", "d2", "d3"}));
    }

    /// The strip blob a previous session saved, one window alone on each
    /// listed desktop of S1.
    static QJsonObject lastSession(QObject* owner, const QList<std::pair<int, const char*>>& windows)
    {
        ScrollEngine* previous = makeProviderEngine(owner, {kS1});
        for (const auto& [desktop, windowId] : windows) {
            previous->setCurrentDesktopForScreen(kS1, desktop);
            previous->windowOpened(QString::fromLatin1(windowId), kS1, 0, 0);
        }
        return previous->serializeStripState();
    }

    /// The window ids @p blob stages for S1's @p desktop, column by column.
    static QStringList stagedOn(const QJsonObject& blob, int desktop)
    {
        QStringList out;
        const QString prefix = kS1 + QLatin1Char('|') + QString::number(desktop) + QLatin1Char('|');
        for (auto it = blob.constBegin(); it != blob.constEnd(); ++it) {
            if (!it.key().startsWith(prefix)) {
                continue;
            }
            const QJsonArray columns = it.value().toObject().value(QLatin1String("columns")).toArray();
            for (const QJsonValue& column : columns) {
                const QJsonArray tiles = column.toObject().value(QLatin1String("tiles")).toArray();
                for (const QJsonValue& tile : tiles) {
                    out.append(tile.toObject().value(QLatin1String("windowId")).toString());
                }
            }
        }
        return out;
    }

    /// app|wN alone on desktop N of S1, for N in 1..@p desktops; S1 left on the last.
    static ScrollEngine* oneWindowPerDesktop(QObject* owner, int desktops)
    {
        ScrollEngine* engine = makeProviderEngine(owner, {kS1});
        for (int desktop = 1; desktop <= desktops; ++desktop) {
            engine->setCurrentDesktopForScreen(kS1, desktop);
            engine->windowOpened(QStringLiteral("app|w%1").arg(desktop), kS1, 0, 0);
        }
        return engine;
    }

    /// The windows of the strip S1 shows on @p desktop.
    static QStringList windowsOn(ScrollEngine* engine, int desktop)
    {
        engine->setCurrentDesktopForScreen(kS1, desktop);
        return engine->managedWindowOrder(kS1);
    }
};

QTEST_GUILESS_MAIN(TestScrollEngineDesktopRemap)
#include "test_scrollengine_desktopremap.moc"
