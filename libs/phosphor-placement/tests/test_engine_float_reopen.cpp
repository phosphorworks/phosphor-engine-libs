// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// A float that the engine decided floats only its own window. These tests pin
// the two writers of that mark on a tiling screen (the close of a window
// outside its engine, and the autotile capture of a rule float) and the
// autotile reopen that reads it.

#include <PhosphorEngine/WindowPlacement.h>
#include <PhosphorPlacement/WindowTrackingService.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorTileEngine/AutotileEngine.h>
#include <PhosphorTiles/AlgorithmRegistry.h>
#include <PhosphorTiles/TilingState.h>
#include <PhosphorZones/LayoutRegistry.h>

#include <QCoreApplication>
#include <QLoggingCategory>
#include <QRect>
#include <QSignalSpy>
#include <QString>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

using PhosphorEngine::EngineSlot;
using PhosphorEngine::WindowPlacement;
using PhosphorPlacement::WindowTrackingService;
using PhosphorTileEngine::AutotileEngine;

namespace {

const QString Screen = QStringLiteral("DP-1");
const QString AppId = QStringLiteral("browser");

QString autotile()
{
    return QString(WindowPlacement::autotileEngineId());
}

struct Fixture
{
    QTemporaryDir tmpDir;
    std::unique_ptr<PhosphorRules::RuleStore> ruleStore;
    std::unique_ptr<PhosphorZones::LayoutRegistry> layoutRegistry;
    std::unique_ptr<WindowTrackingService> wts;

    Fixture()
    {
        ruleStore = std::make_unique<PhosphorRules::RuleStore>(tmpDir.filePath(QStringLiteral("rules.json")));
        layoutRegistry =
            std::make_unique<PhosphorZones::LayoutRegistry>(ruleStore.get(), QStringLiteral("pp-engine-float-layouts"));
        wts = std::make_unique<WindowTrackingService>(layoutRegistry.get(), nullptr, nullptr);
        // Every screen runs autotile, as the daemon's routing resolves it.
        wts->setModeEngineIdResolver([](const QString&, const QString&) {
            return autotile();
        });
    }

    ~Fixture()
    {
        wts->setModeEngineIdResolver({});
    }

    EngineSlot slotOf(const QString& windowId) const
    {
        const auto rec = wts->placementStore().peekExact(windowId);
        return rec ? rec->slotFor(autotile()) : EngineSlot{};
    }
};

WindowPlacement floatingRecord(const QString& windowId, const QRect& frame, bool engineDecided)
{
    WindowPlacement p;
    p.windowId = windowId;
    p.appId = AppId;
    p.screenId = Screen;
    EngineSlot slot;
    slot.state = WindowPlacement::stateFloating();
    slot.engineDecided = engineDecided;
    p.engines.insert(autotile(), slot);
    p.freeGeometryByScreen.insert(Screen, frame);
    return p;
}

} // namespace

