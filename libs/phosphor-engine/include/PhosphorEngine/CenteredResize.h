// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QVariantMap>
#include <QtGlobal>

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

namespace PhosphorEngine::CenteredResize {

/// The span along one axis in which an engine centers a window after a user
/// resize, in logical pixels. A window whose resize the engine centers is laid
/// out at low + (extent - size) / 2 with its size held between minSize and
/// extent. A window larger than the span is laid out at low. An invalid span
/// (extent 0) means that the engine does not center the window, so a resize
/// keeps the edge that the user did not drag.
struct Span
{
    int low = 0;
    int extent = 0;
    /// The axis of the span: false is horizontal (x and width), true is
    /// vertical (y and height).
    bool vertical = false;
    /// The smallest size that the engine gives the window along the span,
    /// for example the declared minimum of another window of its group, at
    /// most extent. 0 is no floor of the engine's own. The window's own
    /// minimum size applies too.
    int minSize = 0;

    bool isValid() const
    {
        return extent > 0;
    }

    bool operator==(const Span&) const = default;
};

/// The wire form of a Span, a map with the keys low, extent, minSize and
/// vertical. An invalid span is the empty map.
inline QVariantMap toVariantMap(const Span& span)
{
    if (!span.isValid()) {
        return {};
    }
    return {{QStringLiteral("low"), span.low},
            {QStringLiteral("extent"), span.extent},
            {QStringLiteral("minSize"), span.minSize},
            {QStringLiteral("vertical"), span.vertical}};
}

/// The Span of a map that toVariantMap wrote. A map with no low or no extent,
/// or with an extent below 1, reads as the invalid span. A missing minSize
/// reads as 0 and a missing vertical as false.
inline Span fromVariantMap(const QVariantMap& map)
{
    const auto low = map.constFind(QStringLiteral("low"));
    const auto extent = map.constFind(QStringLiteral("extent"));
    if (low == map.constEnd() || extent == map.constEnd()) {
        return {};
    }
    Span span;
    span.low = low->toInt();
    span.extent = std::max(0, extent->toInt());
    span.minSize = std::max(0, map.value(QStringLiteral("minSize")).toInt());
    span.vertical = map.value(QStringLiteral("vertical")).toBool();
    return span;
}

/// One side of a frame along the span's axis.
struct Extent
{
    int low = 0;
    int size = 0;

    bool operator==(const Extent&) const = default;
};

/// An edge counts as moved when it is further than this from where the resize
/// started, in logical pixels. A compositor keeps the edge that the user does
/// not drag at its start position exactly, so the tolerance only absorbs
/// floating-point noise.
inline constexpr double EdgeMoveTolerance = 0.01;

/// The extent of a window during a symmetric resize, along the span's axis.
///
/// A compositor's interactive resize moves the edge under the cursor and keeps
/// the other edge (@p steppedLow and @p steppedSize, from @p startLow and
/// @p startSize). When the user drags one edge, the answer moves the other
/// edge by the same distance in the other direction: the size changes by twice
/// the cursor distance, and the window is placed where the engine centers it
/// in @p span. So the window has the size and position during the drag that
/// the engine gives it after the release, and nothing moves at the release.
///
/// The size is held to @p span's extent, to the span's own minimum and to the
/// frame's @p minSize and @p maxSize (0 or less is no maximum). When a minimum
/// is larger than the span, the minimum wins, as the window cannot be smaller,
/// and the window is placed at the span's low edge, where the engine puts a
/// window that does not fit. At a limit the size stops changing while the
/// cursor goes on.
///
/// A drag of both edges or of neither, and an invalid span, have no symmetric
/// extent: the caller keeps the stepped extent as it is.
inline std::optional<Extent> symmetricExtent(double startLow, double startSize, double steppedLow, double steppedSize,
                                             double minSize, double maxSize, const Span& span)
{
    if (!span.isValid()) {
        return std::nullopt;
    }
    const double startHigh = startLow + startSize;
    const double steppedHigh = steppedLow + steppedSize;
    const bool lowMoved = std::abs(steppedLow - startLow) > EdgeMoveTolerance;
    const bool highMoved = std::abs(steppedHigh - startHigh) > EdgeMoveTolerance;
    if (lowMoved == highMoved) {
        return std::nullopt;
    }
    const double grownBy = lowMoved ? startLow - steppedLow : steppedHigh - startHigh;
    const double upper = maxSize > 0 ? std::min(maxSize, double(span.extent)) : double(span.extent);
    const double lower = std::max({1.0, minSize, double(span.minSize)});
    // Clamped as a double, before the conversion, so that a huge drag cannot
    // overflow the int.
    const double size = std::max(lower, std::min(startSize + 2.0 * grownBy, upper));
    const int whole = int(std::lround(std::min(size, double(std::numeric_limits<int>::max() / 2))));
    // The engine's own centering formula (integer division), so that the
    // relayout after the release puts the window at this low edge. A window
    // larger than the span starts at its low edge.
    return Extent{span.low + std::max(0, span.extent - whole) / 2, whole};
}

} // namespace PhosphorEngine::CenteredResize
