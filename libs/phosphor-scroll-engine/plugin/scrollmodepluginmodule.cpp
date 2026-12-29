// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "scrollmodepluginmodule.h"

namespace PhosphorScrollEngine {

ScrollModePluginModule::ScrollModePluginModule(QObject* parent)
    : QObject(parent)
{
}

PhosphorEngine::PlacementModeDescriptor ScrollModePluginModule::descriptor() const
{
    return m_inner.descriptor();
}

void ScrollModePluginModule::registerRuleActions(PhosphorRules::ActionRegistry& registry) const
{
    m_inner.registerRuleActions(registry);
}

void ScrollModePluginModule::registerShortcuts(PhosphorEngine::ShortcutCatalogBuilder& builder) const
{
    m_inner.registerShortcuts(builder);
}

std::unique_ptr<PhosphorEngine::PlacementEngineBase>
ScrollModePluginModule::createEngine(const PhosphorEngine::PlacementModeServices& services, QObject* parent) const
{
    return m_inner.createEngine(services, parent);
}

} // namespace PhosphorScrollEngine
