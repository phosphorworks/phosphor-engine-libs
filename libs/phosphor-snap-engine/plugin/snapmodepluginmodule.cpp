// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "snapmodepluginmodule.h"

namespace PhosphorSnapEngine {

SnapModePluginModule::SnapModePluginModule(QObject* parent)
    : QObject(parent)
{
}

PhosphorEngine::PlacementModeDescriptor SnapModePluginModule::descriptor() const
{
    return m_inner.descriptor();
}

void SnapModePluginModule::registerRuleActions(PhosphorRules::ActionRegistry& registry) const
{
    m_inner.registerRuleActions(registry);
}

void SnapModePluginModule::registerShortcuts(PhosphorEngine::ShortcutCatalogBuilder& builder) const
{
    m_inner.registerShortcuts(builder);
}

std::unique_ptr<PhosphorEngine::PlacementEngineBase>
SnapModePluginModule::createEngine(const PhosphorEngine::PlacementModeServices& services, QObject* parent) const
{
    return m_inner.createEngine(services, parent);
}

} // namespace PhosphorSnapEngine
