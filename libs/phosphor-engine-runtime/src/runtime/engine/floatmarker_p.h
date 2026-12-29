// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorEngine/IPlacementEngine.h>
#include <PhosphorEngine/PlacementEngineBase.h>

#include <QString>
#include <QStringList>

namespace PhosphorEngineRuntime {

/// The windows that float in @p engine on any desktop.
inline QStringList engineFloats(const PhosphorEngine::IPlacementEngine& engine)
{
    return engine.floatingWindows();
}

/// End the note that @p engine floated the window. The note is per window, so it
/// stays while the window floats in one of @p floats, the floating windows of
/// the engine on all desktops.
inline void clearFloatMarker(PhosphorEngine::IPlacementEngine& engine, const QStringList& floats,
                             const QString& windowId)
{
    if (!floats.contains(windowId)) {
        engine.clearModeSpecificFloatMarker(windowId);
    }
}

} // namespace PhosphorEngineRuntime
