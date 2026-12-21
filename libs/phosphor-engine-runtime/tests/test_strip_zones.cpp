// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// StripZones::numberMapsForTiles, the list the navigation OSD reads its
// focus copy from on a scrolling strip. The zone number of a tile is its
// visible slot. Focus that moves along the strip with the view lands in the
// same slot on every step, so the entries also carry the column's place on
// the strip, and the OSD says "Column N of M" from it.

#include <PhosphorEngineRuntime/StripZones.h>

#include <PhosphorScrollEngine/ScrollEngineTypes.h>

#include <QtTest>

using PhosphorEngineRuntime::StripZones::numberMapsForTiles;
using PhosphorEngineRuntime::StripZones::TilePlace;
using PhosphorEngineRuntime::StripZones::VisibleTile;

namespace {

// A shown tile and its place, as visibleTiles and visibleTilePlaces give
// them.
struct Entry
{
    VisibleTile tile;
    TilePlace place;
};

Entry tile(const QString& windowId, int columnIndex, int zoneNumber)
{
    Entry e;
    e.tile.windowId = windowId;
    e.tile.columnIndex = columnIndex;
    e.tile.zoneNumber = zoneNumber;
    e.tile.rect = QRect(0, 0, 100, 100);
    e.place.windowId = windowId;
    // No column of these strips is fully minimized, so the place of a column
    // follows its index.
    e.place.columnNumber = columnIndex + 1;
    return e;
}

QVariantList maps(const QVector<Entry>& entries, int columnCount = 0)
{
    QVector<VisibleTile> tiles;
    QVector<TilePlace> places;
    for (const Entry& e : entries) {
        tiles.append(e.tile);
        places.append(e.place);
    }
    return numberMapsForTiles(tiles, columnCount, places);
}

} // namespace

class TestStripZones : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    /// Two columns in view, the fourth and fifth of six: zone numbers 1 and
    /// 2, columns 4 and 5 of 6.
    void entriesCarryTheColumnOfTheStrip()
    {
        const QVariantList zones = maps({tile(QStringLiteral("app|d"), 3, 1), tile(QStringLiteral("app|e"), 4, 2)}, 6);
        QCOMPARE(zones.size(), 2);
        const QVariantMap second = zones.at(1).toMap();
        QCOMPARE(second.value(QStringLiteral("id")).toString(), QStringLiteral("app|e"));
        QCOMPARE(second.value(QStringLiteral("zoneNumber")).toInt(), 2);
        QCOMPARE(second.value(QStringLiteral("columnNumber")).toInt(), 5);
        QCOMPARE(second.value(QStringLiteral("columnCount")).toInt(), 6);
    }

    /// The tiles of a stacked column share its column number, and each one
    /// carries its place in the column and the column's tile count.
    void stackMatesShareTheirColumn()
    {
        Entry first = tile(QStringLiteral("app|a"), 0, 1);
        first.place.tileNumber = 1;
        first.place.tileCount = 2;
        Entry second = tile(QStringLiteral("app|b"), 0, 2);
        second.place.tileNumber = 2;
        second.place.tileCount = 2;
        const QVariantList zones = maps({first, second}, 1);
        QCOMPARE(zones.size(), 2);
        QCOMPARE(zones.at(0).toMap().value(QStringLiteral("columnNumber")).toInt(), 1);
        QCOMPARE(zones.at(1).toMap().value(QStringLiteral("columnNumber")).toInt(), 1);
        QCOMPARE(zones.at(0).toMap().value(QStringLiteral("tileNumber")).toInt(), 1);
        QCOMPARE(zones.at(1).toMap().value(QStringLiteral("tileNumber")).toInt(), 2);
        QCOMPARE(zones.at(1).toMap().value(QStringLiteral("tileCount")).toInt(), 2);
    }

    /// A column of a linked group names the first column of the group, so
    /// the swap copy names the moved group by it. A column that stands alone
    /// names its own column.
    void entriesCarryTheFirstColumnOfTheirGroup()
    {
        Entry alone = tile(QStringLiteral("app|a"), 0, 1);
        alone.place.groupColumnNumber = 1;
        Entry lead = tile(QStringLiteral("app|x"), 1, 2);
        lead.place.groupColumnNumber = 2;
        Entry partner = tile(QStringLiteral("app|y"), 2, 3);
        partner.place.groupColumnNumber = 2;
        const Entry unset = tile(QStringLiteral("app|z"), 3, 4);
        const QVariantList zones = maps({alone, lead, partner, unset}, 4);
        QCOMPARE(zones.size(), 4);
        QCOMPARE(zones.at(0).toMap().value(QStringLiteral("groupColumnNumber")).toInt(), 1);
        QCOMPARE(zones.at(1).toMap().value(QStringLiteral("groupColumnNumber")).toInt(), 2);
        QCOMPARE(zones.at(2).toMap().value(QStringLiteral("groupColumnNumber")).toInt(), 2);
        QCOMPARE(zones.at(2).toMap().value(QStringLiteral("columnNumber")).toInt(), 3);
        QCOMPARE(zones.at(3).toMap().value(QStringLiteral("groupColumnNumber")).toInt(), 4);
    }

    /// No count, or an index outside it, adds no column keys, so the OSD keeps
    /// its zone copy. Checked by key presence: a coerced 0 cannot tell an
    /// absent key from a zero.
    void noCountAddsNoColumnKeys()
    {
        const QVariantList noCountList = maps({tile(QStringLiteral("app|a"), 0, 1)});
        QCOMPARE(noCountList.size(), 1);
        const QVariantMap noCount = noCountList.at(0).toMap();
        QVERIFY(!noCount.contains(QStringLiteral("columnNumber")));
        QVERIFY(!noCount.contains(QStringLiteral("columnCount")));
        const QVariantList outsideList = maps({tile(QStringLiteral("app|a"), 2, 1)}, 2);
        QCOMPARE(outsideList.size(), 1);
        const QVariantMap outside = outsideList.at(0).toMap();
        QVERIFY(!outside.contains(QStringLiteral("columnNumber")));
    }

    /// A tile whose place is missing, or names another window, gets no column
    /// keys. The places come from a second walk, so a list that does not match
    /// the tiles must not lend a tile the column of another one.
    void aMismatchedPlaceAddsNoColumnKeys()
    {
        const Entry a = tile(QStringLiteral("app|a"), 0, 1);
        Entry b = tile(QStringLiteral("app|b"), 1, 2);
        b.place.windowId = QStringLiteral("app|other");
        const Entry c = tile(QStringLiteral("app|c"), 2, 3);
        const QVariantList zones =
            numberMapsForTiles({a.tile, b.tile, c.tile}, 3, QVector<TilePlace>{a.place, b.place});
        QCOMPARE(zones.size(), 3);
        QCOMPARE(zones.at(0).toMap().value(QStringLiteral("columnNumber")).toInt(), 1);
        QVERIFY(!zones.at(1).toMap().contains(QStringLiteral("columnNumber")));
        QVERIFY(!zones.at(2).toMap().contains(QStringLiteral("columnNumber")));
        QCOMPARE(zones.at(2).toMap().value(QStringLiteral("zoneNumber")).toInt(), 3);
    }
};

QTEST_GUILESS_MAIN(TestStripZones)
#include "test_strip_zones.moc"
