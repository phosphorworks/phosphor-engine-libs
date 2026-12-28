// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorengineruntime_export.h"

#include <PhosphorRules/Rule.h>

#include <QList>
#include <QObject>
#include <QString>

#include <functional>

namespace PhosphorRules {
class RuleStore;
}

namespace PhosphorEngineRuntime {

/**
 * @brief The unified Rule store's service, behind org.phosphor_works.Placement.Rules
 *
 * Transport-agnostic service exposed through phosphor-placement-ipc or
 * in-process host calls.
 *
 * Hand-written (no @c .xml codegen) like every other adaptor in this
 * codebase. The settings app / KCM talks to this adaptor for the daemon's
 * live view of the rules. That store is NOT the only writer of
 * @c rules.json — the settings app writes the file in its own process on a
 * reset, on a per-mode engine disable, and on a config import. Every such
 * out-of-process write reaches the daemon through its watch of
 * @c rules.json, after a short debounce; @ref reloadRules remains for a caller
 * that needs the reload to have happened synchronously before its next call.
 *
 * Rules cross the wire as JSON strings — a single `Rule` serializes to
 * the same @c { id, name, enabled, priority, match, actions } object the
 * store persists, and the whole set is a JSON object @c { _version, rules }.
 * JSON keeps the nested match-expression / action shapes intact without a
 * bespoke D-Bus type registration.
 */
class PHOSPHORENGINERUNTIME_EXPORT RuleService : public QObject
{
    Q_OBJECT

public:
    explicit RuleService(PhosphorRules::RuleStore* store, QObject* parent = nullptr);
    ~RuleService() override = default;

    /// Null the borrowed store pointer and sever the rulesChanged wiring.
    /// Called from EngineRuntime::stop() before the owning unique_ptr destroys the
    /// store, so a late D-Bus call degrades to a null-safe no-op.
    void detach();

    /// The source of windowRulesHeldOnRenumber. Without one, the answer is
    /// false.
    void setWindowRulesHeldSource(std::function<bool()> source);

public Q_SLOTS:
    /// The whole rule set as a JSON object string (@c { _version, rules }).
    QString getAllRules();

    /// The rules to edit for @ref commitRules. Reads rules.json again first when
    /// the last read failed, because the store refuses each write until then.
    QList<PhosphorRules::Rule> rulesForEdit();

    /// Replace the rules. Unlike the setters below, a refused write changes
    /// nothing, also in memory, and returns false.
    [[nodiscard]] bool commitRules(const QList<PhosphorRules::Rule>& rules);

    /// rules.json when its last write failed because another program held the
    /// lock of the file, else empty. This counts each write of the engine, also
    /// one of an assignment.
    QString fileInUse() const;

    /// Replace the entire rule set. @p rulesJson is a JSON object string in
    /// the @c { _version, rules } shape (or a bare object whose @c rules array
    /// carries the list). Individually invalid rules are dropped, with the
    /// counts logged.
    ///
    /// Returns true only when the accepted set was both committed and
    /// persisted. A payload identical to the persisted set is a no-op that
    /// still returns true. False covers a payload above the ~1M-character cap, malformed JSON
    /// or a non-object document, a @c _version that is present and disagrees
    /// with the schema this build reads, a missing @c rules array, a non-empty
    /// payload whose every rule was dropped (a rejected payload, not a clear),
    /// and an in-memory replace whose file write failed.
    bool setAllRules(const QString& rulesJson);

    /// Append one rule from its JSON object string. Returns false if the
    /// payload is over the ~1M-character cap, the JSON is malformed, the rule is
    /// invalid, its id collides, or the file write failed.
    bool addRule(const QString& ruleJson);

    /// Replace the rule with the same id from its JSON object string. Returns
    /// false if the payload is over the ~1M-character cap, the JSON is malformed, the
    /// rule is invalid, no such rule exists, or the file write failed.
    bool updateRule(const QString& ruleJson);

    /// Remove the rule with @p ruleId (a QUuid string). Returns false if the
    /// id is malformed, no such rule exists, or the file write failed.
    bool removeRule(const QString& ruleId);

    /// Set the enabled flag of the rule with @p ruleId. A true return means
    /// the rule now has the requested state, which includes the case where it
    /// already had it — it does not mean anything changed. Returns false if
    /// the id is malformed, no such rule exists, or the file write failed.
    bool setRuleEnabled(const QString& ruleId, bool enabled);

    /// Set the priority of the rule with @p ruleId. Like @ref setRuleEnabled,
    /// a true return means the rule now carries the requested priority, not
    /// that it changed. Returns false if the id is malformed, no such rule
    /// exists, or the file write failed.
    bool setRulePriority(const QString& ruleId, int priority);

    /// Global Restore Defaults hook for the rule store. Window appearance / gap
    /// defaults live in the config store, and the store holds no managed rules,
    /// so this creates and removes nothing: it reloads the store from disk to
    /// pick up an out-of-process write such as Settings::reset()'s
    /// disable-rule drop, which the daemon's borrowed store would otherwise
    /// write back on its next save. rulesChanged fires only when the on-disk
    /// set differs from the one in memory.
    void resetManagedDefaults();

    /// Re-read rules.json from disk.
    ///
    /// The daemon's watch of the file already folds an out-of-process rewrite of
    /// rules.json into the store, but only once its debounce fires on a later
    /// event-loop turn. A caller that rewrites the file and then immediately
    /// reads or mutates rules over D-Bus (the settings app's config import) calls
    /// this so the reload has happened before that next call. load() is idempotent
    /// and emits rulesChanged only when the on-disk content actually differs.
    void reloadRules();

    /// True when the last renumber of the desktops held the window rules as
    /// written and moved only the context settings, as a renumber does while
    /// dynamic workspaces run (holdWindowRulesWhile). False when it moved
    /// every rule, or before the first renumber. The settings app moves its
    /// unsaved rules in the same way.
    bool windowRulesHeldOnRenumber() const;

Q_SIGNALS:
    /// Emitted whenever the store's rule set changes. @p persisted forwards
    /// the upstream contract: true means the change is on disk, false means
    /// the in-memory mutation succeeded but the persist did not.
    void rulesChanged(bool persisted);

private:
    PhosphorRules::RuleStore* m_store;
    std::function<bool()> m_windowRulesHeld;
};

} // namespace PhosphorEngineRuntime
