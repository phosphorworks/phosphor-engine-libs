// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The return of windows to an output that went away.

#include <PhosphorEngine/EngineTypes.h>
#include <PhosphorScreens/IPhysicalScreenSource.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorTileEngine/AutotileEngine.h>
#include <PhosphorTiles/AlgorithmRegistry.h>
#include <PhosphorTiles/TilingAlgorithm.h>
#include <PhosphorTiles/TilingState.h>

#include <QCoreApplication>
#include <QLoggingCategory>
#include <QRect>
#include <QSet>
#include <QString>
#include <QTest>
#include <QVector>

using namespace PhosphorTileEngine;
using PhosphorTiles::AlgorithmRegistry;
using PhosphorTiles::TilingAlgorithm;
using PhosphorTiles::TilingParams;
using PhosphorTiles::TilingState;

namespace {

const QString kScreen = QStringLiteral("S1");

/// Gives each window the whole screen.
class TestFullAlgorithm final : public TilingAlgorithm
{
public:
    using TilingAlgorithm::TilingAlgorithm;

    QString name() const override
    {
        return QStringLiteral("Test Full");
    }

    QString description() const override
    {
        return QStringLiteral("Headless test algorithm");
    }

    QVector<QRect> calculateZones(const TilingParams& params) const override
    {
        return QVector<QRect>(params.windowCount, params.screenGeometry);
    }
};

class OneScreenSource final : public PhosphorScreens::IPhysicalScreenSource
{
public:
    QVector<PhosphorScreens::PhysicalScreen> screens() const override
    {
        return {primaryScreen()};
    }

    PhosphorScreens::PhysicalScreen primaryScreen() const override
    {
        PhosphorScreens::PhysicalScreen s;
        s.name = kScreen;
        s.identifier = kScreen;
        s.geometry = QRect(0, 0, 2000, 1200);
        s.qscreen = nullptr;
        return s;
    }
};

struct EngineFixture
{
    OneScreenSource source;
    PhosphorScreens::ScreenManager manager{
        PhosphorScreens::ScreenManager::Config{.physicalScreenSource = &source, .useGeometrySensors = false}};
    AlgorithmRegistry registry;
    AutotileEngine engine{nullptr, nullptr, &manager, &registry};

    EngineFixture()
    {
        manager.start();
        registry.registerAlgorithm(QStringLiteral("test-full"), new TestFullAlgorithm(&registry));
        engine.setAlgorithm(QStringLiteral("test-full"));
        engine.setCurrentDesktop(1);
        engine.setAutotileScreens({kScreen});
    }

    static QString windowId(int index)
    {
        return QStringLiteral("org.example.app|win-%1").arg(index);
    }

    void openTwoWindows()
    {
        engine.windowOpened(windowId(0), kScreen, 0, 0);
        engine.windowOpened(windowId(1), kScreen, 0, 0);
        QCoreApplication::processEvents();
    }

    TilingState* state()
    {
        return engine.tilingStateForScreen(kScreen);
    }
};

} // namespace

