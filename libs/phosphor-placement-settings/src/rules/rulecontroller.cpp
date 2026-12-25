// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "rulecontroller.h"
#include <PhosphorEngineRuntime/ConfigLogging.h>
#include "placementsettingsnamespace.h"

#include "ruleauthoring.h"
#include "ruletemplates.h"

#include <PhosphorEngineRuntime/DesktopRuleRemap.h>
#include <PhosphorEngineRuntime/Logging.h>
#include "placementi18n.h"

#include <PhosphorProtocol/ClientHelpers.h>
#include <PhosphorProtocol/ServiceConstants.h>
#include <PhosphorRules/MatchTypes.h>
#include <PhosphorRules/RuleSet.h>
#include <PhosphorRules/RuleStore.h>

#include <QDBusConnection>
#include <QDBusPendingCallWatcher>
#include <QDBusMessage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QScopedValueRollback>
#include <QSet>
#include <QUuid>

#include <limits>
#include <utility>

namespace PhosphorPlacementSettings {

namespace {

using PhosphorRules::Rule;
using PhosphorRules::RuleSet;

// Default priority bases by section, shared with the seeded templates
// (ruletemplates.h). Priority renormalization is flat global list-order and does
// NOT use these; they feed only `bandBaseForSection`, which seeds where a newly
// added rule inserts (a new Advanced rule starts above Application, etc.) before
// the user reorders freely.
using RuleTemplates::kAdvancedBandBase;
using RuleTemplates::kAnimationBandBase;
using RuleTemplates::kApplicationBandBase;
using RuleTemplates::kContextBandBase;

/// Convert a JSON map (QML's QVariantMap) into a Rule. Returns a
/// null-id rule on a malformed map.
Rule ruleFromVariant(const QVariantMap& map)
{
    const QJsonObject obj = QJsonObject::fromVariantMap(map);
    const auto rule = Rule::fromJson(obj);
    return rule.value_or(Rule{});
}

} // namespace

RuleController::RuleController(const QString& id, QObject* parent)
    : RuleController(id, DaemonCalls{}, parent)
{
}

RuleController::RuleController(const QString& id, PhosphorRules::RuleStore* store, QObject* parent)
    : PhosphorControl::PageController(id, parent)
    , m_ruleStore(store)
{
    if (!m_ruleStore) {
        m_daemonCalls = withDefaults({});
        if (!subscribeRulesChanged()) {
            qCWarning(lcConfig)
                << "RuleController: failed to subscribe to org.phosphor_works.Placement.Rules.rulesChanged "
                   "— will retry when the daemon becomes reachable";
        }
        reload();
        return;
    }
    m_daemonReachable = true;
    connect(m_ruleStore, &PhosphorRules::RuleStore::rulesChanged, this, &RuleController::onStoreRulesChanged);
    loadFromStore(/*fromRevert=*/false);
}

RuleController::RuleController(const QString& id, DaemonCalls calls, QObject* parent)
    : PhosphorControl::PageController(id, parent)
    , m_daemonCalls(withDefaults(std::move(calls)))
{
    // Re-fetch from the daemon whenever it broadcasts a rule change, but only
    // while the page is clean, so a daemon-side write doesn't silently stomp
    // the user's unsaved staged edits.
    //
    // `QDBusConnection::connect` accepts only the const-char* SLOT form (no
    // member-pointer overload), so the SLOT() macro is canonical here. Capture
    // the return so a failed subscription (e.g. service not yet up) is
    // diagnosable rather than a silent miss. The deferred reload below still
    // fetches the initial state, but without this subscription the page would
    // never re-sync on subsequent daemon-side writes.
    // Subscribe to daemon-side rule mutations. The connect() and the
    // disconnect() in the dtor must use IDENTICAL (service, path,
    // interface, signal, slot) tuples. Otherwise the bus keeps a
    // dangling slot binding referencing a destroyed object. Routing
    // both through `rulesChangedSubscriptionArgs()` makes that
    // symmetry mechanical: a future rename of the signal touches the
    // tuple in one place and connect+disconnect track each other.
    if (!subscribeRulesChanged()) {
        qCWarning(lcConfig) << "RuleController: failed to subscribe to org.phosphor_works.Placement.Rules.rulesChanged "
                               "— will retry when the daemon becomes reachable";
    }
    // Kick off the initial fetch immediately. The call is asynchronous
    // (QDBusPendingCallWatcher), so the constructor returns without
    // blocking and the settings page can finish loading. The reply
    // handler repopulates the model on the next event-loop turn.
    reload();
}

RuleController::~RuleController()
{
    if (!m_ruleStore) {
        // Mirror the `connect()` from the constructor. See subscribe
        // helper docstring above.
        unsubscribeRulesChanged();
    }
}

RuleController::RulesChangedSubscription RuleController::rulesChangedSubscriptionArgs()
{
    // QLatin1String avoids the QString allocation that `QString(...)` of a
    // const-char* produced. The protocol constants are compile-time
    // literals, and the implicit-conversion to QString happens once at
    // the QDBus connect call boundary.
    return {QLatin1String(PhosphorProtocol::Service::Name), QLatin1String(PhosphorProtocol::Service::ObjectPath),
            QLatin1String(PhosphorProtocol::Service::Interface::Rules), QStringLiteral("rulesChanged")};
}

bool RuleController::subscribeRulesChanged()
{
    const auto args = rulesChangedSubscriptionArgs();
    // Owns the flag rather than leaving each caller to assign it, which is how
    // unsubscribeRulesChanged already works. Two callers hand-assigning a
    // member that mirrors this function's own result is one edit away from a
    // subscription the retry path thinks is attached.
    m_rulesChangedSubscribed = QDBusConnection::sessionBus().connect(args.service, args.objectPath, args.interface,
                                                                     args.signalName, this, SLOT(reload()));
    return m_rulesChangedSubscribed;
}

void RuleController::unsubscribeRulesChanged()
{
    const auto args = rulesChangedSubscriptionArgs();
    QDBusConnection::sessionBus().disconnect(args.service, args.objectPath, args.interface, args.signalName, this,
                                             SLOT(reload()));
    m_rulesChangedSubscribed = false;
}

// Label-lookup setters (setScreenLookup, setActivityLookup,
// setSnappingLayoutLookup, setTilingAlgorithmLookup, setShaderEffectLookup,
// setCurveLabelResolver) live in rulecontroller_lookups.cpp.

bool RuleController::isDirty() const
{
    return m_dirty;
}

void RuleController::apply()
{
    // StagingDomain::apply contract: asyncCommit dispatches the
    // setAllRules push via QDBusPendingCallWatcher and emits
    // applyResult(ok, error) on the reply. The chrome's
    // ApplicationController::applyAllAsync waits on this signal so a
    // stuck daemon no longer freezes the Settings window. The user
    // sees a "Saving…" indicator and an error toast if the push
    // fails.
    asyncCommit(/*force=*/false);
}

void RuleController::discard()
{
    // Re-entrant guard: a second discard() while the first revert is
    // in flight would register a second one-shot lambda on
    // revertFinished. Both fire on the next reply and emit
    // discardResult twice, breaking the StagingDomain contract that
    // promises one terminal signal per discard() invocation.
    if (m_discardInFlight) {
        Q_EMIT discardResult(false, PlacementI18n::tr("Discard already in flight."));
        return;
    }
    // Nothing is staged, so nothing is discarded, as a save of a clean
    // page (asyncCommit). A refetch here would fail while the daemon is
    // down, for a page that holds no edit.
    if (!m_dirty) {
        Q_EMIT discardResult(true, QString());
        return;
    }
    m_discardInFlight = true;
    // Qt::SingleShotConnection self-disconnects on first fire, so no
    // heap-allocated QMetaObject::Connection* needed (the prior
    // pattern leaked when ~RuleController ran before
    // revertFinished arrived). The companion destroyed() guard would
    // be redundant here: the lambda's receiver IS `this`, so Qt
    // auto-removes the connection on `this` destruction.
    connect(
        this, &RuleController::revertFinished, this,
        [this](bool success) {
            m_discardInFlight = false;
            Q_EMIT discardResult(success,
                                 success ? QString() : PlacementI18n::tr("Failed to fetch the daemon's rule set."));
        },
        Qt::SingleShotConnection);
    revert();
}

void RuleController::setDirty(bool dirty)
{
    if (m_dirty == dirty) {
        return;
    }
    m_dirty = dirty;
    Q_EMIT dirtyChanged();
}

void RuleController::setDaemonReachable(bool reachable)
{
    if (m_daemonReachable == reachable) {
        return;
    }
    m_daemonReachable = reachable;
    // Retry the rulesChanged subscription if a previous attempt failed.
    // Covers the "controller built before the daemon was up" scenario:
    // the initial subscribe() in the ctor returned false, but once the
    // daemon arrives the next setDaemonReachable(true) reattaches the
    // signal so subsequent daemon-side writes refresh the page.
    if (reachable && !m_rulesChangedSubscribed && subscribeRulesChanged()) {
        qCInfo(lcConfig) << "RuleController: rulesChanged subscription attached after daemon became reachable";
    }
    Q_EMIT daemonReachableChanged();
}

void RuleController::setDaemonChangedWhileDirty(bool changed)
{
    if (m_daemonChangedWhileDirty == changed) {
        return;
    }
    m_daemonChangedWhileDirty = changed;
    Q_EMIT daemonChangedWhileDirtyChanged();
}

std::optional<QString> RuleController::pushPayload(const QList<Rule>& rules)
{
    // Same up-front validation as the sync path. Bail out BEFORE
    // dispatching so a partial-drop never reaches the daemon.
    RuleSet set;
    const int accepted = set.setRules(rules);
    if (accepted != rules.size()) {
        qCWarning(lcConfig) << "RuleController::pushPayload: rejecting push —" << (rules.size() - accepted) << "of"
                            << rules.size() << "rules failed client-side validation; daemon NOT updated";
        return std::nullopt;
    }
    return QString::fromUtf8(QJsonDocument(set.toJson()).toJson(QJsonDocument::Compact));
}

bool RuleController::pushToDaemonAsync(const QList<Rule>& rules)
{
    const std::optional<QString> payload = pushPayload(rules);
    if (!payload) {
        return false;
    }
    // Snapshot the conflict flag at dispatch: a flag that was ALREADY
    // latched belongs to a real foreign write and must survive a failed
    // push (the daemon still holds the foreign set), while one latched
    // during the wire round-trip is this save's own echo and must not
    // block the retry.
    m_reloadSkippedDuringCommit = false;
    sendPush(rules, *payload, m_daemonChangedWhileDirty, /*repush=*/false);
    return true;
}

void RuleController::sendPush(const QList<Rule>& rules, const QString& payload, bool conflictAtDispatch, bool repush)
{
    // Set the in-flight guard before the call. Then a re-entrant
    // asyncCommit refuses to send a second setAllRules, and a renumber heard
    // from now on also moves the pushed set. The guard stays set across the
    // second push of a save. It is cleared when the save ends (onPushReply,
    // failPush).
    m_asyncCommitInFlight = true;
    m_pushedRulesMoved = rules;
    auto* watcher = new QDBusPendingCallWatcher(m_daemonCalls.setAllRules(payload), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
            [this, rules, conflictAtDispatch, repush](QDBusPendingCallWatcher* w) {
                w->deleteLater();
                onPushReply(*w, rules, conflictAtDispatch, repush);
            });
}

void RuleController::onPushReply(const QDBusPendingCall& call, const QList<Rule>& rules, bool conflictAtDispatch,
                                 bool repush)
{
    // m_asyncCommitInFlight stays set until the save ends, at the end of
    // this function or in failPush. Then nothing that a signal below starts
    // can send a second setAllRules beside the second push of a save.
    const QList<Rule> moved = std::exchange(m_pushedRulesMoved, std::nullopt).value_or(rules);
    const bool skippedReload = std::exchange(m_reloadSkippedDuringCommit, false);
    // Read the reply message, not a typed QDBusPendingReply: the answer is
    // checked by its value type, so a test can hand in a completed call
    // (DaemonCalls) that never crossed a bus.
    const QDBusMessage reply = call.reply();
    if (call.isError()) {
        setDaemonReachable(false);
        qCWarning(lcConfig) << "RuleController::onPushReply: setAllRules failed —" << call.error().message();
        failPush(conflictAtDispatch, skippedReload, call.error().message());
        return;
    }
    setDaemonReachable(true);
    // The daemon's bool reply tells us whether it accepted every rule;
    // treat anything other than `true` as a partial-drop failure so the
    // page can stay dirty for retry.
    const QVariantList answer = reply.arguments();
    const bool ok =
        answer.size() == 1 && answer.constFirst().typeId() == QMetaType::Bool && answer.constFirst().toBool();
    if (!ok) {
        failPush(conflictAtDispatch, skippedReload, PlacementI18n::tr("The daemon rejected one or more rules."));
        return;
    }
    if (moved != rules && !repush) {
        // The page heard a renumber that moves the pushed rules while the
        // push was on the wire. The daemon answers setAllRules at once, and
        // sends the desktop ids from the renumber itself. When the renumber
        // came before the daemon handled the push, the daemon holds the
        // pushed set in the old numbering. When the daemon handled the push
        // first, it moved the set itself. Both cases end on the moved set,
        // so the page pushes it once more. The snapshot stays the one from
        // before the save, which renumberDesktops moves, until the save
        // ends. A failed second push then leaves the page dirty. A
        // rulesChanged that the first push skipped stays recorded for the
        // reply of the second push (failPush).
        const std::optional<QString> payload = pushPayload(moved);
        if (!payload) {
            // Defensive: a renumber moves desktop numbers, switches rules
            // off and drops context settings, so valid rules stay valid.
            failPush(conflictAtDispatch, skippedReload,
                     PlacementI18n::tr("One or more rules failed validation and could not be saved. See the log for "
                                       "details."));
            return;
        }
        m_reloadSkippedDuringCommit = skippedReload;
        sendPush(moved, *payload, conflictAtDispatch, /*repush=*/true);
        return;
    }
    // Re-baseline to the set we actually PUSHED (not m_model.rules(), which
    // may carry a CRUD edit that landed during the wire round-trip and was
    // NOT persisted). Baselining the pushed set keeps such an in-flight edit
    // correctly dirty (the applyResult → reconcile re-marks it).
    //
    // `rules` equals what the daemon persisted, but NOT because the two
    // filters coincide. The daemon side is strictly STRICTER: its parse
    // path (RuleSet::fromJson → Rule::fromJson → RuleAction::fromJson)
    // enforces the descriptor's `allowedKeys` strict-key rejection BEFORE
    // its ActionRegistry::validate call, while the client-side
    // Rule::isValid check pushPayload runs (via RuleSet::setRules) calls
    // only validate() and never inspects param keys. A Rule whose action
    // carried an undeclared param key would pass here and be dropped on
    // arrival. That skew is unreachable today only because every in-memory
    // Rule originates from RuleAction::fromJson (already key-filtered) or
    // from the rule builder, which writes only declared keys. That is a
    // provenance guarantee, not a shared-predicate one, and a new Rule
    // producer that synthesizes params by hand would break it. (Both sides
    // also drop duplicate ids, and the accepted-count bail refuses the push
    // on any shortfall, so a duplicate cannot slip through either.) As a
    // backstop, a divergence is not silent forever: the daemon's
    // rulesChanged broadcast drives reload() → fetchAndLoad, which
    // re-baselines from the daemon's authoritative set.
    m_savedRules = rules;
    m_daemonRulesWhileDirty.reset();
    m_asyncCommitInFlight = false;
    setDaemonChangedWhileDirty(false);
    if (moved != rules) {
        // The desktops changed again while the second push was on the wire.
        // The daemon can hold the old numbers, so the save did not work. The
        // snapshot is the pushed set, so the page stays dirty with the moved
        // rules and the next save writes them. The daemon can have moved the
        // set itself, and its rulesChanged can come after this reply. Then
        // the fetch raises the conflict, and the user reviews the rules
        // before the save.
        setDirty(true);
        Q_EMIT applyResult(false,
                           PlacementI18n::tr("The desktop numbers changed during the save. Save again to "
                                             "store the rules with the new desktop numbers."));
        return;
    }
    setDirty(false);
    Q_EMIT applyResult(true, QString());
}

void RuleController::failPush(bool conflictAtDispatch, bool skippedReload, const QString& message)
{
    m_asyncCommitInFlight = false;
    // A failed push leaves the page dirty for retry. Restore the conflict
    // flag to what the dispatch knew, plus any signal that reload() skipped
    // while the push was in flight. A failed push changes nothing on the
    // daemon side, so a skipped signal is not its echo. It is a foreign
    // write that the retry must be warned about, or, after the second push
    // of a save, the echo of the first push. This must not clear a conflict
    // that was latched before, just because the (forced) push failed. It
    // must not keep a latch that the echo of the push raised either.
    m_daemonRulesWhileDirty.reset();
    setDaemonChangedWhileDirty(conflictAtDispatch || skippedReload);
    Q_EMIT applyResult(false, message);
    // A skipped rulesChanged can be the daemon's own move of its rules in a
    // renumber, which the page holds already. The fetch compares the sets
    // (onDaemonRules) and clears the conflict when they match.
    if (skippedReload && !conflictAtDispatch) {
        fetchAndLoad();
    }
}

void RuleController::fetchAndLoad(bool fromRevert)
{
    // Asynchronous `getAllRules`. The reply handler repopulates the model.
    // Bound to `this` for parent, so a controller teardown before the reply
    // arrives cancels the watcher cleanly (no dangling lambda).
    auto* watcher = new QDBusPendingCallWatcher(m_daemonCalls.getAllRules(), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, fromRevert](QDBusPendingCallWatcher* w) {
        w->deleteLater();
        // The reply message, as in onPushReply. A reply that carries
        // no string reads as an empty payload, which onDaemonRules refuses.
        const QDBusMessage reply = w->reply();
        if (w->isError()) {
            // Daemon unreachable or method missing. Leave the model and the
            // dirty bit untouched so a staged-but-unsavable edit isn't silently
            // dropped. `daemonReachable` flips so the page can surface the
            // warning banner. A dirty page cannot compare the daemon's set
            // with its snapshot now, so it raises the conflict, as it did
            // before reload() compared the sets.
            qCWarning(lcConfig) << "RuleController::fetchAndLoad: getAllRules failed —" << w->error().message();
            setDaemonReachable(false);
            if (fromRevert) {
                Q_EMIT revertFinished(false);
            } else if (m_dirty) {
                m_daemonRulesWhileDirty.reset();
                setDaemonChangedWhileDirty(true);
            }
            return;
        }
        setDaemonReachable(true);
        const QVariantList answer = reply.arguments();
        const bool isString = answer.size() == 1 && answer.constFirst().typeId() == QMetaType::QString;
        onDaemonRules(isString ? answer.constFirst().toString() : QString(), fromRevert);
    });
}

