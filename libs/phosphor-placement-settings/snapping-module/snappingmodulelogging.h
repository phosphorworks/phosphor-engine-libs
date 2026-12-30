// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QCoreApplication>
#include <QLoggingCategory>
#include <QString>

namespace PhosphorPlacementSnapping {

Q_DECLARE_LOGGING_CATEGORY(lcSnappingModule)

inline QString snappingTr(const char* sourceText, const char* disambiguation = nullptr, int n = -1)
{
    return QCoreApplication::translate("PhosphorPlacementSnapping", sourceText, disambiguation, n);
}

inline QString scopedSnappingPageId(const QString& localId)
{
    return QStringLiteral("placement-snapping:") + localId;
}

} // namespace PhosphorPlacementSnapping
