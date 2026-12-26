// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorengineruntime_export.h"

#include <PhosphorConfig/Schema.h>

#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

#include <utility>

namespace PhosphorEngineRuntime {

/// One entry of the settings file that the schema does not accept.
struct ConfigMistake
{
    /// The names from the root to the entry. It is a value, or an object that the file has as something else.
    QStringList path;
    /// The translated reason without a period: "Gaps.InnerGap must be a whole number from 0 to 50".
    QString reason;
    /// The declared keys (group and key) that have no good value because of it. A value gives one key.
    QList<std::pair<QString, QString>> keys;

    bool operator==(const ConfigMistake&) const = default;
};

/// The mistakes in the content of a settings file. A value that a read only spells in another way is none, for example
/// a number as a text. A value that a read replaces, limits or shortens is one. The content of an object that a page
/// writes is not a part of it, only that it is an object. The settings of one screen and the splits of a screen are no
/// declared keys, so they are not a part of it. Settings::fileMistakes() has them too.
[[nodiscard]] PHOSPHORENGINERUNTIME_EXPORT QList<ConfigMistake> configMistakes(const PhosphorConfig::Schema& schema,
                                                                               const QJsonObject& root);

/// @p root with the value that a read gives in place of each wrong one. An entry that would have its default goes away.
/// Settings::withoutFileMistakes() also corrects the settings of one screen and the splits. An entry that is no object
/// where one belongs stays for the message about it: no migration writes one.
[[nodiscard]] PHOSPHORENGINERUNTIME_EXPORT QJsonObject withoutConfigMistakes(const PhosphorConfig::Schema& schema,
                                                                             QJsonObject root);

} // namespace PhosphorEngineRuntime
