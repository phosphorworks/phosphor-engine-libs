// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QVariantMap>

namespace PhosphorPlacementSettings {

/// The value bounds of the fields of the global motion Profile that have a row
/// of their own, from ConfigDefaults. See the definition for what the map
/// holds and why. Animations > General gives it as its `animationConstants`
/// part.
QVariantMap animationConstants();

} // namespace PhosphorPlacementSettings
