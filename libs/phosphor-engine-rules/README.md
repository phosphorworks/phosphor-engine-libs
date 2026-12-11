<!-- SPDX-FileCopyrightText: 2026 Phosphor Works Team -->
<!-- SPDX-License-Identifier: LGPL-2.1-or-later -->

# phosphor-engine-rules

phosphor-engine-rules is the rule action vocabulary and the match fields of the placement engines and of the
compositor that hosts them. It registers them in the generic rule engine of phosphor-rules.

## Responsibility

phosphor-rules ships no action vocabulary and no placement match field. This library holds the actions that the
engines and a compositor read:
their wire strings, param keys, bounds and token sets, slot ids and tags. It also holds the descriptors that
validate the actions, the evaluator scopes, the placement match fields, and the helpers that are built on the
vocabulary.

A process registers the vocabulary at its composition root, before it loads a rule. The wire strings are the ones
that `rules.json` holds, so a change here that is not an addition breaks the rule files of users.

## Key types

| Header | Purpose |
|---|---|
| `ActionTypes.h` | The action type ids (wire strings) |
| `ActionParams.h` | Param keys, shared validation bounds, closed token vocabularies |
| `ActionSlots.h` | The slot ids |
| `Tags.h` | The tag strings of the actions |
| `MatchFields.h` | The placement match fields (`MatchField`), the `ModeToken` vocabulary, and `registerPlacementFields()` |
| `Registration.h` | `registerPlacementActions()`, `registerContextActions()`, `registerAppearanceActions()`, `registerAllActions()`, and the evaluator scopes (`Scope`, `evaluatorScope()`) |
| `ContextRuleBridge.h` | Zone assignments and per-mode disables as context rules (header-only) |
| `ExclusionRules.h` | Slicers for the exclusion actions |
| `LiveEffect.h` | `ruleHasLiveEffectAction()`: whether the appearance actions of a rule can take effect |

## Use

```cpp
#include <PhosphorEngineRules/Registration.h>

int main(int argc, char** argv)
{
    // Before anything loads rules.json, the config migration included.
    PhosphorEngineRules::registerAllActions(PhosphorRules::ActionRegistry::instance());
    PhosphorEngineRules::registerPlacementFields(PhosphorRules::FieldRegistry::instance());
    // ...
}
```

An evaluator takes the terminal types of its scope from the same definitions:

```cpp
evaluator.useEvaluatorScope(PhosphorEngineRules::evaluatorScope(PhosphorEngineRules::Scope::Placement));
```

## Domains

| Function | Actions | Scopes |
|---|---|---|
| `registerPlacementActions()` | The window-domain actions that the engine runtime reads: snap to zone, route, float, restore, open column, tab and drop-indicator colors, `excludePlacement`, `excludeOwnWorkspace` | `all`, `placement` |
| `registerContextActions()` | The context-domain actions: engine mode, layout, algorithm, template, disable, lock, assignment, gaps, overlay, OSD, tiling and scrolling params, tab and drop indicators | `all`, `context` |
| `registerAppearanceActions()` | The window-domain actions that the compositor reads: animation, decoration, opacity, layer, border, tint, `excludeAnimations`, `excludeDecorations`, and the verdicts open fullscreen, scroll factor and keep placement | `all`, `appearance`, `verdict` |

Each function also registers `exclude`, the blanket exclusion. A process that reads only some domains can register
only those. A rule action of a domain that the process did not register stays in the rule, unresolved, and is
written back unchanged. A process that writes `rules.json`, or that lists every action to the user, registers all
of them.

## Match fields

| Wire string | Id | Source | Kind |
|---|---|---|---|
| `isFloating` | `MatchField::IsFloating` | window | bool |
| `isSnapped` | `MatchField::IsSnapped` | window | bool |
| `zone` | `MatchField::Zone` | window | string, the snap zone UUID |
| `isTiled` | `MatchField::IsTiled` | window | bool |
| `mode` | `MatchField::Mode` | context, empty when not stamped | string, a `ModeToken` |
| `tiledWindowCount` | `MatchField::TiledWindowCount` | context, absent when unknown | int |
| `activeLayout` | `MatchField::ActiveLayout` | context, empty when not stamped | string, a layout id |
| `windowTag` | `MatchField::WindowTag` | window, absent when the compositor reports none | string, the xdg-toplevel tag |

A producer stamps a value with `query.registeredValues.insert(MatchField::Mode, QString(ModeToken::Tiling))`. A
process that did not register the fields keeps a leaf on one of them as an opaque leaf that never matches, and
writes it back unchanged.

## Dependencies

- `QtCore`
- [`phosphor-rules`](https://github.com/phosphorworks/phosphor-libs/blob/main/libs/phosphor-rules/README.md): the
  registry, the descriptors and the evaluator

The library needs nothing else of this tree. A program that only writes rules for a placement host can add this
directory alone.

## See also

- [`phosphor-zones`](../phosphor-zones/README.md): the context resolution that reads the context actions
- [`phosphor-engine-runtime`](../phosphor-engine-runtime/README.md): the window tracking that reads the placement
  actions
