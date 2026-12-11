// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "fontstyles.h"

#include <QFontDatabase>

namespace PhosphorPlacementSettings {

QStringList FontStyles::fontStylesForFamily(const QString& family) const
{
    return QFontDatabase::styles(family);
}

int FontStyles::fontStyleWeight(const QString& family, const QString& style) const
{
    return QFontDatabase::weight(family, style);
}

bool FontStyles::fontStyleItalic(const QString& family, const QString& style) const
{
    return QFontDatabase::italic(family, style);
}

} // namespace PhosphorPlacementSettings
