// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "appstate/isettingssession.h"
#include "placementsettingsnamespace.h"

#include <PhosphorEngineRuntime/Settings.h>

#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QLatin1String>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVariantList>

namespace PhosphorRules {
class RuleStore;
}
namespace PhosphorPlacementControlCore {
class PlacementIpcClient;
}

namespace PhosphorPlacementSettings {

class AnimationsPageController;
class LayoutStore;
class NamedWorkspaces;
class PageRegistry;
class PlacementOrder;
class ProfilePageController;
class RuleController;
class ScreenHelper;
class SettingsCatalog;
class StagingService;
class VirtualScreenStaging;

/// The settings session: the life of the values that the pages edit, from
/// the load to the save. It owns the lifecycle flags (saving, loading), the
/// external reload that waits for a clean app, the health of the config file
/// and the coalesced dirty reconcile. Its actions are the load, the save (in
/// its fixed order), the factory reset, and the Reset and Discard of a page.
/// It decides the value truth of each page (isPageDirty) and gives the marks
/// to the PageRegistry.
///
/// It holds the services that it saves, resets and reads, as plain pointers
/// in Services. The composition root fills each pointer when it builds that
/// service, so a service that is not built yet is null, and the session skips
/// it.
class SettingsSession : public QObject, public ISettingsSession
{
    Q_OBJECT

public:
    /// The services the session reads and writes. Not owned.
    struct Services
    {
        Settings* settings = nullptr;
        PageRegistry* pages = nullptr;
        StagingService* staging = nullptr;
        ScreenHelper* screens = nullptr;
        PhosphorRules::RuleStore* localRuleStore = nullptr;
        LayoutStore* layoutStore = nullptr;
        SettingsCatalog* catalog = nullptr;
        NamedWorkspaces* workspaces = nullptr;
        VirtualScreenStaging* virtualScreens = nullptr;
        PlacementOrder* snappingOrder = nullptr;
        PlacementOrder* tilingOrder = nullptr;
        PlacementOrder* scrollingOrder = nullptr;
        AnimationsPageController* animations = nullptr;
        RuleController* rules = nullptr;
        ProfilePageController* profiles = nullptr;
        PlacementIpcClient* ipc = nullptr;
    };

    /// Why a reset or save refused, carried by `pageResetFailed` and
    /// `configWriteFailed`. These are stable tokens the shell branches on to
    /// pick wording, not user-facing text: i18n lives in QML in this tree.
    static constexpr QLatin1String ReasonDaemonUnreachable{"daemon-unreachable"};
    static constexpr QLatin1String ReasonOverridesNotCleared{"overrides-not-cleared"};
    /// The cleared configuration could not be written, so nothing was reset.
    /// Raised by the global `defaults()` with an EMPTY page id, because a factory
    /// reset is not scoped to a page.
    static constexpr QLatin1String ReasonResetNotWritten{"reset-not-written"};
    /// rules.json cannot be read or written, so nothing was reset. Carried as
    /// ReasonResetNotWritten.
    static constexpr QLatin1String ReasonRulesNotWritten{"rules-not-written"};
    /// Only the lists that switch placement off were reset, because the config
    /// file could not be written. Carried as ReasonResetNotWritten.
    static constexpr QLatin1String ReasonOnlyDisableListsReset{"only-disable-lists-reset"};
    /// The config file could not be read, so it was not overwritten. Carried
    /// by `pageResetFailed` (a factory reset) and `configWriteFailed`.
    static constexpr QLatin1String ReasonConfigUnreadable{"config-unreadable"};
    /// The config file could be read but the write failed. Carried by
    /// `configWriteFailed`.
    static constexpr QLatin1String ReasonConfigNotWritten{"config-not-written"};
    /// The page cannot be reset (pageSupportsReset is false), so nothing was
    /// reset. Carried by `pageResetFailed`, from refuseReset.
    static constexpr QLatin1String ReasonResetUnsupported{"reset-unsupported"};

