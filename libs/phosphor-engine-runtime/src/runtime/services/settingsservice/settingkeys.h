// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QHash>
#include <QString>

#include <utility>

namespace PhosphorEngineRuntime {

/// Where config.json has a setting: its group and its key. The names are the ones
/// of the registry of SettingsService. A setting that is not in config.json, and one of
/// the host, is not here. The settings of an animation share one key.
const QHash<QString, std::pair<QString, QString>>& settingKeys();

} // namespace PhosphorEngineRuntime