void RuleController::onDaemonRules(const QString& json, bool fromRevert)
{
    RuleSet set;
    bool jsonOk = true;
    if (json.isEmpty()) {
        // An empty payload is NOT an empty rule set. getAllRules serializes
        // a RuleSet, and even a set with no rules comes back as a JSON
        // object carrying `_version` and an empty `rules` array. Thus an
        // empty string means the daemon could not produce its store at all.
        // Decoding it as "no rules" stomped both the model and the saved
        // snapshot with an empty set, and the user's rules then looked
        // deleted. Treat it exactly like malformed JSON below: leave the
        // model alone and let the user retry.
        qCWarning(lcConfig) << "RuleController::fetchAndLoad: daemon returned an empty rule payload";
        jsonOk = false;
    } else {
        QJsonParseError err;
        const QJsonDocument doc = QJsonDocument::fromJson(json.toUtf8(), &err);
        if (err.error == QJsonParseError::NoError && doc.isObject()) {
            set = RuleSet::fromJson(doc.object()).value_or(RuleSet{});
        } else {
            // Malformed JSON: the daemon answered but with a corrupt store.
            // Do NOT stomp the existing model with an empty set: a single
            // corrupt reply could otherwise wipe the user's view of their
            // rules. Treat as transient transport error parallel to
            // reply.isError() above so the model stays intact and the
            // user can retry.
            qCWarning(lcConfig) << "RuleController::fetchAndLoad: malformed daemon JSON —" << err.errorString();
            jsonOk = false;
        }
    }
    if (!jsonOk) {
        if (fromRevert) {
            Q_EMIT revertFinished(false);
        } else if (m_dirty) {
            // The sets cannot be compared, so the conflict stays raised.
            m_daemonRulesWhileDirty.reset();
            setDaemonChangedWhileDirty(true);
        }
        return;
    }
    // While the user has staged edits, a fetch that is not a revert does
    // not stomp them. It compares the daemon's set with the snapshot that
    // the edits started from. When they differ, someone else wrote the
    // rules: flag daemonChangedWhileDirty so the page can warn before a
    // save overwrites the daemon's newer set. When they match, the
    // rulesChanged was a change that the page already holds, such as the
    // daemon's move of its rules after a desktop renumber
    // (renumberDesktops), and there is no conflict.
    //
    // Do NOT emit rulesLoaded here. We did not actually load anything,
    // and downstream observers treat rulesLoaded as "the controller's
    // model now matches the daemon's authoritative set" which would be
    // false after this guard. Tests that synchronize on rulesLoaded
    // would otherwise read isDirty() before the explicit revert's
    // reply lands.
    if (!fromRevert && m_dirty) {
        m_daemonRulesWhileDirty = set.rules();
        setDaemonChangedWhileDirty(*m_daemonRulesWhileDirty != m_savedRules);
        return;
    }
    m_daemonRulesWhileDirty.reset();
    m_model.setRules(set.rules());
    // Re-baseline the per-page dirty snapshot to the daemon's authoritative set.
    captureSavedSnapshot();
    setDirty(false);
    setDaemonChangedWhileDirty(false);
    Q_EMIT rulesLoaded();
    if (fromRevert) {
        Q_EMIT revertFinished(true);
    }
}