class TestEngineFloatReopen : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        QLoggingCategory::setFilterRules(QStringLiteral("org.phosphor.*=false"));
    }

    // A pop-out that the effect stored a spawn frame for, then evicted before
    // the engine captured its tile, closes with a record that holds no
    // autotile slot. The close gives it a floating slot of the engine's
    // verdict: the app's next window takes nothing from it, and the window's
    // own instance still does.
    void closeOutsideTheEngineFloatsOnlyItsOwnWindow()
    {
        Fixture fx;
        const QString popout = QStringLiteral("browser|popout");
        const QRect spawn(716, 280, 488, 666);
        fx.wts->recordFreeGeometry(popout, Screen, spawn, true);
        fx.wts->recordFloatingClose(popout, Screen, spawn, /*engineDecided=*/true);

        const EngineSlot slot = fx.slotOf(popout);
        QCOMPARE(slot.state, QString(WindowPlacement::stateFloating()));
        QVERIFY2(slot.engineDecided, "the close outside the engine marks the float as the engine's");

        auto& store = fx.wts->placementStore();
        QVERIFY2(!store.takeForReopen(autotile(), QStringLiteral("browser|main"), AppId, Screen,
                                      /*fallbackUserFloatsOnly=*/true),
                 "the app's next window must not take the pop-out's record");
        const auto own = store.takeForReopen(autotile(), popout, AppId, Screen, /*fallbackUserFloatsOnly=*/true);
        QVERIFY2(own, "the window's own record still restores it");
        QCOMPARE(own->freeGeometryFor(Screen), spawn);
    }

    // The open claim pairs the app's next window with no engine float of
    // another window. It takes the app's older user float, which the reopen
    // can restore, and does not hold the engine float back from that read.
    void openClaimSkipsAnotherWindowsEngineFloat()
    {
        Fixture fx;
        const QString old = QStringLiteral("browser|old");
        const QString popout = QStringLiteral("browser|popout");
        const QRect userFrame(100, 100, 800, 600);
        QVERIFY(fx.wts->placementStore().record(floatingRecord(old, userFrame, false)));
        QVERIFY(fx.wts->placementStore().record(floatingRecord(popout, QRect(716, 280, 488, 666), true)));

        const QString main = QStringLiteral("browser|main");
        const auto claimed = fx.wts->claimPlacementForOpen(main, Screen, autotile());
        QVERIFY2(claimed, "the app's user float is still free to claim");
        QCOMPARE(claimed->windowId, old);
        const auto taken =
            fx.wts->placementStore().takeForReopen(autotile(), main, AppId, Screen, /*fallbackUserFloatsOnly=*/true);
        QVERIFY(taken);
        QCOMPARE(taken->freeGeometryFor(Screen), userFrame);
        QVERIFY2(fx.wts->placementStore().contains(popout), "the pop-out keeps its record for its own reopen");
    }

    // A user float that never moved has no position. The app's next window
    // can claim it and floats.
    void openClaimTakesAUserFloatWithoutAPosition()
    {
        Fixture fx;
        WindowPlacement old = floatingRecord(QStringLiteral("browser|old"), QRect(), false);
        old.freeGeometryByScreen.clear();
        old.engines[autotile()].userFloat = true;
        QVERIFY(fx.wts->placementStore().record(old));

        const QString main = QStringLiteral("browser|main");
        const auto claimed = fx.wts->claimPlacementForOpen(main, Screen, autotile());
        QVERIFY(claimed);
        QCOMPARE(claimed->windowId, old.windowId);
        QVERIFY(
            fx.wts->placementStore().takeForReopen(autotile(), main, AppId, Screen, /*fallbackUserFloatsOnly=*/true));
    }

    // The claim and the reopen take the same records: a user float with a
    // position on another screen only floats the app's next window here too.
    void openClaimTakesAUserFloatWithAPositionElsewhere()
    {
        Fixture fx;
        WindowPlacement old = floatingRecord(QStringLiteral("browser|old"), QRect(), false);
        old.freeGeometryByScreen.clear();
        old.freeGeometryByScreen.insert(QStringLiteral("elsewhere"), QRect(3000, 100, 800, 600));
        old.engines[autotile()].userFloat = true;
        QVERIFY(fx.wts->placementStore().record(old));

        const auto claimed = fx.wts->claimPlacementForOpen(QStringLiteral("browser|main"), Screen, autotile());
        QVERIFY(claimed);
        QCOMPARE(claimed->windowId, old.windowId);
    }

    // The user floats a window that never moves, and it closes. After a save
    // and a load, the app's next window floats, and the one after it tiles.
    void autotileUserFloatWithoutAPositionReopens()
    {
        Fixture fx;
        PhosphorTiles::AlgorithmRegistry registry;
        AutotileEngine engine(nullptr, fx.wts.get(), nullptr, &registry);
        engine.setAutotileScreens({Screen});
        const QString first = QStringLiteral("browser|first");
        engine.windowOpened(first, Screen);
        QCoreApplication::processEvents();
        engine.setWindowFloat(first, true, Screen);
        QCoreApplication::processEvents();
        const auto captured = engine.capturePlacement(first);
        QVERIFY(captured);
        QVERIFY(!captured->anyFreeGeometry().isValid());
        QVERIFY(captured->slotFor(autotile()).userFloat);

        auto& store = fx.wts->placementStore();
        QVERIFY(store.record(WindowPlacement::fromJson(AppId, captured->toJson())));
        engine.windowClosed(first);
        QCoreApplication::processEvents();

        const QString second = QStringLiteral("browser|second");
        const QString third = QStringLiteral("browser|third");
        store.setLiveInstanceProbe([&](const QString& id) {
            return id == second || id == third;
        });
        engine.windowOpened(second, Screen);
        engine.windowOpened(third, Screen);
        QCoreApplication::processEvents();
        PhosphorTiles::TilingState* state = engine.tilingStateForScreen(Screen);
        QVERIFY(state);
        QVERIFY2(state->isFloating(second), "the app's next window floats");
        QVERIFY(state->containsWindow(third));
        QVERIFY2(!state->isFloating(third), "one float floats one window");
    }

    // The mark also covers a user float slot when the caller says the float
    // is the engine's now (an exclude rule matches the window at close). The
    // plain close keeps the slot's own mark, so a user float stays the user's.
    void closeMarkCoversAnExistingSlot()
    {
        Fixture fx;
        const QString excluded = QStringLiteral("browser|excluded");
        const QString user = QStringLiteral("browser|user");
        const QRect frame(100, 100, 800, 600);
        QVERIFY(fx.wts->placementStore().record(floatingRecord(excluded, frame, false)));
        QVERIFY(fx.wts->placementStore().record(floatingRecord(user, frame, false)));

        fx.wts->recordFloatingClose(excluded, Screen, frame, /*engineDecided=*/true);
        QVERIFY(fx.slotOf(excluded).engineDecided);
        QVERIFY2(fx.wts->placementStore().contains(user),
                 "the close of an engine float does not collapse the app's user float");
        // The close of a user float collapses the app's other pure floats on
        // the screen into it, so it is checked last.
        fx.wts->recordFloatingClose(user, Screen, frame);
        QVERIFY2(!fx.slotOf(user).engineDecided, "the plain close leaves a user float the user's");
    }

    // What the user floats on each desktop belongs to the screen of the record.
    void closeOnAnotherScreenDropsTheFloatsOfEachDesktop()
    {
        Fixture fx;
        const QString user = QStringLiteral("browser|user");
        const QRect frame(100, 100, 800, 600);
        WindowPlacement placement = floatingRecord(user, frame, false);
        const auto engines = placement.engines.keys();
        QVERIFY(!engines.isEmpty());
        const QString engine = engines.first();
        placement.engines[engine].placeByContext = {{{1, QString()}, true}, {{2, QString()}, false}};
        placement.engines[engine].zonesByDesktop = {{2, {QStringLiteral("zone")}}};
        QVERIFY(fx.wts->placementStore().record(placement));
        const auto entries = [&store = fx.wts->placementStore(), &user, &engine] {
            return store.peekExact(user)->slotFor(engine).placeByContext.size();
        };
        fx.wts->recordFloatingClose(user, Screen, frame);
        QCOMPARE(entries(), 2);
        fx.wts->recordFloatingClose(user, QStringLiteral("DP-9"), frame);
        QCOMPARE(entries(), 0);
        QVERIFY(fx.wts->placementStore().peekExact(user)->slotFor(engine).zonesByDesktop.isEmpty());
    }

    // The autotile reopen refuses another window's engine float and opens the
    // window tiled. A user float of the app still floats the next window.
    void autotileReopenRefusesAnotherWindowsEngineFloat()
    {
        Fixture fx;
        PhosphorTiles::AlgorithmRegistry registry;
        AutotileEngine engine(nullptr, fx.wts.get(), nullptr, &registry);
        engine.setAutotileScreens({Screen});
        auto& store = fx.wts->placementStore();
        QVERIFY(store.record(floatingRecord(QStringLiteral("browser|popout"), QRect(716, 280, 488, 666), true)));

        engine.windowOpened(QStringLiteral("browser|main"), Screen);
        QCoreApplication::processEvents();
        PhosphorTiles::TilingState* state = engine.tilingStateForScreen(Screen);
        QVERIFY(state);
        QVERIFY(state->containsWindow(QStringLiteral("browser|main")));
        QVERIFY2(!state->isFloating(QStringLiteral("browser|main")),
                 "the main window must tile, not float at the pop-out's frame");
        QVERIFY2(store.contains(QStringLiteral("browser|popout")), "the refused record is not consumed");

        QVERIFY(store.record(floatingRecord(QStringLiteral("browser|floated"), QRect(200, 150, 900, 700), false)));
        engine.windowOpened(QStringLiteral("browser|next"), Screen);
        QCoreApplication::processEvents();
        QVERIFY2(state->isFloating(QStringLiteral("browser|next")), "a user float still floats the next window");
    }

    // The window's own engine float restores it floating, and the capture
    // keeps the mark, so the float does not become a user float that the
    // app's next window could take.
    void autotileOwnEngineFloatKeepsItsMark()
    {
        Fixture fx;
        PhosphorTiles::AlgorithmRegistry registry;
        AutotileEngine engine(nullptr, fx.wts.get(), nullptr, &registry);
        engine.setAutotileScreens({Screen});
        const QString window = QStringLiteral("browser|own");
        QVERIFY(fx.wts->placementStore().record(floatingRecord(window, QRect(300, 200, 640, 480), true)));

        engine.windowOpened(window, Screen);
        QCoreApplication::processEvents();
        PhosphorTiles::TilingState* state = engine.tilingStateForScreen(Screen);
        QVERIFY(state);
        QVERIFY2(state->isFloating(window), "the own record restores the window floating");
        // What EngineRuntime::syncAutotileFloatStatePassive does for the restored float.
        engine.markModeSpecificFloated(window);

        const auto captured = engine.capturePlacement(window);
        QVERIFY(captured);
        const EngineSlot slot = captured->slotFor(autotile());
        QCOMPARE(slot.state, QString(WindowPlacement::stateFloating()));
        QVERIFY2(slot.engineDecided, "the capture keeps the engine's mark");
    }

    // A "Float this app" rule float is the engine's verdict, also with the
    // user-float marker that the daemon's passive float sync sets on it. A
    // float of a window that no rule matches stays the user's.
    void autotileCaptureMarksARuleFloat()
    {
        Fixture fx;
        PhosphorTiles::AlgorithmRegistry registry;
        AutotileEngine engine(nullptr, fx.wts.get(), nullptr, &registry);
        engine.setAutotileScreens({Screen});
        const QString ruled = QStringLiteral("browser|ruled");
        const QString user = QStringLiteral("browser|user");
        engine.setFloatPredicate([ruled](const QString& windowId, const QString&) {
            return windowId == ruled;
        });

        engine.windowOpened(ruled, Screen);
        engine.windowOpened(user, Screen);
        QCoreApplication::processEvents();
        // What EngineRuntime::syncAutotileFloatStatePassive does for the rule float.
        engine.markModeSpecificFloated(ruled);
        engine.markModeSpecificFloated(user);
        engine.setWindowFloat(user, true, Screen);
        QCoreApplication::processEvents();
        PhosphorTiles::TilingState* state = engine.tilingStateForScreen(Screen);
        QVERIFY(state);
        QVERIFY(state->isFloating(ruled));
        QVERIFY(state->isFloating(user));

        const auto ruledRec = engine.capturePlacement(ruled);
        QVERIFY(ruledRec);
        QVERIFY2(ruledRec->slotFor(autotile()).engineDecided, "a rule float is the engine's");
        const auto userRec = engine.capturePlacement(user);
        QVERIFY(userRec);
        QCOMPARE(userRec->slotFor(autotile()).state, QString(WindowPlacement::stateFloating()));
        QVERIFY2(!userRec->slotFor(autotile()).engineDecided, "a float the user made stays the user's");
    }

    // The app's next window that a float rule matches takes the rule float's
    // record and floats back to its position. A window that no rule matches
    // takes nothing from it (autotileReopenRefusesAnotherWindowsEngineFloat).
    void autotileRuleFloatReopensAtItsPosition()
    {
        Fixture fx;
        PhosphorTiles::AlgorithmRegistry registry;
        AutotileEngine engine(nullptr, fx.wts.get(), nullptr, &registry);
        engine.setAutotileScreens({Screen});
        engine.setFloatPredicate([](const QString&, const QString&) {
            return true;
        });
        const QRect frame(300, 200, 640, 480);
        QVERIFY(fx.wts->placementStore().record(floatingRecord(QStringLiteral("browser|before"), frame, true)));

        QSignalSpy restoreSpy(&engine, &AutotileEngine::geometryRestoreRequested);
        const QString next = QStringLiteral("browser|next");
        engine.windowOpened(next, Screen);
        QCoreApplication::processEvents();
        QCOMPARE(restoreSpy.count(), 1);
        QCOMPARE(restoreSpy.first().at(0).toString(), next);
        QCOMPARE(restoreSpy.first().at(1).toRect(), frame);
    }

    // A rule float that is minimized before a save captured it is still the
    // engine's float.
    void autotileMinimizedRuleFloatKeepsTheMark()
    {
        Fixture fx;
        PhosphorTiles::AlgorithmRegistry registry;
        AutotileEngine engine(nullptr, fx.wts.get(), nullptr, &registry);
        engine.setAutotileScreens({Screen});
        const QString ruled = QStringLiteral("browser|ruled");
        engine.setFloatPredicate([ruled](const QString& windowId, const QString&) {
            return windowId == ruled;
        });
        engine.windowOpened(ruled, Screen);
        QCoreApplication::processEvents();
        engine.markModeSpecificFloated(ruled);
        fx.wts->markSuspensionFloat(ruled);
        QVERIFY(!fx.wts->placementStore().contains(ruled));

        const auto captured = engine.capturePlacement(ruled);
        QVERIFY(captured);
        QCOMPARE(captured->slotFor(autotile()).state, QString(WindowPlacement::stateFloating()));
        QVERIFY2(captured->slotFor(autotile()).engineDecided, "a minimized rule float is the engine's");
    }

    // The close of a user float folds the app's closed pure floats into it,
    // but not the engine float of a sibling: its mark or its frame on another
    // screen would go to the user's float.
    void closeCollapseLeavesTheEngineFloatOut()
    {
        Fixture fx;
        const QString scrolling = QString(WindowPlacement::scrollingEngineId());
        const QString other = QStringLiteral("Other-1");
        const QString sibling = QStringLiteral("browser|sibling");
        const QString user = QStringLiteral("browser|user");
        const QRect frame(100, 100, 800, 600);
        WindowPlacement engineFloat = floatingRecord(sibling, frame, true);
        engineFloat.engines.insert(scrolling, engineFloat.engines.take(autotile()));
        engineFloat.freeGeometryByScreen.insert(other, QRect(2000, 100, 488, 666));
        QVERIFY(fx.wts->placementStore().record(engineFloat));
        QVERIFY(fx.wts->placementStore().record(floatingRecord(user, frame, false)));

        fx.wts->recordFloatingClose(user, Screen, frame);
        const auto rec = fx.wts->placementStore().peekExact(user);
        QVERIFY(rec);
        QVERIFY2(!rec->slotFor(scrolling).engineDecided, "the user's float takes no engine mark of a sibling");
        QVERIFY2(!rec->freeGeometryByScreen.contains(other), "the user's float takes no frame of an engine float");
        QVERIFY2(fx.wts->placementStore().contains(sibling), "the engine float keeps its own record");
    }

    // A full app bucket gives up the closed record that holds only an engine
    // float before the app's older user floats. A record that also holds a
    // snapped slot is no such record.
    void capacityEvictsAnEngineFloatFirst()
    {
        Fixture fx;
        auto& store = fx.wts->placementStore();
        store.setLiveInstanceProbe([](const QString&) {
            return false;
        });
        const QRect frame(100, 100, 800, 600);
        const QString oldest = QStringLiteral("browser|u0");
        QVERIFY(store.record(floatingRecord(oldest, frame, false)));
        const QString mixed = QStringLiteral("browser|mixed");
        WindowPlacement mixedRecord = floatingRecord(mixed, frame, true);
        EngineSlot snapped;
        snapped.state = WindowPlacement::stateSnapped();
        snapped.zoneIds = {QStringLiteral("zone-1")};
        mixedRecord.engines.insert(QString(WindowPlacement::snapEngineId()), snapped);
        QVERIFY(store.record(mixedRecord));
        const QString popout = QStringLiteral("browser|popout");
        QVERIFY(store.record(floatingRecord(popout, frame, true)));
        for (int i = 1; i < PhosphorEngine::WindowPlacementStore::MaxPerApp - 2; ++i) {
            QVERIFY(store.record(floatingRecord(QStringLiteral("browser|u%1").arg(i), frame, false)));
        }
        QVERIFY(store.contains(oldest));
        QVERIFY(store.record(floatingRecord(QStringLiteral("browser|last"), frame, false)));
        QVERIFY2(!store.contains(popout), "the engine float goes first");
        QVERIFY2(store.contains(oldest), "the app's oldest user float stays");
        QVERIFY(store.record(floatingRecord(QStringLiteral("browser|last2"), frame, false)));
        QVERIFY2(!store.contains(oldest), "then the oldest closed record goes");
        QVERIFY2(store.contains(mixed), "a record with a snapped slot is not an engine float only");
    }
};

QTEST_MAIN(TestEngineFloatReopen)
#include "test_engine_float_reopen.moc"
