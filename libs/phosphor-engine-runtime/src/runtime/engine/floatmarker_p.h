// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorEngine/PlacementEngineBase.h>
#include <PhosphorScrollEngine/ScrollEngine.h>
#include <PhosphorTileEngine/AutotileEngine.h>

#include <QString>
#include <QStringList>

namespace PhosphorEngineRuntime {

/// The windows that float in the tiling engine @p engine on any desktop.
inline QStringList tileFloats(const PhosphorEngine::PlacementEngineBase& engine)
{
    const auto* const tile = qobject_cast<const PhosphorTileEngine::AutotileEngine*>(&engine);
    return tile ? tile->allFloatingWindows() : QStringList();
}

/// The windows that float in the scrolling engine @p engine on any desktop.
inline QStringList scrollFloats(const PhosphorEngine::PlacementEngineBase& engine)
{
    const auto* const scroll = qobject_cast<const PhosphorScrollEngine::ScrollEngine*>(&engine);
    return scroll ? scroll->allFloatingWindows() : QStringList();
}

/// End the note that @p engine floated the window. The note is per window, so it stays while the window floats in one
/// of @p floats, the floating windows of the engine on all desktops.
inline void clearFloatMarker(PhosphorEngine::IPlacementEngine& engine, const QStringList& floats,
                             const QString& windowId)
{
    if (!floats.contains(windowId)) {
        engine.clearModeSpecificFloatMarker(windowId);
    }
}

} // namespace PhosphorEngineRuntime
