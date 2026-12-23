// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorProtocol/ServiceConstants.h>

#include <algorithm>
#include <cmath>

namespace PhosphorEngine::SnapAssist {

/// The largest width of a window picture in snap assist, in logical pixels. The
/// engine runtime draws the picture (`thumb` in SnapAssistContent.qml), so
/// change the two together. A small zone shows smaller pictures.
inline constexpr int MaxThumbnailLogicalPx = 168;

/// The side of the square box, in device pixels, that a compositor captures a
/// snap-assist thumbnail into, for an output with @p outputScale. At most
/// PhosphorProtocol::Service::SnapAssistThumbnailMaxDimension, the largest
/// thumbnail that the engine runtime accepts.
inline int thumbnailBoxPx(double outputScale)
{
    // The clamp comes before the conversion, because the conversion of a double
    // that an int cannot hold is undefined.
    return int(std::min(std::ceil(MaxThumbnailLogicalPx * std::max(1.0, outputScale)),
                        double(PhosphorProtocol::Service::SnapAssistThumbnailMaxDimension)));
}

} // namespace PhosphorEngine::SnapAssist