    /// @p services must hold settings, pages, staging and screens, and must
    /// outlive the session. The session reads the other pointers at each
    /// call, so the root can fill them later. It notes the health of the
    /// config file now.
    explicit SettingsSession(const Services& services, QObject* parent = nullptr);
    ~SettingsSession() override;

    /// True when a Save has something to write: a page is marked dirty.
    bool needsSave() const;
    /// True while a load, a reset or a navigation runs: the settings NOTIFYs
    /// then are not edits.
    bool loading() const;
    /// True from the start of save() to one event-loop turn after it.
    bool saving() const
    {
        return m_saving;
    }

    /// Marks the page that the edit belongs to, or clears every mark. With
    /// no page to mark, it marks each page that isPageDirty finds dirty
    /// (PageRegistry::markEdited).
    void setNeedsSave(bool needs);

    /// Returns true if the page (or any child, for parent categories like "snapping" /
    /// "tiling") has unsaved changes. For pages in the per-page config manifest (@ref
    /// pageOwnedConfigKeys) the answer is value-based (any owned key differing from the
    /// committed baseline), which stays correct across a per-page Discard/Reset. The
    /// ordering, shortcuts, virtual-screens, animation and decoration pages are
    /// value-based too, each against its own staged state, and the condensed simple pages
    /// (@ref simplePageBackingPages) answer with the union of their backing pages. Only a
    /// page in none of those groups falls back to its mark in PageRegistry.
    bool isPageDirty(const QString& page) const override;

    // ── Per-page Reset / Discard (kebab menu in the breadcrumb row) ──────────
    /// True when @p page can be reset to defaults: config-manifest pages (schema
    /// defaults, including the Windows appearance page, whose Windows.* /
    /// Gaps.* keys are plain config), the ordering pages (drop the custom order),
    /// the shortcuts pages (unassign every quick slot), the virtual screens page
    /// (unsplit every monitor), the animation pages (clear overrides + reset
    /// animation keys), the decoration pages (clear their surface root), the
    /// condensed simple pages (delegate to their backing pages), and the parent
    /// categories (reset every resettable leaf of the group), which simple mode
    /// reaches through activeDirtyScope.
    bool pageSupportsReset(const QString& page) const override;

    /// True when @p page can discard its own unsaved edits. Byte-identical to
    /// pageSupportsReset today; kept separate so the two kebab items can diverge.
    bool pageSupportsDiscard(const QString& page) const override;
    /// Reset every config key owned by @p page to its schema default, staged
    /// for the user to Save or Discard (never persisted here). Manifest pages
    /// (including Windows appearance) reset their keys; the ordering / shortcuts /
    /// virtual-screens / animation / decoration pages reset through their own
    /// staged machinery; a condensed simple page delegates to each backing page,
    /// which resets those pages' FULL key sets (wider than the subset the simple
    /// page shows, see the pageSupportsReset definition); a parent category
    /// resets its group's resettable leaves. No-op for a page with none of those.
    void resetPage(const QString& page) override;

    /// Revert every config key owned by @p page to the committed baseline,
    /// dropping that page's unsaved edits while leaving other pages untouched.
    /// Handles the same special pages as resetPage (condensed simple pages
    /// included, with the same widened scope), plus parent categories
    /// (discards every discardable child leaf, skipping the simple pages whose
    /// backing pages are siblings in that set). No-op only for a page with
    /// neither a manifest entry, a special-case branch, nor a child group.
    void discardPage(const QString& page) override;
    /// Announce a refused Reset of @p page as pageResetFailed, with
    /// ReasonResetUnsupported. A page that cannot reset calls it, so that the
    /// refusal is not silent.
    void refuseReset(const QString& page) override;

    void load();
    void save();
    void defaults() override;

    /// The files on disk were replaced by an import: adopt them the way
    /// Discard adopts a reverted state. A reload deferred by an external
    /// change would have done the same, so it is dropped.
    void adoptImportedFiles();

    /// The config file a save or reset failure names when it could not be read.
    QString configFilePath() const override;
    /// config.json could not be read, so the pages show a stand-in (defaults,
    /// for an app started on a broken file), Reset is refused and Save writes
    /// only the parts kept outside that file, until it is repaired.
    bool configUnreadable() const override
    {
        return m_configUnreadable;
    }
    bool configWaitsForConversion() const override;
    const QObject* lifetimeObject() const override
    {
        return this;
    }

