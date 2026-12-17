// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRuntime/StripCardSerialize.h>
#include <QVariantMap>

#include <utility>

namespace PhosphorEngineRuntime {

namespace {

namespace K {
constexpr QLatin1String X{"x"};
constexpr QLatin1String Y{"y"};
constexpr QLatin1String Width{"width"};
constexpr QLatin1String Height{"height"};
constexpr QLatin1String ActiveTab{"activeTab"};
constexpr QLatin1String Tabbed{"tabbed"};
constexpr QLatin1String Active{"active"};
constexpr QLatin1String WidthFraction{"widthFraction"};
constexpr QLatin1String Link{"link"};
constexpr QLatin1String Tiles{"tiles"};
} // namespace K

const QString& keyWidthFraction()
{
    static const QString k = QString(K::WidthFraction);
    return k;
}

} // namespace

QList<qreal> stripFractionsFromColumns(const QVariantList& columns)
{
    QList<qreal> fractions;
    fractions.reserve(columns.size());
    const QString& widthFractionKey = keyWidthFraction();
    for (const QVariant& column : columns) {
        const qreal frac = column.typeId() == QMetaType::QVariantMap
            ? static_cast<const QVariantMap*>(column.constData())->value(widthFractionKey).toReal()
            : column.toMap().value(widthFractionKey).toReal();
        fractions.append(frac);
    }
    return fractions;
}

QVariantList stripColumnsToVariantList(const PhosphorScrollEngine::ScrollStripSnapshot& snapshot)
{
    static const QString kX = QString(K::X);
    static const QString kY = QString(K::Y);
    static const QString kWidth = QString(K::Width);
    static const QString kHeight = QString(K::Height);
    static const QString kActiveTab = QString(K::ActiveTab);
    static const QString kTabbed = QString(K::Tabbed);
    static const QString kActive = QString(K::Active);
    static const QString kLink = QString(K::Link);
    static const QString kTiles = QString(K::Tiles);
    const QString& kWidthFraction = keyWidthFraction();

    QVariantList columns;
    columns.reserve(snapshot.columns.size());
    for (int ci = 0; ci < snapshot.columns.size(); ++ci) {
        const PhosphorScrollEngine::ScrollStripSnapshotColumn& column = snapshot.columns.at(ci);
        QVariantList tiles;
        tiles.reserve(column.tiles.size());
        for (const PhosphorScrollEngine::ScrollStripSnapshotTile& tile : column.tiles) {
            QVariantMap tileMap;
            tileMap.insert(kX, tile.relRect.x());
            tileMap.insert(kY, tile.relRect.y());
            tileMap.insert(kWidth, tile.relRect.width());
            tileMap.insert(kHeight, tile.relRect.height());
            tileMap.insert(kActiveTab, tile.activeTab);
            tiles.append(std::move(tileMap));
        }
        QVariantMap columnMap;
        columnMap.insert(kTabbed, column.tabbed);
        columnMap.insert(kActive, ci == snapshot.activeColumnIndex);
        columnMap.insert(kWidthFraction, column.widthFraction);
        columnMap.insert(kLink, column.linkId);
        columnMap.insert(kTiles, std::move(tiles));
        columns.append(std::move(columnMap));
    }
    return columns;
}

} // namespace PhosphorEngineRuntime
