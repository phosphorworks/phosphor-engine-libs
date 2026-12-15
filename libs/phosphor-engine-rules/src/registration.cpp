// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRules/Registration.h>

#include <PhosphorEngineRules/ActionTypes.h>
#include <PhosphorEngineRules/Tags.h>
#include <PhosphorRules/RuleAction.h>

#include "descriptors_p.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace PhosphorEngineRules {

using namespace PhosphorRules;

namespace {

enum class Domain : uint8_t {
    Shared, ///< the blanket exclusion, in every domain
    Placement,
    Context,
    Appearance,
};

bool hasTag(const QStringList& tags, QLatin1StringView needle)
{
    for (const QString& tag : tags) {
        if (tag == needle) {
            return true;
        }
    }
    return false;
}

/// The domain of a descriptor, read from its data: the context domain, the
/// compositor's tags and exclusions, and the rest of the window domain.
Domain domainOf(const ActionDescriptor& d)
{
    if (d.type == ActionType::Exclude) {
        return Domain::Shared;
    }
    if (d.domain == ActionDomain::Context) {
        return Domain::Context;
    }
    if (hasTag(d.tags, Tag::Effect) || hasTag(d.tags, Tag::EffectVerdict) || d.type == ActionType::ExcludeAnimations
        || d.type == ActionType::ExcludeDecorations) {
        return Domain::Appearance;
    }
    return Domain::Placement;
}

struct DescriptorCatalog
{
    QList<ActionDescriptor> descriptors;
    std::vector<qsizetype> placementIndices;
    std::vector<qsizetype> contextIndices;
    std::vector<qsizetype> appearanceIndices;
};

const DescriptorCatalog& descriptorCatalog()
{
    static const DescriptorCatalog catalog = [] {
        DescriptorCatalog built;
        built.descriptors.reserve(96);
        appendEngineDescriptors(built.descriptors);
        appendAppearanceDescriptors(built.descriptors);
        appendIndicatorsDescriptors(built.descriptors);
        const qsizetype count = built.descriptors.size();
        built.placementIndices.reserve(static_cast<std::size_t>(count));
        built.contextIndices.reserve(static_cast<std::size_t>(count));
        built.appearanceIndices.reserve(static_cast<std::size_t>(count));
        for (qsizetype i = 0; i < count; ++i) {
            const Domain of = domainOf(built.descriptors.at(i));
            if (of == Domain::Shared || of == Domain::Placement) {
                built.placementIndices.push_back(i);
            }
            if (of == Domain::Shared || of == Domain::Context) {
                built.contextIndices.push_back(i);
            }
            if (of == Domain::Shared || of == Domain::Appearance) {
                built.appearanceIndices.push_back(i);
            }
        }
        return built;
    }();
    return catalog;
}

/// The scopes of the engine and compositor evaluators. The one definition:
/// the registration functions register them, and evaluatorScope() hands them
/// to the evaluators.
const QList<EvaluatorScope>& scopeTable()
{
    static const QList<EvaluatorScope> table{
        EvaluatorScope{
            .name = QString(Scope::All),
            .terminalTypes = {QString(ActionType::Exclude)},
            .resolvesTerminalActions = true,
        },
        EvaluatorScope{
            .name = QString(Scope::Placement),
            .terminalTypes = {QString(ActionType::Exclude), QString(ActionType::ExcludePlacement)},
            .domain = ActionDomain::Window,
            .excludeTags = {QString(Tag::Effect), QString(Tag::EffectVerdict)},
        },
        EvaluatorScope{
            .name = QString(Scope::Context),
            .terminalTypes = {QString(ActionType::Exclude)},
            .domain = ActionDomain::Context,
        },
        EvaluatorScope{
            .name = QString(Scope::Appearance),
            .terminalTypes = {QString(ActionType::Exclude), QString(ActionType::ExcludeAnimations)},
            .includeTags = {QString(Tag::Effect)},
        },
        EvaluatorScope{
            .name = QString(Scope::Verdict),
            .terminalTypes = {QString(ActionType::Exclude)},
            .includeTags = {QString(Tag::EffectVerdict)},
        },
    };
    return table;
}

void registerScopeByName(ActionRegistry& registry, QLatin1StringView name)
{
    for (const EvaluatorScope& scope : scopeTable()) {
        if (scope.name == name) {
            registry.registerEvaluatorScope(scope);
            return;
        }
    }
    registry.registerEvaluatorScope(EvaluatorScope{.name = QString(name)});
}

void registerBucket(ActionRegistry& registry, const std::vector<qsizetype>& indices,
                    std::initializer_list<QLatin1StringView> scopes)
{
    const QList<ActionDescriptor>& descriptors = descriptorCatalog().descriptors;
    for (const qsizetype idx : indices) {
        registry.registerAction(descriptors.at(idx));
    }
    registerScopeByName(registry, Scope::All);
    for (const QLatin1StringView name : scopes) {
        registerScopeByName(registry, name);
    }
}

} // namespace

PhosphorRules::EvaluatorScope evaluatorScope(QLatin1StringView name)
{
    for (const EvaluatorScope& scope : scopeTable()) {
        if (scope.name == name) {
            return scope;
        }
    }
    return EvaluatorScope{.name = QString(name)};
}

void registerPlacementActions(ActionRegistry& registry)
{
    registerBucket(registry, descriptorCatalog().placementIndices, {Scope::Placement});
}

void registerContextActions(ActionRegistry& registry)
{
    registerBucket(registry, descriptorCatalog().contextIndices, {Scope::Context});
}

void registerAppearanceActions(ActionRegistry& registry)
{
    registerBucket(registry, descriptorCatalog().appearanceIndices, {Scope::Appearance, Scope::Verdict});
}

void registerAllActions(ActionRegistry& registry)
{
    for (const ActionDescriptor& d : descriptorCatalog().descriptors) {
        registry.registerAction(d);
    }
    for (const EvaluatorScope& scope : scopeTable()) {
        registry.registerEvaluatorScope(scope);
    }
}

} // namespace PhosphorEngineRules
