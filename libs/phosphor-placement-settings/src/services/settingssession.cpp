// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The lifecycle of SettingsSession:
//   * adoptOnDiskState(): adopt whatever is on disk as the session state
//                   (settings, local rule store, daemon rules, screens,
//                   layouts) and drop every staged edit. Shared by load()
//                   and the config-import success path.
//   * load():       delegate the whole reload to adoptOnDiskState() and
//                   clear the dirty state when it comes back clean.
//   * save():       flush dirty settings to config.json, write staged quick
//                   slots to quicklayouts.json, and write staged assignments
//                   to rules.json through locked, 3-way-merged stores. The
//                   daemon picks up all three files via its file watchers.
//                   Per-page stagers (animations + rules) commit through the
//                   framework's own domain walk, not from here.
//   * defaults():   restore factory defaults, stage the daemon-backed
//                   clears the config reset cannot cover, and recompute
//                   the dirty set.
// The dirty tracking and the value truth are settingssession_pagestate.cpp,
// and Reset and Discard of a page settingssession_pagereset.cpp.

#include "settingssession.h"
#include <PhosphorEngineRuntime/ConfigLogging.h>
#include "placementsettingsnamespace.h"

#include <PhosphorEngineRuntime/ConfigDefaults.h>

#include "services/settingsedits.h"
#include "pages/pagekeys.h"
#include "pages/animationspagecontroller.h"
#include "pages/placementorder.h"
#include "pages/profilepagecontroller.h"
#include "pages/virtualscreenstaging.h"
#include "rules/rulecontroller.h"
#include "services/externaleditscope.h"
#include "services/layoutstore.h"
#include "services/pageregistry.h"
#include "services/stagingservice.h"
#include "utils/placementipcclient.h"
#include "utils/screenhelper.h"
#include "placementi18n.h"

#include <PhosphorPlacementIpc/Names.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorZones/LayoutRegistry.h>

#include <PhosphorEngineRuntime/Logging.h>

#include <QJsonArray>
#include <QJsonObject>
#include <QMetaMethod>
#include <QScopeGuard>
#include <QStringList>
#include <QTimer>

