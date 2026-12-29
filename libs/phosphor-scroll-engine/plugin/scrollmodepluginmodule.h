// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorEngine/IPlacementModePlugin.h>
#include <PhosphorScrollEngine/ScrollModePlugin.h>

#include <QObject>

namespace PhosphorScrollEngine {

class ScrollModePluginModule final : public QObject, public PhosphorEngine::IPlacementModePlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID PhosphorEnginePlacementModePlugin_iid FILE "scrolling-mode.json")
    Q_INTERFACES(PhosphorEngine::IPlacementModePlugin)

public:
    explicit ScrollModePluginModule(QObject* parent = nullptr);
    ~ScrollModePluginModule() override = default;

    [[nodiscard]] PhosphorEngine::PlacementModeDescriptor descriptor() const override;
    void registerRuleActions(PhosphorRules::ActionRegistry& registry) const override;
    void registerShortcuts(PhosphorEngine::ShortcutCatalogBuilder& builder) const override;
    [[nodiscard]] std::unique_ptr<PhosphorEngine::PlacementEngineBase>
    createEngine(const PhosphorEngine::PlacementModeServices& services, QObject* parent = nullptr) const override;

private:
    ScrollModePlugin m_inner;
};

} // namespace PhosphorScrollEngine
