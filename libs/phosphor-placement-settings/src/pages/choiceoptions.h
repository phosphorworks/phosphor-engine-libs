// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorConfig/Schema.h>

#include <QString>
#include <QVariantList>
#include <QVector>

namespace PhosphorPlacementSettings {

/// The options that the picker of the key (@p group, @p key) offers, as
/// `[{ text, value }, ...]` in the order of @p choices: a WideComboBox model
/// with textRole "text" and valueRole "value". The values are the schema's
/// @p choices, filtered by SettingsValueLabels::uiChoiceSubset, and the words
/// come from the label table, so a picker cannot drift from its key. An empty
/// list, with a warning, for a key with no choices or with no offered choice.
///
/// ConfigPage::options calls it.
QVariantList choiceOptions(const QString& group, const QString& key, const QVector<PhosphorConfig::ChoiceDef>& choices);

} // namespace PhosphorPlacementSettings
