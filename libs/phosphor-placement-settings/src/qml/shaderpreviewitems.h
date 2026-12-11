// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorRendering/ShaderEffect.h>

#include <qqmlintegration.h>

namespace PhosphorPlacementSettings {

// The shader item of the rendering library, under two names for the live
// previews of the module: the animation preview drives its iTime as a leg of
// a transition does, and the pointer preview runs a pack over a stage. Both
// names are the one C++ type.

struct AnimationShaderItemForeign
{
    Q_GADGET
    QML_FOREIGN(PhosphorRendering::ShaderEffect)
    QML_NAMED_ELEMENT(AnimationShaderItem)
};

struct PointerShaderItemForeign
{
    Q_GADGET
    QML_FOREIGN(PhosphorRendering::ShaderEffect)
    QML_NAMED_ELEMENT(PointerShaderItem)
};

} // namespace PhosphorPlacementSettings
