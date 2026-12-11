// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "externaleditscope.h"
#include "services/pageregistry.h"

namespace PhosphorPlacementSettings {

ExternalEditScope::ExternalEditScope(PageRegistry& owner, const QString& page)
    : m_owner(owner)
{
    m_owner.beginExternalEdit(page);
}

ExternalEditScope::~ExternalEditScope()
{
    m_owner.endExternalEdit();
}

} // namespace PhosphorPlacementSettings