void RuleController::onStoreRulesChanged(bool /*persisted*/)
{
    if (m_committingToStore || !m_ruleStore) {
        return;
    }
    loadFromStore(/*fromRevert=*/false);
}

void RuleController::loadFromStore(bool fromRevert)
{
    if (!m_ruleStore) {
        return;
    }
    if (m_ruleStore->loadFailed()) {
        if (fromRevert) {
            Q_EMIT revertFinished(false);
        } else if (m_dirty) {
            m_daemonRulesWhileDirty.reset();
            setDaemonChangedWhileDirty(true);
        }
        return;
    }
    const QList<Rule> storeRules = m_ruleStore->ruleSet().rules();
    if (!fromRevert && m_dirty) {
        m_daemonRulesWhileDirty = storeRules;
        setDaemonChangedWhileDirty(*m_daemonRulesWhileDirty != m_savedRules);
        return;
    }
    m_daemonRulesWhileDirty.reset();
    m_model.setRules(storeRules);
    captureSavedSnapshot();
    setDirty(false);
    setDaemonChangedWhileDirty(false);
    Q_EMIT rulesLoaded();
    if (fromRevert) {
        Q_EMIT revertFinished(true);
    }
}

void RuleController::reload()
{
    if (m_ruleStore) {
        if (m_committingToStore) {
            return;
        }
        {
            const QScopedValueRollback<bool> guard(m_committingToStore, true);
            m_ruleStore->load();
        }
        loadFromStore(/*fromRevert=*/false);
        return;
    }
    // A daemon `rulesChanged` broadcast routes here. If the user has unsaved
    // staged edits, re-fetching would stomp them. Skip the refresh and keep
    // the staged set. The explicit revert() path calls fetchAndLoad()
    // directly so it bypasses this guard.
    if (m_asyncCommitInFlight) {
        // Almost always our OWN write echoing back. The daemon emits
        // rulesChanged while it handles setAllRules, so the echo can land
        // before the reply that clears m_dirty. The guard below would then
        // latch daemonChangedWhileDirty over a conflict that never happened.
        // Record that a signal was skipped, and let the reply decide
        // (onPushReply). On a successful push, D-Bus FIFO ordering makes the
        // skip safe. A signal ordered before our reply is the echo or a write
        // that our push superseded. A later foreign write's signal arrives
        // after the reply clears the guard. On a failed push, failPush
        // re-latches the conflict from this flag, and fetches to compare the
        // sets when no conflict was latched at dispatch.
        m_reloadSkippedDuringCommit = true;
        return;
    }
    if (m_dirty) {
        // The staged set may now differ from the daemon's newer rules. Flag
        // it at once, so that a save before the fetch below answers cannot
        // silently overwrite the daemon-side changes (lost update). The
        // fetch compares the daemon's set with the saved snapshot
        // (onDaemonRules) and clears the flag when they match, as after the
        // daemon's own move of its rules in a desktop renumber.
        m_daemonRulesWhileDirty.reset();
        setDaemonChangedWhileDirty(true);
    }
    fetchAndLoad();
}

