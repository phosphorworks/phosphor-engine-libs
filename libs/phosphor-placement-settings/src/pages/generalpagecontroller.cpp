// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "generalpagecontroller.h"

#include <QStandardPaths>

namespace PhosphorPlacementSettings {

GeneralPageController::GeneralPageController(QObject* parent)
    : QObject(parent)
    , m_cavaAvailable(!QStandardPaths::findExecutable(QStringLiteral("cava")).isEmpty())
{
}

} // namespace PhosphorPlacementSettings
