// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QCoreApplication>
#include <QLoggingCategory>
#include <QString>

namespace PhosphorPlacementScrolling {

Q_DECLARE_LOGGING_CATEGORY(lcScrollingModule)

inline QString scrollingTr(const char* sourceText, const char* disambiguation = nullptr, int n = -1)
{
    return QCoreApplication::translate("PhosphorPlacementScrolling", sourceText, disambiguation, n);
}

inline QString scopedScrollingPageId(const QString& localId)
{
    return QStringLiteral("placement-scrolling:") + localId;
}

} // namespace PhosphorPlacementScrolling