void RuleController::asyncCommit(bool force)
{
    // Push the staged rule set to the daemon and emit applyResult on the
    // reply. Clean state is emitted as applyResult(true, "");
    // refusals + transport errors carry an explanatory message.
    //
    // Refuse re-entrant invocation while a prior setAllRules push is
    // outstanding. A second push would race the first reply (both
    // would call setDirty(false) and emit applyResult), and the
    // daemon receives two identical writes for one user action.
    if (m_asyncCommitInFlight) {
        Q_EMIT applyResult(false, PlacementI18n::tr("A save is already in flight."));
        return;
    }
    if (!m_dirty) {
        Q_EMIT applyResult(true, QString());
        return;
    }
    const auto refuseUnwritten = [this] {
        Q_EMIT applyResult(false,
                           PlacementI18n::tr("Could not save window rules to disk. Check that rules.json is "
                                             "readable and writable."));
    };
    if (m_ruleStore && m_ruleStore->loadFailed()) {
        // The store refuses each write until the next good load, so look at the
        // file again. This is outside the commit guard, so that rules another
        // process wrote meanwhile count as a conflict below.
        const QList<Rule> known = m_ruleStore->ruleSet().rules();
        m_ruleStore->load();
        if (m_ruleStore->loadFailed()) {
            refuseUnwritten();
            return;
        }
        // "Save anyway" was for the rules that the page warned about, not for
        // the ones that came only now.
        force = force && m_ruleStore->ruleSet().rules() == known;
    }
    if (m_ruleStore && m_daemonChangedWhileDirty && !m_daemonRulesWhileDirty) {
        // A broken file raised this conflict. The store tells nothing when the
        // repaired file has the rules that it had, so compare them now.
        loadFromStore(/*fromRevert=*/false);
    }
    if (m_daemonChangedWhileDirty && !force) {
        qCWarning(lcConfig) << "RuleController::asyncCommit: refusing to push — daemon rules changed while the "
                               "page had staged edits; review or force-overwrite required";
        Q_EMIT applyResult(false,
                           PlacementI18n::tr("The daemon's rules changed while you were editing. Review or use "
                                             "Save anyway to overwrite."));
        return;
    }
    if (m_ruleStore) {
        const QList<Rule> rules = m_model.rules();
        if (!pushPayload(rules)) {
            Q_EMIT applyResult(false,
                               PlacementI18n::tr("One or more rules failed validation and could not be saved. See the "
                                                 "log for details."));
            return;
        }
        const QScopedValueRollback<bool> commitGuard(m_committingToStore, true);
        // commitAllRules() keeps the old rules when the write is refused. Do not
        // load here. The page would not learn of the rules of another process,
        // and its next save would delete them.
        if (!m_ruleStore->commitAllRules(rules)) {
            refuseUnwritten();
            return;
        }
        // Reload under the guard so the model and baseline adopt any concurrent
        // external rules that RuleStore::save()'s 3-way merge preserved on disk.
        m_ruleStore->load();
        if (!m_ruleStore->loadFailed()) {
            m_model.setRules(m_ruleStore->ruleSet().rules());
        } else {
            m_model.setRules(rules);
        }
        captureSavedSnapshot();
        m_daemonRulesWhileDirty.reset();
        setDaemonChangedWhileDirty(false);
        setDirty(false);
        // The page can also commit outside a save, to overwrite the rules of
        // another process.
        Q_EMIT filesWritten();
        Q_EMIT applyResult(true, QString());
        return;
    }
    if (!pushToDaemonAsync(m_model.rules())) {
        // The up-front client validation failed (a rule was rejected
        // before any wire dispatch). pushToDaemonAsync already logged a
        // diagnostic; surface a user-readable error so the chrome can
        // toast / banner the failure rather than leaving the page in a
        // silent-fail "still dirty" state.
        Q_EMIT applyResult(false,
                           PlacementI18n::tr("One or more rules failed validation and could not be saved. See the "
                                             "log for details."));
    }
    // onPushReply or failPush emits applyResult when the save ends, after a
    // second push when a renumber moved the pushed rules, so there is
    // nothing to do here.
}

