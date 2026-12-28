// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The scroll engine's evacuee park: a strip on an output that disconnects is
// parked as a stash the removed-screen prune and the saves leave alone, an
// untouched window KWin brings back re-enters its old column through an
// exact-id claim, and a window touched while away never claims it.

#include <PhosphorEngine/DesktopRemap.h>
#include <PhosphorEngine/WindowRegistry.h>
#include <PhosphorScrollEngine/ScrollEngine.h>
#include <PhosphorScrollEngine/ScrollState.h>

#include "scrollstriptestutils.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QtTest>

using namespace PhosphorScrollEngine;
using PhosphorEngine::DesktopRemap;
using ScrollTestUtils::makeProviderEngine;

namespace {
const QString kS1 = QStringLiteral("S1");

ScrollState* stateFor(ScrollEngine* engine, const QString& screenId)
{
    return static_cast<ScrollState*>(engine->stateForScreen(screenId));
}

/// Each column's window ids, in strip order.
QList<QStringList> columnsOf(ScrollEngine* engine, const QString& screenId)
{
    QList<QStringList> out;
    if (ScrollState* state = stateFor(engine, screenId)) {
        for (const Column& col : state->strip().columns()) {
            QStringList ids;
            for (const Tile& tile : col.tiles) {
                ids.append(tile.windowId);
            }
            out.append(ids);
        }
    }
    return out;
}

/// The output coming back: the daemon re-admits it to the scrolling set and
/// reports its desktop, both of which the removed-screen prune dropped.
void returnOutput(ScrollEngine* engine)
{
    engine->setActiveScreens({kS1});
    engine->setCurrentDesktopForScreen(kS1, 1);
    QCoreApplication::processEvents();
}
} // namespace

