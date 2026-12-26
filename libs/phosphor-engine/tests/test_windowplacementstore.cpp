// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngine/DesktopRemap.h>
#include <PhosphorEngine/WindowPlacement.h>
#include <PhosphorEngine/WindowPlacementStore.h>

#include <QJsonObject>
#include <QPoint>
#include <QRect>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTest>

#include <optional>
#include <utility>

using namespace PhosphorEngine;

namespace {

WindowPlacement makeSnapped(const QString& appId, const QString& uuid, const QString& screenId, const QString& zoneId,
                            int desktop = 1, QRect freeRect = QRect(100, 100, 800, 600))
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

    if (freeRect.isValid()) {
        p.freeGeometryByScreen.insert(screenId, freeRect);
    }
    return p;
}

WindowPlacement makeFloating(const QString& appId, const QString& uuid, const QString& screenId,
                             const QString& engineId, QRect freeRect = QRect(120, 140, 700, 500))
{
    WindowPlacement p;
    p.appId = appId;
    p.windowId = appId + QLatin1Char('|') + uuid;
    p.screenId = screenId;
    if (!engineId.isEmpty()) {
        EngineSlot slot;
        slot.state = QString(WindowPlacement::stateFloating());
        p.engines.insert(engineId, slot);
    }
    if (freeRect.isValid()) {
        p.freeGeometryByScreen.insert(screenId, freeRect);
    }
    return p;
}

} // namespace

