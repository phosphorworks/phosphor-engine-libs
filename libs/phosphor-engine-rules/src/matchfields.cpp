// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRules/MatchFields.h>

namespace PhosphorEngineRules {

using namespace PhosphorRules;

QList<FieldDefinition> placementFieldDefinitions()
{
    QStringList modeTokens;
    for (const QLatin1StringView token : kModeTokens) {
        modeTokens.append(QString(token));
    }
    // The operators are those of each value kind, as they were when these
    // fields were built in, so every stored rule keeps loading.
    return {
        FieldDefinition{
            .field = MatchField::IsFloating,
            .wire = QStringLiteral("isFloating"),
            .type = FieldType::Bool,
            .source = FieldSource::Window,
        },
        FieldDefinition{
            .field = MatchField::IsSnapped,
            .wire = QStringLiteral("isSnapped"),
            .type = FieldType::Bool,
            .source = FieldSource::Window,
        },
        FieldDefinition{
            .field = MatchField::Zone,
            .wire = QStringLiteral("zone"),
            .type = FieldType::String,
            .source = FieldSource::Window,
            .kind = QString(MatchFieldKind::Zone),
        },
        FieldDefinition{
            .field = MatchField::IsTiled,
            .wire = QStringLiteral("isTiled"),
            .type = FieldType::Bool,
            .source = FieldSource::Window,
        },
        FieldDefinition{
            .field = MatchField::Mode,
            .wire = QStringLiteral("mode"),
            .type = FieldType::String,
            .source = FieldSource::Context,
            .defaultValue = QString(),
            .kind = QString(MatchFieldKind::Mode),
            .enumWireValues = modeTokens,
        },
        FieldDefinition{
            .field = MatchField::TiledWindowCount,
            .wire = QStringLiteral("tiledWindowCount"),
            .type = FieldType::Int,
            .source = FieldSource::Context,
        },
        FieldDefinition{
            .field = MatchField::ActiveLayout,
            .wire = QStringLiteral("activeLayout"),
            .type = FieldType::String,
            .source = FieldSource::Context,
            .defaultValue = QString(),
            .kind = QString(MatchFieldKind::Layout),
        },
        FieldDefinition{
            .field = MatchField::WindowTag,
            .wire = QStringLiteral("windowTag"),
            .type = FieldType::String,
            .source = FieldSource::Window,
        },
    };
}

void registerPlacementFields(FieldRegistry& registry)
{
    for (const FieldDefinition& definition : placementFieldDefinitions()) {
        registry.registerField(definition);
    }
}

} // namespace PhosphorEngineRules