namespace PhosphorPlacementSettings {

SettingsSession::SettingsSession(const Services& services, QObject* parent)
    : QObject(parent)
    , m_s(services)
    , m_ipc(services.ipc)
{
    // Settings loaded config.json in its constructor. Note the quarantine
    // copies now, before anything slower runs: a daemon starting alongside
    // could move the file aside in between, and its copy must not count as
    // one that was already there.
    m_configUnreadable = m_s.settings->configUnreadable();
    m_configWaitsForConversion = m_s.settings->configWaitsForConversion();
    if (m_configUnreadable && m_s.settings->usesConfigMigrationHost()) {
        m_quarantineCopiesWhenUnreadable = quarantineCopyStamps(m_s.settings->configFilePath());
    }
    // From here on Settings announces flips.
    connect(m_s.settings, &Settings::configUnreadableChanged, this, &SettingsSession::refreshConfigUnreadable);
}

SettingsSession::~SettingsSession()
{
    if (m_ipc) {
        if (m_settingsChangedSub != 0) {
            m_ipc->unsubscribe(m_settingsChangedSub);
        }
        if (m_settingsAppliedSub != 0) {
            m_ipc->unsubscribe(m_settingsAppliedSub);
        }
        if (m_rulesChangedSub != 0) {
            m_ipc->unsubscribe(m_rulesChangedSub);
        }
        if (m_slotsChangedSub != 0) {
            m_ipc->unsubscribe(m_slotsChangedSub);
        }
    }
}

bool SettingsSession::needsSave() const
{
    return m_s.pages->hasDirtyPages();
}

bool SettingsSession::loading() const
{
    return m_loading || m_s.pages->navigating();
}

void SettingsSession::connectSettingsEdits()
{
    // Mark needsSave when any Settings property changes (from QML edits).
    // Use a meta-object connection to catch all NOTIFY signals.
    //
    // QMetaMethod::fromSignal over a private forwarder signal, not a
    // string-based indexOfSlot lookup: routing through a signal-to-signal hop
    // keeps the connect(QMetaMethod, QMetaMethod) overload (the only path that
    // lets us connect a property notifySignal (discovered reflectively) to a
    // sink) while making the sink side PMF-typed at compile time. A rename of
    // `onSettingsPropertyChanged` or `_settingsPropertyNotifyForwarder` fails
    // compilation instead of silently no-op'ing the entire dirty-tracking loop.
    static const QMetaMethod settingsChangedSink =
        QMetaMethod::fromSignal(&SettingsSession::_settingsPropertyNotifyForwarder);
    connect(this, &SettingsSession::_settingsPropertyNotifyForwarder, this,
            &SettingsSession::onSettingsPropertyChanged);
    PhosphorPlacementSettings::connectSettingsEdits(*m_s.settings, this, settingsChangedSink);

    // A number can replace the same number that the style of the tabs gives.
    // The property does not move then, so it has no NOTIFY, but the stored
    // value is an edit that Save must write.
    connect(m_s.settings, &Settings::valueChanged, this, [this](const QString& group, const QString& key) {
        if (group == ConfigDefaults::scrollingTabIndicatorGroup()
            && (key == ConfigDefaults::widthKey() || key == ConfigDefaults::cornerRadiusKey())) {
            onSettingsPropertyChanged();
        }
    });

    // Per-screen override maps and splits have no Q_PROPERTY, so the meta-object loop
    // above never wires their change signals. Connect them explicitly. The
    // Settings layer emits these ONLY when an override actually changes. A
    // no-op write (same value) or a rejected key early-returns without
    // emitting. So routing them through onValueBlindSettingsChanged() gives
    // change-only dirty tracking while SUSPENDING the value-based reconcile:
    // per-screen values live outside every page manifest, so the reconcile
    // would otherwise clear a page whose edit is real but invisible to it
    // (load() populates the maps directly, never via the setters, so this
    // stays quiet during load).
    // The `overrides` parts (PerScreenOverrides) do NOT mark dirty or emit
    // themselves. This change signal is the single source of truth, which is
    // also why clicking a value already set no longer flips the page to
    // "unsaved changes".
    for (void (Settings::*signal)() :
         {&Settings::perScreenAutotileSettingsChanged, &Settings::perScreenSnappingSettingsChanged,
          &Settings::perScreenZoneSelectorSettingsChanged, &Settings::perScreenScrollingZoneSelectorSettingsChanged,
          &Settings::perScreenScrollingSettingsChanged, &Settings::virtualScreenConfigsChanged}) {
        connect(m_s.settings, signal, this, &SettingsSession::onValueBlindSettingsChanged);
    }
}

void SettingsSession::subscribeToDaemon()
{
    if (!m_ipc) {
        m_ipc = m_s.ipc;
    }
    if (!m_ipc || m_subscribed) {
        return;
    }
    m_subscribed = true;
    m_settingsChangedSub =
        m_ipc->subscribe(PhosphorPlacementIpc::Target::Settings, PhosphorPlacementIpc::Event::Changed);
    m_settingsAppliedSub =
        m_ipc->subscribe(PhosphorPlacementIpc::Target::Settings, PhosphorPlacementIpc::Event::Applied);
    m_rulesChangedSub = m_ipc->subscribe(PhosphorPlacementIpc::Target::Rules, PhosphorPlacementIpc::Event::Changed);
    m_slotsChangedSub =
        m_ipc->subscribe(PhosphorPlacementIpc::Target::Assignments, PhosphorPlacementIpc::Event::SlotsChanged);

    connect(m_ipc, &PlacementIpcClient::ready, this, &SettingsSession::onDaemonReady);
    connect(m_ipc, &PlacementIpcClient::disconnected, this, [this](const QString&) {
        ++m_statusGen;
    });
    connect(m_ipc, &PlacementIpcClient::eventReceived, this,
            [this](const QString& target, const QString& signalName, const QJsonArray& args) {
                if (target == PhosphorPlacementIpc::Target::Settings
                    && signalName == PhosphorPlacementIpc::Event::Changed) {
                    onExternalSettingsChanged();
                } else if (target == PhosphorPlacementIpc::Target::Settings
                           && signalName == PhosphorPlacementIpc::Event::Applied) {
                    if (!args.isEmpty() && args.at(0).isObject()) {
                        onSettingsApplied(args.at(0).toObject());
                    }
                } else if (target == PhosphorPlacementIpc::Target::Rules
                           && signalName == PhosphorPlacementIpc::Event::Changed) {
                    const bool persisted = !args.isEmpty() && args.at(0).isObject()
                        ? args.at(0).toObject().value(QLatin1StringView("persisted")).toBool(true)
                        : true;
                    reloadLocalRuleStore(persisted);
                } else if (target == PhosphorPlacementIpc::Target::Assignments
                           && signalName == PhosphorPlacementIpc::Event::SlotsChanged) {
                    Q_EMIT quickLayoutSlotsChanged();
                }
            });
}

void SettingsSession::markQuickLayoutSlotsEdited()
{
    setNeedsSave(true);
    Q_EMIT quickLayoutSlotsChanged();
}

void SettingsSession::reloadLocalRuleStore(bool persisted)
{
    Q_UNUSED(persisted)
    if (m_s.localRuleStore) {
        m_s.localRuleStore->load();
    }
}

void SettingsSession::adoptOnDiskState()
{
    // Hold m_loading for the whole body: every step below can fire a NOTIFY that
    // routes through onSettingsPropertyChanged and would re-dirty the very pages
    // this is cleaning. The caller's setNeedsSave(false) is the authoritative
    // reset, and it runs after the flag drops.
    const ScopedFlag loadingScope(m_loading);

    // The animations page writes only config keys, so `m_s.settings->load()`
    // below reverts every value it owns. `revertPending()` exists for what
    // Settings cannot do: re-emit the page's own signals so an OPEN page
    // rebinds. It runs BEFORE the load so the page's dirty bookkeeping is
    // reset before the reload's signals arrive.
    if (m_s.animations)
        m_s.animations->revertPending();
    m_s.settings->load();
    // Settings borrows the shared local rule store, so Settings::load() above
    // deliberately does NOT reload it (the owner drives reloads, see the
    // borrowed-store note in Settings::load()). As that owner, re-read
    // rules.json here so the store matches its on-disk state.
    // Idempotent: RuleStore::load() only emits when the content differs,
    // mirroring the daemon-rulesChanged path in reloadLocalRuleStore().
    if (m_s.localRuleStore)
        m_s.localRuleStore->load();
    if (m_s.layoutStore)
        m_s.layoutStore->registry().loadAssignments();
    if (m_s.rules)
        m_s.rules->revert();
    m_s.screens->refreshScreens();
    const bool hadStagedQuickSlots = m_s.staging->hasAnyStagedQuickSlots();
    if (m_s.layoutStore)
        m_s.layoutStore->scheduleLoad();
    m_s.staging->clearAll();
    if (hadStagedQuickSlots)
        Q_EMIT quickLayoutSlotsChanged();
    m_s.virtualScreens->clear();
    // Each order announces only a transition (CLAUDE.md's "only emit
    // signals when value actually changes" rule), so the startup load with
    // nothing staged re-walks no binding.
    for (PlacementOrder* order : {m_s.snappingOrder, m_s.tilingOrder, m_s.scrollingOrder}) {
        order->discard();
    }
}

void SettingsSession::adoptImportedFiles()
{
    m_pendingExternalReload = false;
    adoptOnDiskState();
    setNeedsSave(false);
}

bool SettingsSession::configWaitsForConversion() const
{
    return m_s.settings->configWaitsForConversion();
}

QString SettingsSession::configFilePath() const
{
    return m_s.settings->configFilePath();
}

void SettingsSession::load()
{
    // A full load adopts the on-disk state wholesale, which is everything a
    // reload deferred by onExternalSettingsChanged() would have done. Clear
    // the flag so the clean transition at the end of this load doesn't
    // schedule a redundant second reload.
    m_pendingExternalReload = false;
    adoptOnDiskState();
    setNeedsSave(false);
}

void SettingsSession::save()
{
    m_saving = true;
    // Released on EVERY exit (normal or exceptional) and still deferred by
    // one event-loop turn (see the comment on the deferral below). The guard
    // posts the reset rather than performing it. save() raises a suppression
    // flag and then runs code that can throw (the config write, store flushes,
    // allocations). A stranded m_saving = true makes
    // onExternalSettingsChanged drop every later host broadcast for the
    // rest of the session and savingFinished never fire, which is the exact
    // hazard defaults() guards its m_loading against with ScopedFlag. A plain
    // ScopedFlag will not do here because the reset must stay deferred.
    const auto savingRelease = qScopeGuard([this]() {
        QTimer::singleShot(0, this, [this]() {
            m_saving = false;
            // Now that m_saving has drained, downstream consumers
            // (SettingsStagingDomain in particular) can release any
            // in-flight guards and emit their applyResult signals
            // without racing this controller's deferred state reset.
            Q_EMIT savingFinished();
            // An edit of the event-loop turn after the save has no mark yet.
            settleUnmarkedEdits();
        });
    });

    // Look at an unreadable config.json again before capturing anything for
    // the rollbacks below. Settings::save() would do the same look-again, but
    // a repaired file merged in there would come after these captures, and a
    // failed write would then restore pre-repair values over the merged ones.
    // (m_saving is raised, so the adoption's NOTIFYs do not dirty pages.)
    if (m_s.settings->configUnreadable()) {
        m_s.settings->reloadPreservingLocalEdits();
    }

    // Flush the staged orders INTO Settings, but do not consume the staging
    // yet. The write has to happen before Settings::save(), because save() is
    // what persists m_s.settings-> Consuming the staged order here as well is
    // what made a failed write invisible: the ordering pages' dirty check is
    // `staged != saved`, and this write makes the two sides EQUAL. Each order
    // settles at the end of save() (endSave), keyed on whether the disk write
    // actually landed.
    for (PlacementOrder* order : {m_s.snappingOrder, m_s.tilingOrder, m_s.scrollingOrder}) {
        order->beginSave();
    }

    // Persistence phase (pre-save): staged VS configs need to be in Settings
    // before the save flushes config.json. Quick-layout slots (all three modes)
    // flush directly to quicklayouts.json through LayoutRegistry below.
    // Verdict gated like the store flushes below: a staged split whose defs
    // all failed validation is skipped rather than written, and the badge has
    // to stay lit so the user knows the edit did not persist.
    // Kept so a config write that fails can put them back: the staged split
    // stays staged for the next Save, and Settings must not carry it in the
    // meantime (a Discard clears only the staging, and any later Save would
    // write it out).
    const auto virtualScreensBeforeFlush = m_s.settings->virtualScreenConfigs();
    const bool virtualScreensPersisted = m_s.virtualScreens->flushToSettings(*m_s.settings);

    // Save main settings (includes editor settings + VS configs persisted
    // above). The verdict feeds the same commitOk gate as the store flushes:
    // Settings::save() deliberately leaves the committed baseline UNMOVED on
    // a failed disk write so the values stay discardable and the next save
    // retries. Taking the clean transition anyway made the footer report a
    // save that never landed while the manifest pages' value-based dirty
    // still read staged against the unmoved baseline.
    bool commitOk = virtualScreensPersisted;
    // Kept as its own verdict, separate from the aggregate: the ordering
    // staging below depends on whether the FILE was written, and nothing else.
    // A later store flush failing does not un-persist an order that reached
    // disk, so rolling the order back on the aggregate would strand memory
    // disagreeing with a file that is already correct.
    const bool configWritten = m_s.settings->save();
    if (!configWritten) {
        qCWarning(lcConfig) << "save: writing the config file failed — baseline unmoved, values stay staged";
        commitOk = false;
        m_s.settings->revertVirtualScreenConfigs(virtualScreensBeforeFlush);
        Q_EMIT configWriteFailed(
            QString(m_s.settings->configUnreadable() ? ReasonConfigUnreadable : ReasonConfigNotWritten));
    }

    // save() re-captured the committed baseline, so the animation controller's
    // value-based shader-tree dirty check must re-evaluate: apply() (commitPending)
    // may have run earlier in the domain walk, while the tree still read
    // "divergent" against the not-yet-recaptured baseline. This is a no-op flip
    // guard away from free when nothing changed.
    if (m_s.animations)
        m_s.animations->refreshDirtyState();

    // RuleController and AnimationsPageController are registered
    // as their own StagingDomains and the framework's applyAllAsync
    // walks them directly. Both registrations happen in
    // module/placementcomposition_register.cpp and route through
    // trackDomain() (which connects dirtyChanged + appends the
    // controller to m_domains): RuleController via
    // ModuleContext::registerPage(...), and AnimationsPageController
    // via an explicit registerDomain(...) call (it is a headless staging
    // controller, distinct from the "animations" nav-parent node).
    // Their own apply() methods drive the rule store commit (rules)
    // and the snapshot clear (animations). Calling commit/commitPending here
    // would double-dispatch (writing rules twice in the same save tick). The
    // framework owns those terminal signals. This save() handles only the
    // Settings-backed surface.

    // Settings::save() wrote the virtual screen configs to config.json above.
    // The daemon config.json watcher reloads them automatically without an
    // explicit reload call. Clear virtual screen staging once the
    // config write succeeded and every staged split passed validation.
    if (configWritten && virtualScreensPersisted) {
        m_s.virtualScreens->clear();
    }

    // Flush staged quick-layout slots directly to quicklayouts.json through
    // the locked, 3-way-merged LayoutRegistry writer.
    if (m_s.staging->hasAnyStagedQuickSlots()) {
        if (!m_s.layoutStore || !m_s.staging->flushQuickSlots(m_s.layoutStore->registry())) {
            commitOk = false;
        }
    }

    // Flush staged assignment changes directly to rules.json through the
    // locked, 3-way-merged LayoutRegistry writer (preserving rule names,
    // priorities, and non-assignment actions).
    if (m_s.staging->hasPendingAssignments()) {
        if (!m_s.layoutStore) {
            commitOk = false;
        } else {
            const auto templateStillExists = [this](const QString& templateId) {
                return m_s.layoutStore->hasTemplate(templateId);
            };
            QStringList refusedTemplates;
            if (!m_s.staging->flushAssignments(m_s.layoutStore->registry(), templateStillExists, &refusedTemplates)) {
                commitOk = false;
            }
            if (!refusedTemplates.isEmpty()) {
                Q_EMIT layoutOperationFailed(
                    refusedTemplates.size() == 1
                        ? PlacementI18n::tr("A scrolling template you picked has been deleted, so that monitor kept "
                                            "its previous template. Pick one again on the Overview page.")
                        : PlacementI18n::tr("%n scrolling templates you picked have been deleted, so those monitors "
                                            "kept their previous templates. Pick them again on the Overview page.",
                                            nullptr, static_cast<int>(refusedTemplates.size())));
            }
        }
    }

    // Settle the staged orders now that the disk verdict is known. Written:
    // each drops its staged order and announces the transition. Not written:
    // each rolls Settings back to what it held before and KEEPS its staged
    // order, so the page still reads as unsaved and the user's order stays on
    // screen. The rollback's own NOTIFY is swallowed by
    // onSettingsPropertyChanged's m_saving guard, which is still raised here,
    // so it cannot re-dirty a page behind the recompute below.
    for (PlacementOrder* order : {m_s.snappingOrder, m_s.tilingOrder, m_s.scrollingOrder}) {
        order->endSave(configWritten);
    }

    // Defer `m_saving = false` to the next event-loop tick so any queued
    // settingsChanged broadcast from the daemon drains before m_saving drops.
    // Later echoes arriving after the daemon's async config.json watcher fires
    // are also handled idempotently by onExternalSettingsChanged() against the
    // committed baseline, so they never cause spurious reloads or false conflicts.
    //
    // A reload deferred while edits were pending is superseded by a save that
    // WROTE the config. onExternalSettingsChanged() already adopted the
    // external change's untouched config keys and per-screen members when it
    // arrived, and the save writes only this process's changes over the
    // file. Re-reading config.json afterwards would find nothing new. The
    // rest of the deferred state has its own path: the rules reload on the
    // rulesChanged signal of the daemon, the layouts on the reload of their
    // registry, and the save wrote the staged state. Cleared only on a
    // written config. A refused or failed write leaves the external
    // change unread on disk, and the deferred reload picks it up once the
    // pages are clean again.
    if (configWritten) {
        m_pendingExternalReload = false;
    }
    setNeedsSave(false);
    // Window-rule failure handling moved to RuleController itself
    // (see onPushReply and failPush): a failed/partial-drop push keeps the page
    // m_dirty=true and emits applyResult(false), and the framework's
    // applyAllComplete carries the error. SettingsSession::save()
    // no longer dispatches window-rule pushes (see comment above) so
    // there is no commit-result to re-flag here.
    if (!commitOk) {
        // Surface the failed daemon commit to the user, in the same shape
        // as the rules retry path. Without this, a failed batch
        // looks "saved" in the UI while the daemon never applied the
        // edits, so the next launch silently shows stale assignments.
        // MUST wrap in an external-edit envelope targeting "overview",
        // because assignments are edited from MonitorStatePage (Overview), so
        // re-flagging the active page would dirty whatever page the user
        // happens to be viewing at save time, not the page that actually
        // has the unsaved data. Same shape as the rules block above.
        //
        // "overview" is the target for all three flushes, not just
        // assignments: it is the one page that is always registered, and the
        // retained staging is what the badge is really reporting. The
        // virtual-screens and quick-shortcuts pages ALSO light on their own,
        // because their dirty state is value-based over the staging maps that
        // the failed flush just kept.
        ExternalEditScope scope(*m_s.pages, QStringLiteral("overview"));
        setNeedsSave(true);
    }
    // The deferred m_saving release and savingFinished emit ride the scope
    // guard declared at the top of this function, so an exception anywhere
    // above releases them the same way this return does.
}

void SettingsSession::defaults()
{
    // Hold m_loading = true through the ENTIRE reset cleanup, not just
    // the reset() call. revertPending() emits pendingChangesChanged
    // synchronously and the staged-order reset transitions through
    // optional<>::reset() emit NOTIFY signals, all of which route via
    // onSettingsPropertyChanged and would otherwise re-mark the active
    // page dirty before the final dirty-set computation below. Keeping the
    // gate engaged for the full body matches the load()/save() pattern and
    // gives us one clean dirtyPagesChanged emit at the end.
    //
    // ScopedFlag, not a bare pair of assignments: anything below can throw
    // (a file write or QString allocation), and a stranded m_loading = true
    // swallows every subsequent edit for the rest of the session.
    ScopedFlag loadingScope(m_loading);

    // Nothing below may proceed on a reset that did not land. Settings::reset()
    // puts back what it changed, so the staged edits must stay too.
    if (!m_s.settings->reset()) {
        QLatin1String reason = ReasonResetNotWritten;
        switch (m_s.settings->resetProblem()) {
        case Settings::ResetProblem::RulesNotWritten:
            reason = ReasonRulesNotWritten;
            break;
        case Settings::ResetProblem::OnlyDisableLists:
            reason = ReasonOnlyDisableListsReset;
            break;
        default:
            if (m_s.settings->configUnreadable()) {
                reason = ReasonConfigUnreadable;
            }
            break;
        }
        qCWarning(lcConfig) << "defaults: the reset did not land:" << reason;
        Q_EMIT pageResetFailed(QString(), QString(reason));
        // A refused reset can have written a part of the files.
        Q_EMIT filesWritten();
        return;
    }
    // A factory reset that landed removed every group of the schema from the
    // file and read the file again, superseding any reload deferred while
    // edits were pending.
    // Cleared only past the refusal above: a reset that wrote nothing leaves
    // the external change unread, and the deferred reload must still run.
    m_pendingExternalReload = false;

    const bool hadStagedQuickSlots = m_s.staging->hasAnyStagedQuickSlots();
    m_s.staging->clearAll();
    m_s.virtualScreens->clear();
    // Each order announces only a transition (same rationale as load() /
    // save()).
    for (PlacementOrder* order : {m_s.snappingOrder, m_s.tilingOrder, m_s.scrollingOrder}) {
        order->discard();
    }

    // Drop the animations page's in-memory dirty memo so the page matches the
    // reset settings. The per-event timing overrides themselves are config
    // keys since schema v8, so `m_s.settings->reset()` above has already cleared
    // them. There is nothing left for a separate "reset all animation
    // customizations" entry point to do.
    //
    // The return is deliberately ignored: revertPending() drops a memo and
    // cannot fail. It used to refuse while an async discard worker owned the
    // per-event files, and this branch raised pageResetFailed for that; the
    // worker and the files are both gone, so the branch was unreachable.
    if (m_s.animations)
        m_s.animations->revertPending();

    // Quick-layout slots live in quicklayouts.json (mode-keyed LayoutRegistry),
    // so m_s.settings->reset() above does not touch them and clearAll() only
    // drops staged edits. Stage the clears the same way per-page Reset does
    // (through the same helper), so "Restore Defaults" unassigns the slots
    // instead of leaving previous assignments on the three per-mode Quick
    // Shortcuts pages (the Workspaces page holds config keys that reset()
    // already cleared). The clears flush to quicklayouts.json on the next Save,
    // which leaves those pages legitimately dirty below.
    //
    // The loop runs over WIRE MODES, matching AssignmentEntry::Mode, the same
    // enumeration stageQuickSlotClears and flushQuickSlots key on.
    bool quickSlotsStaged = false;
    for (const int wireMode : {QuickSlotModeSnapping, QuickSlotModeTiling, QuickSlotModeScrolling}) {
        bool staged = false;
        if (!stageQuickSlotClears(wireMode, staged)) {
            Q_EMIT pageResetFailed(quickShortcutsPageId(wireMode), QString(ReasonConfigUnreadable));
            continue;
        }
        quickSlotsStaged = quickSlotsStaged || staged;
    }
    if (hadStagedQuickSlots || quickSlotsStaged)
        Q_EMIT quickLayoutSlotsChanged();

    // Refresh screen list, symmetric with load(), which calls this
    // immediately after m_s.settings->load(). reset() can change screen
    // assignments (per-screen overrides cleared) so QML monitor pages
    // need a fresh snapshot too.
    m_s.screens->refreshScreens();

    // Settings::reset() wrote config.json and rules.json directly on disk.
    // The daemon file watchers reload both automatically. Re-read the local
    // rule store and drop staged rule edits so the rules page matches disk.
    if (m_s.localRuleStore) {
        m_s.localRuleStore->load();
    }
    if (m_s.rules) {
        m_s.rules->revert();
    }

    // Drop a staged profile activation the same way the rules staging is
    // dropped. The pointer half of an activation lives in
    // ProfilePageController (staged vs committed active id), OUTSIDE the
    // config store this reset just rewrote. Its config half died with the
    // baseline re-capture, but the pointer would survive as a dirty staging
    // domain and the next Save would commit "profile X is active" over a
    // factory configuration that no longer matches it. discard() reverts the
    // staged pointer to the committed one; whether a factory reset should
    // also clear the COMMITTED pointer is a different question this
    // deliberately does not answer.
    if (m_s.profiles) {
        m_s.profiles->discard();
    }

    // A factory reset is APPLIED, not staged: m_s.settings->reset() wrote the
    // cleared configuration to disk and reloaded from it, and the daemon has
    // been notified. So the config pages are clean, and the blanket "mark every
    // page dirty" this used to do was unbacked. Every one of those pages
    // reports its dirty state value-based (owned keys against the committed
    // baseline, which reset() re-captured), so they read CLEAN no matter what
    // the dirty marks say. All the mark achieved was lighting the footer over a
    // Save that had nothing to write and a Discard that had nothing to revert.
    //
    // What IS genuinely unsaved after this is the staged quick-slot clears
    // above: they live in quicklayouts.json and flush on the next Save.
    // Those pages therefore compute dirty on their own, through the same
    // isPageDirty the rest of the app uses. No special-casing is needed here, and
    // no exclusion list to keep in step with the page tree either (the old
    // "rules" carve-out existed only because the blanket mark would have badged
    // a live, daemon-persisted page it could never clear).
    //
    // Drop m_loading before recomputing so isPageDirty sees the settled state,
    // and guard the emit on actual change to keep the emit-on-change discipline.
    loadingScope.release();
    // The recompute starts from an EMPTY set (see recomputeDirtyPages).
    // A factory reset is a clean transition unconditionally: any value-blind
    // (per-screen) edit was just reset with everything else, so the recompute
    // drops the reconcile latch even when the membership happens to match.
    m_s.pages->recomputeDirtyPages([this](const QString& page) {
        return isPageDirty(page);
    });
    Q_EMIT filesWritten();
}

} // namespace PhosphorPlacementSettings
