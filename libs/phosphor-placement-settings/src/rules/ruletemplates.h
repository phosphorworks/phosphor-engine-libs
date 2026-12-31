// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QString>
#include <QVariantList>
#include <QVariantMap>

namespace PhosphorPlacementSettings::RuleTemplates {

/// Default priority bases by section.
///
/// Used by `RuleController::bandBaseForSection` and `bandSeededInsertIndex` to
/// seed a new rule's initial list position from its section (its match and
/// action shape). The create wizard replaces `rule.priority` with
/// `RuleController::defaultPriorityForRule` so the Priority field matches the
/// normalized value `addRuleFromJson` assigns. Renormalization itself is a
/// flat global list-order, not banded (see
/// `RuleController::renormalizePriorities`). The user reorders freely
/// afterwards.
constexpr int kContextBandBase = 300;
constexpr int kApplicationBandBase = 200;
constexpr int kAnimationBandBase = 100;
constexpr int kAdvancedBandBase = 500;

/// Build a fresh, never-yet-stored rule for the given guided @p subject and
/// return it as a JSON map ready for the editor sheet. See
/// `RuleController::newEmptyRule` for the subject contract, because the
/// controller delegates here. The returned rule has a fresh UUID, a sensible
/// starting match for the subject, and an empty action list.
QVariantMap newEmptyRule(const QString& subject);

/// Catalog of pre-fab rule templates surfaced as quick-starts in the
/// AddRuleWizard. Each entry is `{ id, label, description }`. Use
/// `newRuleFromTemplate(id)` to materialize the rule.
QVariantList ruleTemplates();

/// Build a fully-seeded rule for @p templateId (one of the ids returned by
/// `ruleTemplates()`). Returns an empty map for an unknown id. The rule is
/// NOT added. The editor sheet commits it after the user fills in the
/// remaining match values.
QVariantMap newRuleFromTemplate(const QString& templateId);

} // namespace PhosphorPlacementSettings::RuleTemplates
