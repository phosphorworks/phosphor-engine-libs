// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorScreens/VirtualScreen.h>

#include <QString>
#include <QVariantMap>

namespace PhosphorPlacementSettings::VirtualScreenUtils {

/// Convert a QVariantMap (from QML virtual screen editor) to a VirtualScreenDef.
/// Shared by the immediate-apply path of VirtualScreenStaging and StagingService's
/// persistence + D-Bus flush paths so both emit the same shape regardless of
/// which entry point the user hit.
PhosphorScreens::VirtualScreenDef variantMapToVirtualScreenDef(const QVariantMap& map, const QString& physicalScreenId,
                                                               int index);

} // namespace PhosphorPlacementSettings::VirtualScreenUtils