void RuleController::renumberDesktops(const PhosphorEngine::DesktopRemap& remap)
{
    if (remap.isIdentity()) {
        return;
    }
    // The daemon's answer comes through a blocking call. Ask only when the
    // renumber moves a rule of the page. The answer only narrows the rules
    // that move, so when the renumber moves none with every rule in reach,
    // it moves none with the answer either.
    const auto moves = [&remap](const QList<Rule>& rules) {
        return PhosphorEngineRuntime::renumberDesktopRules(rules, remap).has_value();
    };
    if (!moves(m_savedRules) && !moves(m_model.rules()) && !(m_pushedRulesMoved && moves(*m_pushedRulesMoved))) {
        return;
    }
    // One answer for every list, so that they move under the same filter.
    const bool held = m_windowRulesHeld && m_windowRulesHeld();
    m_savedRules = renumberedRules(m_savedRules, remap, held);
    if (m_pushedRulesMoved) {
        m_pushedRulesMoved = renumberedRules(*m_pushedRulesMoved, remap, held);
    }
    const QList<Rule> staged = renumberedRules(m_model.rules(), remap, held);
    if (staged != m_model.rules()) {
        m_model.setRules(staged);
    }
    // A rulesChanged that the daemon sent for this renumber before the page
    // heard of it raised the conflict against the old snapshot. The moved
    // snapshot now matches that set, so it was no conflict.
    if (m_daemonChangedWhileDirty && m_daemonRulesWhileDirty && *m_daemonRulesWhileDirty == m_savedRules) {
        setDaemonChangedWhileDirty(false);
    }
}