    // Sync the dirty mark of @p page to its value-based dirty state
    // (isPageDirty) after a per-page Reset/Discard, emitting dirtyPagesChanged
    // when it flips so the footer's global needsSave stays consistent. Used for
    // any page whose isPageDirty is value-based: manifest, ordering, shortcuts,
    // animation and decoration pages.
    //
    // ALSO cascades to any condensed simple page backed by @p page (see
    // simplePageBackingPages): reverting a backing page must clear the stale
    // entry on the simple leaf the edit was attributed to while the user was
    // in simple mode. Both syncs share one dirtyPagesChanged emit.
    void reconcilePageDirty(const QString& page);
    // Batched variant for shared-domain groups (animation / decoration leaves)
    // and cross-module baseline updates: reconciles every listed page, drops
    // stranded unattributed edits, and emits dirtyPagesChanged at most once.
    void reconcilePagesDirty(const QSet<QString>& pages);
    // Value-based dirty attribution for the Rules page (the only page backed by
    // the RuleController model now that appearance is config): set the dirty
    // mark of "rules" (= userRulesDirty), emitting dirtyPagesChanged on a
    // change. Called on every rule-model mutation and on revert/apply completion.
    void reconcileRuleBackedDirty();

    /// Turns every NOTIFY of Settings, and its hostValueChanged, into an
    /// edit (onSettingsPropertyChanged), and every per-screen override
    /// signal into a value-blind edit. Call once, before the pages that bind
    /// Settings connect, so that an edit is marked before they rebind.
    void connectSettingsEdits();
    /// An edit of the quick layout slots of one mode: marks the page and
    /// announces the change, so that the slot cards of every mode refresh.
    void markQuickLayoutSlotsEdited();

