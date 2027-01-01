// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorEngine/StripAxis.h>

#include <QRect>
#include <QRectF>
#include <QString>
#include <QVector>

#include <optional>

namespace PhosphorEngine {

/// Per-screen override-map keys for ScrollEngineBase::applyPerScreenConfig.
/// Both sides of the daemon↔engine seam MUST use these accessors so a raw
/// string literal cannot drift across libraries.
namespace ScrollPerScreenKeys {
inline QString centerFocusedColumn()
{
    return QStringLiteral("CenterFocusedColumn");
}
inline QString stripAxis()
{
    return QStringLiteral("StripAxis");
}
inline QString defaultColumnWidth()
{
    return QStringLiteral("DefaultColumnWidth");
}
inline QString defaultColumnDisplay()
{
    return QStringLiteral("DefaultColumnDisplay");
}
inline QString defaultColumnWidthKind()
{
    return QStringLiteral("DefaultColumnWidthKind");
}
inline QString defaultColumnWidthValue()
{
    return QStringLiteral("DefaultColumnWidthValue");
}
inline QString defaultColumnWidthPresetIndex()
{
    return QStringLiteral("DefaultColumnWidthPresetIndex");
}
inline QString defaultWindowHeight()
{
    return QStringLiteral("DefaultWindowHeight");
}
inline QString defaultWindowHeightKind()
{
    return QStringLiteral("DefaultWindowHeightKind");
}
inline QString defaultWindowHeightValue()
{
    return QStringLiteral("DefaultWindowHeightValue");
}
inline QString defaultWindowHeightPresetIndex()
{
    return QStringLiteral("DefaultWindowHeightPresetIndex");
}
inline QString insertPosition()
{
    return QStringLiteral("InsertPosition");
}
inline QString alwaysCenterSingleColumn()
{
    return QStringLiteral("AlwaysCenterSingleColumn");
}
inline QString centerShortColumns()
{
    return QStringLiteral("CenterShortColumns");
}
inline QString respectMinimumSize()
{
    return QStringLiteral("RespectMinimumSize");
}
inline QString cropStraddlers()
{
    return QStringLiteral("CropStraddlers");
}
inline QString focusNewWindows()
{
    return QStringLiteral("FocusNewWindows");
}
inline QString smartGaps()
{
    return QStringLiteral("SmartGaps");
}
inline QString dropSideLinks()
{
    return QStringLiteral("DropSideLinks");
}
inline QString stickyWindowHandling()
{
    return QStringLiteral("StickyWindowHandling");
}
inline QString tabIndicatorEnabled()
{
    return QStringLiteral("TabIndicatorEnabled");
}
inline QString tabIndicatorHideWhenSingleTab()
{
    return QStringLiteral("TabIndicatorHideWhenSingleTab");
}
inline QString tabIndicatorPlaceWithinColumn()
{
    return QStringLiteral("TabIndicatorPlaceWithinColumn");
}
inline QString tabIndicatorGap()
{
    return QStringLiteral("TabIndicatorGap");
}
inline QString tabIndicatorWidth()
{
    return QStringLiteral("TabIndicatorWidth");
}
inline QString tabIndicatorLengthProportion()
{
    return QStringLiteral("TabIndicatorLengthProportion");
}
inline QString tabIndicatorPosition()
{
    return QStringLiteral("TabIndicatorPosition");
}
inline QString presetColumnWidths()
{
    return QStringLiteral("PresetColumnWidths");
}
inline QString presetWindowHeights()
{
    return QStringLiteral("PresetWindowHeights");
}
inline QString templateColumns()
{
    return QStringLiteral("TemplateColumns");
}
inline QString templateColumnWidth()
{
    return QStringLiteral("width");
}
inline QString templateColumnDisplay()
{
    return QStringLiteral("display");
}
} // namespace ScrollPerScreenKeys

/// Narrowest column width accepted as a proportion of the work area.
inline constexpr qreal MinColumnWidthFraction = 0.05;

/// Shortest tile height accepted as a proportion of the work area.
inline constexpr qreal MinWindowHeightFraction = 0.05;

/// Persistent view-centering policy for the focused column. Wire/config
/// encoding is the int value; append only.
enum class CenterFocusedColumn : int {
    Never = 0,
    Always = 1,
    OnOverflow = 2,
};

/// How a column presents its tiles.
enum class ColumnDisplay : int {
    Normal = 0,
    Tabbed = 1,
};

/// How far a screen has worked through its context template's seed blueprint.
struct ScrollBlueprintProgress
{
    int total = 0;
    int used = 0;

