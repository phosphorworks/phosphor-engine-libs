// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Bulk / batch layout-assignment operations — the multi-context "apply all"
// setters (per-screen, per-desktop, per-activity, combined), their shared
// driver, the round-trip projection accessors, and clearAutotileAssignments.
// The single-context resolution + mutation + query members live in
// layoutregistry_assignments.cpp.

#include <PhosphorZones/LayoutRegistry.h>

#include "layoutregistry_rulehelpers_p.h"
#include "zoneslogging.h"

#include <PhosphorEngineRules/ContextRuleBridge.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorRules/Rule.h>

#include <utility>

namespace PhosphorZones {

namespace PWR = PhosphorRules;

using namespace RuleHelpers;

namespace {

// One walk, both directions. @p shouldFlip selects the entries to convert and
// @p target is the mode they are rewritten to; the layout fields (snapping,
// tiling, scrolling template) are carried across verbatim, which is what lets
// the pair round-trip. Returns the flipped rules through @p updated and the
// full context dims to announce through @p affected. The caller commits and
// emits, because the two directions differ in what else they persist.
//
// The rewrite replaces only the assignment slot actions. A MIXED context rule
// (context match + SetEngineMode alongside SetOpacity / Float / Exclude /
// LockContext / OverrideAnimation* / gap actions) must still flip — a mixed
// autotile rule is a real autotile assignment and a global disable has to
// neuter it — so the predicate deliberately does NOT gate on
// isPureAssignmentRule the way the purge path at layoutregistry_assignments.cpp
// does. Assigning makeAssignmentActions' output wholesale would therefore drop
// every non-assignment action such a rule carries, in BOTH directions;
// carryOverNonAssignmentActions preserves them. Dropping a gap action here
// also changed the gap fingerprint the settings layer watches, which
// re-entered the settings handler mid-write; preserving the actions closes
// that re-entrancy exposure too.
template<typename PredicateFn>
int flipAssignmentModes(QList<PWR::Rule>& updated, QSet<ContextDims>& affected, AssignmentEntry::Mode target,
                        PredicateFn shouldFlip)
{
    int flipped = 0;
    for (PWR::Rule& rule : updated) {
        // Context-assignment rules only — a window-property rule that
        // legitimately carries a SetEngineMode action is not an assignment,
        // so a global autotile disable has no business neutering it.
        if (!isContextAssignmentRule(rule)) {
            continue;
        }
        const AssignmentEntry entry = entryFromRuleMatchActions(rule);
        if (!shouldFlip(entry)) {
            continue;
        }
        // Rewrite the slot actions to @p target — preserve all three layout
        // fields so the flip can round-trip, and carry over everything that
        // is not an assignment slot.
        const PWR::Rule previous = rule;
        rule.actions = PhosphorEngineRules::ContextRuleBridge::makeAssignmentActions(
            modeToWireString(target), entry.snappingLayout, entry.tilingAlgorithm, entry.scrollingTemplateLayout);
        carryOverNonAssignmentActions(rule, previous);
        ++flipped;

        // Recover the rule's own context for the layoutAssigned signal.
        affected.insert(decodeDims(rule.match));
    }
    return flipped;
}

} // namespace

void LayoutRegistry::clearAutotileAssignments()
{
    const OwnRuleWrite ownWrite(this);
    // Flip every Autotile assignment rule to Snapping (preserving the layout
    // fields). The autotile quick-layout slots are left alone, as the
    // scrolling ones are when scrolling is switched off: with no context in
    // Autotile the quick-layout shortcut never resolves to that array, and
    // keeping it is what lets a Tiling off/on round trip come back with the
    // user's bindings instead of an empty set restoreAutotileAssignments has
    // nothing to rebuild from.
    QList<PWR::Rule> updated = m_ruleStore->ruleSet().rules();
    // `affected` collects the FULL context dims for the debug log; the EMIT
    // loop below dedupes on (screen, desktop) only. That collapse is
    // deliberate and safe: the payload resolves under m_currentActivity and
    // layoutAssigned carries no activity, so two rules differing only in
    // activity would produce byte-identical signals, each re-running the
    // daemon's full engine-screen re-derive. (An older shape resolved the
    // payload under each rule's OWN activity, and there the per-activity
    // dedupe key was load-bearing — that payload is gone.)
    QSet<ContextDims> affected;
    const int flipped =
        flipAssignmentModes(updated, affected, AssignmentEntry::Snapping, [](const AssignmentEntry& entry) {
            return entry.mode == AssignmentEntry::Autotile;
        });
    // The session switches take the same flip, or a session entry in Autotile
    // would keep its screen tiling after the global disable.
    const QSet<QPair<QString, int>> sessionFlipped =
        flipSessionAssignmentModes(AssignmentEntry::Snapping, [](const AssignmentEntry& entry) {
            return entry.mode == AssignmentEntry::Autotile;
        });
    if (flipped > 0) {
        if (!m_ruleStore->setAllRules(updated)) {
            qCWarning(lcZonesLib) << "clearAutotileAssignments: rule store refused to persist the flipped assignments";
        }
        // The EMIT dedupes on (screen, desktop) only. The payload resolves
        // under m_currentActivity and layoutAssigned carries no activity, so
        // two rules differing only in activity would produce two BYTE-IDENTICAL
        // signals — and each one re-runs updateEngineScreens, updateLayoutFilter
        // and diffActiveAssignments in the daemon. `affected` keeps the full
        // dims for the debug log's sake.
        //
        // A context rule with no screen dimension decodes to an empty screenId
        // and is skipped: the per-screen subscribers cannot act on it, and the
        // LayoutAdaptor would relay a screenLayoutChanged("") onto the bus.
        QSet<QPair<QString, int>> emitted;
        for (const ContextDims& dims : std::as_const(affected)) {
            if (dims.screenId.isEmpty()) {
                continue;
            }
            qCDebug(lcZonesLib) << "clearAutotileAssignments: flipped to Snapping for screen=" << dims.screenId
                                << "desktop=" << dims.virtualDesktop << "activity=" << dims.activity;
            const auto emitKey = qMakePair(dims.screenId, dims.virtualDesktop);
            if (emitted.contains(emitKey)) {
                continue;
            }
            emitted.insert(emitKey);
            // Route through emitLayoutAssigned rather than a bare
            // layoutAssigned(…, nullptr): the flip PRESERVED each rule's
            // snapping layout, so observers should receive the layout the
            // context now resolves to, not a null pointer that reads as
            // "no layout here". The PAYLOAD resolves under the CURRENT
            // activity — layoutAssigned carries only (screen, desktop, layout)
            // and every consumer reads it as "this screen's layout now" —
            // requestRecalculate recomputes zone geometry from it, the KCM
            // renders it, the drag popup selects it. A rule pinned to a
            // non-current activity changes nothing on screen, so resolving
            // under its own activity would fan out a layout that is not live.
            emitLayoutAssigned(dims.screenId, dims.virtualDesktop,
                               assignmentIdForScreen(dims.screenId, dims.virtualDesktop, m_currentActivity));
        }
        qCInfo(lcZonesLib) << "Cleared all autotile assignments";
    }
    // After the rule commit, so the payload reads the flipped rules too.
    for (const auto& [sid, desk] : sessionFlipped) {
        emitLayoutAssigned(sid, desk, assignmentIdForScreen(sid, desk, m_currentActivity));
    }
}

int LayoutRegistry::restoreAutotileAssignments()
{
    const OwnRuleWrite ownWrite(this);
    // Reverse direction of clearAutotileAssignments for the ASSIGNMENT RULES:
    // flip context-assignment rules back to Autotile where a previous global
    // disable neutered them. The quick-layout slots need nothing here, because
    // the disable keeps them.
    //
    // The disable is global — it walks every context-assignment rule regardless
    // of desktop or activity — while the re-enable in the daemon only ever wrote
    // the CURRENT desktop per screen. A Settings off/on round trip therefore
    // stranded every other desktop and every activity-pinned context in Snapping
    // with no way back short of re-assigning each by hand. This closes that.
    //
    // The discriminator is a non-empty tilingAlgorithm on a Snapping entry, and
    // it means exactly one thing: this context ran autotile at some point. Both
    // assignLayout and purgeSnappingLayoutFromAssignments preserve the field, so
    // it survives a user manually switching the context back to Snapping just as
    // it survives the global disable. The restore therefore revives EVERY
    // context carrying algorithm memory, the hand-switched ones included. That
    // is the intended semantics of the global enable: autotile comes back
    // everywhere it has ever been configured, not only where the last disable
    // took it away.
    //
    // Note also that the daemon fires this on every entering-autotile edge, not
    // only after a disable — toggling snapping OFF while autotile is already on
    // is such an edge and revives the same set.
    //
    // snappingLayout is preserved on the way back, symmetric with the disable,
    // so a second disable returns each context to the same snap layout.
    QList<PWR::Rule> updated = m_ruleStore->ruleSet().rules();
    QSet<ContextDims> affected;

    const int restored =
        flipAssignmentModes(updated, affected, AssignmentEntry::Autotile, [](const AssignmentEntry& entry) {
            return entry.effectiveModeId() == PhosphorLayout::ModeId::Snapping && !entry.tilingAlgorithm.isEmpty();
        });
    const QSet<QPair<QString, int>> sessionRestored =
        flipSessionAssignmentModes(AssignmentEntry::Autotile, [](const AssignmentEntry& entry) {
            return entry.effectiveModeId() == PhosphorLayout::ModeId::Snapping && !entry.tilingAlgorithm.isEmpty();
        });

    if (restored > 0) {
        if (!m_ruleStore->setAllRules(updated)) {
            qCWarning(lcZonesLib)
                << "restoreAutotileAssignments: rule store refused to persist the restored assignments";
        }
        // Same emit shape as clearAutotileAssignments: dedupe on
        // (screen, desktop), skip screenless context rules, and resolve the
        // payload under the CURRENT activity so observers receive the layout
        // the context now resolves to.
        QSet<QPair<QString, int>> emitted;
        for (const ContextDims& dims : std::as_const(affected)) {
            if (dims.screenId.isEmpty()) {
                continue;
            }
            qCDebug(lcZonesLib) << "restoreAutotileAssignments: flipped back to Autotile for screen=" << dims.screenId
                                << "desktop=" << dims.virtualDesktop << "activity=" << dims.activity;
            const auto emitKey = qMakePair(dims.screenId, dims.virtualDesktop);
            if (emitted.contains(emitKey)) {
                continue;
            }
            emitted.insert(emitKey);
            emitLayoutAssigned(dims.screenId, dims.virtualDesktop,
                               assignmentIdForScreen(dims.screenId, dims.virtualDesktop, m_currentActivity));
        }
        qCInfo(lcZonesLib) << "Restored" << restored << "autotile assignments";
    }
    for (const auto& [sid, desk] : sessionRestored) {
        emitLayoutAssigned(sid, desk, assignmentIdForScreen(sid, desk, m_currentActivity));
    }
    return restored;
}

// ── Batch setters ───────────────────────────────────────────────────────────

// Shared driver of the four list setters. @p decode gives the context of a hash
// key. @p valid rejects an ill-formed one: a desktop entry must pin a desktop,
// and an activity entry an activity, or the entry would name a rule of another
// family. @p familyMatches selects the rules of the family. @p emitDesktop gives
// the desktop that layoutAssigned names for a stored context. @p label names the
// family in the log.
template<typename KeyT, typename DecodeFn, typename ValidFn, typename FamilyFn, typename EmitFn>
void LayoutRegistry::applyBatchAssignments(const QHash<KeyT, QString>& assignments, DecodeFn decode, ValidFn valid,
                                           FamilyFn familyMatches, EmitFn emitDesktop, const char* label)
{
    const OwnRuleWrite ownWrite(this);
    // The session switches that this save ends. Each one can cover more
    // desktops than the assignment that ends it, so it is announced too.
    QSet<QPair<QString, int>> endedSwitches;
    QSet<ContextDims> emitContexts;
    QSet<ContextDims> storedContexts;
    QList<PWR::Rule> rules = m_ruleStore->ruleSet().rules();

    int count = 0;
    for (auto it = assignments.cbegin(); it != assignments.cend(); ++it) {
        const ContextDims ctx = decode(it.key());
        const QString& layoutId = it.value();
        if (!valid(ctx)) {
            qCWarning(lcZonesLib) << "Skipping invalid" << label << "assignment:" << ctx.screenId << ctx.virtualDesktop
                                  << ctx.activity;
            continue;
        }
        // A saved assignment replaces the session switches that would hide
        // it, as writeAssignment does for a single write.
        endedSwitches.unite(dropSessionAssignmentsCovering(ctx.screenId, ctx.virtualDesktop, ctx.activity));
        const std::optional<AssignmentEntry> stored =
            storedEntry(rules, ctx.screenId, ctx.virtualDesktop, ctx.activity);
        const QString logContext = contextRuleName(ctx.screenId, ctx.virtualDesktop, ctx.activity);
        // An EMPTY id is not "no assignment here". It is what a mode-only pin
        // looks like in the list: a Snapping assignment without a layout has an
        // empty activeLayoutId(), so a caller that gives back the list gives
        // back the empty string. The entry stays then. So does the ID that the
        // rule has already, also when its layout is not loaded now. A rule without
        // a mode is in no list, so its ID is checked like a new one, and an empty
        // one leaves it as it is.
        const AssignmentEntry before = stored.value_or(AssignmentEntry());
        const bool isSame = stored && (layoutId.isEmpty() || layoutId == before.activeLayoutId());
        const bool hasMode =
            exactContextIndex(rules, ctx.screenId, ctx.virtualDesktop, ctx.activity, /*needsMode=*/true) >= 0;
        if (!(isSame && hasMode) && shouldSkipLayoutAssignment(layoutId, logContext)) {
            continue;
        }
        const AssignmentEntry entry = isSame ? before : AssignmentEntry::fromLayoutId(layoutId, before);
        // The caller can give back the list that it read. An entry of that list
        // stays as it is, also one that the user switched off. Only another
        // layout takes effect, or a layout for a rule without a mode, which no
        // list has.
        if (entry != before || !hasMode) {
            assignContext(rules, ctx.screenId, ctx.virtualDesktop, ctx.activity, entry);
        }
        storedContexts.insert(ctx);
        // The observers of the desktop itself, and the ones of the desktop that
        // the screen shows.
        emitContexts.insert(ctx);
        emitContexts.insert(ContextDims{ctx.screenId, emitDesktop(ctx), ctx.activity});
        ++count;
        qCDebug(lcZonesLib) << "Batch: assigned layout" << layoutId << "to" << logContext;
    }

    // The list is the whole family, so a context that is not in it loses its
    // assignment. A rule with other actions keeps them.
    QSet<ContextDims> cleared;
    for (const PWR::Rule& rule : std::as_const(rules)) {
        if (hasEngineModeAction(rule) && familyMatches(rule.match)) {
            if (const ContextDims dims = decodeDims(rule.match); !storedContexts.contains(dims)) {
                cleared.insert(dims);
            }
        }
    }
    for (const ContextDims& ctx : std::as_const(cleared)) {
        clearAssignmentRules(rules, ctx.screenId, ctx.virtualDesktop, ctx.activity);
        // Without the assignment, a switch that covers it goes, as a single clear does.
        endedSwitches.unite(dropSessionAssignmentsCovering(ctx.screenId, ctx.virtualDesktop, ctx.activity));
        // With its own desktop, and not that of emitDesktop: its observers are
        // the ones of the desktop that the rule named.
        emitContexts.insert(ctx);
    }

    m_ruleStore->setAllRules(rules);
    for (const auto& [sid, desk] : std::as_const(endedSwitches)) {
        emitContexts.insert(ContextDims{sid, desk, QString()});
    }
    // The PAYLOAD resolves under the CURRENT activity: layoutAssigned carries
    // no activity of its own and every consumer reads it as "this screen's
    // layout now", so resolving under a rule's non-current activity would hand
    // them a layout that is not on screen. Because the payload is therefore
    // activity-INDEPENDENT, the emit also dedupes on (screen, desktop) only.
    QSet<QPair<QString, int>> emitted;
    for (const ContextDims& ctx : std::as_const(emitContexts)) {
        const auto emitKey = qMakePair(ctx.screenId, ctx.virtualDesktop);
        if (emitted.contains(emitKey)) {
            continue;
        }
        emitted.insert(emitKey);
        emitLayoutAssigned(ctx.screenId, ctx.virtualDesktop,
                           assignmentIdForScreen(ctx.screenId, ctx.virtualDesktop, m_currentActivity));
    }
    qCInfo(lcZonesLib) << "Batch set" << count << label << "assignments";
}

void LayoutRegistry::setAllScreenAssignments(const QHash<QString, QString>& assignments)
{
    applyBatchAssignments(
        assignments,
        [](const QString& screenId) {
            return ContextDims{screenId, 0, QString()};
        },
        [](const ContextDims& ctx) {
            return !ctx.screenId.isEmpty();
        },
        matchIsExactContextBase,
        [](const ContextDims&) {
            return 0;
        },
        "screen");
}

void LayoutRegistry::setAllDesktopAssignments(const QHash<QPair<QString, int>, QString>& assignments)
{
    applyBatchAssignments(
        assignments,
        [](const QPair<QString, int>& key) {
            return ContextDims{key.first, key.second, QString()};
        },
        [](const ContextDims& ctx) {
            return !ctx.screenId.isEmpty() && ctx.virtualDesktop >= 1;
        },
        matchIsExactContextDesktop,
        // Each screen refreshes for the desktop that it shows now.
        [this](const ContextDims& ctx) {
            return currentVirtualDesktopForScreen(ctx.screenId);
        },
        "desktop");
}

void LayoutRegistry::setAllActivityAssignments(const QHash<QPair<QString, QString>, QString>& assignments)
{
    // Use the STRICT per-activity classifier (Activity-only, no Combined) so
    // a `activityAssignments() → setAllActivityAssignments()` round-trip
    // doesn't silently drop the desktop pin on screen+desktop+activity
    // rules. Combined rules live outside the Activity batch API's
    // round-trip and are preserved untouched in the rule store.
    applyBatchAssignments(
        assignments,
        [](const QPair<QString, QString>& key) {
            return ContextDims{key.first, 0, key.second};
        },
        [](const ContextDims& ctx) {
            return !ctx.screenId.isEmpty() && !ctx.activity.isEmpty();
        },
        PhosphorEngineRules::ContextRuleBridge::matchIsExactContextActivityStrict,
        [](const ContextDims&) {
            return 0;
        },
        "activity");
}

void LayoutRegistry::setAllCombinedAssignments(const QHash<CombinedAssignmentKey, QString>& assignments)
{
    applyBatchAssignments(
        assignments,
        [](const CombinedAssignmentKey& key) {
            return ContextDims{key.screenId, key.virtualDesktop, key.activity};
        },
        [](const ContextDims& ctx) {
            return !ctx.screenId.isEmpty() && ctx.virtualDesktop > 0 && !ctx.activity.isEmpty();
        },
        PhosphorEngineRules::ContextRuleBridge::matchIsExactContextCombined,
        [](const ContextDims& ctx) {
            return ctx.virtualDesktop;
        },
        "combined");
}

namespace {
// Adds the assignment of the context of @p rule to @p result, as the list
// setters compare it (storedEntry()). So a caller can give back the list that it
// read, and nothing changes.
template<typename KeyT>
void addAssignment(QHash<KeyT, AssignmentEntry>& result, const KeyT& key, const PWR::Rule& rule,
                   const QList<PWR::Rule>& rules)
{
    if (!result.contains(key)) {
        const ContextDims dims = decodeDims(rule.match);
        result.insert(
            key, storedEntry(rules, dims.screenId, dims.virtualDesktop, dims.activity).value_or(AssignmentEntry()));
    }
}
} // namespace

// NOTE (shared by the three projections below): the value is the decoded
// AssignmentEntry — mode plus all three payload fields — so the D-Bus
// getters can expose the scrolling template beside the activeLayoutId()
// (which for a Scrolling context stays the bare "scrolling:" sentinel).
// The batch SETTERS remain id-string-keyed; the rebuild seeds the template
// from the stored entry, so the write round trip is lossless either way.
QHash<CombinedAssignmentKey, AssignmentEntry> LayoutRegistry::combinedAssignments() const
{
    QHash<CombinedAssignmentKey, AssignmentEntry> result;
    const QList<PWR::Rule>& rules = m_ruleStore->ruleSet().rules();
    for (const PWR::Rule& rule : rules) {
        // Strict Combined-only classifier — Activity-only and Desktop-only
        // rules stay in their own projections.
        //
        // NO purity gate. A MIXED rule (context assignment plus, say,
        // SetOpacity) still assigns a layout to this context, and these three
        // projections are what the D-Bus assignment getters return to the
        // settings UI — gating them made such a context render as unassigned
        // while resolveAssignmentEntry, which is purity-blind, still resolved
        // its layout. The gate was compensating for a destructive write path;
        // the rebuild now merges non-assignment actions instead of replacing
        // them, so the round trip is lossless and the read can be honest.
        if (!hasEngineModeAction(rule)
            || !PhosphorEngineRules::ContextRuleBridge::matchIsExactContextCombined(rule.match)) {
            continue;
        }
        const ContextDims dims = decodeDims(rule.match);
        addAssignment(result, CombinedAssignmentKey{dims.screenId, dims.virtualDesktop, dims.activity}, rule, rules);
    }
    return result;
}

QHash<QString, AssignmentEntry> LayoutRegistry::screenAssignments() const
{
    QHash<QString, AssignmentEntry> result;
    const QList<PWR::Rule>& rules = m_ruleStore->ruleSet().rules();
    for (const PWR::Rule& rule : rules) {
        // No purity gate, for the same reason as combinedAssignments.
        if (hasEngineModeAction(rule) && matchIsExactContextBase(rule.match)) {
            addAssignment(result, decodeDims(rule.match).screenId, rule, rules);
        }
    }
    return result;
}

QHash<QPair<QString, int>, AssignmentEntry> LayoutRegistry::desktopAssignments() const
{
    QHash<QPair<QString, int>, AssignmentEntry> result;
    const QList<PWR::Rule>& rules = m_ruleStore->ruleSet().rules();
    for (const PWR::Rule& rule : rules) {
        // Use the same per-desktop family classifier the batch setter uses,
        // so a window-property rule carrying an engine-mode action plus an
        // incidental VirtualDesktop== predicate cannot leak in.
        // No purity gate, for the same reason as combinedAssignments.
        if (!hasEngineModeAction(rule) || !matchIsExactContextDesktop(rule.match)) {
            continue;
        }
        const ContextDims dims = decodeDims(rule.match);
        addAssignment(result, qMakePair(dims.screenId, dims.virtualDesktop), rule, rules);
    }
    return result;
}

QHash<QPair<QString, QString>, AssignmentEntry> LayoutRegistry::activityAssignments() const
{
    QHash<QPair<QString, QString>, AssignmentEntry> result;
    const QList<PWR::Rule>& rules = m_ruleStore->ruleSet().rules();
    for (const PWR::Rule& rule : rules) {
        // Use the STRICT per-activity classifier (Activity-only, no
        // Combined) so screen+desktop+activity rules are NOT projected
        // into (screen, activity) here — the resulting QHash would
        // overwrite a Combined entry with a pure-Activity entry (or
        // vice versa) keyed by the same pair, silently losing one of
        // the rules. Combined rules live outside this projection and
        // are only reachable through the rule editor.
        // No purity gate, for the same reason as combinedAssignments.
        if (!hasEngineModeAction(rule)
            || !PhosphorEngineRules::ContextRuleBridge::matchIsExactContextActivityStrict(rule.match)) {
            continue;
        }
        const ContextDims dims = decodeDims(rule.match);
        addAssignment(result, qMakePair(dims.screenId, dims.activity), rule, rules);
    }
    return result;
}

} // namespace PhosphorZones
