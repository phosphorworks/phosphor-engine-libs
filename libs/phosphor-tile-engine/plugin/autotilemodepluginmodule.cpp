// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "autotilemodepluginmodule.h"

namespace PhosphorTileEngine {

AutotileModePluginModule::AutotileModePluginModule(QObject* parent)
    : QObject(parent)
{
}

PhosphorEngine::PlacementModeDescriptor AutotileModePluginModule::descriptor() const
{
    return m_inner.descriptor();
}

void AutotileModePluginModule::registerRuleActions(PhosphorRules::ActionRegistry& registry) const
{
    m_inner.registerRuleActions(registry);
}

void AutotileModePluginModule::registerShortcuts(PhosphorEngine::ShortcutCatalogBuilder& builder) const
{
    m_inner.registerShortcuts(builder);
}

std::unique_ptr<PhosphorEngine::PlacementEngineBase>
AutotileModePluginModule::createEngine(const PhosphorEngine::PlacementModeServices& services, QObject* parent) const
{
    return m_inner.createEngine(services, parent);
}

} // namespace PhosphorTileEngine