    bool operator==(const ScrollBlueprintProgress&) const = default;
};

/// Which side of the column the tab indicator runs along.
enum class TabIndicatorPosition : int {
    Left = 0,
    Right = 1,
    Top = 2,
    Bottom = 3,
};

/// True when @p position puts the indicator on a vertical edge.
inline bool isVerticalTabIndicator(TabIndicatorPosition position)
{
    return position == TabIndicatorPosition::Left || position == TabIndicatorPosition::Right;
}

/// Geometry inputs of the tab indicator that affect resolved rects.
struct TabIndicatorParams
{
    bool enabled = true;
    bool hideWhenSingleTab = false;
    bool placeWithinColumn = false;
    int gap = 5;
    int width = 4;
    qreal lengthProportion = 0.5;
    TabIndicatorPosition position = TabIndicatorPosition::Left;

    int reservedThickness(int tileCount) const
    {
        if (!placeWithinColumn || !resolvesFor(tileCount)) {
            return 0;
        }
        return qMax(0, qMax(1, width) + gap);
    }

    bool resolvesFor(int tileCount) const
    {
        return enabled && tileCount > 0 && !(hideWhenSingleTab && tileCount <= 1);
    }

    QRect contentRectFor(const QRect& columnRect, int tileCount) const
    {
        const int reserved = reservedThickness(tileCount);
        if (reserved <= 0) {
            return columnRect;
        }
        QRect content = columnRect;
        switch (position) {
        case TabIndicatorPosition::Left:
            content.setX(columnRect.x() + reserved);
            break;
        case TabIndicatorPosition::Right:
            content.setWidth(columnRect.width() - reserved);
            break;
        case TabIndicatorPosition::Top:
            content.setY(columnRect.y() + reserved);
            break;
        case TabIndicatorPosition::Bottom:
            content.setHeight(columnRect.height() - reserved);
            break;
        }
        return content.isValid() ? content : columnRect;
    }

    QRect indicatorRectFor(const QRect& columnRect, int tileCount) const
    {
        if (!resolvesFor(tileCount)) {
            return QRect();
        }
        const int thickness = qMax(1, width);
        const bool vertical = isVerticalTabIndicator(position);
        const int axisExtent = vertical ? columnRect.height() : columnRect.width();
        if (axisExtent <= 0) {
            return QRect();
        }
        const int length = qBound(1, qRound(axisExtent * lengthProportion), axisExtent);
        const int longOffset = (axisExtent - length) / 2;
        const int outward = placeWithinColumn ? -qMax(0, -(thickness + gap)) : (gap + thickness);
        switch (position) {
        case TabIndicatorPosition::Left:
            return QRect(columnRect.x() - outward, columnRect.y() + longOffset, thickness, length);
        case TabIndicatorPosition::Right:
            return QRect(columnRect.x() + columnRect.width() - thickness + outward, columnRect.y() + longOffset,
                         thickness, length);
        case TabIndicatorPosition::Top:
            return QRect(columnRect.x() + longOffset, columnRect.y() - outward, length, thickness);
        case TabIndicatorPosition::Bottom:
            break;
        }
        return QRect(columnRect.x() + longOffset, columnRect.y() + columnRect.height() - thickness + outward, length,
                     thickness);
    }
};

/// Wire vocabulary of the default column-width kind setting.
enum class DefaultWidthKind : int {
    Proportion = 0,
    Fixed = 1,
    ClientDecides = 2,
    Preset = 3,
};

/// Wire vocabulary of the default window-height kind setting.
enum class DefaultHeightKind : int {
    Auto = 0,
    Fixed = 1,
    Preset = 2,
    ClientDecides = 3,
};

/// Where a fresh-opened window's new column enters the strip.
enum class ScrollInsertPosition : int {
    RightOfActive = 0,
    LeftOfActive = 1,
    First = 2,
    Last = 3,
    IntoActiveColumn = 4,
};

/// Column width intent stored by a scrolling strip.
struct ColumnWidth
{
    enum Kind : int {
        Proportion = 0,
        Fixed = 1,
        Preset = 2,
    };

    Kind kind = Proportion;
    qreal proportion = 0.5;
    int fixedPx = 0;
    qreal presetFraction = 0.5;

    static constexpr ColumnWidth makeProportion(qreal p)
    {
        ColumnWidth w;
        w.kind = Proportion;
        w.proportion = p;
        return w;
    }
    static constexpr ColumnWidth makeFixed(int px)
    {
        ColumnWidth w;
        w.kind = Fixed;
        w.fixedPx = px;
        return w;
    }
    static constexpr ColumnWidth makePreset(qreal fraction)
    {
        ColumnWidth w;
        w.kind = Preset;
        w.presetFraction = fraction;
        return w;
    }

