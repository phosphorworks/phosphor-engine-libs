// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorEngine/IPlacementModePlugin.h>

#include <QObject>

class CapabilityFixturePlugin final : public QObject, public PhosphorEngine::IPlacementModePlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID PhosphorEnginePlacementModePlugin_iid FILE "capability-fixture.json")
    Q_INTERFACES(PhosphorEngine::IPlacementModePlugin)

public:
    explicit CapabilityFixturePlugin(QObject* parent = nullptr);
    ~CapabilityFixturePlugin() override = default;

    [[nodiscard]] PhosphorEngine::PlacementModeDescriptor descriptor() const override;
    [[nodiscard]] std::unique_ptr<PhosphorEngine::PlacementEngineBase>
    createEngine(const PhosphorEngine::PlacementModeServices& services, QObject* parent = nullptr) const override;
};