    /// Subscribes to the placement host's settings, applied-file, rule and
    /// quick-layout-slot IPC events.
    void subscribeToDaemon();

public Q_SLOTS:
    void onSettingsPropertyChanged();
    /// Dirty-marks like onSettingsPropertyChanged but for edits whose value
    /// no page manifest can see (the per-screen overrides and the splits):
    /// latches the value-based dirty reconcile off until the next clean
    /// transition, or until each such value is back to its saved state.
    void onValueBlindSettingsChanged();
    /// Reload deferred by onExternalSettingsChanged() while edits were
    /// pending. Fire it once the app is fully clean again. Connected to
    /// dirtyPagesChanged: that is the one signal every clean-transition path
    /// emits (footer save/discard, per-page kebab Discard, the
    /// virtual-screens discard branch).
    void maybeDrainPendingExternalReload();

Q_SIGNALS:
    /// defaults() wrote the files of the settings, or a part of them before
    /// it was refused. Emitted last, after each call. A save has
    /// savingFinished().
    void filesWritten();
    /// Emitted after a `save()` call has fully completed, including the
    /// deferred `singleShot(0)` reset of the internal `m_saving` guard
    /// that drains lingering daemon broadcasts. Consumers that need to
    /// chain post-save bookkeeping (e.g. SettingsStagingDomain's async
    /// applyResult emission) MUST wait for this signal rather than
    /// inspecting state on `save()` return. The m_saving flag is still
    /// set when save() returns and a second apply can race the open
    /// window otherwise.
    void savingFinished();
    /// Save could not apply the staged assignments. The `library` part
    /// forwards it with the failures of the layout actions.
    void layoutOperationFailed(const QString& reason);
    /// Emitted when `resetPage` refuses, and (with an empty page id) when the
    /// factory reset `defaults()` does, for `ReasonResetNotWritten`,
    /// `ReasonConfigUnreadable`, `ReasonRulesNotWritten` or
    /// `ReasonOnlyDisableListsReset`. resetPage returns void and stages nothing on
    /// that path, so without this the page reconciles CLEAN and the refusal is
    /// indistinguishable from a page already at its defaults. Its two
    /// branches emit it for unrelated reasons the shell must word differently:
    ///   * `ReasonDaemonUnreachable`: a value resetPage must READ first is
    ///     unavailable, currently the daemon's quick-layout slot map.
    ///   * `ReasonOverridesNotCleared`: a WRITE was refused. An animation or decoration
    ///     override could not be cleared (an async discard still owns the snapshot map,
    ///     or a file could not be removed), with the daemon fine.
    /// refuseReset emits it too, with `ReasonResetUnsupported`, for a page
    /// that cannot be reset at all.
    /// @p reason is one of the Reason* constants above, NOT user-facing text:
    /// the shell wires i18n in QML and branches on the token.
    void pageResetFailed(const QString& page, const QString& reason);
    /// Emitted when `discardPage` refuses. It is the Discard analogue of
    /// pageResetFailed. The animation branch reconciles value-based, so a
    /// refused revert leaves the page BADGED with no other word. The only
    /// refusal is a WRITE that could not complete, so `reason` is always
    /// `ReasonOverridesNotCleared`. Since schema v8 the animation revert has
    /// no failure mode a user can reach (it refuses only with no settings
    /// object at all), so this is effectively a wiring-bug signal there.
    void pageDiscardFailed(const QString& page, const QString& reason);
    /// Emitted when `save()` could not write the config file. The values stay
    /// staged and the footer stays lit; this is the word that says why.
    /// @p reason is ReasonConfigUnreadable or ReasonConfigNotWritten.
    void configWriteFailed(const QString& reason);
    void configUnreadableChanged();
    /// The host's service started, found the config file unreadable and
    /// moved it aside (ConfigMigrationHost::quarantineCopies), so the service
    /// and this module now run without it (on defaults, or on what the host
    /// migrated from an older file). @p backupPath is where the old file went.
    void configQuarantined(const QString& backupPath);
    /// The placement host read @p file and reported one or more settings that
    /// could not be applied (`refused`, `changed`, or `unreadable`). Each entry
    /// in @p errors is `{key, reason}`.
    void settingsApplyFailed(const QString& file, const QVariantList& errors);
    /// A quick layout slot of any mode changed: an edit, a reset, a discard
    /// or a change in the daemon. Each QuickLayoutSlots part follows it.
    void quickLayoutSlotsChanged();

    /// Internal forwarder for the Settings-NOTIFY meta-object loop. See
    /// connectSettingsEdits (QMetaMethod::fromSignal vs indexOfSlot).
    void _settingsPropertyNotifyForwarder();

private Q_SLOTS:
    void onExternalSettingsChanged();
    /// The placement host came up on IPC: its startup, including any config
    /// migration that may move an unreadable config.json aside, is done. If
    /// this app is holding a stand-in for an unreadable file, look at it again
    /// now.
    void onDaemonReady();
    /// Daemon rules.changed -> reload the local rule store so the
    /// in-process LayoutRegistry assignment cascade sees rule edits.
    void reloadLocalRuleStore(bool persisted);
    /// Re-read Settings::configUnreadable() into the property, announcing a
    /// change, and note the quarantine copies that exist when it turns on.
    /// Connected to Settings::configUnreadableChanged, which every path that
    /// reads or writes config.json emits through.
    void refreshConfigUnreadable();

private:
    /// Handles a `settings.applied` IPC event (or an entry returned by
    /// `settings.status` catch-up) carrying the file name, content hash, and
    /// any refused/changed/unreadable errors reported by the host.
    void onSettingsApplied(const QJsonObject& payload, bool fromStatusCatchUp = false);
    /// Re-reads an unreadable config.json and emits configQuarantined when the
    /// host moved a broken file aside.
    void recoverReadableConfig();
    /// Queries `settings.status` on connect/reconnect to catch up any
    /// pre-existing `settings.applied` errors.
    void fetchSettingsStatus();
    /// Adopt whatever is on disk as the session's state: reload settings and the
    /// local rule store, re-fetch the daemon's rules into the rules page, refresh
    /// screens and layouts, and drop every staged edit. Shared by load() (the
    /// Discard path) and the config-import success path, which need exactly the
    /// same thing done to the in-memory session. The whole body runs under
    /// m_loading, and the caller owns the trailing setNeedsSave(false).
    void adoptOnDiskState();

