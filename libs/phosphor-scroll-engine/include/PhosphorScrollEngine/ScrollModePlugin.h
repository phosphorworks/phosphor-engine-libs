// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorscrollengine_export.h"

#include <PhosphorEngine/IPlacementModePlugin.h>

namespace PhosphorScrollEngine {

/// Built-in placement mode plugin for scrolling window strips.
class PHOSPHORSCROLLENGINE_EXPORT ScrollModePlugin final : public PhosphorEngine::IPlacementModePlugin
{
public:
    ScrollModePlugin() = default;
    ~ScrollModePlugin() override = default;

    [[nodiscard]] PhosphorEngine::PlacementModeDescriptor descriptor() const override;

    [[nodiscard]] std::unique_ptr<PhosphorEngine::PlacementEngineBase>
    createEngine(const PhosphorEngine::PlacementModeServices& services, QObject* parent = nullptr) const override;
};

} // namespace PhosphorScrollEngine
