// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

// The page ids of the module. The module keys its own data on local ids
// ("general", "snapping-layouts"): the settings session, the PageRegistry of
// the module and pageOwnedConfigKeys. The host knows each page by its scoped
// id, the id of the module, a colon and the local id ("placement:general"),
// as ModuleContext::pageId makes it. Every page controller that the host
// registers as a page reports its scoped id, and every call that asks the
// application about a page (navigation, the current page, the page tree)
// passes the scoped id. A headless staging domain is not a page, and keeps
// its own bare id ("decoration-staging", "profiles-staging").

#include <QLatin1String>
#include <QString>

namespace PhosphorPlacementSettings {

/// The id of the control module, which is the scope of its page ids.
inline QLatin1String placementModuleId()
{
    return QLatin1String("placement");
}

/// The scoped id of the local page id @p localId. An empty id stays empty.
inline QString scopedPageId(const QString& localId)
{
    if (localId.isEmpty()) {
        return QString();
    }
    return QString(placementModuleId()) + QLatin1Char(':') + localId;
}

/// The local id of the scoped page id @p scopedId. Empty when @p scopedId is
/// not a page of this module: the page of another module, or an id with no
/// scope.
inline QString localPageId(const QString& scopedId)
{
    const qsizetype prefixLength = placementModuleId().size() + 1;
    if (scopedId.size() <= prefixLength || !scopedId.startsWith(placementModuleId())
        || scopedId.at(prefixLength - 1) != QLatin1Char(':')) {
        return QString();
    }
    return scopedId.mid(prefixLength);
}

} // namespace PhosphorPlacementSettings
