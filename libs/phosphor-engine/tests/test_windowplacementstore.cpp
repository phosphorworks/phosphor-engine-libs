// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngine/DesktopRemap.h>
#include <PhosphorEngine/WindowPlacement.h>
#include <PhosphorEngine/WindowPlacementStore.h>

#include <QTest>

using PhosphorEngine::DesktopRemap;
using PhosphorEngine::EngineSlot;
using PhosphorEngine::WindowPlacement;
using PhosphorEngine::WindowPlacementStore;

namespace {
WindowPlacement makeSnapped(const QString& appId, const QString& uuid, const QString& screenId, const QString& zoneId,
                            int desktop)
{
    WindowPlacement p;
    p.appId = appId;
    p.windowId = appId + QLatin1Char('|') + uuid;
    p.screenId = screenId;
    p.virtualDesktop = desktop;

    EngineSlot snap;
    snap.state = QString(WindowPlacement::stateSnapped());
    snap.zoneIds = {zoneId};
    snap.zonesByDesktop.insert(desktop, {zoneId});
    p.engines.insert(QStringLiteral("snap"), snap);
    p.freeGeometryByScreen.insert(screenId, QRect(100, 100, 800, 600));
    return p;
}
WindowPlacement makeFloating(const QString& appId, const QString& uuid, const QString& screenId,
                             const QString& engineId, QRect freeRect = QRect(120, 140, 700, 500))
{
    WindowPlacement p;
    p.appId = appId;
    p.windowId = appId + QLatin1Char('|') + uuid;
    p.screenId = screenId;
    EngineSlot slot;
    slot.state = QString(WindowPlacement::stateFloating());
    p.engines.insert(engineId, slot);
    p.freeGeometryByScreen.insert(screenId, freeRect);
    return p;
}
} // namespace

