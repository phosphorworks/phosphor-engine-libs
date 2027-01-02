// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorengine_export.h"

#include <PhosphorLayoutApi/GapKeys.h>

#include <QHash>
#include <QJsonObject>
#include <QLatin1String>
#include <QMetaType>
#include <QRect>
#include <QString>
#include <QVariantMap>

#include <limits>

namespace PhosphorEngine {

/// Auto-tiling contract defaults shared between tiling algorithms, config, and
/// placement engine hosts.
namespace AutotileDefaults {
constexpr qreal DefaultSplitRatio = 0.5;
constexpr int DefaultMasterCount = 1;
constexpr int DefaultMaxWindows = 5;
inline constexpr QLatin1String DefaultAlgorithmId{"bsp"};
inline constexpr QLatin1String NoTilingAlgorithm{"none"};
constexpr qreal DefaultSplitRatioStep = 0.05;
constexpr qreal MinSplitRatioStep = 0.01;
constexpr qreal MaxSplitRatioStep = 0.25;

constexpr qreal MinSplitRatio = 0.1;
constexpr qreal MaxSplitRatio = 0.9;
constexpr int MinMasterCount = 1;
constexpr int MaxMasterCount = 5;
constexpr int DefaultInnerGap = 8;
constexpr int DefaultOuterGap = 8;
constexpr int MinGap = 0;
constexpr int MaxGap = 200;
constexpr int MinMaxWindows = 1;
constexpr int MaxMaxWindows = 12;
constexpr int UnlimitedMaxWindowsSentinel = std::numeric_limits<int>::max() / 2;
constexpr int MinInsertPosition = 0;
constexpr int MaxInsertPosition = 2;
constexpr int MinOverflowBehavior = 0;
constexpr int MaxOverflowBehavior = 4;

/// Returns true if typeId is a numeric QMetaType (Double, Float, Int, UInt, LongLong, ULongLong).
constexpr bool isNumericMetaType(int typeId)
{
    return typeId == QMetaType::Double || typeId == QMetaType::Float || typeId == QMetaType::Int
        || typeId == QMetaType::UInt || typeId == QMetaType::LongLong || typeId == QMetaType::ULongLong;
}
} // namespace AutotileDefaults

/// JSON keys for autotile configuration serialization.
namespace AutotileJsonKeys {
inline constexpr QLatin1String MasterCount{"masterCount"};
inline constexpr QLatin1String SplitRatio{"splitRatio"};
inline constexpr QLatin1String SplitRatioStep{"splitRatioStep"};
inline constexpr QLatin1String CustomParams{"customParams"};

inline constexpr QLatin1String PerAlgorithmSettings{"perAlgorithmSettings"};
inline constexpr QLatin1String AlgorithmId{"algorithmId"};
inline constexpr QLatin1String InnerGap{"innerGap"};
inline constexpr QLatin1String OuterGap{"outerGap"};

using PhosphorLayout::GapKeys::OuterGapBottom;
using PhosphorLayout::GapKeys::OuterGapLeft;
using PhosphorLayout::GapKeys::OuterGapRight;
using PhosphorLayout::GapKeys::OuterGapTop;
using PhosphorLayout::GapKeys::UsePerSideOuterGap;

inline constexpr QLatin1String SmartGaps{"smartGaps"};
inline constexpr QLatin1String FocusNewWindows{"focusNewWindows"};
inline constexpr QLatin1String FocusFollowsMouse{"focusFollowsMouse"};
inline constexpr QLatin1String InsertPosition{"insertPosition"};
inline constexpr QLatin1String RespectMinimumSize{"respectMinimumSize"};
inline constexpr QLatin1String MaxWindows{"maxWindows"};
inline constexpr QLatin1String OverflowBehavior{"overflowBehavior"};
inline constexpr QLatin1String SingleWindowAspect{"singleWindowAspect"};
} // namespace AutotileJsonKeys

/// JSON value strings paired with AutotileJsonKeys.
namespace AutotileJsonValues {
inline constexpr QLatin1String OverflowFloat{"float"};
inline constexpr QLatin1String OverflowUnlimited{"unlimited"};
inline constexpr QLatin1String OverflowNextScreen{"nextScreen"};
inline constexpr QLatin1String OverflowNextDesktop{"nextDesktop"};
inline constexpr QLatin1String OverflowNextScreenThenDesktop{"nextScreenThenDesktop"};

inline constexpr QLatin1String InsertEnd{"end"};
inline constexpr QLatin1String InsertAfterFocused{"afterFocused"};
inline constexpr QLatin1String InsertAsMaster{"asMaster"};
} // namespace AutotileJsonValues

enum class AutotileOverflowBehavior {
    Float = 0,
    Unlimited = 1,
    NextScreen = 2,
    NextDesktop = 3,
    NextScreenThenDesktop = 4
};

enum class AutotileInsertPosition {
    End = 0,
    AfterFocused = 1,
    AsMaster = 2
};

enum class AutotileDragBehavior {
    Float = 0,
    Reorder = 1
};

/// The shape a lone tiled window takes on an area wider than it.
enum class AutotileSingleWindowAspect {
    Fill = 0, ///< the window fills the area
    Widescreen = 1, ///< at most 16:9
    Ultrawide = 2, ///< at most 21:9
};

constexpr int MinSingleWindowAspect = 0;
constexpr int MaxSingleWindowAspect = 2;

/// The width-to-height ratio @p aspect allows, or 0 for Fill.
constexpr qreal singleWindowAspectRatio(AutotileSingleWindowAspect aspect)
{
    switch (aspect) {
    case AutotileSingleWindowAspect::Widescreen:
        return 16.0 / 9.0;
    case AutotileSingleWindowAspect::Ultrawide:
        return 21.0 / 9.0;
    case AutotileSingleWindowAspect::Fill:
        break;
    }
    return 0.0;
}

/// The rect a lone window takes in @p area under @p aspect: @p area itself
/// when the limit is Fill or the area is no wider than the limit, else the
/// widest rect of that ratio at the full height of @p area, centered on it.
inline QRect fitSingleWindow(const QRect& area, AutotileSingleWindowAspect aspect)
{
    const qreal ratio = singleWindowAspectRatio(aspect);
    if (ratio <= 0.0 || area.height() <= 0) {
        return area;
    }
    const int width = static_cast<int>(area.height() * ratio);
    if (width <= 0 || width >= area.width()) {
        return area;
    }
    return QRect(area.x() + (area.width() - width) / 2, area.y(), width, area.height());
}

/**
 * @brief Per-algorithm saved settings (split ratio, master count, max windows)
 *
 * Saved when switching away from an algorithm, restored when switching back,
 * so each algorithm keeps its own tuning.
 */
struct AlgorithmSettings
{
    qreal splitRatio = AutotileDefaults::DefaultSplitRatio;
    int masterCount = AutotileDefaults::DefaultMasterCount;
    int maxWindows = AutotileDefaults::DefaultMaxWindows;
    QVariantMap customParams; ///< Algorithm-declared custom parameter values