class TestScrollEngineEvacuee : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        AX_GUARD_SUITE();
    }

    // The strip comes back as it was: each window into its own column, in
    // the strip's order, however KWin interleaves the returns.
    void parkedStripComesBackInOrder()
    {
        QObject owner;
        ScrollEngine* engine = makeProviderEngine(&owner, {kS1});
        engine->setCurrentDesktopForScreen(kS1, 1);
        const QStringList ids{QStringLiteral("app|a"), QStringLiteral("app|b"), QStringLiteral("app|c")};
        for (const QString& id : ids) {
            engine->windowOpened(id, kS1, 0, 0);
        }
        QCoreApplication::processEvents();
        const QList<QStringList> before = columnsOf(engine, kS1);
        QCOMPARE(before.size(), 3);

        QStringList parked = engine->parkOutput(kS1);
        std::sort(parked.begin(), parked.end());
        QCOMPARE(parked, ids);
        engine->pruneStatesForRemovedScreen(kS1);
        QVERIFY(!engine->isWindowTracked(ids.at(0)));
        QVERIFY(engine->hasParked(ids.at(0), kS1));
        returnOutput(engine);

        QVERIFY(engine->readoptParked(ids.at(2), kS1, kS1));
        QVERIFY(engine->readoptParked(ids.at(0), kS1, kS1));
        QVERIFY(engine->readoptParked(ids.at(1), kS1, kS1));
        QCoreApplication::processEvents();
        QCOMPARE(columnsOf(engine, kS1), before);
        QVERIFY(!engine->hasParked(ids.at(0), QString()));
    }

    // The client can change its minimum while its output is away. The park
    // takes the new minimum, and the re-seat lays the window out with it: the
    // host reports a minimum only when it changes, so nothing reports it again.
    void minimumChangedWhileParkedComesBack()
    {
        QObject owner;
        ScrollEngine* engine = makeProviderEngine(&owner, {kS1});
        engine->setCurrentDesktopForScreen(kS1, 1);
        const QString id = QStringLiteral("app|grows");
        engine->windowOpened(id, kS1, 300, 200);
        QCoreApplication::processEvents();
        QCOMPARE(engine->windowMinimumSize(id), QSize(300, 200));

        engine->parkOutput(kS1);
        engine->pruneStatesForRemovedScreen(kS1);
        QVERIFY(!engine->isWindowTracked(id));
        engine->windowMinSizeUpdated(id, 700, 500);
        returnOutput(engine);

        QVERIFY(engine->readoptParked(id, kS1, kS1));
        QCoreApplication::processEvents();
        QCOMPARE(engine->windowMinimumSize(id), QSize(700, 500));
    }

    // The save keeps a parked strip. After a restart, a tile that the park owes to a live window does not age, and one
    // that nothing owes does.
    void parkedStripIsSaved()
    {
        const QString window = QStringLiteral("app|saved");
        QObject owner;
        ScrollEngine* engine = makeProviderEngine(&owner, {kS1});
        engine->setCurrentDesktopForScreen(kS1, 1);
        engine->windowOpened(window, kS1, 0, 0);
        QCoreApplication::processEvents();
        engine->parkOutput(kS1);
        engine->pruneStatesForRemovedScreen(kS1);
        const QJsonObject blob = engine->serializeStripState();
        const auto places = engine->parkedPlaces(window, kS1);
        QCOMPARE(places.size(), 1);

        const auto sessionsOf = [](const QJsonObject& strips) {
            const QJsonObject strip = strips.constBegin()->toObject();
            return strip.value(QLatin1String("columns"))
                .toArray()
                .at(0)
                .toObject()
                .value(QLatin1String("tiles"))
                .toArray()
                .at(0)
                .toObject()
                .value(QLatin1String("unclaimedSessions"))
                .toInt(-1);
        };
        QCOMPARE(blob.size(), 1);
        QCOMPARE(sessionsOf(blob), 0);
        for (const bool isOwed : {true, false}) {
            QObject nextOwner;
            ScrollEngine* next = makeProviderEngine(&nextOwner, {});
            next->restoreStripState(blob);
            if (isOwed) {
                next->restoreParked(window, kS1, places);
            }
            const QJsonObject again = next->serializeStripState();
            QCOMPARE(again.size(), 1);
            QCOMPARE(sessionsOf(again), isOwed ? 0 : 1);
        }
    }

    // A window touched while away is dropped from the park, and the stash can
    // never hand it its old column: it opens like any other window.
    void droppedWindowNeverClaimsItsColumn()
    {
        QObject owner;
        ScrollEngine* engine = makeProviderEngine(&owner, {kS1});
        engine->setCurrentDesktopForScreen(kS1, 1);
        const QString kept = QStringLiteral("app|kept");
        const QString touched = QStringLiteral("app|touched");
        engine->windowOpened(kept, kS1, 0, 0);
        engine->windowOpened(touched, kS1, 0, 0);
        QCoreApplication::processEvents();
        engine->parkOutput(kS1);
        engine->pruneStatesForRemovedScreen(kS1);

        returnOutput(engine);
        engine->dropParked(touched, QString(), 0, QString());
        QVERIFY(!engine->hasParked(touched, QString()));
        QVERIFY(!engine->readoptParked(touched, kS1, kS1));
        QVERIFY(engine->hasParked(kept, kS1));
        QVERIFY(engine->readoptParked(kept, kS1, kS1));
        QVERIFY(engine->isWindowTracked(kept));
    }

    // A strip parked on a desktop or activity that is then removed is dropped
    // with it: its context never comes into view again, so nothing is owed
    // and nothing is granted (F1024).
    void parkOnARemovedContextIsDropped_data()
    {
        QTest::addColumn<bool>("activity");
        QTest::newRow("activity") << true;
        QTest::newRow("desktop") << false;
    }

    void parkOnARemovedContextIsDropped()
    {
        QFETCH(bool, activity);
        QObject owner;
        ScrollEngine* engine = makeProviderEngine(&owner, {kS1});
        engine->setCurrentActivity(QStringLiteral("act-a"));
        engine->setCurrentDesktopForScreen(kS1, 1);
        const QString window = QStringLiteral("app|away");
        engine->windowOpened(window, kS1, 0, 0);
        QCoreApplication::processEvents();
        engine->parkOutput(kS1);
        engine->pruneStatesForRemovedScreen(kS1);
        QVERIFY(engine->hasParked(window, kS1));

        if (activity) {
            engine->pruneStatesForActivities({QStringLiteral("act-b")});
        } else {
            engine->pruneStatesForDesktop(1);
        }
        QVERIFY(!engine->hasParked(window, QString()));
        returnOutput(engine);
        QVERIFY(!engine->readoptParked(window, kS1, kS1));
    }

    // A window parked floating holds no column in the parked stash, so its
    // drop marks nothing consumed there: the stash still owes both tiles and
    // rebuilds the strip in its order (F1025).
    void droppedFloatLeavesTheStashWhole()
    {
        QObject owner;
        ScrollEngine* engine = makeProviderEngine(&owner, {kS1});
        engine->setCurrentDesktopForScreen(kS1, 1);
        const QString a = QStringLiteral("app|a");
        const QString b = QStringLiteral("app|b");
        const QString floater = QStringLiteral("app|floater");
        engine->windowOpened(a, kS1, 0, 0);
        engine->windowOpened(b, kS1, 0, 0);
        engine->windowOpened(floater, kS1, 0, 0);
        engine->setWindowFloat(floater, true, kS1);
        QCoreApplication::processEvents();
        const QList<QStringList> before = columnsOf(engine, kS1);
        QCOMPARE(before, (QList<QStringList>{QStringList{a}, QStringList{b}}));
        engine->parkOutput(kS1);
        engine->pruneStatesForRemovedScreen(kS1);
        returnOutput(engine);

        engine->dropParked(floater, QString(), 0, QString());
        QVERIFY(engine->readoptParked(b, kS1, kS1));
        QVERIFY(engine->readoptParked(a, kS1, kS1));
        QCoreApplication::processEvents();
        QCOMPARE(columnsOf(engine, kS1), before);
    }

    // A window parked floating comes back floating where KWin put it: it
    // never takes a column on the way, so no strip apply moves it (F1028).
    void parkedFloatComesBackWithoutAColumn()
    {
        QObject owner;
        ScrollEngine* engine = makeProviderEngine(&owner, {kS1});
        engine->setCurrentDesktopForScreen(kS1, 1);
        const QString tile = QStringLiteral("app|tile");
        const QString floater = QStringLiteral("app|floater");
        engine->windowOpened(tile, kS1, 0, 0);
        engine->windowOpened(floater, kS1, 0, 0);
        engine->setWindowFloat(floater, true, kS1);
        QCoreApplication::processEvents();
        engine->parkOutput(kS1);
        engine->pruneStatesForRemovedScreen(kS1);
        returnOutput(engine);
        QVERIFY(engine->readoptParked(tile, kS1, kS1));
        QCoreApplication::processEvents();

        QSignalSpy tiled(engine, &ScrollEngine::windowsTiled);
        QVERIFY(engine->readoptParked(floater, kS1, kS1));
        QCoreApplication::processEvents();
        QVERIFY(engine->isWindowFloatingInScroll(floater));
        QCOMPARE(columnsOf(engine, kS1), QList<QStringList>{QStringList{tile}});
        for (const auto& emission : std::as_const(tiled)) {
            const QJsonArray batch = QJsonDocument::fromJson(emission.at(0).toString().toUtf8()).array();
            for (const QJsonValue& entry : batch) {
                QVERIFY2(entry.toObject().value(QLatin1String("windowId")).toString() != floater,
                         "the float is never laid out as a tile");
            }
        }
    }

    // A slot of a signal of the return can park the output again, or drop
    // the last other window of a context. The return then goes on with no
    // iterator into the old park.
    void parkChangesWhileAWindowComesBack_data()
    {
        QTest::addColumn<bool>("isParkedAgain");
        QTest::addColumn<int>("desktop");
        QTest::newRow("output parked again") << true << 1;
        QTest::newRow("output parked again, out of view") << true << 2;
        QTest::newRow("last other window dropped") << false << 1;
        QTest::newRow("last other window dropped, out of view") << false << 2;
    }

    void parkChangesWhileAWindowComesBack()
    {
        QFETCH(bool, isParkedAgain);
        QFETCH(int, desktop);
        QObject owner;
        ScrollEngine* engine = makeProviderEngine(&owner, {kS1});
        engine->setCurrentDesktopForScreen(kS1, desktop);
        const QString tile = QStringLiteral("app|tile");
        const QString floater = QStringLiteral("app|floater");
        engine->windowOpened(tile, kS1, 0, 0);
        engine->windowOpened(floater, kS1, 0, 0);
        engine->setWindowFloat(floater, true, kS1);
        QCoreApplication::processEvents();
        engine->parkOutput(kS1);
        engine->pruneStatesForRemovedScreen(kS1);
        returnOutput(engine);

        int calls = 0;
        QObject::connect(engine, &ScrollEngine::windowFloatingStateSynced, engine,
                         [engine, &calls, isParkedAgain, tile] {
                             if (++calls > 1) {
                                 return;
                             }
                             if (isParkedAgain) {
                                 engine->parkOutput(kS1);
                             } else {
                                 engine->dropParked(tile, kS1, 0, QString());
                             }
                         });
        QVERIFY(engine->readoptParked(floater, kS1, kS1));
        QCOMPARE(calls, 1);
        QVERIFY(engine->isWindowFloatingInScroll(floater));
        // The newest park of the output holds the window.
        QCOMPARE(engine->hasParked(floater, kS1), isParkedAgain);
        // The tile did not come back yet. It keeps its place until it does, unless it was dropped.
        QCOMPARE(engine->hasParked(tile, kS1), isParkedAgain);
        if (isParkedAgain) {
            engine->pruneStatesForRemovedScreen(kS1);
            returnOutput(engine);
            QVERIFY(engine->readoptParked(tile, kS1, kS1));
            QCoreApplication::processEvents();
            QVERIFY(!engine->hasParked(tile, kS1));
            engine->setCurrentDesktopForScreen(kS1, desktop);
            QCOMPARE(columnsOf(engine, kS1), QList<QStringList>{QStringList{tile}});
        }
    }

    // Three columns are granted. Two windows take theirs, and then the desktop leaves scrolling. The third window
    // closes. The other two keep their columns.
    void closeOfAGrantedWindowKeepsTheOtherColumns()
    {
        QObject owner;
        ScrollEngine* engine = makeProviderEngine(&owner, {kS1});
        engine->setCurrentDesktopForScreen(kS1, 1);
        const QString a = QStringLiteral("app|a");
        const QString b = QStringLiteral("app|b");
        const QString c = QStringLiteral("app|c");
        for (const QString& windowId : {a, b, c}) {
            engine->windowOpened(windowId, kS1, 0, 0);
        }
        engine->parkOutput(kS1);
        engine->pruneStatesForRemovedScreen(kS1);
        engine->setActiveScreens({});
        for (const QString& windowId : {a, b, c}) {
            QVERIFY(engine->readoptParked(windowId, kS1, kS1));
        }
        returnOutput(engine);
        engine->windowOpened(a, kS1, 0, 0);
        engine->windowOpened(c, kS1, 0, 0);
        QCOMPARE(columnsOf(engine, kS1), (QList<QStringList>{QStringList{a}, QStringList{c}}));
        engine->setActiveScreens({});

        engine->dropParked(b, QString(), 0, QString());
        returnOutput(engine);
        engine->windowOpened(c, kS1, 0, 0);
        engine->windowOpened(a, kS1, 0, 0);
        QCOMPARE(columnsOf(engine, kS1), (QList<QStringList>{QStringList{a}, QStringList{c}}));
    }

    // The same for a context out of view when KWin returns the windows: they
    // are seated into that desktop's strip at once, the float floating, since
    // nothing announces them again when the desktop is shown (F1095, live).
    void outOfViewParkedFloatArrivesWithoutAColumn()
    {
        QObject owner;
        ScrollEngine* engine = makeProviderEngine(&owner, {kS1});
        engine->setCurrentDesktopForScreen(kS1, 2);
        const QString tile = QStringLiteral("app|tile");
        const QString floater = QStringLiteral("app|floater");
        engine->windowOpened(tile, kS1, 0, 0);
        engine->windowOpened(floater, kS1, 0, 0);
        engine->setWindowFloat(floater, true, kS1);
        QCoreApplication::processEvents();
        engine->parkOutput(kS1);
        engine->pruneStatesForRemovedScreen(kS1);
        returnOutput(engine); // desktop 1 in view, the parked strip is on 2
        QSignalSpy tiled(engine, &ScrollEngine::windowsTiled);
        QVERIFY(engine->readoptParked(tile, kS1, kS1));
        QVERIFY(engine->readoptParked(floater, kS1, kS1));
        QVERIFY(engine->isWindowTracked(tile));

        // The desktop is shown, and no open is announced for either window.
        engine->setCurrentDesktopForScreen(kS1, 2);
        QCoreApplication::processEvents();
        QVERIFY(engine->isWindowFloatingInScroll(floater));
        QCOMPARE(columnsOf(engine, kS1), QList<QStringList>{QStringList{tile}});
        for (const auto& emission : std::as_const(tiled)) {
            const QJsonArray batch = QJsonDocument::fromJson(emission.at(0).toString().toUtf8()).array();
            for (const QJsonValue& entry : batch) {
                QVERIFY2(entry.toObject().value(QLatin1String("windowId")).toString() != floater,
                         "the float is never laid out as a tile");
            }
        }
    }

    // A window parked floating that KWin returns before its screen scrolls
    // again is granted with its float verdict: announced once the screen
    // scrolls, it seats floating and takes no column (F1095).
    void floatReturnedBeforeTheScreenScrollsArrivesFloating_data()
    {
        QTest::addColumn<bool>("isEngineFloat");
        QTest::newRow("user float") << false;
        QTest::newRow("engine float") << true;
    }
    void floatReturnedBeforeTheScreenScrollsArrivesFloating()
    {
        QFETCH(bool, isEngineFloat);
        QObject owner;
        ScrollEngine* engine = makeProviderEngine(&owner, {kS1});
        engine->setCurrentDesktopForScreen(kS1, 1);
        const QString tile = QStringLiteral("app|tile");
        const QString floater = QStringLiteral("app|floater");
        engine->windowOpened(tile, kS1, 0, 0);
        engine->windowOpened(floater, kS1, 0, 0);
        engine->setWindowFloat(floater, true, kS1);
        if (isEngineFloat) {
            engine->markEngineFloat(floater);
        }
        QCoreApplication::processEvents();
        engine->parkOutput(kS1);
        engine->pruneStatesForRemovedScreen(kS1);
        // Returned while S1 is not a scrolling screen: both are granted.
        QVERIFY(engine->readoptParked(tile, kS1, kS1));
        QVERIFY(engine->readoptParked(floater, kS1, kS1));
        QVERIFY(!engine->isWindowTracked(floater));

        returnOutput(engine);
        QSignalSpy tiled(engine, &ScrollEngine::windowsTiled);
        engine->windowOpened(tile, kS1, 0, 0);
        engine->windowOpened(floater, kS1, 0, 0);
        QCoreApplication::processEvents();
        QVERIFY(engine->isWindowFloatingInScroll(floater));
        const auto placement = engine->capturePlacement(floater);
        QVERIFY(placement);
        QCOMPARE(placement->slotFor(engine->engineId()).engineDecided, isEngineFloat);
        QCOMPARE(columnsOf(engine, kS1), QList<QStringList>{QStringList{tile}});
        for (const auto& emission : std::as_const(tiled)) {
            const QJsonArray batch = QJsonDocument::fromJson(emission.at(0).toString().toUtf8()).array();
            for (const QJsonValue& entry : batch) {
                QVERIFY2(entry.toObject().value(QLatin1String("windowId")).toString() != floater,
                         "the float is never laid out as a tile");
            }
        }
    }

    // A window can float on one desktop and have a column on another. Each desktop gets its own seat back, and the
    // float stays the engine's.
    void windowWithTwoSeatsGetsEachBack_data()
    {
        QTest::addColumn<int>("floatDesktop");
        QTest::addColumn<bool>("isEngineFloat");
        QTest::addColumn<bool>("isBackBeforeItsScreen");
        for (const int desktop : {1, 2}) {
            for (const bool isEarly : {false, true}) {
                const char* const when = isEarly ? "before its screen scrolls" : "on a scrolling screen";
                QTest::addRow("engine float on desktop %d, back %s", desktop, when) << desktop << true << isEarly;
                QTest::addRow("user float on desktop %d, back %s", desktop, when) << desktop << false << isEarly;
            }
        }
    }
    void windowWithTwoSeatsGetsEachBack()
    {
        QFETCH(int, floatDesktop);
        QFETCH(bool, isEngineFloat);
        QFETCH(bool, isBackBeforeItsScreen);
        QObject owner;
        ScrollEngine* engine = makeProviderEngine(&owner, {kS1});
        const QString window = QStringLiteral("app|sticky");
        engine->setCurrentDesktopForScreen(kS1, 1);
        engine->windowOpened(window, kS1, 0, 0);
        const auto onAllDesktops = [](const QString&) {
            PhosphorEngine::DesktopSpan span;
            span.known = true;
            span.sticky = true;
            return span;
        };
        engine->setCurrentDesktopForScreen(kS1, 2);
        engine->reconcileDesktopMemberships(kS1, onAllDesktops);
        engine->setCurrentDesktopForScreen(kS1, floatDesktop);
        engine->setWindowFloat(window, true, kS1);
        if (isEngineFloat) {
            engine->markEngineFloat(window);
        }
        QCoreApplication::processEvents();
        const auto floatsOn = [&](int desktop) {
            engine->setCurrentDesktopForScreen(kS1, desktop);
            const ScrollState* state = stateFor(engine, kS1);
            return state && state->containsWindow(window) && state->isFloating(window);
        };
        const auto isTileOn = [&](int desktop) {
            engine->setCurrentDesktopForScreen(kS1, desktop);
            return columnsOf(engine, kS1) == QList<QStringList>{QStringList{window}};
        };
        const int tileDesktop = 3 - floatDesktop;
        QVERIFY(floatsOn(floatDesktop));
        QVERIFY(isTileOn(tileDesktop));

        engine->parkOutput(kS1);
        engine->pruneStatesForRemovedScreen(kS1);
        if (isBackBeforeItsScreen) {
            QVERIFY(engine->readoptParked(window, kS1, kS1));
            QVERIFY(!engine->isWindowTracked(window));
            returnOutput(engine);
            engine->windowOpened(window, kS1, 0, 0);
            QSignalSpy synced(engine, &ScrollEngine::windowFloatingStateSynced);
            engine->setCurrentDesktopForScreen(kS1, 2);
            engine->reconcileDesktopMemberships(kS1, onAllDesktops);
            // The mirror of the daemon knows one state for each window.
            QVERIFY(!synced.isEmpty());
            QCOMPARE(synced.last().at(1).toBool(), floatDesktop == 2);
        } else {
            returnOutput(engine);
            QVERIFY(engine->readoptParked(window, kS1, kS1));
        }
        QCoreApplication::processEvents();

        QVERIFY(isTileOn(tileDesktop));
        QVERIFY(floatsOn(floatDesktop));
        const auto placement = engine->capturePlacement(window);
        QVERIFY(placement);
        const auto slot = placement->slotFor(engine->engineId());
        QCOMPARE(slot.state, PhosphorEngine::WindowPlacement::stateFloating());
        QCOMPARE(slot.engineDecided, isEngineFloat);

        // The daemon knows one float state for each window, so each desktop tells its own.
        for (const int desktop : {1, 2}) {
            engine->setCurrentDesktopForScreen(kS1, desktop);
            QSignalSpy synced(engine, &ScrollEngine::windowFloatingStateSynced);
            engine->reconcileDesktopMemberships(kS1, onAllDesktops);
            QCOMPARE(synced.size(), 1);
            QCOMPARE(synced.first().at(1).toBool(), desktop == floatDesktop);
        }
    }

    // A minimized window takes no column on a desktop that comes into view, also when a column waits for it there. The
    // stash does not wait for it either, so a later window of the application cannot take that place.
    void minimizedWindowGivesItsParkedColumnUp_data()
    {
        QTest::addColumn<bool>("isTileElsewhere");
        QTest::newRow("a tile on the other desktop") << true;
        QTest::newRow("a float on the other desktop") << false;
    }
    void minimizedWindowGivesItsParkedColumnUp()
    {
        QFETCH(bool, isTileElsewhere);
        QObject owner;
        ScrollEngine* engine = makeProviderEngine(&owner, {kS1});
        auto* registry = new PhosphorEngine::WindowRegistry(&owner);
        engine->setWindowRegistry(registry);
        const QString window = QStringLiteral("app|sticky");
        constexpr int minWidth = 640;
        const auto onAllDesktops = [](const QString&) {
            PhosphorEngine::DesktopSpan span;
            span.known = true;
            span.sticky = true;
            return span;
        };
        engine->setCurrentDesktopForScreen(kS1, 1);
        engine->windowOpened(window, kS1, minWidth, 0);
        engine->setCurrentDesktopForScreen(kS1, 2);
        engine->reconcileDesktopMemberships(kS1, onAllDesktops);
        QCoreApplication::processEvents();
        QCOMPARE(columnsOf(engine, kS1), QList<QStringList>{QStringList{window}});
        engine->setCurrentDesktopForScreen(kS1, 1);
        engine->parkOutput(kS1);
        engine->pruneStatesForRemovedScreen(kS1);
        QVERIFY(engine->readoptParked(window, kS1, kS1));
        returnOutput(engine);
        engine->windowOpened(window, kS1, minWidth, 0);
        if (!isTileElsewhere) {
            engine->setWindowFloat(window, true, kS1);
        }
        PhosphorEngine::WindowMetadata metadata;
        metadata.appId = QStringLiteral("app");
        metadata.isMinimized = true;
        registry->upsert(QStringLiteral("sticky"), metadata);
        QVERIFY(registry->isMinimized(window));

        engine->setCurrentDesktopForScreen(kS1, 2);
        engine->reconcileDesktopMemberships(kS1, onAllDesktops);
        QVERIFY(columnsOf(engine, kS1).isEmpty());
        QVERIFY(stateFor(engine, kS1)->isFloating(window));

        // The strip does not wait for the minimized window: another window that comes back from a workspace of its own
        // gets its place with the switch, before the compositor announces it.
        const QString other = QStringLiteral("other|1");
        engine->windowOpened(other, kS1, 0, 0);
        engine->holdForOwnWorkspace(other);
        engine->handoffRelease(other);
        engine->setCurrentDesktopForScreen(kS1, 3);
        engine->windowOpened(other, kS1, 0, 0);
        engine->returnFromOwnWorkspace(other);
        engine->handoffRelease(other);
        engine->setCurrentDesktopForScreen(kS1, 2);
        QCOMPARE(columnsOf(engine, kS1), QList<QStringList>{QStringList{other}});
        engine->windowClosed(other);

        metadata.isMinimized = false;
        registry->upsert(QStringLiteral("sticky"), metadata);
        engine->setWindowFloat(window, false, kS1);
        QCOMPARE(columnsOf(engine, kS1), QList<QStringList>{QStringList{window}});
        QCOMPARE(stateFor(engine, kS1)->strip().columns().first().tiles.first().minWidth, minWidth);
        engine->windowClosed(window);
        // The place that the stash held for the window is gone, so the new window is only a new window.
        engine->windowOpened(QStringLiteral("app|new"), kS1, 0, 0);
        QCOMPARE(columnsOf(engine, kS1), QList<QStringList>{QStringList{QStringLiteral("app|new")}});
    }

    // A minimized window gets a second desktop while that one shows. It floats there as the engine's, and the daemon
    // hears of the float, because it ends it when the window shows again.
    void minimizedWindowOnANewDesktopTellsItsFloat()
    {
        QObject owner;
        ScrollEngine* engine = makeProviderEngine(&owner, {kS1});
        auto* registry = new PhosphorEngine::WindowRegistry(&owner);
        engine->setWindowRegistry(registry);
        const QString window = QStringLiteral("app|both");
        engine->setCurrentDesktopForScreen(kS1, 1);
        engine->windowOpened(window, kS1, 0, 0);
        engine->setCurrentDesktopForScreen(kS1, 2);
        PhosphorEngine::WindowMetadata metadata;
        metadata.appId = QStringLiteral("app");
        metadata.isMinimized = true;
        registry->upsert(QStringLiteral("both"), metadata);
        QSignalSpy synced(engine, &ScrollEngine::windowFloatingStateSynced);
        engine->reconcileWindowMemberships(window, [](const QString&) {
            PhosphorEngine::DesktopSpan span;
            span.known = true;
            span.desktops = {1, 2};
            return span;
        });
        QVERIFY(stateFor(engine, kS1)->isFloating(window));
        QCOMPARE(synced.count(), 1);
        QCOMPARE(synced.first().at(1).toBool(), true);
        QVERIFY(engine->isModeSpecificFloated(window));
        const auto placement = engine->capturePlacement(window);
        QVERIFY(placement);
        QVERIFY(placement->slotFor(engine->engineId()).engineDecided);
    }

    // A window has a column on one desktop and floats on the next one. When it gets a column on a third desktop, the
    // daemon hears that it does not float there, also when the first desktop is not the one that floats it.
    void columnOnAThirdDesktopTellsTheFloatState()
    {
        QObject owner;
        ScrollEngine* engine = makeProviderEngine(&owner, {kS1});
        const QString window = QStringLiteral("app|w");
        const auto onAllDesktops = [](const QString&) {
            PhosphorEngine::DesktopSpan span;
            span.known = true;
            span.sticky = true;
            return span;
        };
        engine->setCurrentDesktopForScreen(kS1, 1);
        engine->windowOpened(window, kS1, 0, 0);
        engine->setCurrentDesktopForScreen(kS1, 2);
        engine->reconcileDesktopMemberships(kS1, onAllDesktops);
        QCoreApplication::processEvents();
        engine->setWindowFloat(window, true, kS1);
        QVERIFY(stateFor(engine, kS1)->isFloating(window));

        engine->setCurrentDesktopForScreen(kS1, 3);
        QSignalSpy synced(engine, &ScrollEngine::windowFloatingStateSynced);
        engine->reconcileWindowMemberships(window, onAllDesktops);
        QCOMPARE(columnsOf(engine, kS1), QList<QStringList>{QStringList{window}});
        QVERIFY(!synced.isEmpty());
        QVERIFY(!synced.last().at(1).toBool());
    }

    // Once every window of a parked context is granted (returned before its
    // screen scrolls again), the stash stays parked until the tiles arrive.
    // The save keeps it, and the tiles come back in their order after a restart.
    void fullyGrantedStashIsSaved()
    {
        QObject owner;
        ScrollEngine* engine = makeProviderEngine(&owner, {kS1});
        engine->setCurrentDesktopForScreen(kS1, 2);
        const QString a = QStringLiteral("app|a");
        const QString b = QStringLiteral("app|b");
        engine->windowOpened(a, kS1, 0, 0);
        engine->windowOpened(b, kS1, 0, 0);
        QCoreApplication::processEvents();
        engine->parkOutput(kS1);
        engine->pruneStatesForRemovedScreen(kS1);
        // Returned before the screen is scrolling again, so both are granted.
        QVERIFY(engine->readoptParked(a, kS1, kS1));
        QVERIFY(engine->readoptParked(b, kS1, kS1));
        QVERIFY(!engine->hasParked(a, QString()));
        QVERIFY(!engine->isWindowTracked(a));

        const QJsonObject blob = engine->serializeStripState();
        QObject nextOwner;
        ScrollEngine* next = makeProviderEngine(&nextOwner, {kS1});
        next->setCurrentDesktopForScreen(kS1, 2);
        next->restoreStripState(blob);
        next->windowOpened(b, kS1, 0, 0);
        next->windowOpened(a, kS1, 0, 0);
        QCoreApplication::processEvents();
        QCOMPARE(columnsOf(next, kS1), (QList<QStringList>{QStringList{a}, QStringList{b}}));
    }

    // A touch on the last window a parked context still owes does not take
    // the stash from tiles already granted: they come back in their order
    // when they arrive (F1097).
    void dropAfterGrantsKeepsTheStashForTheGrantedTiles()
    {
        QObject owner;
        ScrollEngine* engine = makeProviderEngine(&owner, {kS1});
        engine->setCurrentDesktopForScreen(kS1, 2);
        const QString a = QStringLiteral("app|a");
        const QString b = QStringLiteral("app|b");
        const QString c = QStringLiteral("app|c");
        engine->windowOpened(a, kS1, 0, 0);
        engine->windowOpened(b, kS1, 0, 0);
        engine->windowOpened(c, kS1, 0, 0);
        QCoreApplication::processEvents();
        QCOMPARE(columnsOf(engine, kS1), (QList<QStringList>{QStringList{a}, QStringList{b}, QStringList{c}}));
        engine->parkOutput(kS1);
        engine->pruneStatesForRemovedScreen(kS1);
        // Returned before the screen is scrolling again, so a and c are
        // granted; the screen's return to scrolling announces them.
        QVERIFY(engine->readoptParked(a, kS1, kS1));
        QVERIFY(engine->readoptParked(c, kS1, kS1));
        QVERIFY(!engine->isWindowTracked(a));
        engine->dropParked(b, QString(), 0, QString());

        returnOutput(engine);
        engine->setCurrentDesktopForScreen(kS1, 2);
        engine->windowOpened(c, kS1, 0, 0);
        engine->windowOpened(a, kS1, 0, 0);
        QCoreApplication::processEvents();
        QCOMPARE(columnsOf(engine, kS1), (QList<QStringList>{QStringList{a}, QStringList{c}}));
    }

    // A desktop removed while its strip is parked takes the window's parked
    // float verdict with it: parked again later as a tile, it comes back a
    // tile (F1026).
    void removedDesktopParkLeavesNoFloatVerdict()
    {
        QObject owner;
        ScrollEngine* engine = makeProviderEngine(&owner, {kS1});
        engine->setCurrentDesktopForScreen(kS1, 1);
        const QString window = QStringLiteral("app|window");
        engine->windowOpened(window, kS1, 0, 0);
        engine->setWindowFloat(window, true, kS1);
        QCoreApplication::processEvents();
        engine->parkOutput(kS1);
        engine->pruneStatesForRemovedScreen(kS1);
        engine->remapDesktops(DesktopRemap::removal(1, 2));
        QVERIFY(!engine->hasParked(window, QString()));

        returnOutput(engine);
        engine->windowOpened(window, kS1, 0, 0);
        QCoreApplication::processEvents();
        QVERIFY(!engine->isWindowFloatingInScroll(window));
        engine->parkOutput(kS1);
        engine->pruneStatesForRemovedScreen(kS1);
        returnOutput(engine);
        QVERIFY(engine->readoptParked(window, kS1, kS1));
        QCoreApplication::processEvents();
        QVERIFY2(!engine->isWindowFloatingInScroll(window), "the dropped park's float verdict does not linger");
        QCOMPARE(columnsOf(engine, kS1), QList<QStringList>{QStringList{window}});
    }

    // A parked desktop given another mode while the output was away gets
    // nothing back when it is not in view, whether or not the screen scrolls
    // yet. One that still scrolls comes back, whatever the desktop in view
    // runs (F1102).
    void outOfViewContextInAnotherModeGetsNothing_data()
    {
        QTest::addColumn<bool>("scrollingYet");
        QTest::addColumn<bool>("parkedScrolls");
        QTest::newRow("parked desktop now snaps, screen scrolling") << true << false;
        QTest::newRow("parked desktop now snaps, screen not scrolling yet") << false << false;
        QTest::newRow("parked desktop still scrolls") << true << true;
    }

    void outOfViewContextInAnotherModeGetsNothing()
    {
        QFETCH(bool, scrollingYet);
        QFETCH(bool, parkedScrolls);
        QObject owner;
        ScrollEngine* engine = makeProviderEngine(&owner, {kS1});
        engine->setCurrentDesktopForScreen(kS1, 2);
        const QString window = QStringLiteral("app|window");
        engine->windowOpened(window, kS1, 0, 0);
        QCoreApplication::processEvents();
        engine->parkOutput(kS1);
        engine->pruneStatesForRemovedScreen(kS1);
        // Desktop 2 holds the parked strip; desktop 1, shown on the return,
        // resolves to another mode in every row.
        engine->setScrollingModeResolver([parkedScrolls](const QString&, int desktop, const QString&) {
            return desktop == 2 && parkedScrolls;
        });
        if (scrollingYet) {
            returnOutput(engine);
        }

        QCOMPARE(engine->readoptParked(window, kS1, kS1), parkedScrolls);
        QCOMPARE(engine->isWindowTracked(window), parkedScrolls);
        if (parkedScrolls) {
            // An announce that does come when the desktop is shown adds nothing.
            engine->setCurrentDesktopForScreen(kS1, 2);
            engine->windowOpened(window, kS1, 0, 0);
            QCoreApplication::processEvents();
            QCOMPARE(columnsOf(engine, kS1), QList<QStringList>{QStringList{window}});
        }
    }

    // The daemon's prune of a shrunk desktop count reaches only the desktops
    // desktopsWithActiveState lists, and neither a parked strip nor a grant
    // has a live state left to list its desktop (F1100).
    void countPruneReachesAParkedStrip_data()
    {
        QTest::addColumn<bool>("granted");
        QTest::newRow("parked") << false;
        QTest::newRow("granted") << true;
    }

    void countPruneReachesAParkedStrip()
    {
        QFETCH(bool, granted);
        QObject owner;
        ScrollEngine* engine = makeProviderEngine(&owner, {kS1});
        engine->setCurrentDesktopForScreen(kS1, 3);
        const QString window = QStringLiteral("app|window");
        engine->windowOpened(window, kS1, 0, 0);
        engine->setWindowFloat(window, true, kS1);
        QCoreApplication::processEvents();
        engine->parkOutput(kS1);
        engine->pruneStatesForRemovedScreen(kS1);
        if (granted) {
            // Returned before the screen scrolls again: its float is granted.
            QVERIFY(engine->readoptParked(window, kS1, kS1));
            QVERIFY(!engine->hasParked(window, QString()));
        }

        const QSet<int> desktops = engine->desktopsWithActiveState();
        QVERIFY(desktops.contains(3));
        for (const int desktop : desktops) {
            if (desktop > 2) {
                engine->pruneStatesForDesktop(desktop);
            }
        }
        QVERIFY(!engine->hasParked(window, QString()));
        // A desktop 3 made later gives the window nothing: no float grant.
        returnOutput(engine);
        engine->setCurrentDesktopForScreen(kS1, 3);
        engine->windowOpened(window, kS1, 0, 0);
        QCoreApplication::processEvents();
        QVERIFY(!engine->isWindowFloatingInScroll(window));
    }
};

QTEST_MAIN(TestScrollEngineEvacuee)
#include "test_scrollengine_evacuee.moc"