class TestWindowPlacementStore : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void recordMergeRenameAndEviction()
    {
        WindowPlacementStore store;
        store.reserve(32);

        const QString appA = QStringLiteral("org.example.alpha");
        const QString appB = QStringLiteral("org.example.beta");

        WindowPlacement p1 = makeSnapped(appA, QStringLiteral("u1"), QStringLiteral("DP-1"), QStringLiteral("z1"), 1);
        QVERIFY(store.record(p1));
        QCOMPARE(store.size(), 1);

        // Content-identical re-capture returns false and keeps sequence unchanged.
        const quint64 seq1 = store.sequence();
        QVERIFY(!store.record(p1));
        QCOMPARE(store.sequence(), seq1);

        // Merge second engine slot and second desktop zone without clobbering snap slot.
        WindowPlacement tileMerge = makeFloating(appA, QStringLiteral("u1"), QStringLiteral("DP-1"),
                                                 QStringLiteral("autotile"), QRect(300, 300, 600, 400));
        EngineSlot snapD2;
        snapD2.state = QString(WindowPlacement::stateSnapped());
        snapD2.zoneIds = {QStringLiteral("z2")};
        snapD2.zonesByDesktop.insert(2, {QStringLiteral("z2")});
        tileMerge.engines.insert(QStringLiteral("snap"), snapD2);
        QVERIFY(store.record(tileMerge));
        QCOMPARE(store.size(), 1);

        const auto merged = store.peekExact(QStringLiteral("anyprefix|u1"));
        QVERIFY(merged.has_value());
        QVERIFY(merged->engines.contains(QStringLiteral("snap")));
        QVERIFY(merged->engines.contains(QStringLiteral("autotile")));
        QCOMPARE(merged->engines.value(QStringLiteral("snap")).zonesByDesktop.value(1),
                 QStringList{QStringLiteral("z1")});
        QCOMPARE(merged->engines.value(QStringLiteral("snap")).zonesByDesktop.value(2),
                 QStringList{QStringLiteral("z2")});

        // Open claim survives mid-session appId rename.
        QVERIFY(store.claimForOpen(QStringLiteral("org.example.alpha|u1"), appA).has_value());
        WindowPlacement renamed = *merged;
        renamed.appId = appB;
        renamed.windowId = appB + QLatin1String("|u1");
        QVERIFY(store.record(renamed));
        QCOMPARE(store.size(), 1);
        QVERIFY(!store.contains(QString(), appA));
        QVERIFY(store.contains(QString(), appB));
        const auto stillClaimed = store.claimForOpen(QStringLiteral("org.example.alpha|u1"), appB);
        QVERIFY(stillClaimed.has_value());
        QCOMPARE(stillClaimed->windowId, renamed.windowId);

        // Capacity eviction drops contentless residue first, then non-live records.
        store.releaseOpenClaim(QStringLiteral("org.example.alpha|u1"));
        QSet<QString> liveIds;
        liveIds.insert(renamed.windowId);
        store.setLiveInstanceProbe([&liveIds](const QString& id) {
            return liveIds.contains(id);
        });

        // Insert a contentless floating stub (no freeGeometry), then fill past MaxPerApp.
        WindowPlacement stub =
            makeFloating(appB, QStringLiteral("stub"), QStringLiteral("DP-1"), QStringLiteral("autotile"), QRect());
        QVERIFY(store.record(stub));
        for (int i = 0; i < WindowPlacementStore::MaxPerApp; ++i) {
            QVERIFY(store.record(
                makeSnapped(appB, QStringLiteral("fill-%1").arg(i), QStringLiteral("DP-1"), QStringLiteral("z1"))));
        }
        QCOMPARE(store.size(), WindowPlacementStore::MaxPerApp);
        QVERIFY(!store.contains(stub.windowId, QString()));
        QVERIFY(store.contains(renamed.windowId, QString()));
    }

    void keyClassificationMatchesSameWindowInstance()
    {
        WindowPlacementStore store;

        // Bare IDs and trailing-pipe IDs must not fuzzy-match composite UUIDs.
        WindowPlacement comp = makeSnapped(QStringLiteral("org.example.app"), QStringLiteral("uuid42"),
                                           QStringLiteral("DP-1"), QStringLiteral("z1"));
        QVERIFY(store.record(comp));

        QVERIFY(!store.peekExact(QStringLiteral("uuid42")).has_value());
        QVERIFY(!store.contains(QStringLiteral("uuid42"), QString()));
        QVERIFY(store.peekExact(QStringLiteral("other|uuid42")).has_value());

        // Trailing-pipe IDs match only exact string.
        WindowPlacement trailing = comp;
        trailing.windowId = QStringLiteral("org.example.app|");
        QVERIFY(store.record(trailing));
        QVERIFY(store.peekExact(QStringLiteral("org.example.app|")).has_value());
        QVERIFY(!store.peekExact(QStringLiteral("other|")).has_value());

        // Multiple bare-id records in distinct buckets are all reached by clearFreeGeometry and clear.
        WindowPlacement bareA = makeFloating(QStringLiteral("org.example.a"), QStringLiteral("x"),
                                             QStringLiteral("DP-1"), QStringLiteral("snap"));
        bareA.windowId = QStringLiteral("bare-token");
        WindowPlacement bareB = makeFloating(QStringLiteral("org.example.b"), QStringLiteral("x"),
                                             QStringLiteral("DP-1"), QStringLiteral("snap"));
        bareB.windowId = QStringLiteral("bare-token");
        QVERIFY(store.record(bareA));
        QVERIFY(store.record(bareB)); // same bare windowId merges and re-buckets to app B
        QCOMPARE(store.size(), 3);
        QVERIFY(!store.contains(QString(), QStringLiteral("org.example.a")));
        QVERIFY(store.contains(QString(), QStringLiteral("org.example.b")));

        QVERIFY(store.clearFreeGeometry(QStringLiteral("bare-token"), QStringLiteral("DP-1")));
        QVERIFY(!store.clearFreeGeometry(QStringLiteral("bare-token")));
        QVERIFY(store.clear(QStringLiteral("bare-token")));
        QVERIFY(!store.contains(QStringLiteral("bare-token"), QString()));
    }

    /// A window that takes the place of a closed one takes its record too, also
    /// from another window that waits to open.
    void moveOpenClaim_freesTheOtherRecord()
    {
        const QString app = QStringLiteral("org.example.term");
        const QString screen = QStringLiteral("DP-1");
        const QString engine = QStringLiteral("scrolling");
        const QString first = QStringLiteral("org.example.term|open1");
        const QString second = QStringLiteral("org.example.term|open2");
        for (const bool isSecondWaiting : {false, true}) {
            WindowPlacementStore store;
            const WindowPlacement tile = makeSnapped(app, QStringLiteral("u-tile"), screen, QStringLiteral("z1"));
            const WindowPlacement floating =
                makeFloating(app, QStringLiteral("u-float"), screen, engine, QRect(10, 10, 500, 400));
            store.record(tile);
            store.record(floating);
            const auto claimed = store.claimForOpen(first, app);
            QVERIFY(claimed);
            QCOMPARE(claimed->windowId, floating.windowId);
            if (isSecondWaiting) {
                QCOMPARE(store.claimForOpen(second, app)->windowId, tile.windowId);
            }
            store.moveOpenClaim(first, tile.windowId);
            QCOMPARE(store.claimForOpen(first, app)->windowId, tile.windowId);
            const auto reopened = store.takeForReopen(engine, second, app, screen);
            QVERIFY(reopened);
            QCOMPARE(reopened->windowId, second);
        }
        // No record to move to: the claim goes, and the float is free again.
        WindowPlacementStore store;
        store.record(makeFloating(app, QStringLiteral("u-float"), screen, engine, QRect(10, 10, 500, 400)));
        QVERIFY(store.claimForOpen(first, app));
        store.moveOpenClaim(first, QStringLiteral("org.example.term|unknown"));
        QVERIFY(store.takeForReopen(engine, second, app, screen));
        // A window with a record of its own does not float at the place of the closed one.
        WindowPlacementStore live;
        live.record(makeFloating(app, QStringLiteral("u-float"), screen, engine, QRect(10, 10, 500, 400)));
        live.record(makeSnapped(app, QStringLiteral("open1"), screen, QStringLiteral("z1")));
        QCOMPARE(live.claimForOpen(first, app)->windowId, first);
        live.moveOpenClaim(first, QStringLiteral("org.example.term|u-float"));
        QCOMPARE(live.claimForOpen(first, app)->windowId, first);
        QVERIFY(!live.takeForReopen(engine, first, app, screen));
        QCOMPARE(live.peekExact(first)->slotFor(QStringLiteral("snap")).zoneIds, QStringList{QStringLiteral("z1")});
    }

    void takeTakeForReopenClaimsAndCollapse()
    {
        WindowPlacementStore store;
        const QString app = QStringLiteral("org.example.term");

        WindowPlacement pOld = makeFloating(app, QStringLiteral("u-old"), QStringLiteral("DP-1"),
                                            QStringLiteral("autotile"), QRect(10, 10, 500, 400));
        WindowPlacement pNew = makeSnapped(app, QStringLiteral("u-new"), QStringLiteral("DP-1"), QStringLiteral("z3"));
        WindowPlacement pLive = makeFloating(app, QStringLiteral("u-live"), QStringLiteral("DP-1"),
                                             QStringLiteral("autotile"), QRect(40, 40, 600, 500));

        store.record(pOld);
        store.record(pNew);
        store.record(pLive);

        store.setLiveInstanceProbe([&](const QString& id) {
            return id == pLive.windowId;
        });

        // peekLiveSibling finds live sibling only.
        const auto liveSib = store.peekLiveSibling(QStringLiteral("org.example.term|fresh"), app);
        QVERIFY(liveSib.has_value());
        QCOMPARE(liveSib->windowId, pLive.windowId);

        // claimForOpen reserves newest non-live record. A sibling cannot steal it.
        const QString opener1 = QStringLiteral("org.example.term|open1");
        const QString opener2 = QStringLiteral("org.example.term|open2");
        const auto claim1 = store.claimForOpen(opener1, app);
        QVERIFY(claim1.has_value());
        QCOMPARE(claim1->windowId, pNew.windowId);

        const auto claim2 = store.claimForOpen(opener2, app);
        QVERIFY(claim2.has_value());
        QCOMPARE(claim2->windowId, pOld.windowId);

        // peekForReclaim honors claims.
        const auto reclaim1 = store.peekForReclaim(opener1, app);
        const auto reclaim2 = store.peekForReclaim(opener2, app);
        QVERIFY(reclaim1.has_value());
        QVERIFY(reclaim2.has_value());
        QCOMPARE(reclaim1->windowId, pNew.windowId);
        QCOMPARE(reclaim2->windowId, pOld.windowId);

        // take() consumes opener1's claimed record and releases claim.
        const auto taken1 = store.take(opener1, app);
        QVERIFY(taken1.has_value());
        QCOMPARE(taken1->windowId, pNew.windowId);

        // takeForReopen consumes opener2's floating record and re-binds it to opener2.
        const auto reopened2 = store.takeForReopen(QStringLiteral("autotile"), opener2, app, QStringLiteral("DP-1"));
        QVERIFY(reopened2.has_value());
        QCOMPARE(reopened2->windowId, opener2);
        QVERIFY(store.peekExact(opener2).has_value());

        // collapsePureFloatSiblings absorbs non-overlapping screen geometry and drops duplicate.
        WindowPlacement dup =
            makeFloating(app, QStringLiteral("u-dup"), QStringLiteral("DP-1"), QString(), QRect(90, 90, 500, 400));
        dup.freeGeometryByScreen.insert(QStringLiteral("DP-2"), QRect(2000, 100, 600, 500));
        store.record(dup);
        QVERIFY(store.collapsePureFloatSiblings(app, opener2));
        QVERIFY(!store.contains(dup.windowId, QString()));
        const auto kept = store.peekExact(opener2);
        QVERIFY(kept.has_value());
        QCOMPARE(kept->freeGeometryByScreen.value(QStringLiteral("DP-2")), QRect(2000, 100, 600, 500));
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

        // A float of the user floats the app's next window without a position
        // too. A float with no mark and no position is a leftover of a close.
        {
            const QString other = QStringLiteral("org.example.other");
            WindowPlacementStore bare;
            WindowPlacement leftover;
            leftover.appId = other;
            leftover.windowId = QStringLiteral("u-leftover");
            leftover.screenId = screen;
            EngineSlot slot;
            slot.state = WindowPlacement::stateFloating();
            leftover.engines.insert(scrolling, slot);
            QVERIFY(!leftover.hasRestorableContent());
            QVERIFY(bare.record(leftover));
            QVERIFY(!bare.takeForReopen(scrolling, QStringLiteral("u-next"), other, screen, true));

            leftover.engines[scrolling].userFloat = true;
            QVERIFY(leftover.hasRestorableContent());
            QVERIFY2(bare.record(leftover), "a change of the mark alone must reach the store");
            QVERIFY(WindowPlacement::fromJson(other, leftover.toJson()).slotFor(scrolling).userFloat);
            QVERIFY(!bare.takeForReopen(scrolling, QStringLiteral("u-next"), other, QStringLiteral("DP-2"), true));
            QVERIFY(bare.takeForReopen(scrolling, QStringLiteral("u-next"), other, screen, true));
        }

        // The window's own engine-decided record floats it, with the mark.
        const auto own =
            store.takeForReopen(scrolling, engineFloat.windowId, app, screen, /*fallbackUserFloatsOnly=*/true);
        QVERIFY(own.has_value());
        QVERIFY(own->slotFor(scrolling).engineDecided);
        QCOMPARE(own->freeGeometryFor(screen), engineFloat.freeGeometryFor(screen));
    }

    // A float of the user that never moved has no position. Its record is one
    // more float of the app on that screen, so a close folds it as the others.
    // A slot that the engine released is no float any more.
    void userFloatWithoutAPositionFoldsAndReleases()
    {
        const QString app = QStringLiteral("org.example.app");
        const QString scrolling = QStringLiteral("scrolling");
        const QString screen = QStringLiteral("DP-1");
        const QRect frame(30, 30, 640, 480);
        const auto unmoved = [&](const QString& id, const QString& onScreen) {
            WindowPlacement p;
            p.appId = app;
            p.windowId = id;
            p.screenId = onScreen;
            EngineSlot slot;
            slot.state = WindowPlacement::stateFloating();
            slot.userFloat = true;
            p.engines.insert(scrolling, slot);
            return p;
        };
        WindowPlacement moved = makeFloating(app, QStringLiteral("u-moved"), screen, scrolling, frame);
        moved.engines[scrolling].userFloat = true;
        WindowPlacement engineFloat = makeFloating(app, QStringLiteral("u-engine"), screen, scrolling, frame);
        engineFloat.engines[scrolling].engineDecided = true;

        WindowPlacementStore store;
        QVERIFY(store.record(moved));
        QVERIFY(store.record(unmoved(QStringLiteral("u-older"), screen)));
        QVERIFY(store.record(unmoved(QStringLiteral("u-elsewhere"), QStringLiteral("DP-2"))));
        QVERIFY(store.record(engineFloat));
        QVERIFY(store.record(unmoved(QStringLiteral("u-closed"), screen)));
        QVERIFY(store.collapsePureFloatSiblings(app, QStringLiteral("u-closed")));
        QVERIFY(!store.peekExact(moved.windowId));
        QVERIFY(!store.peekExact(QStringLiteral("u-older")));
        QVERIFY2(store.peekExact(QStringLiteral("u-elsewhere")), "a float of another screen stays");
        QVERIFY2(store.peekExact(engineFloat.windowId), "a float that the engine decided stays");
        QVERIFY(store.peekExact(QStringLiteral("u-closed")));

        // The other direction: a moved float folds one with no position.
        QVERIFY(store.record(moved));
        QVERIFY(store.collapsePureFloatSiblings(app, moved.windowId));
        QVERIFY(!store.peekExact(QStringLiteral("u-closed")));
        QCOMPARE(store.peekExact(moved.windowId)->freeGeometryFor(screen), frame);

        QVERIFY(store.record(unmoved(QStringLiteral("u-released"), screen)));
        QVERIFY(store.releaseEngineSlot(QStringLiteral("u-released"), scrolling));
        const auto released = store.peekExact(QStringLiteral("u-released"));
        QVERIFY(released);
        QVERIFY(!released->slotFor(scrolling).userFloat);
        QVERIFY2(!released->hasRestorableContent(), "a released float keeps nothing to restore");
    }

    void desktopRemapTransformRemoveIfAndSerializeRoundTrip()
    {
        WindowPlacementStore store;
        const QString app = QStringLiteral("org.example.browser");
        const WindowPlacement p1 =
            makeSnapped(app, QStringLiteral("u1"), QStringLiteral("DP-1"), QStringLiteral("z1"), 3);
        const WindowPlacement p2 =
            makeSnapped(app, QStringLiteral("u2"), QStringLiteral("DP-1"), QStringLiteral("z2"), 2);
        store.record(p1);
        store.record(p2);

        const quint64 restoredUpTo = store.sequence();

        // Touch u2 via releaseEngineSlot so remapRestoredDesktopZones skips u2 but remaps u1.
        QVERIFY(store.releaseEngineSlot(p2.windowId, QStringLiteral("snap")));
        QCOMPARE(store.remapRestoredDesktopZones(DesktopRemap::removal(1, 3), restoredUpTo), 1);
        const auto afterP1 = store.peekExact(p1.windowId);
        const auto afterP2 = store.peekExact(p2.windowId);
        QVERIFY(afterP1.has_value());
        QVERIFY(afterP2.has_value());
        QCOMPARE(afterP1->virtualDesktop, 2);
        QCOMPARE(afterP2->virtualDesktop, 2);

        // forgetDesktopZones removes a single desktop entry.
        QVERIFY(store.forgetDesktopZones(p1.windowId, QStringLiteral("snap"), 2));
        QVERIFY(!store.forgetDesktopZones(p1.windowId, QStringLiteral("snap"), 2));

        // transform re-keys windowId changes cleanly.
        const int transformed = store.transform([](WindowPlacement& p) {
            if (p.windowId.endsWith(QLatin1String("|u1"))) {
                p.windowId = QStringLiteral("org.example.browser|u1-renamed");
                return true;
            }
            return false;
        });
        QCOMPARE(transformed, 1);
        QVERIFY(!store.contains(p1.windowId, QString()));
        QVERIFY(store.contains(QStringLiteral("org.example.browser|u1-renamed"), QString()));

        // Serialize with output origin shift and deserialize preserving order.
        const auto originFor = [](const QString& screenId) -> std::optional<QPoint> {
            if (screenId == QStringLiteral("DP-1")) {
                return QPoint(1920, 0);
            }
            return std::nullopt;
        };
        const QJsonObject json = store.serialize({}, originFor);
        WindowPlacementStore reloaded;
        reloaded.deserialize(json, originFor);
        QCOMPARE(reloaded.size(), 2);
        const auto reloadedP1 = reloaded.peekExact(QStringLiteral("org.example.browser|u1-renamed"));
        QVERIFY(reloadedP1.has_value());
        QCOMPARE(reloadedP1->freeGeometryByScreen.value(QStringLiteral("DP-1")), QRect(100, 100, 800, 600));

        // removeIf drops matching records.
        QCOMPARE(reloaded.removeIf([](const WindowPlacement& p) {
            return p.windowId.endsWith(QLatin1String("|u2"));
        }),
                 1);
        QCOMPARE(reloaded.size(), 1);
    }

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
        store.record(first);
        store.record(last);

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
        single.record(makeSnapped(app, QStringLiteral("u4"), QStringLiteral("DP-1"), QStringLiteral("z4"), 2));
        QCOMPARE(single.renumberDesktopZones(2), 1);
        const auto afterSingle = single.peekExact(app + QStringLiteral("|u4"));
        QVERIFY(afterSingle.has_value());
        QCOMPARE(afterSingle->virtualDesktop, 2);
        QVERIFY(afterSingle->slotFor(QStringLiteral("snap")).zonesByDesktop.isEmpty());
    }

    void copyAndMovePreserveStoreInvariants()
    {
        WindowPlacementStore original;
        const QString app = QStringLiteral("org.example.copy");
        const WindowPlacement p1 = makeSnapped(app, QStringLiteral("c1"), QStringLiteral("DP-1"), QStringLiteral("z1"));
        const WindowPlacement p2 = makeSnapped(app, QStringLiteral("c2"), QStringLiteral("DP-1"), QStringLiteral("z2"));
        original.record(p1);
        original.record(p2);

        // Copy preserves all records and allows safe slot removal without reallocating m_freeSlots.
        WindowPlacementStore copied(original);
        QCOMPARE(copied.size(), 2);
        QVERIFY(copied.clear(p1.windowId));
        QCOMPARE(copied.size(), 1);
        QVERIFY(original.contains(p1.windowId, QString()));

        // Move leaves moved-from store cleanly reusable.
        WindowPlacementStore moved(std::move(original));
        QCOMPARE(moved.size(), 2);
        QCOMPARE(original.size(), 0);
        QCOMPARE(original.sequence(), quint64{0});
        QVERIFY(original.record(p1));
        QCOMPARE(original.size(), 1);
        QVERIFY(original.peekExact(p1.windowId).has_value());
    }
};

QTEST_APPLESS_MAIN(TestWindowPlacementStore)
#include "test_windowplacementstore.moc"
