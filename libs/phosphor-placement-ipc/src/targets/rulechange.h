// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorRules/Rule.h>

#include <QJsonObject>
#include <QString>

#include <expected>

// The rule that a client gives to rules.save(). The loader of the rules drops the
// parts that it does not take, so that a file stays usable. Here each such part is an
// error, because the client would lose it.

namespace PhosphorPlacementIpc {

/// What is wrong in a rule.
struct RuleFault
{
    QString message;
    /// The place, for example `actions[1]` or `match.all[0]`
    QString path;
};

/// @p before is the rule with the same ID, or null for a new one, which gets an ID.
/// An action or a match that the engine does not know is only taken when @p before
/// has it, because the engine cannot check it.
std::expected<PhosphorRules::Rule, RuleFault> readRule(const QJsonObject& object, const PhosphorRules::Rule* before);

} // namespace PhosphorPlacementIpc