/// The desktop renumber of the placement store: a record of a removed desktop
/// takes its successor.
class TestWindowPlacementStore : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    /// A record of a removed desktop follows the desktop that KWin moves its
    /// windows to. It never becomes a record of all desktops (0), and the
    /// zones of the removed desktop go with it.
    void removedDesktopRecordTakesItsSuccessor()
    {
        WindowPlacementStore store;
        const QString app = QStringLiteral("org.example.editor");
        const WindowPlacement first =
            makeSnapped(app, QStringLiteral("u1"), QStringLiteral("DP-1"), QStringLiteral("z1"), 1);
        const WindowPlacement last =
            makeSnapped(app, QStringLiteral("u3"), QStringLiteral("DP-1"), QStringLiteral("z3"), 3);
        QVERIFY(store.record(first));
        QVERIFY(store.record(last));

        // Desktop 1 of 3 goes: desktop 2 takes its number.
        QCOMPARE(store.remapDesktopZones(DesktopRemap::removal(1, 3)), 2);
        auto afterFirst = store.peekExact(first.windowId);
        QVERIFY(afterFirst.has_value());
        QCOMPARE(afterFirst->virtualDesktop, 1);
        QVERIFY(afterFirst->slotFor(QStringLiteral("snap")).zonesByDesktop.isEmpty());
        auto afterLast = store.peekExact(last.windowId);
        QVERIFY(afterLast.has_value());
        QCOMPARE(afterLast->virtualDesktop, 2);

        // The last desktop goes: the one before it is the successor.
        QCOMPARE(store.remapDesktopZones(DesktopRemap::removal(2, 2)), 1);
        afterLast = store.peekExact(last.windowId);
        QVERIFY(afterLast.has_value());
        QCOMPARE(afterLast->virtualDesktop, 1);
        QVERIFY(afterLast->slotFor(QStringLiteral("snap")).zonesByDesktop.isEmpty());

        // The single-removal form, for the highest number any record holds: a
        // desktop with no record can follow it, so the record keeps the number.
        WindowPlacementStore single;
        QVERIFY(single.record(makeSnapped(app, QStringLiteral("u4"), QStringLiteral("DP-1"), QStringLiteral("z4"), 2)));
        QCOMPARE(single.renumberDesktopZones(2), 1);
        const auto afterSingle = single.peekExact(app + QStringLiteral("|u4"));
        QVERIFY(afterSingle.has_value());
        QCOMPARE(afterSingle->virtualDesktop, 2);
        QVERIFY(afterSingle->slotFor(QStringLiteral("snap")).zonesByDesktop.isEmpty());
    }

    // A float that the engine decided (EngineSlot::engineDecided) persists. A
    // change of the mark alone is a change. The gated reopen gives such a
    // float to no other window, which takes an older float that the user
    // made. The window's own record still floats it, with its mark.
    void engineDecidedFloatRoundTripAndFallbackUserFloatsOnly()
    {
        const QString app = QStringLiteral("org.example.settings");
        const QString scrolling = QStringLiteral("scrolling");
        const QString screen = QStringLiteral("DP-1");

        WindowPlacement engineFloat = makeFloating(app, QStringLiteral("u-engine"), screen, scrolling);
        engineFloat.engines[scrolling].engineDecided = true;
        const WindowPlacement read = WindowPlacement::fromJson(app, engineFloat.toJson());
        QVERIFY(read.slotFor(scrolling).engineDecided);
        QVERIFY(!WindowPlacement::fromJson(app, makeFloating(app, QStringLiteral("u"), screen, scrolling).toJson())
                     .slotFor(scrolling)
                     .engineDecided);

        WindowPlacementStore store;
        WindowPlacement userFloat =
            makeFloating(app, QStringLiteral("u-user"), screen, scrolling, QRect(30, 30, 640, 480));
        QVERIFY(store.record(userFloat));
        WindowPlacement unmarked = engineFloat;
        unmarked.engines[scrolling].engineDecided = false;
        QVERIFY(store.record(unmarked));
        QVERIFY2(store.record(engineFloat), "a change of the mark alone must reach the store");
        const auto kept = store.peekExact(engineFloat.windowId);
        QVERIFY(kept.has_value());
        QVERIFY(kept->slotFor(scrolling).engineDecided);

        // The close of the engine's float keeps the user's float record.
        QVERIFY(!store.collapsePureFloatSiblings(app, engineFloat.windowId));
        QVERIFY(store.peekExact(userFloat.windowId).has_value());

        // Another window: the newest record is the engine's, so the user's older float is taken.
        const QString opener = QStringLiteral("org.example.settings|open");
        const auto taken = store.takeForReopen(scrolling, opener, app, screen, /*fallbackUserFloatsOnly=*/true);
        QVERIFY(taken.has_value());
        QCOMPARE(taken->freeGeometryFor(screen), QRect(30, 30, 640, 480));
        QVERIFY(store.peekExact(engineFloat.windowId).has_value());

        // The opener stays open, so its record is not another window's history.
        // With only the engine's float left, a further window takes nothing.
        store.setLiveInstanceProbe([&opener](const QString& id) {
            return id == opener;
        });
        const QString second = QStringLiteral("org.example.settings|second");
        QVERIFY(!store.takeForReopen(scrolling, second, app, screen, /*fallbackUserFloatsOnly=*/true));
        QVERIFY(store.peekExact(engineFloat.windowId).has_value());

        // The window's own engine-decided record floats it, with the mark.
        const auto own =
            store.takeForReopen(scrolling, engineFloat.windowId, app, screen, /*fallbackUserFloatsOnly=*/true);
        QVERIFY(own.has_value());
        QVERIFY(own->slotFor(scrolling).engineDecided);
        QCOMPARE(own->freeGeometryFor(screen), engineFloat.freeGeometryFor(screen));
    }
};

QTEST_APPLESS_MAIN(TestWindowPlacementStore)
#include "test_windowplacementstore.moc"
