// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

// The translations of the placement settings module. Its C++ strings go
// through PlacementI18n::tr() under the "PhosphorPlacementSettings" context.
// The host holds the catalog of this context and installs its translator, as
// it does for the strings of the engine runtime. lupdate reads
// Q_DECLARE_TR_FUNCTIONS and tr() as they are.

#include <QCoreApplication>
#include <QString>

class PlacementI18n
{
    Q_DECLARE_TR_FUNCTIONS(PhosphorPlacementSettings)
};
