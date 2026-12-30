// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QCoreApplication>
#include <QLoggingCategory>
#include <QString>

namespace PhosphorPlacementTiling {

Q_DECLARE_LOGGING_CATEGORY(lcTilingModule)

inline QString tilingTr(const char* sourceText, const char* disambiguation = nullptr, int n = -1)
{
    return QCoreApplication::translate("PhosphorPlacementTiling", sourceText, disambiguation, n);
}

inline QString scopedTilingPageId(const QString& localId)
{
    return QStringLiteral("placement-tiling:") + localId;
}

} // namespace PhosphorPlacementTiling
