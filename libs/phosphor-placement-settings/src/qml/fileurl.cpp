// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "qml/fileurl.h"

namespace PhosphorPlacementSettings {

FileUrl::FileUrl(QObject* parent)
    : QObject(parent)
{
}

QString FileUrl::toLocalFile(const QUrl& url)
{
    return url.toLocalFile();
}

} // namespace PhosphorPlacementSettings
