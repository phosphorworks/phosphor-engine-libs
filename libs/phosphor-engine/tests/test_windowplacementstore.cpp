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
};

QTEST_APPLESS_MAIN(TestWindowPlacementStore)
#include "test_windowplacementstore.moc"