    bool operator==(const AlgorithmSettings& other) const
    {
        if (masterCount != other.masterCount || maxWindows != other.maxWindows
            || !qFuzzyCompare(1.0 + splitRatio, 1.0 + other.splitRatio)) {
            return false;
        }
        if (customParams.size() != other.customParams.size()) {
            return false;
        }
        for (auto it = customParams.constBegin(); it != customParams.constEnd(); ++it) {
            auto oit = other.customParams.constFind(it.key());
            if (oit == other.customParams.constEnd()) {
                return false;
            }
            const QVariant& a = it.value();
            const QVariant& b = oit.value();
            const bool aNumeric = AutotileDefaults::isNumericMetaType(a.typeId());
            const bool bNumeric = AutotileDefaults::isNumericMetaType(b.typeId());
            const bool aBool = a.typeId() == QMetaType::Bool;
            const bool bBool = b.typeId() == QMetaType::Bool;
            if (aNumeric && bNumeric) {
                if (!qFuzzyCompare(1.0 + a.toDouble(), 1.0 + b.toDouble())) {
                    return false;
                }
            } else if (aBool && bBool) {
                if (a.toBool() != b.toBool()) {
                    return false;
                }
            } else if (a != b) {
                return false;
            }
        }
        return true;
    }
};

/// The settings that give the split ratio and the master count to the algorithms.
struct TuningSettings
{
    qreal splitRatio;
    int masterCount;
    int maxWindows;
    QHash<QString, AlgorithmSettings> perAlgorithm;
    /// The default ratio of each algorithm. A script that the user edits can bring another one.
    QHash<QString, qreal> defaultRatios;
    /// The algorithm that the user set as the default one. The engine can run another one in its place.
    QString defaultAlgorithm;
};

/**
 * @brief Configuration for autotiling behavior
 *
 * Value type holding all user-configurable options for automatic window tiling.
 */
struct PHOSPHORENGINE_EXPORT AutotileConfig
{
    QString algorithmId = AutotileDefaults::DefaultAlgorithmId;

    qreal splitRatio = AutotileDefaults::DefaultSplitRatio;
    qreal splitRatioStep = AutotileDefaults::DefaultSplitRatioStep;
    int masterCount = AutotileDefaults::DefaultMasterCount;

    QHash<QString, AlgorithmSettings> savedAlgorithmSettings;

    static QHash<QString, AlgorithmSettings> perAlgoFromVariantMap(const QVariantMap& map);
    static QVariantMap perAlgoToVariantMap(const QHash<QString, AlgorithmSettings>& hash);

    int innerGap = AutotileDefaults::DefaultInnerGap;
    int outerGap = AutotileDefaults::DefaultOuterGap;
    bool usePerSideOuterGap = false;
    int outerGapTop = AutotileDefaults::DefaultOuterGap;
    int outerGapBottom = AutotileDefaults::DefaultOuterGap;
    int outerGapLeft = AutotileDefaults::DefaultOuterGap;
    int outerGapRight = AutotileDefaults::DefaultOuterGap;

    using InsertPosition = AutotileInsertPosition;
    InsertPosition insertPosition = InsertPosition::End;

    bool focusFollowsMouse = false;
    bool focusNewWindows = true;
    bool smartGaps = true;
    AutotileSingleWindowAspect singleWindowAspect = AutotileSingleWindowAspect::Fill;
    bool respectMinimumSize = true;

    int maxWindows = AutotileDefaults::DefaultMaxWindows;
    AutotileOverflowBehavior overflowBehavior = AutotileOverflowBehavior::Float;

    bool operator==(const AutotileConfig& other) const;
    bool operator!=(const AutotileConfig& other) const;

    QJsonObject toJson() const;
    static AutotileConfig fromJson(const QJsonObject& json);
    static AutotileConfig defaults();
};

} // namespace PhosphorEngine

Q_DECLARE_METATYPE(PhosphorEngine::AutotileConfig)
Q_DECLARE_METATYPE(PhosphorEngine::AutotileConfig::InsertPosition)
