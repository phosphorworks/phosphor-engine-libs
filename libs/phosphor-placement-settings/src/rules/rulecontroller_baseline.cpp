// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// Per-page dirty split + global managed reset for RuleController.
// The controller's class definition spans this TU and rulecontroller.cpp.
//
// Covers: the value-based user-rule dirty check (userRulesDirty against the last
// daemon-synced snapshot) and the fire-and-forget global daemon reset
// (resetManagedDefaults). Window appearance defaults moved to the config store,
// so the per-page appearance-baseline reset/discard that used to live here is
// gone. The Rules page carries only user-authored rules now.

#include "rulecontroller.h"
#include <PhosphorEngineRuntime/ConfigLogging.h>
#include "placementsettingsnamespace.h"

#include <PhosphorEngineRuntime/Logging.h>

#include <PhosphorRules/Rule.h>
#include <PhosphorRules/RuleStore.h>

#include <QList>
#include <QSet>
#include <QString>

namespace PhosphorPlacementSettings {

namespace {
// The user rules (order preserved so the comparison catches reorders). No managed
// rules are seeded now that appearance is config-backed, so every rule is a user
// rule; this filter stays for the value-based dirty comparison.
QList<PhosphorRules::Rule> userSubset(const QList<PhosphorRules::Rule>& rules)
{
    QList<PhosphorRules::Rule> out;
    for (const PhosphorRules::Rule& r : rules) {
        if (!r.managed)
            out.append(r);
    }
    return out;
}
} // namespace

void RuleController::captureSavedSnapshot()
{
    m_savedRules = m_model.rules();
}

bool RuleController::userRulesDirty() const
{
    return !m_invalidDraftRuleId.isEmpty() || userSubset(m_model.rules()) != userSubset(m_savedRules);
}

void RuleController::stageUserRules(const QList<PhosphorRules::Rule>& userRules)
{
    // Replace the user subset with the profile's resolved rules, keeping any
    // managed rules the store owns. When the staged user subset diverges from
    // the committed snapshot, renormalizePriorities re-stamps priority from
    // list order (keeping managed rules pinned at lowest precedence) and marks
    // the controller dirty; matching the committed snapshot leaves priorities
    // untouched and clears dirty unless a daemon conflict is active.
    QSet<QUuid> managedIds;
    for (const PhosphorRules::Rule& r : m_model.rules()) {
        if (r.managed)
            managedIds.insert(r.id);
    }

    QList<PhosphorRules::Rule> next;
    next.reserve(userRules.size() + m_model.rules().size());
    for (const PhosphorRules::Rule& r : userRules) {
        // Boundary defense for this PUBLIC entry point, mirroring addRule:
        // one invalid rule in the model poisons the eventual Save whole
        // (RuleSet::setRules drops it, accepted < size, and the entire push
        // is rejected with a generic error the user cannot trace). Today's
        // sole producer (ProfileStore::resolveRules) cannot deliver one
        // (Rule::fromJson validates every clause isValid() checks), so this
        // guards direct and future callers, not a loader gap.
        if (!r.isValid()) {
            qCWarning(lcConfig) << "stageUserRules: dropping an invalid profile rule" << r.id;
            continue;
        }
        // A hand-edited profile file could carry a rule whose id collides with
        // a managed rule; appending it would put two rules with the same UUID
        // in the set. Managed rules are daemon-owned, so the managed one wins.
        if (managedIds.contains(r.id)) {
            qCWarning(lcConfig) << "stageUserRules: dropping profile rule" << r.id
                                << "— its id collides with a managed rule";
            continue;
        }
        PhosphorRules::Rule copy = r;
        copy.managed = false; // defensive: a profile only ever carries user rules
        next.append(copy);
    }
    for (const PhosphorRules::Rule& r : m_model.rules()) {
        if (r.managed)
            next.append(r);
    }
    if (next != m_model.rules()) {
        m_model.setRules(next);
    }
    if (userSubset(m_model.rules()) != userSubset(m_savedRules)) {
        renormalizePriorities();
    }

    // Deliberately NOT captureSavedSnapshot(): the staged rules must read dirty
    // iff they actually diverge from the saved snapshot (or a daemon conflict
    // is still unresolved, preserving m_daemonChangedWhileDirty => m_dirty so
    // "Save anyway" and Discard keep working). Badging and committing ride two
    // different mechanisms and BOTH need driving here: reconcileRuleBackedDirty
    // derives the badge from value-based userRulesDirty(), while asyncCommit
    // gates setAllRules on m_dirty and reload() overwrites the model whenever
    // m_dirty is false. Re-staging while already dirty still emits so reconcile
    // re-runs against the new model contents.
    const bool hadInvalidDraft = !m_invalidDraftRuleId.isEmpty();
    if (hadInvalidDraft) {
        m_invalidDraftRuleId.clear();
        m_invalidDraftMessage.clear();
    }

    const bool wasDirty = m_dirty;
    const bool dirty = userRulesDirty() || m_daemonChangedWhileDirty;
    const bool dirtyChangedNow = (m_dirty != dirty);
    m_dirty = dirty;
    if (hadInvalidDraft) {
        Q_EMIT hasInvalidDraftChanged();
    }
    if (dirtyChangedNow || (wasDirty && dirty)) {
        Q_EMIT dirtyChanged();
    }
}

void RuleController::resetManagedDefaults()
{
    if (m_ruleStore) {
        m_ruleStore->load();
        return;
    }
    if (m_daemonCalls.resetManagedDefaults) {
        m_daemonCalls.resetManagedDefaults();
    }
}

} // namespace PhosphorPlacementSettings
