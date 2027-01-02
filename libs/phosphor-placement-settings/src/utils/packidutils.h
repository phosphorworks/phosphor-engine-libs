// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QLatin1Char>
#include <QLatin1String>
#include <QString>

namespace PhosphorPlacementSettings {

/// Whether @p id can be the id of a shader pack: not too long, and with no
/// part of a path. It does not tell whether the pack is installed. An empty id
/// means "no pack" and is good.
inline bool isWellFormedPackId(const QString& id)
{
    return id.size() <= 256 && !id.contains(QLatin1Char('/')) && !id.contains(QLatin1Char('\\'))
        && !id.contains(QLatin1String("..")) && !id.contains(QLatin1Char('\0'));
}

} // namespace PhosphorPlacementSettings
