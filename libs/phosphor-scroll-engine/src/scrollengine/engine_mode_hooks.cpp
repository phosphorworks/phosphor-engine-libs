// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorScrollEngine/ScrollEngine.h>

#include <PhosphorLayoutApi/LayoutId.h>
#include <PhosphorLayoutApi/ModeId.h>
#include <PhosphorProtocol/ServiceConstants.h>
#include <PhosphorScrollEngine/IScrollSettings.h>

#include <QRect>
#include <QVariantList>

#include <algorithm>

namespace PhosphorScrollEngine {

QString ScrollEngine::modeId() const
{
    return QString(PhosphorLayout::ModeId::Scrolling);
}

bool ScrollEngine::isMasterEnabled() const
{
    auto* settings = qobject_cast<PhosphorEngine::IScrollSettings*>(engineSettings());
    return !settings || settings->scrollingEnabled();
}

bool ScrollEngine::shouldClaimContext(const PhosphorEngine::ContextClaimQuery& query) const
{
    return isMasterEnabled() && !query.contextDisabled && query.assignedModeId == PhosphorLayout::ModeId::Scrolling;
}

QString ScrollEngine::formatActiveLayoutId(const QString& payload) const
{
    return PhosphorLayout::LayoutId::makeScrollingId(payload);
}

std::optional<QString> ScrollEngine::parseLayoutId(const QString& id) const
{
    if (!PhosphorLayout::LayoutId::isScrollingFamily(id)) {
        return std::nullopt;
    }
    return PhosphorLayout::LayoutId::extractTemplateId(id);
}

QList<PhosphorEngine::PlacementModePreset> ScrollEngine::availablePresets(const QString& screenId) const
{
    if (m_presetListProvider) {
        return m_presetListProvider(screenId);
    }
    return {};
}

bool ScrollEngine::applyPreset(const QString& screenId, const QString& presetId, bool sessionOnly)
{
    if (m_presetApplyHandler) {
        return m_presetApplyHandler(screenId, presetId, sessionOnly);
    }
    return false;
}

PhosphorEngine::PlacementModeDragModel ScrollEngine::dragPolicyForScreen(const QString& screenId) const
{
    return isActiveOnScreen(screenId) ? PhosphorEngine::PlacementModeDragModel::DragInsert
                                      : PhosphorEngine::PlacementModeDragModel::Passthrough;
}

QVariantMap ScrollEngine::overlayVisualModel(const QString& screenId, const QString& role,
                                             const QVariantMap& params) const
{
    QVariantMap result;
    result.insert(QStringLiteral("modeId"), modeId());
    result.insert(QStringLiteral("role"), role);

    const bool active = isActiveOnScreen(screenId);
    result.insert(QStringLiteral("active"), active);

    if (role == QLatin1String("stripAxis")) {
        const bool vertical = active && stripAxisForScreen(screenId).isVertical();
        result.insert(QStringLiteral("vertical"), vertical);
        return result;
    }

    if (role == QLatin1String("stripAxisUnchecked")) {
        result.insert(QStringLiteral("vertical"), stripAxisForScreen(screenId).isVertical());
        return result;
    }

    if (!active) {
        return result;
    }

    if (role == QLatin1String("navZones")) {
        const QVector<VisibleTile> tiles = visibleTiles(screenId);
        const int colCount = columnCount(screenId);
        QVariantList zones;
        zones.reserve(tiles.size());
        for (const VisibleTile& tile : tiles) {
            QVariantMap zone;
            zone.insert(QStringLiteral("id"), tile.windowId);
            zone.insert(QStringLiteral("zoneNumber"), tile.zoneNumber);
            if (colCount > 0 && tile.columnNumber >= 1 && tile.columnNumber <= colCount) {
                zone.insert(QStringLiteral("columnNumber"), tile.columnNumber);
                zone.insert(QStringLiteral("columnCount"), colCount);
                zone.insert(QStringLiteral("tileNumber"), tile.tileNumber);
                zone.insert(QStringLiteral("tileCount"), tile.tileCount);
                zone.insert(QStringLiteral("groupColumnNumber"),
                            tile.groupColumnNumber >= 1 && tile.groupColumnNumber <= tile.columnNumber
                                ? tile.groupColumnNumber
                                : tile.columnNumber);
            }
            zones.append(std::move(zone));
        }
        result.insert(QStringLiteral("zones"), std::move(zones));
        return result;
    }

    if (role == QLatin1String("stripCards")) {
        const QString excludeWindowId = params.value(QStringLiteral("excludeWindowId")).toString();
        const ScrollStripSnapshot snapshot = stripSnapshot(screenId, excludeWindowId);
        QVariantList columns;
        columns.reserve(snapshot.columns.size());
        for (int ci = 0; ci < snapshot.columns.size(); ++ci) {
            const ScrollStripSnapshotColumn& column = snapshot.columns.at(ci);
            QVariantList tiles;
            tiles.reserve(column.tiles.size());
            for (const ScrollStripSnapshotTile& tile : column.tiles) {
                QVariantMap tileMap;
                tileMap.insert(QStringLiteral("x"), tile.relRect.x());
                tileMap.insert(QStringLiteral("y"), tile.relRect.y());
                tileMap.insert(QStringLiteral("width"), tile.relRect.width());
                tileMap.insert(QStringLiteral("height"), tile.relRect.height());
                tileMap.insert(QStringLiteral("activeTab"), tile.activeTab);
                tiles.append(std::move(tileMap));
            }
            QVariantMap columnMap;
            columnMap.insert(QStringLiteral("tabbed"), column.tabbed);
            columnMap.insert(QStringLiteral("active"), ci == snapshot.activeColumnIndex);
            columnMap.insert(QStringLiteral("widthFraction"), column.widthFraction);
            columnMap.insert(QStringLiteral("link"), column.linkId);
            columnMap.insert(QStringLiteral("tiles"), std::move(tiles));
            columns.append(std::move(columnMap));
        }
        result.insert(QStringLiteral("cards"), std::move(columns));
        result.insert(QStringLiteral("vertical"), stripAxisForScreen(screenId).isVertical());
        return result;
    }

    if (role == QLatin1String("stripPreview")) {
        const QVector<VisibleTile> tiles = visibleTiles(screenId);
        const QRect screenGeometry = params.value(QStringLiteral("screenGeometry")).toRect();
        QVariantList zones;
        if (screenGeometry.width() > 0 && screenGeometry.height() > 0) {
            const qreal originX = screenGeometry.x();
            const qreal originY = screenGeometry.y();
            const qreal spanX = screenGeometry.width();
            const qreal spanY = screenGeometry.height();
            zones.reserve(tiles.size());
            for (const VisibleTile& tile : tiles) {
                const QRect& r = tile.rect;
                QVariantMap relGeo;
                relGeo.insert(QStringLiteral("x"), (r.x() - originX) / spanX);
                relGeo.insert(QStringLiteral("y"), (r.y() - originY) / spanY);
                relGeo.insert(QStringLiteral("width"), r.width() / spanX);
                relGeo.insert(QStringLiteral("height"), r.height() / spanY);
                QVariantMap zoneMap;
                zoneMap.insert(QStringLiteral("zoneNumber"), tile.zoneNumber);
                zoneMap.insert(QStringLiteral("relativeGeometry"), std::move(relGeo));
                zoneMap.insert(QStringLiteral("id"), QStringLiteral("strip:%1:%2").arg(screenId).arg(tile.zoneNumber));
                zoneMap.insert(QStringLiteral("name"), QString());
                zoneMap.insert(QStringLiteral("useCustomColors"), false);
                if (tile.tabCount > 0) {
                    zoneMap.insert(PhosphorProtocol::Service::StripPreviewKey::TabCount, tile.tabCount);
                    zoneMap.insert(PhosphorProtocol::Service::StripPreviewKey::ActiveTab,
                                   std::clamp(tile.activeTabIndex, 0, tile.tabCount - 1));
                    zoneMap.insert(PhosphorProtocol::Service::StripPreviewKey::TabPosition,
                                   static_cast<int>(tile.tabIndicatorPosition));
                    zoneMap.insert(PhosphorProtocol::Service::StripPreviewKey::TabLength, tile.tabLengthProportion);
                }
                if (tile.linkId > 0) {
                    zoneMap.insert(PhosphorProtocol::Service::StripPreviewKey::Link, tile.linkId);
                }
                zones.append(std::move(zoneMap));
            }
        }
        result.insert(QStringLiteral("zones"), std::move(zones));
        result.insert(QStringLiteral("tileCount"), tiles.size());
        result.insert(QStringLiteral("vertical"), stripAxisForScreen(screenId).isVertical());
        return result;
    }

    return result;
}

QVariantMap ScrollEngine::describeContextOsd(const QString& screenId, const QString& payload) const
{
    return {
        {QStringLiteral("modeId"), modeId()},
        {QStringLiteral("screenId"), screenId},
        {QStringLiteral("kind"), QStringLiteral("strip")},
        {QStringLiteral("id"), formatActiveLayoutId(payload)},
        {QStringLiteral("title"), QStringLiteral("Scrolling")},
        {QStringLiteral("vertical"), stripAxisForScreen(screenId).isVertical()},
        {QStringLiteral("columnCount"), columnCount(screenId)},
    };
}

QVariantMap ScrollEngine::handoffMetadata(const QString& windowId) const
{
    const QString screenId = screenForTrackedWindow(windowId);
    return {
        {QStringLiteral("modeId"), modeId()},
        {QStringLiteral("engineId"), engineId()},
        {QStringLiteral("screenId"), screenId},
        {QStringLiteral("tracked"), isWindowTracked(windowId)},
        {QStringLiteral("tiled"), isWindowTiled(windowId)},
        {QStringLiteral("floating"), isWindowFloatingInScroll(windowId)},
        {QStringLiteral("maximizedToEdges"), isMaximizedToEdges(windowId)},
        {QStringLiteral("slotIndex"), screenId.isEmpty() ? -1 : columnIndexForWindow(screenId, windowId)},
    };
}

QVariantMap ScrollEngine::invokeModeAction(const QString& actionId, const QVariantMap& params)
{
    const QString screenId = params.value(QStringLiteral("screenId")).toString();
    const int delta = params.value(QStringLiteral("delta"), 1).toInt();
    if (!screenId.isEmpty()) {
        setActiveScreenHint(screenId);
    }

    if (actionId == QLatin1String("focusColumnByDelta")) {
        focusColumnByDelta(delta, screenId);
        return {{QStringLiteral("handled"), true}};
    }
    if (actionId == QLatin1String("moveColumnByDelta")) {
        moveColumnByDelta(delta, screenId);
        return {{QStringLiteral("handled"), true}};
    }
    if (actionId == QLatin1String("focusWindowByCrossDelta")) {
        focusWindowByCrossDelta(delta, screenId);
        return {{QStringLiteral("handled"), true}};
    }
    if (actionId == QLatin1String("cycleTab")) {
        cycleTab(delta, screenId);
        return {{QStringLiteral("handled"), true}};
    }
    if (actionId == QLatin1String("consumeOrExpelWindow")) {
        consumeOrExpelWindow(delta, screenId);
        return {{QStringLiteral("handled"), true}};
    }
    if (actionId == QLatin1String("swapColumnByDelta")) {
        swapColumnByDelta(delta, screenId);
        return {{QStringLiteral("handled"), true}};
    }
    if (actionId == QLatin1String("focusColumnFirst")) {
        focusColumnFirst(screenId);
        return {{QStringLiteral("handled"), true}};
    }
    if (actionId == QLatin1String("focusColumnLast")) {
        focusColumnLast(screenId);
        return {{QStringLiteral("handled"), true}};
    }
    if (actionId == QLatin1String("cycleColumnPresetWidth")) {
        cycleColumnPresetWidth(delta, screenId);
        return {{QStringLiteral("handled"), true}};
    }
    if (actionId == QLatin1String("toggleMaximizeColumn")) {
        toggleMaximizeColumn(screenId);
        return {{QStringLiteral("handled"), true}};
    }
    if (actionId == QLatin1String("centerColumn")) {
        centerColumn(screenId);
        return {{QStringLiteral("handled"), true}};
    }
    if (actionId == QLatin1String("toggleColumnTabbed")) {
        toggleColumnTabbed(screenId);
        return {{QStringLiteral("handled"), true}};
    }
    if (actionId == QLatin1String("toggleMaximizeToEdges")) {
        toggleMaximizeToEdges(screenId);
        return {{QStringLiteral("handled"), true}};
    }
    return {{QStringLiteral("handled"), false}};
}

QVariantMap ScrollEngine::queryModeState(const QString& screenId) const
{
    QVariantMap state = IPlacementEngine::queryModeState(screenId);
    state.insert(QStringLiteral("columnCount"), columnCount(screenId));
    state.insert(QStringLiteral("verticalAxis"), stripAxisForScreen(screenId).isVertical());
    if (const auto* s = stateForScreen(screenId)) {
        state.insert(QStringLiteral("tiledWindowCount"), s->tiledWindowCount());
        state.insert(QStringLiteral("floatingWindowCount"), s->floatingWindows().size());
    }
    return state;
}

bool ScrollEngine::isWindowFloating(const QString& windowId) const
{
    return isWindowFloatingInScroll(windowId);
}

QStringList ScrollEngine::floatingWindows() const
{
    return allFloatingWindows();
}

int ScrollEngine::handoffSlotIndex(const QString& screenId, const QString& windowId) const
{
    return columnIndexForWindow(screenId, windowId);
}

} // namespace PhosphorScrollEngine
