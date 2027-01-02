// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorengineruntime_export.h"

namespace PhosphorEngineRuntime {

/// Register what each process needs before it reads the settings, the rules or
/// the shader packs of a host of this runtime:
///  - the folder of the surface packs (PhosphorSurfaceShaders::
///    setSurfacePackDataSubdir()) and of the overlay packs
///    (PhosphorZoneRendering::setOverlayPackDataSubdir()), each only when the
///    process named none. Both are in the data that the suite shares.
///  - the decoration surfaces (registerDecorationSurfaces()). Without them,
///    the settings drop each decoration at a path that they do not know.
///  - the rule actions and the match fields of placement.
///
/// PlacementControlSession calls it, so a settings program that only loads a
/// placement module calls nothing. A call after the first one is safe.
PHOSPHORENGINERUNTIME_EXPORT void registerEngineRuntime();

} // namespace PhosphorEngineRuntime
