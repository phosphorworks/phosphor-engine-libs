// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngine/EngineTypes.h>
#include <PhosphorEngine/IPlacementEngine.h>
#include <PhosphorEngine/IPlacementState.h>
#include <PhosphorScreens/IPhysicalScreenSource.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorTileEngine/AutotileEngine.h>
#include <PhosphorTiles/AlgorithmRegistry.h>
#include <PhosphorTiles/TilingAlgorithm.h>
#include <PhosphorTiles/TilingState.h>

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QList>
#include <QLoggingCategory>
#include <QRect>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTest>
#include <QVector>

using namespace PhosphorTiles;
using namespace PhosphorTileEngine;

namespace {

const QString kScreen1 = QStringLiteral("S1");
const QString kScreen2 = QStringLiteral("S2");
const QString kScreen3 = QStringLiteral("S3");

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

class ThreeScreenSource final : public PhosphorScreens::IPhysicalScreenSource
{
public:
    QVector<PhosphorScreens::PhysicalScreen> screens() const override
    {
        return {screen(kScreen1, 0), screen(kScreen2, 2000), screen(kScreen3, 4000)};
    }

    PhosphorScreens::PhysicalScreen primaryScreen() const override
    {
        return screen(kScreen1, 0);
    }

private:
    static PhosphorScreens::PhysicalScreen screen(const QString& id, int x)
    {
        PhosphorScreens::PhysicalScreen s;
        s.name = id;
        s.identifier = id;
        s.geometry = QRect(x, 0, 2000, 1200);
        s.qscreen = nullptr;
        return s;
    }
};

QString window(int index)
{
    return QStringLiteral("org.example.app|win-%1").arg(index);
}

/// Screens 1 and 2 tile, with one window each on desktop 1.
struct World
{
    ThreeScreenSource source;
    PhosphorScreens::ScreenManager manager{
        PhosphorScreens::ScreenManager::Config{.physicalScreenSource = &source, .useGeometrySensors = false}};
    AlgorithmRegistry registry;
    AutotileEngine engine{nullptr, nullptr, &manager, &registry};

    World()
    {
        manager.start();
        registry.registerAlgorithm(QStringLiteral("test-full"), new TestFullAlgorithm(&registry));
        engine.setAlgorithm(QStringLiteral("test-full"));
        engine.setCurrentDesktop(1);
        engine.setAutotileScreens({kScreen1, kScreen2});
        engine.windowOpened(window(1), kScreen1, 0, 0);
        engine.windowOpened(window(2), kScreen2, 0, 0);
        QCoreApplication::processEvents();
    }
};

/// The screen of a windowsTiled signal.
QString screenOf(const QString& tiles)
{
    const QJsonArray entries = QJsonDocument::fromJson(tiles.toUtf8()).array();
    return entries.isEmpty() ? QString() : entries.first().toObject().value(QLatin1String("screenId")).toString();
}

QString otherScreen(const QString& screen)
{
    return screen == kScreen1 ? kScreen2 : kScreen1;
}

} // namespace

// The signals of the engine reach their slots at once. A slot can change the
// screens of the engine while the engine walks them. The order of the screens
// differs from run to run, so each test takes the first one as it comes.
class TestAutotileRetileScreens : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        QLoggingCategory::setFilterRules(
            QStringLiteral("org.phosphor.tile-engine=false\norg.phosphor.tiles=false\nphosphor.screens=false"));
    }

    void screensThatGoAwayDuringARetile()
    {
        World world;
        AutotileEngine& engine = world.engine;
        int layouts = 0;
        connect(&engine, &AutotileEngine::windowsTiled, this, [&layouts, &engine] {
            ++layouts;
            engine.setAutotileScreens({});
        });
        engine.retile();
        QCOMPARE(layouts, 1);
        QVERIFY(engine.autotileScreens().isEmpty());
    }

    // The screen that stays gets its layout in the same pass, and the new one
    // gets its own afterwards.
    void screenThatComesDuringARetile()
    {
        World world;
        AutotileEngine& engine = world.engine;
        QStringList layouts;
        connect(&engine, &AutotileEngine::windowsTiled, this, [&layouts, &engine](const QString& tiles) {
            layouts.append(screenOf(tiles));
            if (layouts.size() == 1) {
                engine.setAutotileScreens({otherScreen(layouts.first()), kScreen3});
                engine.windowOpened(window(3), kScreen3, 0, 0);
            }
        });
        engine.retile();
        QCOMPARE(layouts.size(), 2);
        QCOMPARE(layouts.at(1), otherScreen(layouts.at(0)));
        QCoreApplication::processEvents();
        QVERIFY(layouts.contains(kScreen3));
    }

    // The screen that goes keeps its tiles on desktop 2, and the slot also
    // shows that desktop. The engine must not lay them out.
    void screenThatGoesButKeepsTilesOnTheNextDesktop()
    {
        World world;
        AutotileEngine& engine = world.engine;
        engine.setCurrentDesktop(2);
        engine.windowOpened(window(3), kScreen1, 0, 0);
        engine.windowOpened(window(4), kScreen2, 0, 0);
        QCoreApplication::processEvents();
        engine.setCurrentDesktop(1);
        QCoreApplication::processEvents();

        QStringList layouts;
        connect(&engine, &AutotileEngine::windowsTiled, this, [&layouts, &engine](const QString& tiles) {
            layouts.append(screenOf(tiles));
            if (layouts.size() == 1) {
                engine.setAutotileScreens({layouts.first()});
                engine.setCurrentDesktop(2);
            }
        });
        engine.retile();
        QVERIFY(!layouts.isEmpty());
        const QString gone = otherScreen(layouts.first());
        const PhosphorEngine::IPlacementState* const kept = engine.stateForContext(gone, 2, {});
        QVERIFY(kept);
        QCOMPARE(kept->tiledWindowCount(), 1);
        QVERIFY(!layouts.contains(gone));
    }

    // Both screens are pinned to desktop 1, and a window of each goes to
    // desktop 2. The end of the pins there displaces these windows. One signal
    // tells of both, when the engine is done with all screens.
    void screensThatGoAwayWhenPinsEnd()
    {
        World world;
        AutotileEngine& engine = world.engine;
        bool isSticky = true;
        const PhosphorEngine::StickyPredicate sticky = [&isSticky](const QString&) {
            return isSticky;
        };
        engine.updateStickyScreenPins(sticky, PhosphorEngine::StickyPinPhase::Acquire);
        engine.setCurrentDesktop(2);
        const QStringList screens{kScreen1, kScreen2};
        for (int i = 0; i < screens.size(); ++i) {
            PhosphorEngine::IPlacementEngine::HandoffContext handoff;
            handoff.windowId = window(3 + i);
            handoff.fromEngineId = QStringLiteral("snap");
            handoff.toScreenId = screens.at(i);
            handoff.toDesktop = 2;
            engine.handoffReceive(handoff);
        }

        QList<QStringList> released;
        connect(&engine, &AutotileEngine::windowsReleased, this, [&released, &engine](const QStringList& windows) {
            released.append(windows);
            if (released.size() == 1) {
                engine.setAutotileScreens({});
            }
        });
        isSticky = false;
        engine.updateStickyScreenPins(sticky, PhosphorEngine::StickyPinPhase::Release);
        QVERIFY(!released.isEmpty());
        QStringList displaced = released.first();
        displaced.sort();
        QCOMPARE(displaced, (QStringList{window(3), window(4)}));
        QVERIFY(engine.autotileScreens().isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestAutotileRetileScreens)
#include "test_autotile_retile_screens.moc"