QList<Rule> RuleController::renumberedRules(const QList<Rule>& rules, const PhosphorEngine::DesktopRemap& remap,
                                            bool windowRulesHeld)
{
    // The daemon's own move (EngineRuntime::onDesktopsRenumbered), so the
    // page and the daemon end on the same rules.
    return PhosphorEngineRuntime::renumberDesktopRules(rules, remap,
                                                       PhosphorEngineRuntime::holdWindowRulesWhile(windowRulesHeld, {}))
        .value_or(rules);
}

RuleController::DaemonCalls RuleController::withDefaults(DaemonCalls calls)
{
    if (!calls.getAllRules) {
        calls.getAllRules = [] {
            return PhosphorProtocol::ClientHelpers::asyncCall(QString(PhosphorProtocol::Service::Interface::Rules),
                                                              QStringLiteral("getAllRules"));
        };
    }
    if (!calls.setAllRules) {
        calls.setAllRules = [](const QString& rulesJson) {
            return PhosphorProtocol::ClientHelpers::asyncCall(QString(PhosphorProtocol::Service::Interface::Rules),
                                                              QStringLiteral("setAllRules"), {rulesJson});
        };
    }
    return calls;
}

void RuleController::setWindowRulesHeldProvider(std::function<bool()> provider)
{
    m_windowRulesHeld = std::move(provider);
}

void RuleController::revert()
{
    if (m_ruleStore) {
        {
            const QScopedValueRollback<bool> guard(m_committingToStore, true);
            m_ruleStore->load();
        }
        loadFromStore(/*fromRevert=*/true);
        return;
    }
    // Discard staged edits by re-fetching the daemon's authoritative set,
    // and bypass reload()'s dirty guard. fetchAndLoad() is async; the reply
    // handler clears the dirty bit only on success. A failed re-fetch keeps
    // the page dirty (and `daemonReachable` false) rather than silently
    // dropping the staged edits.
    //
    // Tag this fetch explicitly as fromRevert=true so the reply handler
    // emits revertFinished. The composition of the module connects a PERMANENT
    // listener to it (module/placementcomposition.cpp, next to the rulesLoaded
    // and applyResult ones) which re-derives the page's dirty state from userRulesDirty, so a
    // failed revert re-adds the "rules" entry that the surrounding
    // setNeedsSave(false) blanket-clear had dropped, and a successful one
    // leaves the page clean. The prior counter-based tagging was
    // spoofable by a concurrent daemon broadcast: a reload() arriving
    // mid-revert would read m_pendingRevertFetches > 0 and tag itself
    // as fromRevert, emitting a spurious revertFinished(true).
    fetchAndLoad(/*fromRevert=*/true);
}

// NOTE: the user-rule dirty check + global managed reset methods
// (captureSavedSnapshot, userRulesDirty, resetManagedDefaults) live in
// rulecontroller_baseline.cpp.

int RuleController::bandBaseForSection(RuleModel::Section section)
{
    switch (section) {
    case RuleModel::Section::Advanced:
        return kAdvancedBandBase;
    case RuleModel::Section::Monitor:
    case RuleModel::Section::Activity:
        return kContextBandBase;
    case RuleModel::Section::Application:
        return kApplicationBandBase;
    case RuleModel::Section::Animation:
        return kAnimationBandBase;
    case RuleModel::Section::System:
        // Managed System rules keep their pinned INT_MIN priority. They are
        // never renumbered by renormalizePriorities (the managed guard skips
        // them). Report INT_MIN so a System rule seeds below every user rule.
        return std::numeric_limits<int>::min();
    }
    return kAnimationBandBase;
}

void RuleController::renormalizePriorities()
{
    // Priority is a single GLOBAL list-order sequence: earlier list row ⇒ higher
    // priority, full stop. There are no priority bands. A rule's precedence is
    // purely its position in the one flat list, and the user can freely
    // interleave rules from what used to be separate "sections" (sections are
    // now only a display label + a default-seeding hint, see
    // bandSeededInsertIndex). The evaluator only ever reads this integer
    // (descending, list-order tie-break), so a flat global sequence evaluates
    // identically to the old banded scheme. It just lets cross-section drags
    // actually change who wins.
    //
    // Invoked ONLY when list order changes: on a drag-reorder (moveRule) and
    // when a rule is added (addRuleFromJson). An in-place edit
    // (updateRuleFromJson) never reorders the list, so it does not call this:
    // the Advanced editor exposes `priority` directly and an explicit edit there
    // is honored verbatim until the next reorder. Only the priority changes,
    // so push through setPriorities() so the model emits a single
    // dataChanged(PriorityRole) instead of a full reset.
    const QList<Rule>& rules = m_model.rules();
    const int n = rules.size();
    QList<int> priorities;
    priorities.resize(n);
    // Spaced by kStep so a manual Advanced-editor priority edit has room to land
    // between two neighbors before the next reorder renumbers. Start from the
    // top (highest priority = first row) and step down.
    constexpr int kStep = 16;
    int userCount = 0;
    for (int i = 0; i < n; ++i) {
        if (!rules.at(i).managed)
            ++userCount;
    }
    int rank = userCount;
    for (int i = 0; i < n; ++i) {
        // A managed rule (now only a stale appearance baseline from an older build,
        // before appearance moved to config) carries a pinned priority (INT_MIN)
        // that fixes it below every user rule regardless of list position. Never
        // re-stamp it, or it'd jump above user rules.
        if (rules.at(i).managed) {
            priorities[i] = rules.at(i).priority;
            continue;
        }
        priorities[i] = rank * kStep;
        --rank;
    }
    m_model.setPriorities(priorities);
}

