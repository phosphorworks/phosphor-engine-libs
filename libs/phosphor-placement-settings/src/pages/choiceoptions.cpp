// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "choiceoptions.h"
#include "placementsettingsnamespace.h"
#include "config/settingsvaluelabels.h"

#include <PhosphorEngineRuntime/ConfigLogging.h>

namespace PhosphorPlacementSettings {

QVariantList choiceOptions(const QString& group, const QString& key, const QVector<PhosphorConfig::ChoiceDef>& choices)
{
    QVariantList out;
    if (choices.isEmpty()) {
        qCWarning(lcConfig) << "choiceOptions: no declared choices for" << group << key
                            << "— the picker will be empty. Check the (group, key) pair against the schema.";
        return out;
    }

    // A key can accept more values than its picker offers (legal set vs UI
    // set); an empty subset means offer everything.
    const QStringList offered = SettingsValueLabels::uiChoiceSubset(group, key);

    for (const PhosphorConfig::ChoiceDef& choice : choices) {
        if (!offered.isEmpty() && !offered.contains(choice.token)) {
            continue;
        }
        const QString label = SettingsValueLabels::enumLabel(group, key, choice.token);
        out.append(QVariantMap{
            {QStringLiteral("value"), choice.value},
            // A token with no word still shows something the user can report.
            {QStringLiteral("text"), label.isEmpty() ? choice.token : label},
        });
    }
    if (out.isEmpty()) {
        // A non-empty UI subset whose tokens match none of the declared
        // choices filters everything out. That is the same silent-empty-picker
        // failure the no-choices branch above warns about.
        qCWarning(lcConfig) << "choiceOptions: the UI subset for" << group << key
                            << "matches none of the schema's choice tokens — the picker will be empty.";
    }
    return out;
}

} // namespace PhosphorPlacementSettings
