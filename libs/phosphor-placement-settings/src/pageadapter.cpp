// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "pageadapter.h"

namespace PhosphorPlacementSettings {

PageAdapter::PageAdapter(QString id, QObject* parent)
    : PhosphorControl::PageController(std::move(id), parent)
{
}

PageAdapter::~PageAdapter() = default;

bool PageAdapter::isDirty() const
{
    // Dirty tracking is global in the module. SettingsSession::needsSave
    // flows through SettingsStagingDomain (see settingsstagingdomain.h),
    // which is registered alongside these adapters on the same
    // ApplicationController. Adapter pages stay clean so the global dirty
    // flag is the sole signal driving the footer.
    return false;
}

void PageAdapter::apply()
{
}

void PageAdapter::discard()
{
}

} // namespace PhosphorPlacementSettings
