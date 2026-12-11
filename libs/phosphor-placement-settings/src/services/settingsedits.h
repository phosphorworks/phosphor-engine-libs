// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "placementsettingsnamespace.h"

#include <PhosphorEngineRuntime/Settings.h>

#include <QMetaMethod>
#include <QObject>

namespace PhosphorPlacementSettings {

/// Connects each signal with which @p settings announces an edit to @p sink,
/// a method of @p receiver that takes no arguments. These signals are the
/// NOTIFY signal of each Q_PROPERTY of Settings. SettingsSession marks the
/// page of an edit dirty through it. A key that the host's settings extension
/// declares is left out: no page of the module owns it, and the host's
/// extension tracks its edits in its own staging domain.
void connectSettingsEdits(Settings& settings, QObject* receiver, const QMetaMethod& sink);

} // namespace PhosphorPlacementSettings