int RuleController::bandSeededInsertIndex(const Rule& rule) const
{
    // Seed the new rule's DEFAULT position by band so defaults stay sensible (a
    // new Advanced rule starts high, a new Animation rule starts low) even
    // though priority is now one free-form global sequence. Insert above the
    // first existing rule of a strictly lower band, or above the managed block.
    // Existing same-band rules are stepped over, so the new rule lands at the
    // bottom of its own tier (just above the next lower band), keeping
    // earlier-added rules ahead of it within the tier. The user can drag it
    // anywhere afterwards.
    const int band = bandBaseForSection(RuleModel::sectionFor(rule));
    const QList<Rule>& rules = m_model.rules();
    // Where the managed block starts, if there is one. Managed rules are SKIPPED
    // by the band walk rather than ending it: they carry a pinned INT_MIN
    // priority that puts them below every user rule whatever their list
    // position, so their band says nothing about where a new rule belongs. The
    // old early return meant a single managed rule dragged to row 0 made every
    // new rule of every section insert at the top.
    int firstManaged = -1;
    for (int i = 0; i < rules.size(); ++i) {
        const Rule& r = rules.at(i);
        if (r.managed) {
            if (firstManaged < 0)
                firstManaged = i;
            continue;
        }
        if (bandBaseForSection(RuleModel::sectionFor(r)) < band)
            return i;
    }
    // No lower band among the user rules: land above the managed block if there
    // is one (that was the point of the old early return), otherwise at the end.
    return firstManaged >= 0 ? firstManaged : rules.size();
}

QVariantMap RuleController::newEmptyRule(const QString& subject) const
{
    return RuleTemplates::newEmptyRule(subject);
}

QVariantList RuleController::ruleTemplates() const
{
    return RuleTemplates::ruleTemplates();
}

QVariantMap RuleController::newRuleFromTemplate(const QString& templateId) const
{
    return RuleTemplates::newRuleFromTemplate(templateId);
}

QString RuleController::addRuleFromJson(const QVariantMap& ruleJson)
{
    // The editor sheet may hand back a map with no id (a never-stored rule).
    // Inject a fresh UUID into the JSON *before* Rule::fromJson runs.
    // fromJson rejects an id-less object outright, so generating the id after
    // the fact would silently drop the name / match / actions the user built.
    QJsonObject obj = QJsonObject::fromVariantMap(ruleJson);
    const QString idStr = obj.value(QLatin1String("id")).toString();
    if (idStr.isEmpty() || QUuid::fromString(idStr).isNull()) {
        obj.insert(QLatin1String("id"), QUuid::createUuid().toString());
    }
    const auto parsed = Rule::fromJson(obj);
    if (!parsed || !parsed->isValid()) {
        qCWarning(lcConfig) << "RuleController::addRuleFromJson: rejecting malformed rule payload";
        return QString();
    }
    // Insert at the band-seeded position so a new rule's DEFAULT precedence
    // reflects its section (Advanced high, Animation low) rather than always
    // landing at the bottom of the flat list. The user can drag it afterwards.
    if (!m_model.addRuleAt(*parsed, bandSeededInsertIndex(*parsed))) {
        qCWarning(lcConfig) << "RuleController::addRuleFromJson: model rejected rule" << parsed->id.toString()
                            << "(id collision or invalid)";
        return QString();
    }
    // Re-stamp priorities so list order maps onto evaluation order exactly as it
    // does after a drag-reorder.
    renormalizePriorities();
    setDirty(true);
    return parsed->id.toString();
}

bool RuleController::updateRuleFromJson(const QVariantMap& ruleJson)
{
    Rule rule = ruleFromVariant(ruleJson);
    if (rule.id.isNull()) {
        // ruleFromVariant() yields a null-id rule when Rule::fromJson
        // rejects the payload (malformed map, missing/invalid id).
        qCWarning(lcConfig) << "RuleController::updateRuleFromJson: rejecting malformed rule payload";
        return false;
    }
    // A managed rule (now only a stale appearance baseline left by an older build
    // until the daemon strips it) is app-owned: a save must never demote it to a
    // user rule, retarget its catch-all match, or unpin its priority.
    // Force-preserve those from the stored rule regardless of the payload.
    const Rule existing = m_model.ruleById(rule.id);
    if (existing.managed) {
        rule.managed = true;
        rule.priority = existing.priority;
        rule.match = existing.match;
    }
    const RuleModel::UpdateResult result = m_model.updateRule(rule);
    switch (result) {
    case RuleModel::UpdateResult::NotFound:
        qCWarning(lcConfig) << "RuleController::updateRuleFromJson: no rule with id" << rule.id.toString();
        return false;
    case RuleModel::UpdateResult::Unchanged:
        // A genuine no-op save. The rule is unchanged, so do not dirty the
        // page. Still report success: the caller's "save" intent succeeded.
        return true;
    case RuleModel::UpdateResult::Applied:
        setDirty(true);
        return true;
    case RuleModel::UpdateResult::AppliedSectionChanged:
        // The edit reclassified the rule's section (e.g. adding an animation
        // action moves a Monitor rule to Animation). Section no longer feeds
        // priority (only list position does) and the in-place edit leaves the
        // row where it was, so this re-stamp is normally a no-op. It is kept to
        // re-sync PriorityRole with model row order in case an earlier explicit
        // priority edit (the Applied path, which does not renormalize) had
        // diverged the two. A same-section edit keeps any explicit priority
        // verbatim.
        renormalizePriorities();
        setDirty(true);
        return true;
    }
    return false;
}

