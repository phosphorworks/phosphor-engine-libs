// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QLatin1String>

namespace PhosphorZones::LayoutSettingsKeys {

/// The appearance of each zone of a layout in layout-settings.json, by the ID of the zone. It is not `zones`, so it
/// has its own name in a merged document.
inline constexpr QLatin1String ZoneAppearanceMap{"zoneAppearance"};

} // namespace PhosphorZones::LayoutSettingsKeys
