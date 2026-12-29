// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngine/DesktopRemap.h>
#include <PhosphorEngine/WindowPlacement.h>
#include <PhosphorEngine/WindowPlacementStore.h>

#include <QJsonArray>
#include <QJsonObject>
#include <QPoint>
#include <QRect>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTest>
#include <QVariant>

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
    // A released slot is a verdict. When it still keeps a zone or a float, the window left that only on another
    // monitor.
    void releasedSlotWithPlaces_countsOnAnotherMonitor()
    {
        const QStringList zone{QStringLiteral("{zone}")};
        const QList<QPair<DesktopPlace, bool>> places{{DesktopPlace{false, zone}, true},
                                                      {DesktopPlace{true, {}}, true},
                                                      {DesktopPlace{false, {}}, false}};
        WindowPlacement own;
        own.screenId = QStringLiteral("A/vs:0");
        for (const auto& [place, isPlace] : places) {
            EngineSlot slot;
            slot.state = QString(WindowPlacement::stateReleased());
            slot.placeByContext.insert({2, QString()}, place);
            own.engines.insert(WindowPlacement::snapEngineId(), slot);
            QCOMPARE(PhosphorEngine::ownRecordLeftScreen(own, QStringLiteral("B")), isPlace);
            QVERIFY(!PhosphorEngine::ownRecordLeftScreen(own, QStringLiteral("A/vs:1")));
            QVERIFY(!PhosphorEngine::ownRecordLeftScreen(own, own.screenId));
        }
        EngineSlot live;
        live.state = QString(WindowPlacement::stateSnapped());
        own.engines.insert(WindowPlacement::snapEngineId(), live);
        QVERIFY(PhosphorEngine::ownRecordLeftScreen(own, QStringLiteral("A/vs:1")));
    }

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

    /// The next window of an app that opens in tiling takes the zones that the closed one had where the new one is. It
    /// takes no float of snapping, and no zone of a desktop that the closed window left.
    void nextWindowTakesTheZonesWhereItIs()
    {
        using PhosphorEngine::DesktopContext;
        using PhosphorEngine::DesktopPlace;
        using PhosphorEngine::DesktopSpan;
        const QString app = QStringLiteral("org.example.term");
        const QString screen = QStringLiteral("DP-1");
        const QString tiling = QStringLiteral("autotile");
        const QString next = QStringLiteral("org.example.term|next");
        const QString open = QStringLiteral("org.example.term|open");
        const QString home = QStringLiteral("home");
        const QString work = QStringLiteral("work");
        const QString z1 = QStringLiteral("z1");
        const QString z2 = QStringLiteral("z2");
        const auto closed = [&](const QHash<DesktopContext, DesktopPlace>& places) {
            WindowPlacement record = makeSnapped(app, QStringLiteral("u-old"), screen, z1);
            record.activity = home;
            record.engines.insert(tiling, makeFloating(app, QStringLiteral("u-old"), screen, tiling).slotFor(tiling));
            record.freeGeometryByScreen.insert(screen, QRect(10, 10, 500, 400));
            PhosphorEngine::EngineSlot& snapping = record.engines[WindowPlacement::snapEngineId()];
            snapping.placeByContext = places;
            // Desktop 3 is one that the closed window left.
            snapping.zonesByDesktop = {{1, {z1}}, {2, {z2}}, {3, {QStringLiteral("z3")}}};
            return record;
        };
        const auto taken = [&](const WindowPlacement& record, const DesktopSpan& span) {
            WindowPlacementStore store;
            store.record(record);
            const auto reopened = store.takeForReopen(tiling, next, app, screen, false, span);
            return reopened ? *reopened : WindowPlacement{};
        };
        const DesktopSpan onFirst{.known = true, .desktops = {1}};
        const DesktopSpan everywhere{.known = true, .sticky = true};
        const QHash<DesktopContext, DesktopPlace> zones{{{1, home}, {false, {z1}}},
                                                        {{1, work}, {true}},
                                                        {{2, home}, {false, {z2}}}};

        const auto first = taken(closed(zones), onFirst).slotFor(WindowPlacement::snapEngineId());
        QCOMPARE(first.placeByContext, (QHash<DesktopContext, DesktopPlace>{{{1, home}, {false, {z1}}}}));
        QCOMPARE(first.state, QString(WindowPlacement::stateSnapped()));
        QCOMPARE(first.zoneIds, QStringList{z1});
        QCOMPARE(first.zonesByDesktop.keys(), QList<int>{1});
        const auto both = taken(closed(zones), everywhere).slotFor(WindowPlacement::snapEngineId());
        QCOMPARE(both.zonesIn({1, home}), QStringList{z1});
        QCOMPARE(both.zonesIn({1, work}), QStringList{});
        QCOMPARE(both.zonesIn({2, home}), QStringList{z2});
        QVERIFY(!both.zonesByDesktop.contains(3));
        // The desktop of the record is not one of the new window.
        const auto second = taken(closed(zones), {.known = true, .desktops = {2}});
        QCOMPARE(second.slotFor(WindowPlacement::snapEngineId()).state, QString(WindowPlacement::stateSnapped()));
        QCOMPARE(second.slotFor(WindowPlacement::snapEngineId()).zoneIds, QStringList{z2});
        QCOMPARE(second.snapSlotIn({2, home}).zoneIds, QStringList{z2});

        // An older program reads no activity. It gets no zone of an activity where the window is not.
        const DesktopSpan inHome{.known = true, .desktops = {1}, .activity = home};
        const auto oneActivity = taken(closed({{{1, home}, {false, {z2}}}, {{1, work}, {false, {z1}}}}), inHome)
                                     .slotFor(WindowPlacement::snapEngineId());
        QCOMPARE(oneActivity.zonesByDesktop, (QHash<int, QStringList>{{1, {z2}}}));
        QCOMPARE(oneActivity.zoneIds, QStringList{z2});

        // Without a zone here, the window is new to snapping. That a window is on no known desktop tells of no zone.
        const DesktopSpan inWork{.known = true, .desktops = {1}, .activity = work};
        for (const DesktopSpan& span : {inWork, DesktopSpan{.known = true, .desktops = {4}}, DesktopSpan{}}) {
            const WindowPlacement record = taken(closed(zones), span);
            QVERIFY(record.isValid());
            QVERIFY(!record.engines.contains(WindowPlacement::snapEngineId()));
        }
        // A float of the user hides the place from before the activity was known, and goes with the closed window.
        WindowPlacement floating = closed({{{1, QString()}, {false, {z1}}}, {{1, home}, {true}}});
        floating.engines[WindowPlacement::snapEngineId()].state = WindowPlacement::stateFloating();
        QVERIFY(!taken(floating, onFirst).engines.contains(WindowPlacement::snapEngineId()));
        // An older program tells no activity.
        const auto old = taken(closed({}), onFirst).slotFor(WindowPlacement::snapEngineId());
        QCOMPARE(old.zoneIds, QStringList{z1});
        QCOMPARE(old.zonesByDesktop.size(), 3);
        // Its float does not go along, and snapping calls a window without a zone floating too.
        for (const QStringList& kept : {QStringList{z1}, QStringList{}}) {
            WindowPlacement unsnapped = closed({});
            PhosphorEngine::EngineSlot& snapping = unsnapped.engines[WindowPlacement::snapEngineId()];
            snapping.state = WindowPlacement::stateFloating();
            snapping.zoneIds = kept;
            snapping.zonesByDesktop.clear();
            QVERIFY(!taken(unsnapped, onFirst).engines.contains(WindowPlacement::snapEngineId()));
        }

        // Another window of the app is open. Its record is the newest one, but its zone stays its own.
        for (const bool isClosedThere : {true, false}) {
            WindowPlacementStore two;
            two.setLiveInstanceProbe([&open](const QString& id) {
                return id == open;
            });
            if (isClosedThere) {
                two.record(closed(zones));
            }
            WindowPlacement other = closed({{{1, home}, {false, {z2}}}});
            other.windowId = open;
            two.record(other);
            QCOMPARE(two.takeForReopen(tiling, next, app, screen, false, everywhere).has_value(), isClosedThere);
            const auto record = two.peekExact(next);
            QCOMPARE(record ? record->snapSlotIn({1, home}).zoneIds : QStringList{},
                     isClosedThere ? QStringList{z1} : QStringList{});
            QCOMPARE(two.peekExact(open)->snapSlotIn({1, home}).zoneIds, QStringList{z2});
        }

        // Snapping puts the window into a zone at once, and keeps who made a float.
        for (const bool isFloat : {false, true}) {
            WindowPlacementStore snaps;
            snaps.record(isFloat ? floating : closed(zones));
            const auto record = snaps.take(next, app, {});
            QVERIFY(record);
            const PhosphorEngine::EngineSlot slot = record->slotFor(WindowPlacement::snapEngineId());
            QVERIFY(slot.placeByContext.isEmpty());
            QVERIFY(!slot.zonesByDesktop.contains(3));
            QCOMPARE(slot.isSnapFloatOfUser({1, home}), isFloat);
        }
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

    // zonesByDesktop has no activity. It names a zone of a desktop only while an activity has one there.
    void placeOfAnActivity_goesAlone()
    {
        const QString snap = QStringLiteral("snap");
        const DesktopContext atHome{2, QStringLiteral("home")};
        const DesktopContext atWork{2, QStringLiteral("work")};
        const QStringList homeZone{QStringLiteral("z1")};
        const QStringList workZone{QStringLiteral("z2")};
        WindowPlacement record = makeSnapped(QStringLiteral("org.example.browser"), QStringLiteral("u1"),
                                             QStringLiteral("DP-1"), QStringLiteral("z1"), 2);
        record.engines[snap].zonesByDesktop = {{2, homeZone}};
        record.engines[snap].placeByContext = {{atHome, {false, homeZone}}, {atWork, {false, workZone}}};
        const auto slotOf = [&](const WindowPlacementStore& store) {
            return store.peekExact(record.windowId)->slotFor(snap);
        };

        WindowPlacementStore store;
        store.record(record);
        QVERIFY(store.forgetDesktopZones(record.windowId, snap, 2, atHome.activity));
        QCOMPARE(slotOf(store).placeByContext.keys(), QList{atWork});
        QCOMPARE(slotOf(store).zonesByDesktop.value(2), workZone);
        QCOMPARE(slotOf(store).zonesIn(atHome), QStringList{});
        QCOMPARE(slotOf(store).zonesIn(atWork), workZone);
        QVERIFY(store.forgetDesktopZones(record.windowId, snap, 2));
        QVERIFY(slotOf(store).placeByContext.isEmpty());
        QVERIFY(slotOf(store).zonesByDesktop.isEmpty());

        // The same for a removed activity, and for a desktop that the window left.
        WindowPlacementStore others;
        others.record(record);
        QCOMPARE(others.forgetUserFloatsOfOtherActivities({atWork.activity}), 1);
        QCOMPARE(slotOf(others).zonesByDesktop.value(2), workZone);
        // A closed window keeps its last place, which no activity shows. An open window loses it.
        WindowPlacementStore open;
        open.setLiveInstanceProbe([](const QString&) {
            return true;
        });
        open.record(record);
        QCOMPARE(open.forgetUserFloatsOfOtherActivities({QStringLiteral("play")}), 1);
        QVERIFY(slotOf(open).zonesByDesktop.isEmpty());
        QCOMPARE(others.forgetUserFloatsOfOtherActivities({QStringLiteral("play")}), 0);
        QCOMPARE(slotOf(others).placeByContext.keys(), QList{atWork});
        QCOMPARE(slotOf(others).zonesByDesktop.value(2), workZone);
        QVERIFY(others.record(record));
        QVERIFY(others.forgetUserFloats(record.windowId, snap, [](const DesktopContext& context) {
            return context.desktop == 2;
        }));
        QVERIFY(slotOf(others).zonesByDesktop.isEmpty());

        // A place where no engine can capture the window. The zones of an old file become places first.
        WindowPlacement old = record;
        old.engines[snap].placeByContext.clear();
        old.activity = atHome.activity;
        WindowPlacementStore written;
        written.record(old);
        const PhosphorEngine::DesktopPlace place{false, workZone};
        QVERIFY(!written.recordPlace(record.windowId, snap, QStringLiteral("DP-2"), atWork, place));
        QVERIFY(written.recordPlace(record.windowId, snap, record.screenId, atWork, place));
        QVERIFY(!written.recordPlace(record.windowId, snap, record.screenId, atWork, place));
        QCOMPARE(slotOf(written).zonesIn(atHome), homeZone);
        QCOMPARE(slotOf(written).zonesIn(atWork), workZone);

        // The zones of a screen stay behind when the record goes to another one.
        record.moveToScreen(QStringLiteral("DP-2"));
        QVERIFY(record.slotFor(snap).placeByContext.isEmpty());
        QVERIFY(record.slotFor(snap).zonesByDesktop.isEmpty());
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

    /// The user floats a window on desktop 2. It has a tile on desktop 1, and on desktop 3 in an activity.
    void userFloatsOfEachDesktop()
    {
        using PhosphorEngine::DesktopContext;
        const QString engine = QString(WindowPlacement::autotileEngineId());
        const QString activity = QStringLiteral("work");
        const auto placement = [&engine](const QString& screenId, int desktop, bool floats) {
            WindowPlacement p;
            p.appId = QStringLiteral("org.example.editor");
            p.windowId = QStringLiteral("org.example.editor|u1");
            p.screenId = screenId;
            p.virtualDesktop = desktop;
            EngineSlot slot;
            slot.state = QString(floats ? WindowPlacement::stateFloating() : WindowPlacement::stateTiled());
            slot.userFloat = floats;
            slot.placeByContext.insert({desktop, QString()}, floats);
            p.engines.insert(engine, slot);
            return p;
        };
        const QString screen = QStringLiteral("DP-1");
        WindowPlacementStore store;
        QVERIFY(store.record(placement(screen, 2, true)));
        const QString id = placement(screen, 1, false).windowId;
        const auto slotOf = [&engine, &id](const WindowPlacementStore& from) {
            const auto record = from.peekExact(id);
            return record ? record->slotFor(engine) : EngineSlot{};
        };
        const auto savedKeys = [&store, &engine]() {
            const QJsonArray records = store.serialize({}).value(QStringLiteral("org.example.editor")).toArray();
            return records.first()
                .toObject()
                .value(QStringLiteral("engines"))
                .toObject()
                .value(engine)
                .toObject()
                .keys();
        };
        const QString key = QStringLiteral("placeByDesktop");
        QVERIFY(savedKeys().contains(key));

        // An engine tells of all desktops at once. A writer that tells nothing leaves them.
        WindowPlacement inActivity = placement(screen, 1, false);
        inActivity.engines[engine].placeByContext.insert({3, activity}, false);
        inActivity.engines[engine].placeByContext.insert({2, QString()}, true);
        QVERIFY(store.record(inActivity));
        const QHash<DesktopContext, DesktopPlace> all{{{1, QString()}, false},
                                                      {{2, QString()}, true},
                                                      {{3, activity}, false}};
        QCOMPARE(slotOf(store).placeByContext, all);
        QVERIFY(!store.record(inActivity));
        WindowPlacement plain = placement(screen, 1, true);
        plain.engines[engine].placeByContext.clear();
        QVERIFY(store.record(plain));
        QCOMPARE(slotOf(store).placeByContext, all);
        QVERIFY(store.record(inActivity));
        // An engine that gives the window to another one keeps them.
        QVERIFY(store.releaseEngineSlot(id, engine));
        QCOMPARE(slotOf(store).placeByContext, all);

        WindowPlacementStore reloaded;
        reloaded.deserialize(store.serialize({}));
        QCOMPARE(slotOf(reloaded).placeByContext, all);

        // Desktop 1 of 3 goes, and then the user ends the float.
        QCOMPARE(reloaded.remapDesktopZones(DesktopRemap::removal(1, 3)), 1);
        const QHash<DesktopContext, DesktopPlace> moved{{{1, QString()}, true}, {{2, activity}, false}};
        QCOMPARE(slotOf(reloaded).placeByContext, moved);
        QVERIFY(reloaded.record(placement(screen, 1, false)));
        QVERIFY(!slotOf(reloaded).placeByContext.value({1, QString()}, true).isFloat);

        // The window leaves a desktop, and then the screen.
        const auto isDesktop3 = [](const DesktopContext& context) {
            return context.desktop == 3;
        };
        QVERIFY(store.forgetUserFloats(id, engine, isDesktop3));
        QVERIFY(!store.forgetUserFloats(id, engine, isDesktop3));
        QVERIFY(store.record(placement(QStringLiteral("DP-2"), 1, false)));
        QCOMPARE(slotOf(store).placeByContext, (QHash<DesktopContext, DesktopPlace>{{{1, QString()}, false}}));

        // Nothing else changes when an engine says that no desktop has an entry any more.
        WindowPlacement ended = placement(QStringLiteral("DP-2"), 1, false);
        ended.engines[engine].placeByContext.clear();
        QVERIFY(!store.record(ended));
        ended.engines[engine].hasAllUserFloats = true;
        QVERIFY(store.record(ended));
        QVERIFY(slotOf(store).placeByContext.isEmpty());
    }

    /// The entries alone tell of the desktops. The record names one desktop, and another engine can have written it, so
    /// the state of a slot does not say for which desktop it is.
    void userFloatsAreSavedWithEachState()
    {
        const QString engine = QString(WindowPlacement::autotileEngineId());
        for (const bool floats : {false, true}) {
            for (const bool isEngineFloat : {false, true}) {
                for (const bool entry : {false, true}) {
                    WindowPlacement p;
                    p.appId = QStringLiteral("org.example.editor");
                    p.windowId = QStringLiteral("org.example.editor|u1");
                    p.screenId = QStringLiteral("DP-1");
                    p.virtualDesktop = 2;
                    EngineSlot slot;
                    slot.state = QString(floats ? WindowPlacement::stateFloating() : WindowPlacement::stateTiled());
                    slot.engineDecided = floats && isEngineFloat;
                    slot.userFloat = floats && !isEngineFloat;
                    slot.placeByContext = {{{1, QString()}, entry}};
                    p.engines.insert(engine, slot);
                    const WindowPlacement read = WindowPlacement::fromJson(p.appId, p.toJson());
                    QCOMPARE(read.slotFor(engine).placeByContext, slot.placeByContext);
                    p.engines[engine].placeByContext.clear();
                    const QJsonObject slots = p.toJson().value(QStringLiteral("engines")).toObject();
                    QVERIFY(!slots.value(engine).toObject().contains(QStringLiteral("placeByDesktop")));
                }
            }
        }
    }

    /// The reader of v0.3 asks for these keys by name, with these types, and for no others. Apart
    /// from the new key, a file with the entries is the same as one without them.
    void userFloatsLeaveTheFileReadableForV03()
    {
        const auto readAsV03 = [](const QJsonObject& json) {
            const auto keys = [](const QJsonObject& from, const QStringList& names) {
                QJsonObject read;
                for (const QString& name : names) {
                    if (from.contains(name)) {
                        read.insert(name, from.value(name));
                    }
                }
                return read;
            };
            QJsonObject read = keys(json,
                                    {QStringLiteral("windowId"), QStringLiteral("screen"), QStringLiteral("desktop"),
                                     QStringLiteral("activity"), QStringLiteral("freeGeo"), QStringLiteral("seq")});
            QJsonObject engines;
            const QJsonObject saved = json.value(QStringLiteral("engines")).toObject();
            for (auto it = saved.constBegin(); it != saved.constEnd(); ++it) {
                engines.insert(it.key(),
                               keys(it->toObject(),
                                    {QStringLiteral("state"), QStringLiteral("zoneIds"), QStringLiteral("order"),
                                     QStringLiteral("maximizedToEdges"), QStringLiteral("engineDecided"),
                                     QStringLiteral("zonesByDesktop")}));
            }
            read.insert(QStringLiteral("engines"), engines);
            return read;
        };
        WindowPlacement p;
        p.appId = QStringLiteral("org.example.editor");
        p.windowId = QStringLiteral("org.example.editor|u1");
        p.screenId = QStringLiteral("DP-1");
        p.virtualDesktop = 2;
        p.freeGeometryByScreen.insert(p.screenId, QRect(10, 20, 800, 600));
        EngineSlot snapped;
        snapped.state = QString(WindowPlacement::stateSnapped());
        snapped.zoneIds = {QStringLiteral("z2")};
        snapped.zonesByDesktop = {{1, {QStringLiteral("z1")}}, {2, {QStringLiteral("z2")}}};
        EngineSlot tiled;
        tiled.state = QString(WindowPlacement::stateFloating());
        tiled.order = 3;
        p.engines = {{QString(WindowPlacement::snapEngineId()), snapped},
                     {QString(WindowPlacement::autotileEngineId()), tiled}};
        const QJsonObject before = p.toJson();
        for (EngineSlot& slot : p.engines) {
            slot.placeByContext = {{{1, QString()}, true}, {{2, QStringLiteral("work")}, false}};
        }
        const QJsonObject after = p.toJson();
        QVERIFY(after != before);
        QCOMPARE(readAsV03(after), before);

        // A file that v0.3 wrote again has lost the entries, and loads as one state for all desktops.
        const WindowPlacement again = WindowPlacement::fromJson(p.appId, readAsV03(after));
        QCOMPARE(again.slotFor(QString(WindowPlacement::autotileEngineId())).state,
                 QString(WindowPlacement::stateFloating()));
        QCOMPARE(again.slotFor(QString(WindowPlacement::snapEngineId())).zonesByDesktop, snapped.zonesByDesktop);
        QVERIFY(again.slotFor(QString(WindowPlacement::autotileEngineId())).placeByContext.isEmpty());
    }

    /// A new window that takes the record of a closed one was on none of its desktops.
    void userFloatsStayWithTheirWindow()
    {
        const QString engine = QString(WindowPlacement::autotileEngineId());
        const QString app = QStringLiteral("org.example.editor");
        const QString closed = app + QStringLiteral("|u1");
        const QString opened = app + QStringLiteral("|u2");
        const auto fill = [&](WindowPlacementStore& store) {
            WindowPlacement p;
            p.appId = app;
            p.windowId = closed;
            p.screenId = QStringLiteral("DP-1");
            p.virtualDesktop = 2;
            EngineSlot slot;
            slot.state = QString(WindowPlacement::stateFloating());
            slot.userFloat = true;
            slot.placeByContext = {{{1, QString()}, false}, {{2, QString()}, true}};
            p.engines.insert(engine, slot);
            return store.record(p);
        };
        for (const bool reopens : {false, true}) {
            for (const QString& window : {closed, opened}) {
                WindowPlacementStore store;
                QVERIFY(fill(store));
                const auto taken = reopens ? store.takeForReopen(engine, window, app, QStringLiteral("DP-1"))
                                           : store.take(window, app);
                QVERIFY(taken);
                QCOMPARE(taken->slotFor(engine).placeByContext.isEmpty(), window == opened);
            }
        }
    }

    // One desktop in two activities, with a zone in each. A desktop without an entry has no zone of another one.
    void zonesOfEachActivity()
    {
        const QString engine = QString(WindowPlacement::snapEngineId());
        WindowPlacement p = makeSnapped(QStringLiteral("org.example.editor"), QStringLiteral("u1"),
                                        QStringLiteral("DP-1"), QStringLiteral("z-home"));
        EngineSlot slot;
        slot.state = QString(WindowPlacement::stateSnapped());
        slot.zoneIds = {QStringLiteral("z-home")};
        slot.zonesByDesktop = {{1, {QStringLiteral("z-work")}}};
        const DesktopContext home{1, QStringLiteral("home")};
        const DesktopContext work{1, QStringLiteral("work")};
        const DesktopContext floating{2, QStringLiteral("home")};
        slot.placeByContext = {{home, {false, {QStringLiteral("z-home")}}},
                               {work, {false, {QStringLiteral("z-work")}}},
                               {floating, {true, {QStringLiteral("z-before")}}}};
        p.engines = {{engine, slot}};
        const WindowPlacement read = WindowPlacement::fromJson(p.appId, p.toJson());
        QCOMPARE(read.slotFor(engine), slot);
        QCOMPARE(read.snapSlotIn(home).zoneIds, QStringList{QStringLiteral("z-home")});
        QCOMPARE(read.snapSlotIn(work).zoneIds, QStringList{QStringLiteral("z-work")});
        QCOMPARE(read.snapSlotIn(floating).state, QString(WindowPlacement::stateFloating()));
        QCOMPARE(read.snapSlotIn(floating).zoneIds, QStringList{QStringLiteral("z-before")});
        const EngineSlot none = read.snapSlotIn({3, QStringLiteral("home")});
        QVERIFY(none.state.isEmpty());
        QVERIFY(none.zoneIds.isEmpty());

        // A released slot has no zone to go back to, but still tells where the window did not float.
        WindowPlacementStore store;
        QVERIFY(store.record(p));
        QVERIFY(store.releaseEngineSlot(p.windowId, engine));
        const WindowPlacement released = *store.peekExact(p.windowId);
        QCOMPARE(released.slotFor(engine).placeByContext,
                 (QHash<DesktopContext, DesktopPlace>{{home, false}, {work, false}, {floating, true}}));
        QVERIFY(released.snapSlotIn(home).zoneIds.isEmpty());

        // An older record tells of one state for all desktops.
        p.engines[engine].placeByContext.clear();
        QCOMPARE(p.snapSlotIn({3, QString()}).zoneIds, QStringList{QStringLiteral("z-home")});
    }

    /// A file of an earlier version has one state for all desktops, and a wrong desktop number gives no entry.
    void userFloatsOfAnotherFile()
    {
        const auto slotFrom = [](const QJsonObject& slot) {
            const QJsonObject record{
                {QStringLiteral("windowId"), QStringLiteral("org.example.editor|u1")},
                {QStringLiteral("screen"), QStringLiteral("DP-1")},
                {QStringLiteral("desktop"), 2},
                {QStringLiteral("engines"), QJsonObject{{QStringLiteral("autotile"), slot}}},
            };
            return WindowPlacement::fromJson(QStringLiteral("org.example.editor"), record)
                .slotFor(QStringLiteral("autotile"));
        };
        QJsonObject slot{{QStringLiteral("state"), QStringLiteral("floating")}, {QStringLiteral("userFloat"), true}};
        QVERIFY(slotFrom(slot).isUserFloat());
        QVERIFY(slotFrom(slot).placeByContext.isEmpty());
        QJsonArray contexts;
        for (const int desktop : {0, 2, 100000}) {
            contexts.append(QJsonObject{{QStringLiteral("desktop"), desktop}, {QStringLiteral("floats"), true}});
        }
        slot[QStringLiteral("placeByDesktop")] = contexts;
        QCOMPARE(slotFrom(slot).placeByContext,
                 (QHash<PhosphorEngine::DesktopContext, PhosphorEngine::DesktopPlace>{{{2, QString()}, true}}));
    }

    /// The record of an older program has one state for all desktops and does not tell who made a float. There, the
    /// user can float only a window that has a zone. A float in a tiling mode has no zone, and it is one of the user.
    void floatOfAnOlderProgram_data()
    {
        QTest::addColumn<QString>("engine");
        QTest::addColumn<bool>("hasZone");
        QTest::addColumn<bool>("hasPlaces");
        QTest::addColumn<bool>("isOfUser");
        for (const bool hasPlaces : {false, true}) {
            const char* const form = hasPlaces ? "with places" : "of an older program";
            QTest::addRow("%s, snapping with a zone", form) << QStringLiteral("snap") << true << hasPlaces << true;
            QTest::addRow("%s, snapping without a zone", form) << QStringLiteral("snap") << false << hasPlaces << false;
        }
        QTest::addRow("with places, tiling") << QStringLiteral("autotile") << false << true << true;
        QTest::addRow("with places, scrolling") << QStringLiteral("scrolling") << false << true << true;
    }
    void floatOfAnOlderProgram()
    {
        QFETCH(QString, engine);
        QFETCH(bool, hasZone);
        QFETCH(bool, hasPlaces);
        QFETCH(bool, isOfUser);
        const QJsonArray zones{QStringLiteral("{zone-1}")};
        QJsonObject slot{{QStringLiteral("state"), QStringLiteral("floating")}};
        QJsonObject place{{QStringLiteral("desktop"), 1}, {QStringLiteral("floats"), true}};
        if (hasZone) {
            slot[QStringLiteral("zoneIds")] = zones;
            place[QStringLiteral("zones")] = zones;
        }
        if (hasPlaces) {
            slot[QStringLiteral("placeByDesktop")] = QJsonArray{place};
        }
        const QJsonObject record{{QStringLiteral("windowId"), QStringLiteral("org.example.editor|u1")},
                                 {QStringLiteral("screen"), QStringLiteral("DP-1")},
                                 {QStringLiteral("desktop"), 1},
                                 {QStringLiteral("engines"), QJsonObject{{engine, slot}}}};
        const DesktopContext context{1, QString()};
        const WindowPlacement read = WindowPlacement::fromJson(QStringLiteral("org.example.editor"), record);
        QCOMPARE(read.slotFor(engine).isSnapFloatOfUser(context), isOfUser);
        // The next file says the same.
        const WindowPlacement again = WindowPlacement::fromJson(read.appId, read.toJson());
        QCOMPARE(again.slotFor(engine).isSnapFloatOfUser(context), isOfUser);
    }

    /// The file tells who made a float of snapping. Without a zone it always does, because an older file does not.
    void unchosenFloatIsSaved()
    {
        WindowPlacement p;
        p.appId = QStringLiteral("org.example.editor");
        p.windowId = QStringLiteral("org.example.editor|u1");
        p.screenId = QStringLiteral("DP-1");
        p.virtualDesktop = 1;
        const QString engine = QString(WindowPlacement::snapEngineId());
        const QStringList zones{QStringLiteral("{zone-1}")};
        EngineSlot slot;
        slot.state = QString(WindowPlacement::stateFloating());
        slot.placeByContext = {{{1, QString()}, {true, zones}},
                               {{2, QString()}, {true, zones, true}},
                               {{3, QString()}, {true, {}}},
                               {{4, QString()}, {true, {}, true}},
                               {{5, QString()}, {false, zones}}};
        p.engines.insert(engine, slot);
        const QJsonObject json = p.toJson();
        QCOMPARE(WindowPlacement::fromJson(p.appId, json).slotFor(engine).placeByContext, slot.placeByContext);
        QStringList keys;
        const QJsonArray places = json.value(QStringLiteral("engines"))
                                      .toObject()
                                      .value(engine)
                                      .toObject()
                                      .value(QStringLiteral("placeByDesktop"))
                                      .toArray();
        for (const QJsonValue& place : places) {
            const QJsonValue key = place.toObject().value(QStringLiteral("unchosen"));
            keys.append(key.isUndefined() ? QStringLiteral("none") : QVariant(key.toBool()).toString());
        }
        QCOMPARE(keys.join(QLatin1Char(' ')), QStringLiteral("none true false true none"));
    }

    /// The next window of the app takes the record of the closed one without its places. The float still tells whether
    /// the user made it, also in the file.
    void unchosenFloatOfAClosedWindow_data()
    {
        QTest::addColumn<bool>("isUnchosen");
        QTest::addColumn<bool>("isOnOther");
        QTest::addColumn<bool>("isRemoved");
        for (const bool isRemoved : {false, true}) {
            const char* const end = isRemoved ? "the desktops go" : "another window";
            QTest::addRow("a drag, %s", end) << true << false << isRemoved;
            QTest::addRow("a float of the user, %s", end) << false << false << isRemoved;
            // The state of the record is that of its own desktop.
            QTest::addRow("a drag, and a float of the user on another desktop, %s", end) << true << true << isRemoved;
            QTest::addRow("a float of the user, and a drag on another desktop, %s", end) << false << true << isRemoved;
        }
    }
    void unchosenFloatOfAClosedWindow()
    {
        QFETCH(bool, isUnchosen);
        QFETCH(bool, isOnOther);
        QFETCH(bool, isRemoved);
        WindowPlacement p;
        p.appId = QStringLiteral("org.example.editor");
        p.windowId = QStringLiteral("org.example.editor|u1");
        p.screenId = QStringLiteral("DP-1");
        p.virtualDesktop = 1;
        const QString engine = QString(WindowPlacement::snapEngineId());
        const QStringList zones{QStringLiteral("{zone-1}")};
        const DesktopContext context{1, QString()};
        EngineSlot slot;
        slot.state = QString(WindowPlacement::stateFloating());
        slot.zoneIds = zones;
        slot.placeByContext = {{context, {true, zones, isUnchosen}}};
        if (isOnOther) {
            slot.placeByContext.insert({2, QString()}, {true, zones, !isUnchosen});
        }
        p.engines.insert(engine, slot);
        if (isRemoved) {
            WindowPlacementStore store;
            store.record(p);
            for (const int desktop : {2, 1}) {
                store.renumberDesktopZones(desktop);
            }
            p = store.peekExact(p.windowId).value_or(WindowPlacement{});
        } else {
            p.forgetUserFloats();
        }
        QVERIFY(p.slotFor(engine).placeByContext.isEmpty());
        QCOMPARE(p.slotFor(engine).isSnapFloatOfUser(context), !isUnchosen);
        const WindowPlacement read = WindowPlacement::fromJson(p.appId, p.toJson());
        QCOMPARE(read.slotFor(engine).isSnapFloatOfUser(context), !isUnchosen);
    }

    /// The activity of a closed window goes, and its place in another activity stays. The float is still that of the
    /// first activity when the other place ends too.
    void unchosenFloatOfARemovedActivity_data()
    {
        QTest::addColumn<bool>("isUnchosen");
        QTest::addColumn<bool>("isRestart");
        for (const bool isRestart : {false, true}) {
            const char* const when = isRestart ? ", with a restart" : "";
            QTest::addRow("a drag%s", when) << true << isRestart;
            QTest::addRow("a float of the user%s", when) << false << isRestart;
        }
    }
    void unchosenFloatOfARemovedActivity()
    {
        QFETCH(bool, isUnchosen);
        QFETCH(bool, isRestart);
        WindowPlacement p;
        p.appId = QStringLiteral("org.example.editor");
        p.windowId = QStringLiteral("org.example.editor|u1");
        p.screenId = QStringLiteral("DP-1");
        p.virtualDesktop = 1;
        p.activity = QStringLiteral("home");
        const QString engine = QString(WindowPlacement::snapEngineId());
        const QStringList zones{QStringLiteral("{zone-1}")};
        EngineSlot slot;
        slot.state = QString(WindowPlacement::stateFloating());
        slot.zoneIds = zones;
        slot.placeByContext = {{{1, p.activity}, {true, zones, isUnchosen}},
                               {{1, QStringLiteral("work")}, {true, zones, !isUnchosen}}};
        p.engines.insert(engine, slot);
        WindowPlacementStore store;
        store.record(p);
        QCOMPARE(store.forgetUserFloatsOfOtherActivities({QStringLiteral("work")}), 1);
        p = store.peekExact(p.windowId).value_or(WindowPlacement{});
        QCOMPARE(p.slotFor(engine).placeByContext.size(), 1);
        if (isRestart) {
            p = WindowPlacement::fromJson(p.appId, p.toJson());
        }
        p.forgetUserFloats();
        QCOMPARE(p.slotFor(engine).isSnapFloatOfUser({1, QString()}), !isUnchosen);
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

    // The record keeps the places on a monitor that is away. A damaged value costs only these places.
    void waitingPlaces_roundTripAndDamage()
    {
        WindowPlacement record;
        record.windowId = QStringLiteral("app|one");
        record.appId = QStringLiteral("app");
        record.screenId = QStringLiteral("DP-2");
        record.virtualDesktop = 1;
        EngineSlot slot;
        slot.state = WindowPlacement::stateSnapped();
        slot.zoneIds = {QStringLiteral("{zone}")};
        record.engines.insert(WindowPlacement::snapEngineId(), slot);
        const WindowPlacement without = record;
        PhosphorEngine::WaitingPlaces waiting;
        waiting.physicalId = QStringLiteral("DP-1");
        waiting.outputUuid = QStringLiteral("uuid");
        waiting.windowState = {.moveResizeCount = 3, .maximizeMode = 1, .quickTileMode = 2, .isFullscreen = true};
        waiting.floatsInSnapping = true;
        waiting.isFloatOfUser = true;
        waiting.places.insert(WindowPlacement::snapEngineId(),
                              {{.screenId = QStringLiteral("DP-1/vs:1"),
                                .context = {2, QStringLiteral("work")},
                                .place = {true, {QStringLiteral("{a}"), QStringLiteral("{b}")}, true}}});
        waiting.places.insert(
            WindowPlacement::autotileEngineId(),
            {{.screenId = QStringLiteral("DP-1"), .context = {1, QString()}, .place = {}, .order = 4}});
        record.waiting = {waiting};
        const QJsonObject json = record.toJson();
        QCOMPARE(WindowPlacement::fromJson(record.appId, json).toJson(), json);
        QVERIFY(!without.toJson().contains(QLatin1String("waiting")));

        const QJsonObject monitor = json.value(QLatin1String("waiting")).toArray().first().toObject();
        const auto changed = [&monitor](QLatin1String key, const QJsonValue& value) {
            QJsonObject copy = monitor;
            copy[key] = value;
            return copy;
        };
        const auto withPlace = [&changed](const QJsonObject& place) {
            return changed(QLatin1String("engines"), QJsonObject{{QLatin1String("snap"), QJsonArray{place}}});
        };
        const QList<QJsonValue> damaged{
            QStringLiteral("text"),
            7,
            QJsonObject{},
            QJsonArray{1, QStringLiteral("text"), QJsonValue(), QJsonObject{}},
            QJsonArray{changed(QLatin1String("monitor"), 5)},
            QJsonArray{changed(QLatin1String("monitor"), QStringLiteral("DP-3"))},
            QJsonArray{changed(QLatin1String("engines"), QStringLiteral("text"))},
            QJsonArray{withPlace({})},
            QJsonArray{
                withPlace({{QLatin1String("screen"), QStringLiteral("DP-1")}, {QLatin1String("desktop"), 5000}})},
            QJsonArray{withPlace(
                {{QLatin1String("screen"), QStringLiteral("DP-1")}, {QLatin1String("desktop"), QStringLiteral("x")}})},
        };
        for (const QJsonValue& value : damaged) {
            QJsonObject file = json;
            file[QLatin1String("waiting")] = value;
            QCOMPARE(WindowPlacement::fromJson(record.appId, file).toJson(), without.toJson());
        }
        // One wrong monitor costs only itself.
        QJsonObject file = json;
        file[QLatin1String("waiting")] = QJsonArray{changed(QLatin1String("monitor"), 5), monitor};
        QCOMPARE(WindowPlacement::fromJson(record.appId, file).toJson(), json);
    }

    // The places move with the numbers of the desktops, and another window of the app does not get them.
    void waitingPlaces_followDesktopsAndStayWithTheWindow()
    {
        WindowPlacement record;
        record.windowId = QStringLiteral("app|one");
        record.appId = QStringLiteral("app");
        record.screenId = QStringLiteral("DP-2");
        record.virtualDesktop = 1;
        record.freeGeometryByScreen.insert(QStringLiteral("DP-2"), QRect(1, 2, 300, 400));
        EngineSlot slot;
        slot.state = WindowPlacement::stateFloating();
        slot.userFloat = true;
        const QString engine = WindowPlacement::autotileEngineId();
        record.engines.insert(engine, slot);
        PhosphorEngine::WaitingPlaces waiting;
        waiting.physicalId = QStringLiteral("DP-1");
        waiting.places.insert(
            engine,
            {{.screenId = QStringLiteral("DP-1"), .context = {1, QString()}, .place = {}, .order = 0},
             {.screenId = QStringLiteral("DP-1"), .context = {3, QString()}, .place = {}, .order = 1}});
        WindowPlacementStore store;
        QVERIFY(store.record(record));
        QVERIFY(store.setWaitingPlaces(record.windowId, {waiting}));
        QVERIFY(!store.setWaitingPlaces(record.windowId, {waiting}));
        // A later capture knows nothing of them.
        record.freeGeometryByScreen.insert(QStringLiteral("DP-2"), QRect(5, 6, 300, 400));
        QVERIFY(store.record(record));
        QCOMPARE(store.peekExact(record.windowId)->waiting.size(), 1);
        store.remapDesktopZones(PhosphorEngine::DesktopRemap::removal(1, 3));
        const auto moved = store.peekExact(record.windowId)->waiting;
        QCOMPARE(moved.size(), 1);
        QCOMPARE(moved.constFirst().places.value(engine).size(), 1);
        QCOMPARE(moved.constFirst().places.value(engine).constFirst().context.desktop, 2);
        const auto taken = store.takeForReopen(engine, QStringLiteral("app|two"), record.appId, QStringLiteral("DP-2"));
        QVERIFY(taken);
        QVERIFY(taken->waiting.isEmpty());
    }

    // The record of an open window can have no other content than the places that wait for a monitor.
    void waitingPlaces_keepTheRecord()
    {
        using PhosphorEngine::DesktopContext;
        const QString app = QStringLiteral("app");
        const QString window = QStringLiteral("app|one");
        const QString engine = WindowPlacement::autotileEngineId();
        const auto waitingOn = [&engine](const QList<DesktopContext>& contexts) {
            PhosphorEngine::WaitingPlaces waiting;
            waiting.physicalId = QStringLiteral("DP-1");
            for (const DesktopContext& context : contexts) {
                waiting.places[engine].append(
                    {.screenId = QStringLiteral("DP-1"), .context = context, .place = {}, .order = -1});
            }
            return waiting;
        };
        const auto contextsIn = [&engine, &window](const WindowPlacementStore& store) {
            QList<DesktopContext> contexts;
            const auto record = store.peekExact(window);
            for (const auto& waiting : record ? record->waiting : QList<PhosphorEngine::WaitingPlaces>{}) {
                for (const auto& place : waiting.places.value(engine)) {
                    contexts.append(place.context);
                }
            }
            return contexts;
        };
        const QString home = QStringLiteral("home");
        const QString work = QStringLiteral("work");

        // More records of the app do not evict it.
        WindowPlacementStore store;
        store.setLiveInstanceProbe([&window](const QString& id) {
            return id == window;
        });
        QVERIFY(store.record(makeFloating(app, QStringLiteral("one"), QStringLiteral("DP-2"), engine, QRect())));
        QVERIFY(store.setWaitingPlaces(window, {waitingOn({{1, home}, {5, work}})}));
        for (int i = 0; i < WindowPlacementStore::MaxPerApp; ++i) {
            store.record(
                makeSnapped(app, QStringLiteral("fill-%1").arg(i), QStringLiteral("DP-2"), QStringLiteral("z")));
        }
        QCOMPARE(contextsIn(store), (QList<DesktopContext>{{1, home}, {5, work}}));
        // The last desktop is the one of a waiting place.
        store.renumberDesktopZones(2);
        QCOMPARE(contextsIn(store), (QList<DesktopContext>{{1, home}, {4, work}}));
        // The places of a removed activity end.
        store.forgetUserFloatsOfOtherActivities({home});
        QCOMPARE(contextsIn(store), (QList<DesktopContext>{{1, home}}));
    }

    void engineSlot_customDataAndManagedRoundTrip()
    {
        const QString app = QStringLiteral("app");
        const QString window = QStringLiteral("app|custom-1");
        const QString screen = QStringLiteral("DP-1");
        const QString modeEngine = QStringLiteral("monocle");

        WindowPlacement initial;
        initial.windowId = window;
        initial.appId = app;
        initial.screenId = screen;
        initial.virtualDesktop = 2;
        EngineSlot slot;
        slot.state = QStringLiteral("focused");
        slot.managed = true;
        slot.data = QJsonObject{
            {QStringLiteral("stackIndex"), 3},
            {QStringLiteral("pinned"), true},
            {QStringLiteral("group"), QStringLiteral("editors")},
        };
        initial.engines.insert(modeEngine, slot);

        QVERIFY(!slot.isEmpty());
        QVERIFY(initial.hasPlacedContent());
        QVERIFY(initial.hasRestorableContent());

        WindowPlacementStore store;
        QVERIFY(store.record(initial));
        // Content-identical re-record must short-circuit.
        QVERIFY(!store.record(initial));

        // Updating ONLY slot.data must NOT be skipped by the fast-path identical check.
        WindowPlacement updatedData = initial;
        updatedData.engines[modeEngine].data.insert(QStringLiteral("stackIndex"), 4);
        QVERIFY(store.record(updatedData));
        QCOMPARE(store.peekExact(window)->slotFor(modeEngine).data.value(QStringLiteral("stackIndex")).toInt(), 4);

        // Updating ONLY slot.managed must NOT be skipped either.
        WindowPlacement updatedManaged = updatedData;
        updatedManaged.engines[modeEngine].managed = false;
        QVERIFY(store.record(updatedManaged));
        QCOMPARE(store.peekExact(window)->slotFor(modeEngine).managed, false);

        // Restore managed=true and verify full JSON serialize -> deserialize round-trip.
        QVERIFY(store.record(updatedData));
        const QJsonObject serialized = store.serialize();
        WindowPlacementStore reloaded;
        reloaded.deserialize(serialized);

        const auto restored = reloaded.peekExact(window);
        QVERIFY(restored.has_value());
        const EngineSlot restoredSlot = restored->slotFor(modeEngine);
        QCOMPARE(restoredSlot.state, QStringLiteral("focused"));
        QCOMPARE(restoredSlot.managed, true);
        QCOMPARE(restoredSlot.data, updatedData.engines[modeEngine].data);
        QCOMPARE(restoredSlot, updatedData.engines[modeEngine]);

        // Releasing the slot clears managed and data.
        QVERIFY(reloaded.releaseEngineSlot(window, modeEngine));
        const EngineSlot afterRelease = reloaded.peekExact(window)->slotFor(modeEngine);
        QCOMPARE(afterRelease.state, QString(WindowPlacement::stateReleased()));
        QCOMPARE(afterRelease.managed, false);
        QVERIFY(afterRelease.data.isEmpty());

        // Legacy slot with managed=false and empty data omits both JSON keys.
        const WindowPlacement legacy = makeSnapped(app, QStringLiteral("legacy-1"), screen, QStringLiteral("zone-1"));
        const QJsonObject legacyEngineJson = legacy.toJson()
                                                 .value(QStringLiteral("engines"))
                                                 .toObject()
                                                 .value(WindowPlacement::snapEngineId())
                                                 .toObject();
        QVERIFY(!legacyEngineJson.contains(QStringLiteral("managed")));
        QVERIFY(!legacyEngineJson.contains(QStringLiteral("data")));

        // EngineSlot::isEmpty() and toJson()/fromJson() handle empty state with non-empty data or managed=true.
        {
            WindowPlacement dataOnly;
            dataOnly.windowId = QStringLiteral("app|data-only");
            dataOnly.appId = app;
            dataOnly.screenId = screen;
            EngineSlot dataSlot;
            dataSlot.data = QJsonObject{{QStringLiteral("slot"), 2}};
            QVERIFY(!dataSlot.isEmpty());
            dataOnly.engines.insert(modeEngine, dataSlot);
            const QJsonObject dataJson = dataOnly.toJson();
            const QJsonObject dataSlotJson =
                dataJson.value(QStringLiteral("engines")).toObject().value(modeEngine).toObject();
            QVERIFY(!dataSlotJson.contains(QStringLiteral("state")));
            QCOMPARE(dataSlotJson.value(QStringLiteral("data")).toObject(), dataSlot.data);
            const WindowPlacement dataRead = WindowPlacement::fromJson(app, dataJson);
            QCOMPARE(dataRead.slotFor(modeEngine), dataSlot);

            WindowPlacement managedOnly;
            managedOnly.windowId = QStringLiteral("app|managed-only");
            managedOnly.appId = app;
            managedOnly.screenId = screen;
            EngineSlot managedSlot;
            managedSlot.managed = true;
            QVERIFY(!managedSlot.isEmpty());
            managedOnly.engines.insert(modeEngine, managedSlot);
            const QJsonObject managedJson = managedOnly.toJson();
            const QJsonObject managedSlotJson =
                managedJson.value(QStringLiteral("engines")).toObject().value(modeEngine).toObject();
            QVERIFY(!managedSlotJson.contains(QStringLiteral("state")));
            QCOMPARE(managedSlotJson.value(QStringLiteral("managed")).toBool(), true);
            const WindowPlacement managedRead = WindowPlacement::fromJson(app, managedJson);
            QCOMPARE(managedRead.slotFor(modeEngine), managedSlot);
        }

        // collapsePureFloatSiblings() preserves a custom managed=true record carrying freeGeometryByScreen.
        {
            WindowPlacementStore collapseStore;
            WindowPlacement customManaged = initial;
            customManaged.windowId = QStringLiteral("app|managed-sibling");
            customManaged.freeGeometryByScreen.insert(screen, QRect(40, 40, 700, 500));
            const WindowPlacement floatingKeeper =
                makeFloating(app, QStringLiteral("keep"), screen, QStringLiteral("autotile"), QRect(10, 10, 500, 400));
            QVERIFY(collapseStore.record(customManaged));
            QVERIFY(collapseStore.record(floatingKeeper));
            QVERIFY(!collapseStore.collapsePureFloatSiblings(app, floatingKeeper.windowId));
            QVERIFY(collapseStore.peekExact(customManaged.windowId).has_value());
            QVERIFY(collapseStore.peekExact(customManaged.windowId)->slotFor(modeEngine).managed);
        }

        // forgetUserFloatsOfOtherActivities() clears managed and data when a live window loses its last activity.
        {
            WindowPlacementStore actStore;
            WindowPlacement liveCustom = initial;
            liveCustom.windowId = QStringLiteral("app|live-act");
            liveCustom.activity = QStringLiteral("gone-activity");
            liveCustom.engines[modeEngine].placeByContext.insert({2, QStringLiteral("gone-activity")}, {false});
            actStore.setLiveInstanceProbe([&liveCustom](const QString& id) {
                return id == liveCustom.windowId;
            });
            QVERIFY(actStore.record(liveCustom));
            QCOMPARE(actStore.forgetUserFloatsOfOtherActivities({QStringLiteral("kept-activity")}), 1);
            const EngineSlot cleared = actStore.peekExact(liveCustom.windowId)->slotFor(modeEngine);
            QCOMPARE(cleared.state, QString(WindowPlacement::stateReleased()));
            QCOMPARE(cleared.managed, false);
            QVERIFY(cleared.data.isEmpty());
        }

        // Malformed JSON types on managed and data degrade safely to false and empty object.
        {
            const QJsonObject malformedSlot1{
                {QStringLiteral("state"), QStringLiteral("focused")},
                {QStringLiteral("managed"), QStringLiteral("yes")},
                {QStringLiteral("data"), QJsonArray{1, 2, 3}},
            };
            const QJsonObject malformedRecord1{
                {QStringLiteral("windowId"), QStringLiteral("app|bad-1")},
                {QStringLiteral("screen"), screen},
                {QStringLiteral("desktop"), 1},
                {QStringLiteral("engines"), QJsonObject{{modeEngine, malformedSlot1}}},
            };
            const EngineSlot parsed1 = WindowPlacement::fromJson(app, malformedRecord1).slotFor(modeEngine);
            QCOMPARE(parsed1.state, QStringLiteral("focused"));
            QCOMPARE(parsed1.managed, false);
            QVERIFY(parsed1.data.isEmpty());

            const QJsonObject malformedSlot2{
                {QStringLiteral("state"), QStringLiteral("focused")},
                {QStringLiteral("managed"), 1},
                {QStringLiteral("data"), QStringLiteral("not-an-object")},
            };
            const QJsonObject malformedRecord2{
                {QStringLiteral("windowId"), QStringLiteral("app|bad-2")},
                {QStringLiteral("screen"), screen},
                {QStringLiteral("desktop"), 1},
                {QStringLiteral("engines"), QJsonObject{{modeEngine, malformedSlot2}}},
            };
            const EngineSlot parsed2 = WindowPlacement::fromJson(app, malformedRecord2).slotFor(modeEngine);
            QCOMPARE(parsed2.state, QStringLiteral("focused"));
            QCOMPARE(parsed2.managed, false);
            QVERIFY(parsed2.data.isEmpty());
        }
    }
};

QTEST_APPLESS_MAIN(TestWindowPlacementStore)
#include "test_windowplacementstore.moc"