bool RuleController::removeRule(const QString& ruleId)
{
    const QUuid id = QUuid::fromString(ruleId);
    if (id.isNull()) {
        // Distinguish "you sent garbage" from "rule doesn't exist". Both
        // return false but the garbage path deserves a warning so a buggy
        // caller doesn't silently fail in production.
        if (!ruleId.isEmpty()) {
            qCWarning(lcConfig) << "RuleController::removeRule: invalid UUID:" << ruleId;
        }
        return false;
    }
    if (!m_model.removeRule(id)) {
        return false;
    }
    setDirty(true);
    return true;
}

QString RuleController::duplicateRule(const QString& ruleId)
{
    const Rule source = m_model.ruleById(QUuid::fromString(ruleId));
    if (source.id.isNull()) {
        return QString();
    }
    Rule clone = source;
    clone.id = QUuid::createUuid();
    // A duplicate of a managed rule is an ordinary user rule. The managed flag
    // (non-deletable, pinned priority) does not carry over.
    clone.managed = false;
    // Auto-suffix the name when the source has one so the two rules don't
    // share an identical label in the list. An empty source name stays empty.
    // The matchSummary will distinguish the clone in that case (and the
    // user typically renames immediately on duplicate anyway).
    if (!source.name.isEmpty()) {
        // Walk existing rules ONCE into a name → present set, then
        // probe candidate names against the set so duplicating into a
        // list with M existing duplicates is O(N + M) instead of
        // O(N · M) (the prior shape walked all N rules per candidate
        // probe). Three duplicates of the same source still land as
        // "X (copy)", "X (copy) 2", "X (copy) 3".
        QSet<QString> takenNames;
        const auto& existing = m_model.rules();
        takenNames.reserve(existing.size());
        for (const Rule& r : existing)
            takenNames.insert(r.name);
        const QString base = PlacementI18n::tr("%1 (copy)").arg(source.name);
        QString candidate = base;
        int n = 2;
        while (takenNames.contains(candidate))
            candidate = base + QStringLiteral(" %1").arg(n++);
        clone.name = candidate;
    }
    // Locate the source's slot ONCE and insert the clone directly into
    // sourceIndex+1 via addRuleAt. The old shape fired addRule (append)
    // + up to two moveRule() calls + a final renormalize, producing
    // four model signals per Duplicate click. Now one beginInsertRows/
    // endInsertRows pair carries everything.
    int sourceIndex = -1;
    const auto& rules = m_model.rules();
    for (int i = 0; i < rules.size(); ++i) {
        if (rules.at(i).id == source.id) {
            sourceIndex = i;
            break;
        }
    }
    // Source vanished between ruleById() and this lookup (concurrent
    // teardown / race). Bail out instead of inserting at a guessed
    // index that could land in the wrong section.
    if (sourceIndex < 0) {
        qCWarning(lcConfig) << "RuleController::duplicateRule: source rule disappeared during clone"
                            << source.id.toString();
        return QString();
    }
    if (!m_model.addRuleAt(clone, sourceIndex + 1)) {
        qCWarning(lcConfig) << "RuleController::duplicateRule: model rejected clone" << clone.id.toString();
        return QString();
    }
    // The clone inherited the source's priority verbatim. Re-stamp the global
    // list-order priorities so the clone, inserted directly after the source,
    // gets a distinct rank and evaluates immediately after it instead of tying on
    // the inherited integer. Mirrors the renormalize call addRuleFromJson does.
    renormalizePriorities();
    setDirty(true);
    return clone.id.toString();
}

bool RuleController::setRuleEnabled(const QString& ruleId, bool enabled)
{
    Rule rule = m_model.ruleById(QUuid::fromString(ruleId));
    if (rule.id.isNull()) {
        return false;
    }
    if (rule.enabled == enabled) {
        // No-op: the rule is already in the requested state. Report success so
        // a QML caller toggling a switch into its current state doesn't surface
        // a spurious "save failed" toast.
        return true;
    }
    rule.enabled = enabled;
    // The enabled-flag flip is guaranteed a real change (guarded above), so
    // anything other than Applied is a model-level failure.
    if (m_model.updateRule(rule) != RuleModel::UpdateResult::Applied) {
        return false;
    }
    setDirty(true);
    return true;
}

bool RuleController::moveRule(const QString& ruleId, const QString& beforeRuleId)
{
    // Capture order BEFORE the move so a no-op move (drop a rule on its
    // own slot, or the slot immediately after, both of which the model accepts
    // and returns true for) doesn't flip the dirty flag. The model has its
    // own no-op short-circuit but reports success either way; the user-
    // visible "drag-drop back to where it started" should never pollute
    // the dirty state.
    QList<QUuid> before;
    before.reserve(m_model.rules().size());
    for (const Rule& r : m_model.rules()) {
        before.append(r.id);
    }
    if (!m_model.moveRule(QUuid::fromString(ruleId), QUuid::fromString(beforeRuleId))) {
        return false;
    }
    bool actuallyMoved = false;
    const auto& after = m_model.rules();
    if (after.size() != before.size()) {
        actuallyMoved = true;
    } else {
        for (int i = 0; i < after.size(); ++i) {
            if (after.at(i).id != before.at(i)) {
                actuallyMoved = true;
                break;
            }
        }
    }
    if (!actuallyMoved) {
        return true;
    }
    renormalizePriorities();
    setDirty(true);
    return true;
}

QVariantMap RuleController::ruleJson(const QString& ruleId) const
{
    const Rule rule = m_model.ruleById(QUuid::fromString(ruleId));
    return rule.id.isNull() ? QVariantMap{} : rule.toJson().toVariantMap();
}

} // namespace PhosphorPlacementSettings