    /// Reload the config store from disk keeping every unsaved edit
    /// (Settings::adoptExternalChanges) with dirty tracking suppressed, then
    /// let value truth re-decide the dirty pages. Returns true iff the on-disk
    /// baseline or readability moved (false on a late daemon echo of our own
    /// save).
    bool adoptExternalConfigKeepingEdits();
    /// Reload the clean session while preserving any host-owned edits that no
    /// page of this module tracks.
    void reloadCleanExternalState();
    /// Stage an empty layout id for every quick-layout slot of @p wireMode
    /// that currently holds one (a slot's default IS "no assignment"), setting
    /// @p stagedAny to whether anything was staged. False when the daemon's slot
    /// map could not be read, and then NOTHING is staged: an error map reads the
    /// same as "all slots already unassigned", so reporting success would show a
    /// clean page for a reset that never happened. Shared by per-page Reset and
    /// defaults(). Quick slots are daemon-backed, so Settings::reset() cannot
    /// clear them. @p wireMode is an AssignmentEntry::Mode value on the wire (see
    /// the QuickSlotMode* constants in pages/pagekeys.h).
    bool stageQuickSlotClears(int wireMode, bool& stagedAny);
    /// The order of the Priority page @p page, or null for another page.
    PlacementOrder* placementOrderFor(const QString& page) const;
    /// Coalesces onSettingsPropertyChanged()'s queued dirty-set reconcile
    /// (one per event-loop turn) so a value edited back to its committed
    /// state drops its dirty mark instead of stranding needsSave().
    void scheduleDirtyReconcile();
    /// Mark the page of an edit of a setting. A page that shows no setting of
    /// its own (isMarkOnlyPage) does not get the mark.
    /// While a page is open and @p canWait is true, the queued reconcile
    /// finds the page of such an edit, one time for a burst of edits.
    void markSettingEdited(bool canWait);
    /// Match the edits that have no mark to the store: drop an edit with no
    /// page once the store holds no unsaved edit, and mark the page of each
    /// edit in the store when no mark is left. Runs after each reconcile, in
    /// its batch.
    void settleUnmarkedEdits();
    /// The quarantine copies of @p configPath with their change times.
    static QHash<QString, QDateTime> quarantineCopyStamps(const QString& configPath);

    const Services& m_s;
    QPointer<PlacementIpcClient> m_ipc;
    int m_settingsChangedSub = 0;
    int m_settingsAppliedSub = 0;
    int m_rulesChangedSub = 0;
    int m_slotsChangedSub = 0;
    bool m_subscribed = false;
    /// Last reported settings.applied error signature per file, to avoid
    /// repeating identical error notifications. Cleared on a clean apply for
    /// that file.
    QHash<QString, QString> m_lastAppliedErrorKey;
    quint64 m_statusGen = 0;
    bool m_saving = false;
    bool m_loading = false;
    /// A daemon settingsChanged broadcast arrived while local edits were
    /// pending. onExternalSettingsChanged() adopted the untouched config keys
    /// and per-screen overrides at once, and deferred the full reload (rules,
    /// layouts, staging) instead of clobbering the edits. Drained (one queued
    /// reload) by maybeDrainPendingExternalReload() when the app next
    /// transitions to fully clean. Cleared without a reload by save(), because
    /// the adoption already took the external keys and per-screen members, and
    /// the save writes only this process's changes.
    bool m_pendingExternalReload = false;
    bool m_configUnreadable = false;
    bool m_configWaitsForConversion = false;
    /// The quarantine copies of config.json that existed when it was found
    /// unreadable, so onDaemonReady can tell which one a daemon start made.
    QHash<QString, QDateTime> m_quarantineCopiesWhenUnreadable;
    bool m_dirtyReconcileQueued = false;
};

} // namespace PhosphorPlacementSettings
