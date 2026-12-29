// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorengine_export.h"

#include <PhosphorEngine/PlacementEngineBase.h>
#include <PhosphorEngine/PlacementModeDescriptor.h>
#include <PhosphorEngine/PlacementModeServices.h>

#include <QtCore/qtclasshelpermacros.h>
#include <QtPlugin>

#include <memory>

namespace PhosphorRules {
class ActionRegistry;
} // namespace PhosphorRules

namespace PhosphorEngine {

/// Plugin contract for built-in and dynamically loaded placement modes.
///
/// A loadable plugin implements this interface on its root QObject and declares
/// Q_PLUGIN_METADATA(IID PhosphorEnginePlacementModePlugin_iid ...). Built-in
/// modes implement the same interface and register directly into
/// PlacementModeRegistry.
class PHOSPHORENGINE_EXPORT IPlacementModePlugin
{
public:
    virtual ~IPlacementModePlugin() = default;
    Q_DISABLE_COPY_MOVE(IPlacementModePlugin)

    /// Static descriptor identifying the mode, its layout prefix, capabilities,
    /// drag model, shortcut scope, and overview actions.
    [[nodiscard]] virtual PlacementModeDescriptor descriptor() const = 0;

    /// Register any mode-specific rule actions with the shared rule registry.
    virtual void registerRuleActions(PhosphorRules::ActionRegistry& registry) const
    {
        Q_UNUSED(registry)
    }

    /// Contribute mode-specific shortcut specifications to the catalog builder.
    virtual void registerShortcuts(ShortcutCatalogBuilder& builder) const
    {
        Q_UNUSED(builder)
    }

    /// Create the runtime placement engine for this mode using host services.
    [[nodiscard]] virtual std::unique_ptr<PlacementEngineBase> createEngine(const PlacementModeServices& services,
                                                                            QObject* parent = nullptr) const = 0;

protected:
    IPlacementModePlugin() = default;
};

} // namespace PhosphorEngine

#define PhosphorEnginePlacementModePlugin_iid "org.phosphor_works.PlacementMode/1"
Q_DECLARE_INTERFACE(PhosphorEngine::IPlacementModePlugin, PhosphorEnginePlacementModePlugin_iid)