    bool operator==(const ColumnWidth& other) const
    {
        if (kind != other.kind) {
            return false;
        }
        switch (kind) {
        case Proportion:
            return qFuzzyCompare(proportion, other.proportion);
        case Fixed:
            return fixedPx == other.fixedPx;
        case Preset:
            return qFuzzyCompare(presetFraction, other.presetFraction);
        }
        return false;
    }
};

/// Tile height intent within a column.
struct WindowHeight
{
    enum Kind : int {
        Auto = 0,
        Fixed = 1,
        Preset = 2,
    };

    Kind kind = Auto;
    qreal weight = 1.0;
    int fixedPx = 0;
    qreal presetFraction = 0.5;

    static constexpr WindowHeight makeAuto(qreal w = 1.0)
    {
        WindowHeight h;
        h.kind = Auto;
        h.weight = w;
        return h;
    }
    static constexpr WindowHeight makeFixed(int px)
    {
        WindowHeight h;
        h.kind = Fixed;
        h.fixedPx = px;
        return h;
    }
    static constexpr WindowHeight makePreset(qreal fraction)
    {
        WindowHeight h;
        h.kind = Preset;
        h.presetFraction = fraction;
        return h;
    }

    bool operator==(const WindowHeight& other) const
    {
        if (kind != other.kind) {
            return false;
        }
        switch (kind) {
        case Auto:
            return qFuzzyCompare(weight, other.weight);
        case Fixed:
            return fixedPx == other.fixedPx;
        case Preset:
            return qFuzzyCompare(presetFraction, other.presetFraction);
        }
        return false;
    }
};

/// Why ScrollEngineBase::focusedColumnWindows answered empty.
enum class FocusedColumnRefusal : quint8 {
    None,
    NotScrolling,
    NoColumn,
    FloatFocused,
};

/// Per-window open-behavior overrides resolved from window rules.
struct ScrollOpenParams
{
    std::optional<qreal> widthFraction;
    std::optional<qreal> heightFraction;
    std::optional<bool> tabbed;
    std::optional<bool> consume;
    std::optional<bool> link;
    std::optional<bool> maximized;
    std::optional<bool> focused;
    std::optional<QString> tabGroup;
};

/// One visible tile of a strip: the unit of the scroll zone-number space.
struct ScrollVisibleTile
{
    QString windowId;
    int columnIndex = -1;
    int zoneNumber = 0;
    QRect rect;
    int tabCount = 0;
    int activeTabIndex = -1;
    TabIndicatorPosition tabIndicatorPosition = TabIndicatorPosition::Left;
    qreal tabLengthProportion = 0.0;
    int linkId = 0;
    int tileNumber = 0;
    int tileCount = 0;
    int columnNumber = 0;
    int groupColumnNumber = 0;
};

/// A tile paired with its screen-normalized rect from one strip walk.
struct ScrollVisibleTileWithRect
{
    ScrollVisibleTile tile;
    QRectF relativeRect;
};

/// One tile of a strip snapshot for drag-popup renderers.
struct ScrollStripSnapshotTile
{
    QString windowId;
    QRectF relRect;
    bool minimized = false;
    bool hidden = false;
    bool activeTab = false;
};

/// One column of a strip snapshot in strip order.
struct ScrollStripSnapshotColumn
{
    bool tabbed = false;
    qreal widthFraction = 0.0;
    int linkId = 0;
    QVector<ScrollStripSnapshotTile> tiles;
};

/// Column-aware strip snapshot for drag-popup renderers.
struct ScrollStripSnapshot
{
    QVector<ScrollStripSnapshotColumn> columns;
    int activeColumnIndex = -1;
    bool valid = false;
};

/// One tile of a whole strip at its own place, on or off screen.
struct ScrollStripPlacedTile
{
    QString windowId;
    QRect rect;
    bool hidden = false;
    bool overflows = false;

    bool operator==(const ScrollStripPlacedTile&) const = default;
};

/// One tile of a strip model for whole-strip map renderers.
struct ScrollStripModelTile
{
    QString windowId;
    int crossPx = 0;
    bool minimized = false;
};

/// One column of a strip model in strip order.
struct ScrollStripModelColumn
{
    int index = -1;
    int stripPosPx = 0;
    int extentPx = 0;
    ColumnDisplay display = ColumnDisplay::Normal;
    int activeTile = 0;
    bool maximized = false;
    int linkId = 0;
    QVector<ScrollStripModelTile> tiles;
};

/// Whole strip model for one screen.
struct ScrollStripModel
{
    StripAxis axis = StripAxis::horizontal();
    int viewOffsetPx = 0;
    int viewportPx = 0;
    int stripExtentPx = 0;
    int activeColumn = -1;
    QVector<ScrollStripModelColumn> columns;
};

} // namespace PhosphorEngine
