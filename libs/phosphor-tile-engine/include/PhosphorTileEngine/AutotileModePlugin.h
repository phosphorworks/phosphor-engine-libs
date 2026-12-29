// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphortileengine_export.h"

#include <PhosphorEngine/IPlacementModePlugin.h>

namespace PhosphorTileEngine {

/// Built-in placement mode plugin for automatic window tiling.
class PHOSPHORTILEENGINE_EXPORT AutotileModePlugin final : public PhosphorEngine::IPlacementModePlugin
{
public:
    AutotileModePlugin() = default;
    ~AutotileModePlugin() override = default;

    [[nodiscard]] PhosphorEngine::PlacementModeDescriptor descriptor() const override;

    [[nodiscard]] std::unique_ptr<PhosphorEngine::PlacementEngineBase>
    createEngine(const PhosphorEngine::PlacementModeServices& services, QObject* parent = nullptr) const override;
};

} // namespace PhosphorTileEngine
