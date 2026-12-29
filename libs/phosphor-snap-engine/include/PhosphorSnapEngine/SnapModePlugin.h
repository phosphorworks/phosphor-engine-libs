// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorsnapengine_export.h"

#include <PhosphorEngine/IPlacementModePlugin.h>

namespace PhosphorSnapEngine {

/// Built-in placement mode plugin for zone-based snapping.
class PHOSPHORSNAPENGINE_EXPORT SnapModePlugin final : public PhosphorEngine::IPlacementModePlugin
{
public:
    SnapModePlugin() = default;
    ~SnapModePlugin() override = default;

    [[nodiscard]] PhosphorEngine::PlacementModeDescriptor descriptor() const override;

    [[nodiscard]] std::unique_ptr<PhosphorEngine::PlacementEngineBase>
    createEngine(const PhosphorEngine::PlacementModeServices& services, QObject* parent = nullptr) const override;
};

} // namespace PhosphorSnapEngine