class TestAutotileEvacuee : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        QLoggingCategory::setFilterRules(
            QStringLiteral("org.phosphor.tile-engine=false\norg.phosphor.tiles=false\nphosphor.screens=false"));
    }

    /// The output is parked again during a return, with the same desktop out of view. The return must leave the new
    /// park alone, so the next return finds the window there.
    void olderReturnLeavesTheNewerPark()
    {
        EngineFixture fx;
        const QString wid = EngineFixture::windowId(0);
        AutotileEngine& engine = fx.engine;
        const auto holdOnBothDesktops = [&engine, wid] {
            engine.setCurrentDesktop(2);
            engine.reconcileWindowMemberships(wid, [](const QString&) {
                PhosphorEngine::DesktopSpan s;
                s.known = true;
                s.desktops = {1, 2};
                return s;
            });
            engine.setCurrentDesktop(1);
        };
        const auto isOnSecond = [&engine, wid] {
            const auto* const state = engine.stateForContext(kScreen, 2, QString());
            return state && state->managedWindows().contains(wid);
        };
        const auto comesBack = [&engine] {
            engine.pruneStatesForRemovedScreen(kScreen);
            engine.setAutotileScreens(QSet<QString>{kScreen});
            engine.setCurrentDesktop(1);
        };
        fx.openTwoWindows();
        holdOnBothDesktops();
        QVERIFY(isOnSecond());
        QCOMPARE(engine.parkOutput(kScreen).size(), 2);
        comesBack();
        int calls = 0;
        bool wasOnSecond = false;
        QObject::connect(&engine, &AutotileEngine::windowFloatingStateSynced, &engine, [&] {
            if (++calls == 1) {
                holdOnBothDesktops();
                wasOnSecond = isOnSecond();
                engine.parkOutput(kScreen);
            }
        });
        QVERIFY(engine.readoptParked(wid, kScreen, kScreen));
        QVERIFY(calls > 0 && wasOnSecond);
        comesBack();
        QVERIFY(!isOnSecond());
        QVERIFY(engine.readoptParked(wid, kScreen, kScreen));
        QVERIFY(isOnSecond());
    }

    /// The window comes back before its screen tiles, and it floats on the desktop in view. The tile that it had on
    /// another desktop stays a tile.
    void parkedTileOutranksAFloatElsewhere()
    {
        EngineFixture fx;
        const QString wid = EngineFixture::windowId(0);
        AutotileEngine& engine = fx.engine;
        const auto showOnSecond = [&engine, wid] {
            engine.setCurrentDesktop(2);
            engine.reconcileWindowMemberships(wid, [](const QString&) {
                PhosphorEngine::DesktopSpan s;
                s.known = true;
                s.desktops = {1, 2};
                return s;
            });
        };
        fx.openTwoWindows();
        showOnSecond();
        QVERIFY(fx.state()->containsWindow(wid) && !fx.state()->isFloating(wid));
        engine.setCurrentDesktop(1);
        engine.parkOutput(kScreen);
        engine.pruneStatesForRemovedScreen(kScreen);
        engine.setAutotileScreens({});
        QVERIFY(engine.readoptParked(wid, kScreen, kScreen));

        engine.setAutotileScreens(QSet<QString>{kScreen});
        engine.setCurrentDesktop(1);
        engine.windowOpened(wid, kScreen, 0, 0);
        engine.setWindowFloat(wid, true, kScreen);
        QVERIFY(fx.state()->isFloating(wid));
        int synced = 0;
        bool isToldToFloat = true;
        QObject::connect(&engine, &AutotileEngine::windowFloatingStateSynced, &engine,
                         [&synced, &isToldToFloat](const QString&, bool isFloating) {
                             ++synced;
                             isToldToFloat = isFloating;
                         });
        showOnSecond();
        QVERIFY(synced > 0 && !isToldToFloat);
        QVERIFY(fx.state()->containsWindow(wid));
        QVERIFY(!fx.state()->isFloating(wid));
        engine.setCurrentDesktop(1);
        QVERIFY(fx.state()->isFloating(wid));
    }

    /// The re-seat of a window tells its float state. A slot of that signal
    /// can change the park: the output goes away again, or another parked
    /// window closes. The newest entry of the output counts.
    void parkChangesWhileAWindowComesBack_data()
    {
        QTest::addColumn<bool>("isParkedAgain");
        QTest::newRow("output parked again") << true;
        QTest::newRow("last other window of a context dropped") << false;
    }

    void parkChangesWhileAWindowComesBack()
    {
        QFETCH(bool, isParkedAgain);
        EngineFixture fx;
        const QString wid = EngineFixture::windowId(0);
        const QString other = EngineFixture::windowId(1);
        fx.openTwoWindows();
        for (const int desktop : {2, 3}) {
            fx.engine.setCurrentDesktop(desktop);
            fx.engine.reconcileWindowMemberships(wid, [&](const QString& w) {
                PhosphorEngine::DesktopSpan s;
                s.known = true;
                s.desktops = w == wid ? QSet<int>{1, 2, 3} : QSet<int>{1};
                return s;
            });
            fx.engine.retile(kScreen);
            QCoreApplication::processEvents();
            QVERIFY(fx.state()->containsWindow(wid));
        }
        fx.engine.setCurrentDesktop(1);
        QCOMPARE(fx.engine.parkOutput(kScreen).size(), 2);
        fx.engine.pruneStatesForRemovedScreen(kScreen);
        fx.engine.setAutotileScreens(QSet<QString>{kScreen});
        fx.engine.setCurrentDesktop(1);

        int calls = 0;
        // The lambda takes no type of this file, because a unity build warns about one.
        AutotileEngine& engine = fx.engine;
        QObject::connect(&engine, &AutotileEngine::windowFloatingStateSynced, &engine,
                         [&engine, &calls, isParkedAgain, other] {
                             if (++calls > 1) {
                                 return;
                             }
                             if (isParkedAgain) {
                                 engine.parkOutput(kScreen);
                             } else {
                                 engine.dropParked(other, kScreen, 0, QString());
                             }
                         });
        QVERIFY(fx.engine.readoptParked(wid, kScreen, kScreen));
        QVERIFY(calls > 0);
        QVERIFY(fx.state()->containsWindow(wid));
        // The output parked again holds the window for its one new context.
        QCOMPARE(fx.engine.hasParked(wid, kScreen), isParkedAgain);
        for (const int desktop : {2, 3}) {
            const auto* const state = fx.engine.stateForContext(kScreen, desktop, QString());
            QCOMPARE(state && state->managedWindows().contains(wid), !isParkedAgain);
        }
    }
};

QTEST_GUILESS_MAIN(TestAutotileEvacuee)
#include "test_autotile_evacuee.moc"
