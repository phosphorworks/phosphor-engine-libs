// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Rule-shape classification and context helpers for the LayoutRegistry
// assignment cascade — see layoutregistry_rulehelpers_p.h for the rationale
// behind the split out of layoutregistry_assignments.cpp.

#include "layoutregistry_rulehelpers_p.h"

#include "zoneslogging.h"

#include <PhosphorEngineRules/ContextRuleBridge.h>
#include <PhosphorEngineRules/MatchFields.h>
#include <PhosphorRules/MatchExpression.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorRules/Rule.h>
#include <PhosphorEngineRules/ActionParams.h>
#include <PhosphorEngineRules/ActionTypes.h>

#include <QUuid>

#include <algorithm>
#include <utility>

namespace PhosphorZones::RuleHelpers {

namespace CRB = PhosphorEngineRules::ContextRuleBridge;

PWR::WindowQuery makeContextQuery(const QString& screenId, int virtualDesktop, const QString& activity,
                                  const QString& mode)
{
    PWR::WindowQuery query;
    query.screenId = screenId;
    query.virtualDesktop = virtualDesktop;
    query.activity = activity;
    query.registeredValues.insert(PhosphorEngineRules::MatchField::Mode, mode);
    return query;
}

QSet<PWR::Field> unknownScreenShapeFields(const PWR::WindowQuery& query)
{
    QSet<PWR::Field> unknown;
    if (query.screenOrientation.isEmpty()) {
        unknown.insert(PWR::Field::ScreenOrientation);
    }
    if (!query.screenWidth) {
        unknown.insert(PWR::Field::ScreenWidth);
    }
    if (!query.screenHeight) {
        unknown.insert(PWR::Field::ScreenHeight);
    }
    if (query.screenAspectRatio.isEmpty()) {
        unknown.insert(PWR::Field::ScreenAspectRatio);
    }
    return unknown;
}

bool negatesUnknownScreenShape(const PWR::MatchExpression& match, const QSet<PWR::Field>& unknown)
{
    return !unknown.isEmpty() && match.negatesAnyField(unknown);
}

QString contextRuleName(const QString& screenId, int virtualDesktop, const QString& activity)
{
    // Single formula lives in ContextRuleBridge — this private helper stays as
    // a thin forwarder so callers inside phosphor-zones don't need to reach
    // into the rule namespace directly.
    return CRB::contextRuleName(screenId, virtualDesktop, activity);
}

ContextDims decodeDims(const PWR::MatchExpression& match)
{
    ContextDims dims;
    CRB::contextDimsOf(match, dims.screenId, dims.virtualDesktop, dims.activity);
    return dims;
}

bool matchIsExactContext(const PWR::MatchExpression& match, const QString& screenId, int virtualDesktop,
                         const QString& activity)
{
    // Delegate to the public bridge so there's exactly one implementation
    // of the context-shape predicate across the codebase.
    return CRB::matchIsExactContext(match, screenId, virtualDesktop, activity);
}

bool hasEngineModeAction(const PWR::Rule& rule)
{
    for (const PWR::RuleAction& action : rule.actions) {
        if (action.type == QLatin1String(PhosphorEngineRules::ActionType::SetEngineMode)) {
            return true;
        }
    }
    return false;
}

bool hasSnappingLayoutAction(const PWR::Rule& rule)
{
    for (const PWR::RuleAction& action : rule.actions) {
        if (action.type == QLatin1String(PhosphorEngineRules::ActionType::SetSnappingLayout)) {
            return true;
        }
    }
    return false;
}

bool hasTilingAlgorithmAction(const PWR::Rule& rule)
{
    for (const PWR::RuleAction& action : rule.actions) {
        if (action.type == QLatin1String(PhosphorEngineRules::ActionType::SetTilingAlgorithm)) {
            return true;
        }
    }
    return false;
}

bool hasScrollingTemplateAction(const PWR::Rule& rule)
{
    for (const PWR::RuleAction& action : rule.actions) {
        if (action.type == QLatin1String(PhosphorEngineRules::ActionType::SetScrollingTemplate)) {
            return true;
        }
    }
    return false;
}

namespace {
/// The ONE definition of "assignment slot action". All three predicates below
/// and the carry-over filter share it, so a new assignment slot (like the
/// scrolling template) cannot be added to some of them and missed in others —
/// exactly the drift that let carryOverNonAssignmentActions duplicate
/// SetScrollingTemplate on every rebuild while the purity gates classified
/// template rules as mixed.
bool isAssignmentSlotAction(const PWR::RuleAction& action)
{
    return action.type == QLatin1String(PhosphorEngineRules::ActionType::SetEngineMode)
        || action.type == QLatin1String(PhosphorEngineRules::ActionType::SetSnappingLayout)
        || action.type == QLatin1String(PhosphorEngineRules::ActionType::SetTilingAlgorithm)
        || action.type == QLatin1String(PhosphorEngineRules::ActionType::SetScrollingTemplate);
}
} // namespace

bool isPureAssignmentRule(const PWR::Rule& rule)
{
    // True when every action belongs to the four assignment slots
    // (SetEngineMode / SetSnappingLayout / SetTilingAlgorithm /
    // SetScrollingTemplate), i.e. the rule is a PURE assignment. False on an
    // empty action list as well — a context match with no actions is not an
    // assignment rule.
    //
    // NOT the claim predicate. findExactContextRule used to gate on this and
    // now uses hasAnyAssignmentSlotAction, because the rebuild paths carry
    // non-assignment actions across (carryOverNonAssignmentActions) and so no
    // longer strip a mixed rule. The remaining user is the one that needs
    // "pure" specifically: purgeLayoutIdFromAssignments' Shape-1 gate.
    if (rule.actions.isEmpty()) {
        return false;
    }
    for (const PWR::RuleAction& action : rule.actions) {
        if (!isAssignmentSlotAction(action)) {
            return false;
        }
    }
    return true;
}

bool hasAnyAssignmentSlotAction(const PWR::Rule& rule)
{
    // True when at least ONE action fills an assignment slot, regardless of
    // what else the rule carries. isPureAssignmentRule is the stricter "and
    // nothing else" form; this is the claim predicate, used where a MIXED
    // rule is still legitimately the rule that assigns a context. Admits a
    // layout-only rule (SetSnappingLayout with no SetEngineMode).
    for (const PWR::RuleAction& action : rule.actions) {
        if (isAssignmentSlotAction(action)) {
            return true;
        }
    }
    return false;
}

void carryOverNonAssignmentActions(PWR::Rule& rebuilt, const PWR::Rule& existing)
{
    // makeAssignmentRule emits ONLY the four assignment slot actions, so a
    // wholesale `rebuilt` would silently destroy anything else the rule
    // carried. The Monitors page and the Rules editor address the same rule
    // by its deterministic context id, so a user who adds SetOpacity (or
    // LockContext, or an animation override) to a context assignment rule and
    // later changes that context's layout would lose the extra action with no
    // diagnostic.
    //
    // Purity gates elsewhere refuse to CLAIM a mixed rule, which protects the
    // paths that can walk away. The rebuild paths cannot: the deterministic id
    // means `rebuilt` collides with the mixed rule whether or not it was
    // claimed, so the only safe rebuild is a merge. Slot actions come from
    // `rebuilt` (they are what the caller is changing); everything else rides
    // across in its original order. SetScrollingTemplate MUST be in the
    // excluded set: carrying it over duplicated the action per rebuild, and
    // the carried OLD copy won entryFromRuleMatchActions' last-wins decode,
    // making a template permanently unchangeable after its first assignment.
    for (const PWR::RuleAction& action : existing.actions) {
        if (!isAssignmentSlotAction(action)) {
            rebuilt.actions.append(action);
        }
    }
}

qsizetype exactContextIndex(const QList<PWR::Rule>& rules, const QString& screenId, int virtualDesktop,
                            const QString& activity, bool needsMode)
{
    const QUuid bridgeId = CRB::assignmentRuleIdFor(screenId, virtualDesktop, activity);
    qsizetype active = -1;
    qsizetype switchedOff = -1;
    for (qsizetype i = 0; i < rules.size(); ++i) {
        const PWR::Rule& rule = rules.at(i);
        if (!(needsMode ? hasEngineModeAction(rule) : hasAnyAssignmentSlotAction(rule))
            || !matchIsExactContext(rule.match, screenId, virtualDesktop, activity)) {
            continue;
        }
        if (rule.enabled) {
            // The first one of a priority wins, as in the evaluator.
            if (active < 0 || rule.priority > rules.at(active).priority) {
                active = i;
            }
        } else if (switchedOff < 0 || rule.id == bridgeId) {
            switchedOff = i;
        }
    }
    return active >= 0 ? active : switchedOff;
}

std::optional<AssignmentEntry> storedEntry(const QList<PWR::Rule>& rules, const QString& screenId, int virtualDesktop,
                                           const QString& activity)
{
    const qsizetype index = exactContextIndex(rules, screenId, virtualDesktop, activity);
    if (index < 0) {
        return std::nullopt;
    }
    if (!rules.at(index).enabled) {
        return entryFromRuleMatchActions(rules.at(index));
    }
    QList<const PWR::Rule*> active;
    for (const PWR::Rule& rule : rules) {
        if (rule.enabled && hasAnyAssignmentSlotAction(rule)
            && matchIsExactContext(rule.match, screenId, virtualDesktop, activity)) {
            active.append(&rule);
        }
    }
    std::stable_sort(active.begin(), active.end(), [](const PWR::Rule* a, const PWR::Rule* b) {
        return a->priority > b->priority;
    });
    PWR::Rule merged;
    for (const PWR::Rule* const rule : std::as_const(active)) {
        // From the end, because the evaluator takes the last action of a type.
        for (auto it = rule->actions.crbegin(); it != rule->actions.crend(); ++it) {
            const PWR::RuleAction& action = *it;
            const bool isFilled =
                std::any_of(merged.actions.cbegin(), merged.actions.cend(), [&action](const PWR::RuleAction& other) {
                    return other.type == action.type;
                });
            if (isAssignmentSlotAction(action) && !isFilled) {
                merged.actions.append(action);
            }
        }
    }
    return entryFromRuleMatchActions(merged);
}

bool storesEngineMode(const QList<PWR::Rule>& rules, const QString& screenId, int virtualDesktop,
                      const QString& activity)
{
    const qsizetype withMode = exactContextIndex(rules, screenId, virtualDesktop, activity, true);
    return withMode >= 0
        && (rules.at(withMode).enabled
            || !rules.at(exactContextIndex(rules, screenId, virtualDesktop, activity)).enabled);
}

bool assignContext(QList<PWR::Rule>& rules, const QString& screenId, int virtualDesktop, const QString& activity,
                   const AssignmentEntry& entry)
{
    qsizetype index = exactContextIndex(rules, screenId, virtualDesktop, activity);
    bool isCleared = false;
    if (index < 0 || !rules.at(index).enabled) {
        // A clear leaves the other actions of the rule in place. It is still the
        // rule of this context, so the new assignment goes back into it. It also
        // goes before a second rule that is switched off.
        const QUuid bridgeId = CRB::assignmentRuleIdFor(screenId, virtualDesktop, activity);
        const auto cleared = std::find_if(rules.cbegin(), rules.cend(), [&](const PWR::Rule& rule) {
            return rule.enabled && rule.id == bridgeId
                && matchIsExactContext(rule.match, screenId, virtualDesktop, activity);
        });
        isCleared = cleared != rules.cend();
        if (isCleared) {
            index = std::distance(rules.cbegin(), cleared);
        }
    }
    if (index >= 0 && !isCleared && rules.at(index).enabled
        && storesEngineMode(rules, screenId, virtualDesktop, activity)
        && storedEntry(rules, screenId, virtualDesktop, activity) == entry) {
        return false;
    }
    const bool keepsPriority = index >= 0 && hasEngineModeAction(rules.at(index));
    const int stored = index >= 0 ? rules.at(index).priority : 0;
    const int priority = keepsPriority ? stored : std::max(stored, nextAssignmentPriority(rules));
    const QList<PWR::Rule> before = rules;
    // An empty name: the user interface makes a title from the match, with the
    // names of the screen and the activity.
    PWR::Rule rule =
        CRB::makeAssignmentRule(QString(), screenId, virtualDesktop, activity, modeToWireString(entry.mode),
                                entry.snappingLayout, entry.tilingAlgorithm, priority, entry.scrollingTemplateLayout);
    PWR::Rule others;
    if (index >= 0) {
        carryOverNonAssignmentActions(others, rules.at(index));
    }
    const bool staysOff = index >= 0 && !rules.at(index).enabled && !others.actions.isEmpty();
    if (index >= 0 && !staysOff) {
        const PWR::Rule& existing = rules.at(index);
        rule.id = existing.id;
        rule.name = existing.name;
        rule.managed = existing.managed;
        rule.actions += others.actions;
        rules[index] = rule;
    } else {
        if (staysOff) {
            rules[index].actions = others.actions;
        }
        // Another rule can have the id of the bridge: it is switched off, or
        // the user changed its match. The new one needs this id,
        // so that a renumbering of the desktops finds it.
        for (PWR::Rule& other : rules) {
            if (other.id == rule.id) {
                other.id = QUuid::createUuid();
            }
        }
        // Of two rules with one priority, the first one wins, so this one takes
        // the place of the old one.
        rules.insert(staysOff ? index : rules.size(), rule);
    }
    if (!keepsPriority) {
        liftNarrowerAssignmentsAbove(rules, rule);
    }
    if (storedEntry(rules, screenId, virtualDesktop, activity) != entry) {
        for (PWR::Rule& other : rules) {
            if (other.enabled && other.id != rule.id
                && matchIsExactContext(other.match, screenId, virtualDesktop, activity)) {
                other.actions.removeIf(isAssignmentSlotAction);
            }
        }
        rules.removeIf([](const PWR::Rule& other) {
            return other.actions.isEmpty();
        });
    }
    return rules != before;
}

bool clearAssignmentRules(QList<PWR::Rule>& rules, const QString& screenId, int virtualDesktop, const QString& activity)
{
    bool isChanged = false;
    for (;;) {
        const qsizetype index = exactContextIndex(rules, screenId, virtualDesktop, activity);
        if (index < 0 || (isChanged && !rules.at(index).enabled)) {
            return isChanged;
        }
        isChanged = true;
        PWR::Rule others;
        carryOverNonAssignmentActions(others, rules.at(index));
        const bool wasEnabled = rules.at(index).enabled;
        if (others.actions.isEmpty()) {
            rules.removeAt(index);
        } else {
            rules[index].actions = others.actions;
        }
        if (!wasEnabled) {
            return true;
        }
    }
}

bool matchIsExactContextBase(const PWR::MatchExpression& match)
{
    return CRB::matchIsExactContextBase(match);
}

bool matchIsExactContextDesktop(const PWR::MatchExpression& match)
{
    return CRB::matchIsExactContextDesktop(match);
}

bool matchIsExactContextActivity(const PWR::MatchExpression& match)
{
    return CRB::matchIsExactContextActivity(match);
}

bool isContextAssignmentRule(const PWR::Rule& rule)
{
    if (!hasEngineModeAction(rule) || rule.match.isCatchAll()) {
        return false;
    }
    return matchIsExactContextBase(rule.match) || matchIsExactContextDesktop(rule.match)
        || matchIsExactContextActivity(rule.match);
}

AssignmentEntry entryFromRuleMatchActions(const PWR::Rule& rule)
{
    AssignmentEntry entry;
    // A rule with no SetEngineMode action leaves the mode at the Snapping
    // default — make that explicit rather than relying on AssignmentEntry's
    // default member initializer.
    entry.mode = AssignmentEntry::Snapping;
    for (const PWR::RuleAction& action : rule.actions) {
        if (action.type == QLatin1String(PhosphorEngineRules::ActionType::SetEngineMode)) {
            // Decode through `modeFromWireString` so every token the
            // ActionRegistry validator accepts round-trips end-to-end.
            // The canonical vocabulary lives at `engineModeOptions()` in
            // libs/phosphor-engine-rules/src/descriptors_p.h — today
            // snapping / autotile / scrolling. The previous two-valued
            // `== "autotile"` ternary silently coerced every non-Autotile
            // token to Snapping — including the registered, picker-exposed
            // "scrolling" wire string written by Settings via
            // `modeToWireString(Scrolling)`. Unknown tokens
            // (`modeFromWireString` returns nullopt) leave the entry on
            // its prior value, which is the Snapping default initialized
            // above — matching the bridge's open-vocabulary contract
            // documented in ContextRuleBridge.h's makeAssignmentActions.
            const QString modeToken = action.params.value(PhosphorEngineRules::ActionParam::Mode).toString();
            if (const auto mode = modeFromWireString(modeToken)) {
                entry.mode = *mode;
            } else if (!modeToken.isEmpty()) {
                // A non-empty token the closed mode vocabulary doesn't recognize
                // (a typo in a hand-edited rules.json, or a token from a newer
                // schema). We keep the Snapping default rather than reject the
                // rule, but log it so the silent degrade is diagnosable.
                qCWarning(PhosphorZones::lcZonesLib)
                    << "Assignment rule" << rule.id.toString() << "carries an unrecognized SetEngineMode token"
                    << modeToken << "— keeping the Snapping default";
            }
        } else if (action.type == QLatin1String(PhosphorEngineRules::ActionType::SetSnappingLayout)) {
            entry.snappingLayout = action.params.value(PhosphorEngineRules::ActionParam::LayoutId).toString();
        } else if (action.type == QLatin1String(PhosphorEngineRules::ActionType::SetTilingAlgorithm)) {
            entry.tilingAlgorithm = action.params.value(PhosphorEngineRules::ActionParam::Algorithm).toString();
        } else if (action.type == QLatin1String(PhosphorEngineRules::ActionType::SetScrollingTemplate)) {
            entry.scrollingTemplateLayout = action.params.value(PhosphorEngineRules::ActionParam::LayoutId).toString();
        }
    }
    return entry;
}

int nextAssignmentPriority(const QList<PWR::Rule>& rules)
{
    bool sawAny = false;
    int maxPriority = 0;
    // Scan only assignment rules (those carrying a SetEngineMode action). A
    // user-authored layout-only context rule is not counted, so creating an
    // assignment while such a rule outranks it is the one case the seed can
    // land below an existing rule; the user resolves it by dragging.
    for (const PWR::Rule& rule : rules) {
        if (!isContextAssignmentRule(rule)) {
            continue;
        }
        if (!sawAny || rule.priority > maxPriority) {
            maxPriority = rule.priority;
            sawAny = true;
        }
    }
    // No assignment rule yet — seed at the Context band top so the first
    // assignment lands inside the Settings Context band; later creates climb
    // from the running max. The unbounded `max + 1` climb is deliberate: it is
    // how "the newest assignment wins" is realized under priority-wins (a
    // clamp would tie the new rule with the current top and lose the tie by
    // list order). After enough concurrent assignments the climb can cross out
    // of the Context band; a Settings reorder renormalizes it back, and the
    // band number only affects cross-section display order, never which
    // assignment a context resolves to.
    if (!sawAny) {
        return PhosphorEngineRules::ContextRuleBridge::kContextBandBase + 99;
    }
    return maxPriority + 1;
}

bool contextIsNarrowerThan(const ContextDims& narrow, const ContextDims& broad)
{
    if (narrow.screenId != broad.screenId) {
        return false;
    }
    if (broad.virtualDesktop != 0 && narrow.virtualDesktop != broad.virtualDesktop) {
        return false;
    }
    if (!broad.activity.isEmpty() && narrow.activity != broad.activity) {
        return false;
    }
    const bool moreDesktop = broad.virtualDesktop == 0 && narrow.virtualDesktop != 0;
    const bool moreActivity = broad.activity.isEmpty() && !narrow.activity.isEmpty();
    return moreDesktop || moreActivity;
}

QList<QUuid> liftNarrowerAssignmentsAbove(QList<PWR::Rule>& rules, const PWR::Rule& written)
{
    if (!isContextAssignmentRule(written)) {
        return {};
    }
    const ContextDims writtenDims = decodeDims(written.match);
    // Candidates in list order (the tie-break order), so the lift keeps
    // their relative standing.
    QList<int> shadowed;
    for (int i = 0; i < rules.size(); ++i) {
        const PWR::Rule& rule = rules.at(i);
        if (rule.id == written.id || !isContextAssignmentRule(rule) || rule.priority > written.priority) {
            continue;
        }
        if (contextIsNarrowerThan(decodeDims(rule.match), writtenDims)) {
            shadowed.append(i);
        }
    }
    std::stable_sort(shadowed.begin(), shadowed.end(), [&rules](int a, int b) {
        return rules.at(a).priority < rules.at(b).priority;
    });
    QList<QUuid> lifted;
    int next = written.priority + 1;
    for (int index : shadowed) {
        rules[index].priority = next++;
        lifted.append(rules.at(index).id);
    }
    return lifted;
}

} // namespace PhosphorZones::RuleHelpers
