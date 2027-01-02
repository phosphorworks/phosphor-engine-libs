// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorControl/PageController.h>
#include <QJSValue>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <QtTypes>

#include <functional>
#include <optional>

#include <PhosphorEngine/DesktopRemap.h>
#include <PhosphorRules/Rule.h>
#include <PhosphorZones/AssignmentEntry.h>

#include "rulemodel.h"
#include "services/packowner.h"

namespace PhosphorRules {
class RuleStore;
} // namespace PhosphorRules
namespace PhosphorPlacementControlCore {
class PlacementIpcClient;
} // namespace PhosphorPlacementControlCore

namespace PhosphorPlacementSettings {

using PhosphorPlacementControlCore::PlacementIpcClient;

/**
 * @brief Q_PROPERTY surface for the unified "Rules" settings page.
 *
 * Replaces `AnimationsPageController`'s app-rule block, `SnappingBridge`, and
 * `TilingBridge` with a single controller. It owns one `RuleModel`
 * (`QAbstractListModel`) and a staging copy of the rule set:
 *
 *   1. On construction (and on an external `rules.json` reload while the page
 *      is clean) it loads the rule set from the injected `RuleStore` (or, when
 *      no store is injected, asynchronously over placement IPC or an injected
 *      `DaemonCalls` seam) into the model.
 *   2. Every QML CRUD call mutates the in-memory model and flips the dirty bit.
 *   3. On `apply()` the staged rule set writes directly to `rules.json`
 *      through the locked, 3-way-merged `RuleStore` (falling back to the
 *      injected async `DaemonCalls::setAllRules` seam only when no `RuleStore`
 *      is injected). The daemon watches `rules.json` and reloads automatically.
 *   4. On `revert()` the staged set reloads from `RuleStore` (or re-fetches
 *      from the daemon when no store is injected) and drops staged edits.
 *
 * Dirty-tracking + revert/commit mirror `AnimationsPageController`'s
 * pending-changes contract: `SettingsSession` reconciles its dirty state
 * value-based off `dirtyChanged` (reattributeRuleDirty), the framework's
 * StagingDomain drives `apply()` (which dispatches `asyncCommit`) and
 * `discard()`, and the load path of `SettingsSession` drives `revert()`.
 *
 * The controller encapsulates both the direct `RuleStore` persistence path and
 * the async IPC / daemon-callback fallback. The model and QML never touch
 * storage or the wire.
 */
class RuleController : public PhosphorControl::PageController
{
    Q_OBJECT

    Q_PROPERTY(RuleModel* model READ model CONSTANT)
    // `dirty` Q_PROPERTY + `dirtyChanged()` signal are inherited from
    // PhosphorControl::StagingDomain via PageController. Do not redeclare.
    Q_PROPERTY(bool daemonReachable READ daemonReachable NOTIFY daemonReachableChanged)
    /// True when a daemon `rulesChanged` broadcast arrived while the page had
    /// unsaved staged edits. `reload()` skipped the refresh to avoid stomping
    /// them, so the staged set is now divergent from the daemon's. The page
    /// surfaces a "rules changed on disk" notice that asks for a review before
    /// saving. While this flag is set, `asyncCommit(false)` refuses the push so
    /// it cannot silently overwrite the daemon's newer rules. The user must
    /// review/revert or call `asyncCommit(true)` to force the overwrite.
    Q_PROPERTY(bool daemonChangedWhileDirty READ daemonChangedWhileDirty NOTIFY daemonChangedWhileDirtyChanged)
    /// Distinct zone names across the layouts on disk, trimmed, deduplicated
    /// case-insensitively (the key the engine's zoneByName matches on) and
    /// sorted for display. The SnapToZone "Zone names" picker offers these; the
    /// rule resolves against whichever layout is active on the placement screen
    /// at open time, so this is a suggestion list, not a constraint. Filled by
    /// the provider RuleLookups::install sets (setZoneNamesProvider) and
    /// re-read on refreshZoneLists(); empty until then.
    Q_PROPERTY(QStringList zoneNames READ zoneNames NOTIFY zoneNamesChanged)
    /// Every zone of every layout on disk, for the `Zone` match condition's
    /// picker and the read-only match tree. Each entry is
    /// `{ id: zone UUID (braced), displayName: "<layout> — <zone>", zoneName,
    /// layoutName, layoutOrder }`, ordered by layout name and then zone number
    /// (RulePickerOptions::zoneMatchOptions builds it). The id is the wire
    /// value a Zone leaf stores. Filled by the provider RuleLookups::install sets
    /// (setZoneMatchOptionsProvider) and re-read on refreshZoneLists(); empty
    /// until then.
    Q_PROPERTY(QVariantList zoneMatchOptions READ zoneMatchOptions NOTIFY zoneMatchOptionsChanged)
    /// The catalogs and helpers that the Rules page reads, by name, as the
    /// parts of a ConfigPage: `catalog`, `scope`, `assignments`, `workspaces`,
    /// the three preset bridges, the three shader domain controllers,
    /// `tuning` and `runningWindows`. The owner sets them once, before the
    /// page is shown.
    Q_PROPERTY(QVariantMap parts READ parts CONSTANT)
    /// True while the inline rule editor holds an incomplete or invalid draft
    /// that cannot yet be staged into the model. Keeps the controller dirty so
    /// Discard works and blocks asyncCommit so broken edits never silently apply.
    Q_PROPERTY(bool hasInvalidDraft READ hasInvalidDraft NOTIFY hasInvalidDraftChanged)

public:
    /// The controller of the Rules page. @p id is the id of the page that the
    /// host knows: the scoped id of the local page "rules" (pageids.h) for a
    /// module page.
    explicit RuleController(const QString& id, QObject* parent = nullptr);
    /// Direct RuleStore-backed constructor. Reads and writes rules.json through
    /// @p store (locked + 3-way merged) with no wire push or fetch calls.
    RuleController(const QString& id, PhosphorRules::RuleStore* store, QObject* parent = nullptr);
    /// The asynchronous reply of a daemon rule fetch or push.
    struct DaemonReply
    {
        bool ok = false;
        /// Serialized RuleSet JSON for getAllRules. Unused for setAllRules.
        QString payload;
        /// Whether the daemon accepted every rule in setAllRules.
        bool accepted = false;
        QString errorMessage;
        /// False when the call failed because the operation is unsupported
        /// rather than a connectivity or transport failure.
        bool transportFailure = true;
    };
    /// Asynchronous daemon calls when no local RuleStore is injected. With an
    /// injected PlacementIpcClient, an empty @c getAllRules defaults to
    /// placement IPC (`rules.list`). Rule writes (`setAllRules`) and managed
    /// resets (`resetManagedDefaults`) are RuleStore-only or injected-seam-only
    /// because placement IPC exposes rules read-only. Without an IPC client,
    /// empty members fail asynchronously as disconnected so headless tests
    /// never touch an ambient socket.
    struct DaemonCalls
    {
        std::function<void(std::function<void(DaemonReply)>)> getAllRules;
        std::function<void(const QString& rulesJson, std::function<void(DaemonReply)>)> setAllRules;
        std::function<void()> resetManagedDefaults;
    };
    RuleController(const QString& id, DaemonCalls calls, QObject* parent = nullptr, PlacementIpcClient* ipc = nullptr);
    ~RuleController() override;

    /// PhosphorControl::StagingDomain contract. apply() dispatches
    /// asyncCommit() (the staged set goes to the daemon); discard() forwards to
    /// revert() (the daemon's set is re-fetched into the model).
    bool isDirty() const override;
    void apply() override;
    void discard() override;

    QVariantMap parts() const
    {
        return m_parts;
    }
    /// Sets the parts once, before QML reads them (the property is CONSTANT).
    void setParts(const QVariantMap& parts)
    {
        m_parts = parts;
    }

    /// Wire the id → display-name lookups used by the model's `matchSummary`
    /// / `actionSummary` and by the controller's own `monitorOverview`
    /// summary. The lookups that RuleLookups::install sets read their sources
    /// live on every call. Install-once: when that state changes,
    /// the parent calls `RuleModel::refreshLabels()` on the model to re-emit
    /// the label roles. Re-installing the lookups would just churn the
    /// closures without changing behavior.
    ///
    /// All lookups (screen, activity, zone, virtualDesktop, workspace,
    /// snappingLayout, tilingAlgorithm, shaderEffect, animationEvent,
    /// overlayShader, decorationPack, curve) must be wired for the model to render rich
    /// `matchSummary` / `actionSummary` cells. A missing lookup falls back
    /// to printing the raw id/UUID. RuleLookups::install sets every one but
    /// the curve resolver (rules/rulelookups.h);
    /// the rules page installs the curve resolver from QML
    /// (setCurveLabelResolver).
    void setScreenLookup(RuleModel::LabelLookup fn);
    void setActivityLookup(RuleModel::LabelLookup fn);
    /// zone UUID → "<layout> — <zone>" resolver for `Zone` match-leaf labels.
    void setZoneLookup(RuleModel::LabelLookup fn);
    /// desktop number → name resolver for `VirtualDesktop` match-leaf labels.
    void setVirtualDesktopLookup(RuleModel::LabelLookup fn);
    /// Named-workspace entry id → current name resolver for RouteToWorkspace
    /// actions. Answers empty for an id no declared workspace carries.
    void setWorkspaceLookup(RuleModel::LabelLookup fn);
    /// layoutId UUID → display label resolver for SetSnappingLayout actions.
    void setSnappingLayoutLookup(RuleModel::LabelLookup fn);
    /// Algorithm token ("bsp", …) → display label resolver for SetTilingAlgorithm actions.
    void setTilingAlgorithmLookup(RuleModel::LabelLookup fn);
    /// Effect id ("dissolve", …) → display name resolver for
    /// OverrideAnimationShader actions. RuleLookups wires this from the
    /// animation shader registry (the same source the rule editor's shader
    /// picker uses), so the list renders "Dissolve" rather than the raw id.
    void setShaderEffectLookup(RuleModel::LabelLookup fn);
    /// Animation profile path ("window.open") → event display name resolver
    /// for the per-event animation overrides (OverrideAnimationShader /
    /// Timing / Curve), so a rule overriding two events summarizes them
    /// distinctly. RuleLookups wires this from the animations page
    /// controller's event taxonomy.
    void setAnimationEventLookup(RuleModel::LabelLookup fn);
    /// Surface-pack id → display name resolver for OverrideDecorationChain
    /// actions. RuleLookups wires this from the surface shader
    /// registry (the source the decoration pages' pack picker reads), so the
    /// list renders "Frosted Glass" rather than the raw id.
    void setDecorationPackLookup(RuleModel::LabelLookup fn);
    /// Overlay shader id → display name resolver for OverrideOverlayShader
    /// actions. RuleLookups wires this from the overlay/snapping shader
    /// registry (the source the rule editor's overlay-shader picker uses), so
    /// the list renders the friendly name rather than the raw id.
    void setOverlayShaderLookup(RuleModel::LabelLookup fn);
    /// Install the zone-name enumerator behind the `zoneNames` property. The
    /// provider walks the caller's layout registry (the LayoutPreview list the
    /// settings app publishes to QML carries geometry and numbers, not names)
    /// and returns the distinct sorted names; the controller caches the result
    /// and emits zoneNamesChanged only when it differs. Install-once, then
    /// call refreshZoneLists() on every registry reload; pass `{}` to clear
    /// before the captured registry is destroyed.
    void setZoneNamesProvider(std::function<QStringList()> provider);
    /// Install the enumerator behind the `zoneMatchOptions` property. Same
    /// contract as setZoneNamesProvider: it reads the caller's layout
    /// registry, the controller caches the answer and emits
    /// zoneMatchOptionsChanged only when it differs, and `{}` clears it before
    /// the captured registry is destroyed.
    void setZoneMatchOptionsProvider(std::function<QVariantList()> provider);
    /// Install the color-scheme token ("light" / "dark") monitorOverview
    /// stamps on each screen's query, read live per call. Unset stamps an
    /// empty token.
    void setColorSchemeProvider(std::function<QString()> provider);
    /// Install the global default assignment monitorOverview bases a screen on
    /// when a rule fills a layout slot but no rule sets the engine mode (the
    /// daemon's level-1 default, suppression included). Read live per call.
    /// Unset reads an empty Snapping entry.
    void setDefaultAssignmentProvider(std::function<PhosphorZones::AssignmentEntry()> provider);
    /// Re-read each installed zone provider and publish whichever result
    /// changed; a cleared provider keeps its last list. Each provider walks
    /// every layout, but the controller emits only on a real change, so the
    /// parent may call this on every registry reload without an equality
    /// guard of its own.
    void refreshZoneLists();
    QStringList zoneNames() const
    {
        return m_zoneNames;
    }
    QVariantList zoneMatchOptions() const
    {
        return m_zoneMatchOptions;
    }

    /// Curve wire-string → display name resolver for OverrideAnimationCurve
    /// actions. Q_INVOKABLE and QJSValue-typed because the canonical curve
    /// naming (easing-preset matching + spring formatting + i18n labels) lives
    /// in the QML CurvePresets singleton; the rules page passes that JS
    /// resolver here and this wraps it into a model LabelLookup, so the list
    /// reuses the editor's naming with no easing tables duplicated in C++.
    /// Passing a non-callable value clears the resolver (raw value shown).
    Q_INVOKABLE void setCurveLabelResolver(const QJSValue& resolver);

    RuleModel* model()
    {
        return &m_model;
    }

    bool daemonReachable() const
    {
        return m_daemonReachable;
    }

    bool daemonChangedWhileDirty() const
    {
        return m_daemonChangedWhileDirty;
    }

    bool hasInvalidDraft() const
    {
        return !m_invalidDraftRuleId.isEmpty();
    }

    /// Record that the inline editor for @p ruleId currently holds an
    /// incomplete or semantically invalid edit. Marks the controller dirty so
    /// Discard can revert it, and blocks asyncCommit() until cleared or fixed.
    Q_INVOKABLE void setInvalidDraft(const QString& ruleId, const QString& message);
    /// Clear the inline invalid-draft block and reconcile dirty against the
    /// staged model.
    Q_INVOKABLE void clearInvalidDraft();

    // ── Lifecycle / staging contract ──────────────────────────────────────

    /// (Re)fetch the rule set from the daemon and load it into the model.
    /// Clears the dirty bit. Safe to call when the daemon is down. The model
    /// is then left empty and `daemonReachable` is false.
    Q_INVOKABLE void reload();

    /// Push the staged rule set asynchronously and emit the inherited
    /// `applyResult(ok, error)` signal on the reply. UI threads never block
    /// waiting for the daemon (a stuck daemon would otherwise freeze the
    /// Settings window).
    ///
    /// This is the live save path: `apply()` (the StagingDomain slot
    /// `SettingsSession::save()` drives) dispatches through
    /// `asyncCommit(false)`, and the daemon-changed banner forces an
    /// overwrite via `asyncCommit(true)`. Refuses (emits
    /// `applyResult(false, …)`, leaves the page dirty) when
    /// `daemonChangedWhileDirty` is set and @p force is false, so an
    /// unconditional push can't silently clobber the daemon's newer rules.
    /// After a file that could not be read, @p force does not count when the
    /// file now has other rules, because the page has not warned about them.
    Q_INVOKABLE void asyncCommit(bool force = false);

    /// Discard staged edits and re-fetch from the daemon. The fetch is async,
    /// so this returns immediately. The model is repopulated when the reply
    /// arrives (signaled by `rulesLoaded()`). The dirty +
    /// `daemonChangedWhileDirty` bits are cleared in the reply handler only
    /// if the re-fetch succeeded; if the daemon is unreachable the staged
    /// edits are left in place (there is nothing authoritative to reload
    /// to), and `daemonReachable` is cleared so the page surfaces the
    /// failure. Called by `SettingsSession::adoptOnDiskState()` (load,
    /// global Discard, settings import), `SettingsSession::defaults()`,
    /// and `discard()`.
    ///
    /// @note While the revert fetch is in flight, any in-QML edits to rules
    /// are discarded when the daemon snapshot lands, because the reply handler
    /// unconditionally replaces the model with the fetched set. Callers
    /// should avoid surfacing edit UI between `revert()` and
    /// `revertFinished()`. That window is short (a single IPC round-trip)
    /// and the "Discard" affordance that drives revert is itself a modal
    /// confirmation, so a user editing during the window is not a realistic
    /// path. Documenting the discard semantics rather than blocking edits
    /// keeps the controller stateless from QML's perspective.
    ///
    /// Q_INVOKABLE so the "Discard and reload" affordance on the
    /// daemonChangedWhileDirty banner can drive it directly; the
    /// revertFinished re-marking in SettingsSession is wired off the
    /// signal, so it fires regardless of whether QML or load() calls this.
    Q_INVOKABLE void revert();

    // ── User-rule dirty check (the Rules page) ───────────────────────────────
    //
    // The Rules page stages into this model. This value-based query compares the
    // current model to the last daemon-synced snapshot (`m_savedRules`) so
    // `SettingsSession` can tell whether the staged rules differ.

    /// True iff the (non-managed) user rules differ from the last synced
    /// snapshot, including order (drives the Rules page's dirty state).
    bool userRulesDirty() const;

    /// Snapshot the current staged model as the committed baseline that
    /// userRulesDirty compares against. Called internally wherever
    /// the model becomes equal to the daemon's persisted set (the fetchAndLoad
    /// reply and a successful commit). Public so headless tests can establish a
    /// baseline without a live daemon.
    void captureSavedSnapshot();

    /// Reload the local rule store (or invoke the optional daemon reset hook
    /// when no store is injected) after a global Restore Defaults reset.
    void resetManagedDefaults();

    /// Stage a resolved USER rule subset (non-managed) into the live model,
    /// preserving any managed rules and applying the given order. Leaves the
    /// committed snapshot untouched; renormalizes priorities and marks the
    /// Rules page dirty only when the staged user rules diverge from the
    /// committed snapshot (or keeps dirty while a daemon conflict is active).
    /// Used by the settings-profiles feature when a profile is activated. The
    /// whole-set replacement matches the whole-set rule persistence contract.
    void stageUserRules(const QList<PhosphorRules::Rule>& userRules);

    /// The staged rules of the user with an action that names the pack @p id,
    /// by the title that the Rules page shows.
    QList<PackUse> packUses(PackFamily family, const QString& id) const;
    /// Stage these rules without the pack: an action that chooses one pack then
    /// chooses none, and a chain keeps its other packs.
    void dropPack(PackFamily family, const QString& id);

    /// Moves the desktops that the staged rules and the saved snapshot name
    /// after KWin renumbered its desktops, as the daemon moves its saved
    /// rules (ContextRuleBridge::remapContextRules with
    /// DesktopRemap::settingTarget). An unsaved rule then names the desktop
    /// it was made for. The daemon's rulesChanged for the same renumber
    /// matches the moved snapshot, so it raises no conflict. When that
    /// rulesChanged came first and raised the conflict, the moved snapshot
    /// clears it. RuleLookups::install connects this to
    /// SettingsCatalog::desktopsRenumbered.
    void renumberDesktops(const PhosphorEngine::DesktopRemap& remap);
    /// Whether the daemon holds the window rules through a renumber and
    /// moves only the context settings, as it does while dynamic workspaces
    /// run (PhosphorEngineRuntime::holdWindowRulesWhile). renumberDesktops
    /// then does the same. RuleLookups::install sets it to ask the daemon
    /// (windowRulesHeldOnRenumber). Without one, the window rules move.
    void setWindowRulesHeldProvider(std::function<bool()> provider);

    // ── Rule CRUD, keyed by UUID, never by index ──────────────────────────

    /// Build a fresh, never-yet-stored rule for the given guided subject and
    /// return it as a JSON map ready for the editor sheet. @p subject is one
    /// of "monitor" / "desktop" / "application" / "activity" / "animation" /
    /// "custom". The returned rule has a fresh UUID, a sensible starting
    /// match for the subject, and an empty action list. It is NOT added to
    /// the model. The editor sheet calls `addRuleFromJson` once the user
    /// confirms.
    Q_INVOKABLE QVariantMap newEmptyRule(const QString& subject) const;

    /// Catalog of pre-fab rule templates surfaced as quick-starts in the
    /// AddRuleWizard. Each entry is `{ id, label, description }`.
    /// Use `newRuleFromTemplate(id)` to materialize the rule.
    Q_INVOKABLE QVariantList ruleTemplates() const;

    /// Build a fully-seeded rule for @p templateId (one of the ids returned
    /// by `ruleTemplates()`). Returns an empty map for an unknown id. Like
    /// `newEmptyRule`, the rule is NOT added. The editor sheet commits it
    /// after the user fills in the remaining match values (e.g. picks the
    /// app for a Float template).
    Q_INVOKABLE QVariantMap newRuleFromTemplate(const QString& templateId) const;

    /// The priority `addRuleFromJson` assigns to @p ruleJson when inserted at
    /// its default band-seeded position and renormalized into the current list.
    /// The create wizard uses this so the displayed priority matches what the
    /// controller assigns on commit.
    Q_INVOKABLE int defaultPriorityForRule(const QVariantMap& ruleJson) const;

    /// Add a rule from its JSON map (the editor sheet's output). Returns the
    /// rule's UUID string on success, or an empty string on failure. When
    /// @p preservePriority is false (the default), the rule inserts at its
    /// band-seeded slot and `renormalizePriorities()` re-stamps global list
    /// order. When true (the user explicitly set a priority in the create
    /// wizard), the rule inserts by its priority and keeps that value verbatim.
    Q_INVOKABLE QString addRuleFromJson(const QVariantMap& ruleJson, bool preservePriority = false);

    /// Replace the rule with the matching id from its JSON map. Returns false
    /// on a malformed map or an unknown id. An in-place edit leaves the rule's
    /// row position unchanged, so a same-section edit does NOT renormalize and an
    /// explicit `priority` edit in the Advanced editor is honored verbatim. An
    /// edit that reclassifies the rule's section re-syncs the global list-order
    /// priorities (see the AppliedSectionChanged path).
    Q_INVOKABLE bool updateRuleFromJson(const QVariantMap& ruleJson);

    /// Remove the rule with @p ruleId (a UUID string). Returns false if absent.
    Q_INVOKABLE bool removeRule(const QString& ruleId);

    /// Clone the rule with @p ruleId. The clone gets a fresh UUID and an
    /// auto-suffixed name ("X (copy)") when the source's name is non-empty so the
    /// two are distinguishable in the list. It is inserted directly after the
    /// source and the global list-order priorities are re-stamped, so it
    /// evaluates immediately after the source.
    ///
    /// Returns the new rule's UUID string on success, or an empty string if
    /// the source id is unknown or the clone could not be added (id collision
    /// or invalid rule. Neither should happen for a freshly-stamped clone).
    Q_INVOKABLE QString duplicateRule(const QString& ruleId);

    /// Toggle the enabled flag of the rule with @p ruleId.
    Q_INVOKABLE bool setRuleEnabled(const QString& ruleId, bool enabled);

    /// Reorder @p ruleId to sit immediately before @p beforeRuleId (an empty
    /// @p beforeRuleId drops it at the end), then renormalize priorities so
    /// list order maps onto evaluation order. Returns false on a rejected
    /// (unknown id) move and true on success, including a no-op drop back to
    /// the same slot, which leaves the dirty flag untouched.
    Q_INVOKABLE bool moveRule(const QString& ruleId, const QString& beforeRuleId);

    /// The rule with @p ruleId as a JSON map, or an empty map if absent.
    Q_INVOKABLE QVariantMap ruleJson(const QString& ruleId) const;

    // ── List / section metadata for the page ──────────────────────────────

    /// The ordered section descriptors for the section filter menu and the
    /// per-row section badge labels.
    /// Each entry: `{ value: int (Section enum), label }`. The order is the
    /// canonical display order; QML must not hardcode the enum values.
    Q_INVOKABLE QVariantList sections() const;

    /// A snapshot of every rule as a map keyed by the model's role names
    /// (`ruleId`, `name`, `enabled`, `priority`, `section`, `sectionLabel`,
    /// `matchSummary`, `actionSummary`, `conditionCount`, `actionCount`,
    /// `isComposite`, `screenIds`, `validationIssueCount`, `managed`). Lets the
    /// page filter / sort rules without ever referencing raw `Qt.UserRole + N`
    /// integers.
    Q_INVOKABLE QVariantList rulesSnapshot() const;

    // ── Monitor overview strip ────────────────────────────────────────────

    /// Read-only per-monitor summary for the overview strip. Each entry:
    /// `{ screenId, layoutName, engineEnabled, ruleCount, assigned, locked }`
    /// (`locked` is true when a LockContext rule locks the monitor's layout).
    /// @p screens is the `ScreenHelper::screens` list (each a map with a
    /// `name` field, and a `screenId` fallback) so the overview can list every
    /// connected monitor, including ones with no rule at all (the "Not
    /// assigned" tile). Its `pixelWidth` / `pixelHeight` give the screen's
    /// shape when `pixelSizeKnown` is set, and its logical `width` / `height`
    /// give only the orientation otherwise, as in the daemon.
    ///
    /// Every tile describes what the STAGED rules do to that screen in its
    /// current state: each rule's whole match is evaluated against a query
    /// built from the screen's shape, the color-scheme provider, and the
    /// matching @p screenStates entry (`ScreenAssignments::screenStates`:
    /// `screenId`, `virtualDesktop`, `activity`, `tiledWindowCount`). The
    /// layout and lock come from the daemon's own slot resolvers
    /// (LayoutRegistry::resolveRuleSlots / resolveLockRule).
    Q_INVOKABLE QVariantList monitorOverview(const QVariantList& screens,
                                             const QVariantList& screenStates = QVariantList()) const;

    /// Plain-prose note on the current device-pixel size and nearest aspect
    /// ratio of each screen @p matchJson pins (RuleModel::screenIdsOf), read
    /// from @p screens (the `ScreenHelper::screens` list). A pinned
    /// monitor split into virtual screens is named through each of them. The
    /// daemon retries a virtual screen against its monitor's rules only when
    /// the virtual screen's own rules fill no slot, and on that retry the
    /// monitor's rules read the virtual screen's size.
    /// The rule editor shows it under a Screen width, Screen height or
    /// Screen aspect ratio value. Empty when the match pins no connected
    /// screen whose size the daemon knows (`pixelSizeKnown`).
    Q_INVOKABLE QString screenSizeHint(const QVariantList& screens, const QVariantMap& matchJson) const;

    // ── Authoring metadata for the QML editors ────────────────────────────

    /// Match fields suitable for the leaf-editor field dropdown. Each entry:
    /// `{ value: int (Field enum), wire: QString (JSON wire string), label,
    ///    valueKind: "string"|"number"|"bool"|"windowType"|"virtualDesktop"|
    ///    "screen"|"activity"|"mode"|"orientation"|"aspectRatio"|"layout"|"colorScheme"|"zone" }`. The screen /
    /// activity / virtualDesktop / layout / zone kinds drive dedicated pickers; the
    /// closed-vocab kinds (windowType / mode / orientation / aspectRatio / colorScheme) also carry an
    /// `options` list. QML keys off `wire` so it never has to reconstruct the
    /// enum↔wire-string table.
    Q_INVOKABLE QVariantList matchFields() const;

    /// Operators valid for @p fieldValue (a `Field` enum int). Each entry:
    /// `{ value: int (Operator enum), wire: QString (JSON wire string), label }`.
    Q_INVOKABLE QVariantList operatorsForField(int fieldValue) const;

    /// Every operator with its translated label, independent of any field.
    /// The leaf editor uses this to size the operator dropdown to the widest
    /// possible label so the operator column lines up across condition rows.
    /// Same entry shape as operatorsForField.
    Q_INVOKABLE QVariantList allOperators() const;

    /// Optional input hint for a match condition's value editor, keyed on the
    /// operator wire token @p op (the leaf's `node.op`). Empty when the operator
    /// needs none. Shown beneath the value field for operators whose syntax or
    /// matching semantics aren't obvious from a plain text box (regex, app-id
    /// match). The match-side counterpart to the per-param action hints.
    Q_INVOKABLE QString matchValueHint(const QString& op) const;

    /// Registered action types for the action-editor dropdown. Each entry:
    /// `{ value: QString (action type id), label, params: [ ... ],
    ///   domain: "context"|"window" }` where each param descriptor is
    /// `{ key, kind, label, hint? }` (`hint` is the input hint shown under
    /// free-text editors, absent when the kind needs none). `kind` is one of
    /// the descriptor kinds the ActionRow editor dispatches on (enum, number,
    /// percent, bool, color, string, zoneOrdinals, zoneNames, screenId,
    /// virtualDesktop, workspaceName, snappingLayout, scrollingTemplate,
    /// tilingAlgorithm, animationEvent, shaderEffect, shaderPreset,
    /// overlayShader, overlayLayout, decorationChain, curveEditor). Optional
    /// fields are carried whenever the schema declares them: `options` (a list
    /// of `{ value: QString (wire token), label }` maps, for `enum`),
    /// `min`/`max`/`scale`/`defaultDisplay` (display-unit bounds and seed; the
    /// value stored is `display * scale`; `zoneOrdinals` uses `max` as its
    /// advisory ordinal cap, and `zoneNames`, `workspaceName` and the
    /// free-text `string` params use it as a character cap),
    /// `onLabel`/`offLabel` (for `bool`, when the polarity wording exists),
    /// `invertBool` (for `bool`, true when UI ON corresponds to wire `false`),
    /// and `acceptsAccent` (for `color`).
    /// QML drives the per-type editor entirely from this descriptor; the
    /// `domain` field lets the picker disable types incompatible with the
    /// current match expression (a context-domain action against a
    /// window-property match never fires).
    Q_INVOKABLE QVariantList actionTypes() const;

    /// A complete, default-seeded action payload for @p typeWire: a JSON map
    /// of the form `{ type: <typeWire>, ...defaults }` ready to drop into a
    /// rule's `actions` list. Each parameter declared by the type's descriptor
    /// gets a kind-appropriate starting value (first enum option, the
    /// descriptor's declared `defaultDisplay` else its minimum for numbers,
    /// empty string for picker kinds with no implicit default). Used
    /// by the QML action row when the user switches an existing row's type
    /// (so the new param set is pre-seeded and `canSave` doesn't immediately
    /// gate on missing values) and by the action-list editor when appending
    /// a freshly-added action. An unknown @p typeWire returns just
    /// `{ type: <typeWire> }`. Kept C++-side so the seeding rules live next
    /// to the descriptor that drives them (single source of truth).
    Q_INVOKABLE QVariantMap defaultPayloadFor(const QString& typeWire) const;

    /// The SnapToZone "Zone names" free-text contract, kept C++-side so the
    /// editor and the summary cannot drift on what a name list looks like.
    /// parseZoneNameList splits @p text on `,` / `;` outside straight double
    /// quotes (a quoted token may contain separators; `""` inside it is one
    /// literal quote), trims, drops blank and over-long entries, and
    /// deduplicates case-insensitively keeping the first spelling.
    /// formatZoneNameList is its inverse: joins with ", ", quoting any name the
    /// parser could not otherwise read back verbatim. Delegates to
    /// RuleAuthoring.
    Q_INVOKABLE QStringList parseZoneNameList(const QString& text) const;
    Q_INVOKABLE QString formatZoneNameList(const QStringList& names) const;

    /// Semantic validation issues for the rule represented by @p ruleJson
    /// (the editor sheet's working copy). Same check `RuleSet::fromJson`
    /// runs at load time and `RuleModel::ValidationIssueCountRole`
    /// exposes per-row; surfaced live so the editor can show an inline
    /// message and block save until the user resolves the mismatch.
    ///
    /// Each entry: `{ code: int (ValidationIssue::Code),
    ///   actionIndex: int, actionType: QString, message: QString }`.
    /// An empty list means no issues. Tolerates a partial working rule (no
    /// id / no actions yet). Only the @c match and @c actions sub-trees
    /// drive the check.
    Q_INVOKABLE QVariantList validationIssuesForJson(const QVariantMap& ruleJson) const;

    /// True iff the @p matchJson sub-tree references only context fields, that
    /// is, it is compatible with every action's domain. "Context field" is whatever
    /// `PhosphorRules::fieldIsContext` reports, which is every
    /// `FieldSource::Context` row of the field table (ScreenId, VirtualDesktop,
    /// Activity, Mode and the other context rows there). The picker uses this to flag context-domain
    /// action types as incompatible when the current match has a
    /// window-property leaf. An empty / catch-all match counts as
    /// context-only.
    Q_INVOKABLE bool matchIsContextOnly(const QVariantMap& matchJson) const;

    /// A translated hint for a rule whose match checks the placement mode
    /// while it carries actions the daemon decides before the mode is known,
    /// or "" when there is nothing to say. The daemon's open routing and its
    /// restore predicates admit no rule that references Field::Mode
    /// (rules_admission.h, admitScreenStamped), so in such a rule
    /// RouteToWorkspace, RouteToScreen, RouteToDesktop, RestorePosition and
    /// SetRestoreToZoneOnLogin never take effect, and SnapToZone does not
    /// place the window when it opens. Not a validation issue: the rule is
    /// well formed and saving it is the user's call, so the editor shows this
    /// beside the issues without gating Save on it.
    Q_INVOKABLE QString modeScopedInertHint(const QVariantMap& ruleJson) const;

Q_SIGNALS:
    // dirtyChanged() inherited from StagingDomain.
    /// A commit wrote the file of the rule store. Without a store, the
    /// daemon writes the rules and this is never emitted.
    void filesWritten();
    void daemonReachableChanged();
    void daemonChangedWhileDirtyChanged();
    void hasInvalidDraftChanged();
    void zoneNamesChanged();
    void zoneMatchOptionsChanged();
    /// Emitted on the async fetch reply path after the model has been
    /// repopulated with the daemon's authoritative rule set. Lets tests and
    /// QML observers know when the initial load (or a daemon-broadcast
    /// reload) has completed.
    void rulesLoaded();
    /// Emitted on the async reply path that resolves a user-driven `revert()`
    /// call (Discard). `success` is true iff the re-fetch landed and the
    /// staged edits were dropped. It is false on an IPC or host error, in which
    /// case the staged edits are intentionally preserved (the page stays
    /// dirty). The composition root holds a PERMANENT listener (its
    /// constructor) that re-derives the rule-backed pages' dirty state by
    /// value on every emission, so a failed revert re-badges the Rules page
    /// after the caller's `setNeedsSave(false)` blanket-clear and a
    /// successful one leaves it clean. `discard()` also listens once, to emit
    /// its discardResult.
    void revertFinished(bool success);

private Q_SLOTS:
    // A slot so that the tests can hand it a reply through
    // QMetaObject::invokeMethod. Connect no signal to it.
    /// The reply of getAllRules: @p json is the daemon's rule set. A fetch
    /// of revert() (@p fromRevert) loads it. Another fetch loads it while
    /// the page is clean. While the page is dirty it only compares the set
    /// with the saved snapshot, and raises daemonChangedWhileDirty when
    /// they differ. A malformed or empty @p json changes no rule. On a dirty
    /// page it raises daemonChangedWhileDirty, because the sets cannot be
    /// compared.
    void onDaemonRules(const QString& json, bool fromRevert);

private:
    QVariantMap m_parts;
    void setDirty(bool dirty);
    void setDaemonReachable(bool reachable);
    void setDaemonChangedWhileDirty(bool changed);

    /// Subscribe / unsubscribe the `rules.changed` placement IPC event when
    /// running in IPC-backed mode (no local RuleStore).
    void subscribeRulesChanged();
    void unsubscribeRulesChanged();

    /// Re-fetch the rule set from the daemon and load it into the model. The
    /// fetch is asynchronous. The function returns immediately and the model
    /// is repopulated on the reply. On success the dirty +
    /// `daemonChangedWhileDirty` bits are cleared in the reply handler and
    /// `rulesLoaded()` is emitted. On an error `daemonReachable` is
    /// cleared and the staged model is left untouched. The public `reload()`
    /// slot guards on the dirty bit so a daemon broadcast can't stomp staged
    /// edits. `revert()` calls this directly to bypass that guard.
    /// @p fromRevert tags this fetch as originating from an explicit
    /// revert() (true) vs. ctor/reload() (false). The reply handler
    /// only emits revertFinished when fromRevert is true.
    void fetchAndLoad(bool fromRevert = false);

    /// Dispatch `setAllRules` asynchronously and emit applyResult on the
    /// reply. Returns false ONLY for the up-front validation failure (a rule
    /// was rejected client-side). The async leg covers transport errors via
    /// the applyResult signal.
    bool pushToDaemonAsync(const QList<PhosphorRules::Rule>& rules);
    /// The setAllRules payload of @p rules, or std::nullopt when a rule
    /// fails the client-side validation.
    static std::optional<QString> pushPayload(const QList<PhosphorRules::Rule>& rules);
    /// Sends @p payload, the payload of @p rules, to the daemon. @p repush
    /// marks the second push of a save, which sends the pushed set again
    /// after a renumber moved it on the wire.
    void sendPush(const QList<PhosphorRules::Rule>& rules, const QString& payload, bool conflictAtDispatch,
                  bool repush);
    /// The reply of a push of @p rules (sendPush).
    void onPushReply(const DaemonReply& reply, const QList<PhosphorRules::Rule>& rules, bool conflictAtDispatch,
                     bool repush);
    /// A push that the daemon refused or that failed on the wire. Emits
    /// applyResult(false, @p message), restores the conflict flag, and
    /// fetches the rules again when a skipped rulesChanged must be compared.
    void failPush(bool conflictAtDispatch, bool skippedReload, const QString& message);

    /// @p rules with the desktops they name moved by @p remap, as the daemon
    /// moves its saved rules.
    static QList<PhosphorRules::Rule> renumberedRules(const QList<PhosphorRules::Rule>& rules,
                                                      const PhosphorEngine::DesktopRemap& remap, bool windowRulesHeld);

    /// Re-stamp every rule's priority as one global descending list-order
    /// sequence (earlier row ⇒ higher priority, spaced by a fixed step). There
    /// are no priority bands: a rule's precedence is purely its position in the
    /// one flat list. Managed rules keep their pinned INT_MIN priority and are
    /// skipped, so they never consume a rank and always sort below user rules.
    void renormalizePriorities();

    /// Priority-band base for a section. It is used now ONLY to seed a sensible
    /// DEFAULT position for a newly added rule (see `bandSeededInsertIndex`), so
    /// a new Advanced rule starts high and a new Animation rule starts low.
    /// Priority itself is a single global list-order sequence
    /// (`renormalizePriorities`), no longer banded. Managed System rules are
    /// pinned at INT_MIN, so System reports the lowest base.
    static int bandBaseForSection(RuleModel::Section section);

    /// Row index at which a freshly added rule should be inserted so its default
    /// precedence reflects its section's band: above the first existing rule of
    /// a lower band (or the first managed rule). Existing same-band rules are
    /// stepped over, so the new rule lands at the bottom of its own tier. The
    /// user can then freely drag it anywhere; this only seeds the default.
    int bandSeededInsertIndex(const PhosphorRules::Rule& rule) const;

    /// Row index at which a rule with an explicit user-chosen @p priority
    /// belongs in descending priority order (above the first non-managed rule
    /// with a strictly lower priority, and above the managed block).
    int priorityInsertIndex(int priority) const;

    RuleModel m_model;
    /// The rule set as last synced with the daemon. Backs the value-based
    /// userRulesDirty check.
    QList<PhosphorRules::Rule> m_savedRules;
    /// The daemon's set that the last fetch while dirty found. A renumber
    /// that moves the snapshot onto it clears the conflict it raised.
    std::optional<QList<PhosphorRules::Rule>> m_daemonRulesWhileDirty;
    /// See setWindowRulesHeldProvider.
    std::function<bool()> m_windowRulesHeld;
    DaemonCalls withDefaults(DaemonCalls calls);
    QPointer<PlacementIpcClient> m_ipc;
    int m_rulesChangedSub = 0;
    quint64 m_fetchGen = 0;
    DaemonCalls m_daemonCalls;
    /// The set that the setAllRules push on the wire sends, moved by every
    /// renumber heard since the push went out. std::nullopt while no push
    /// is on the wire. When it differs from the pushed set at the reply, the page
    /// pushes it once more (onPushReply).
    std::optional<QList<PhosphorRules::Rule>> m_pushedRulesMoved;
    bool m_dirty = false;
    bool m_daemonReachable = false;
    bool m_daemonChangedWhileDirty = false;
    /// In-flight guard for the StagingDomain discard() entry point.
    /// Set true on discard() dispatch, cleared in the one-shot
    /// revertFinished handler. A second discard() while the first
    /// revert is still in flight is rejected with a failed
    /// discardResult so the framework's wait-counter ticks down
    /// rather than the chrome stalling.
    bool m_discardInFlight = false;
    /// Symmetric guard for the StagingDomain apply() entry point. Set while
    /// a save is on the wire, its second push included, and cleared before
    /// the applyResult emit that ends the save (onPushReply, failPush).
    /// Refuses re-entrant apply() while a setAllRules push is still
    /// outstanding. Without this, a second apply() dispatches a duplicate
    /// setAllRules push, and the reply lambdas race on setDirty(false) +
    /// applyResult emission.
    bool m_asyncCommitInFlight = false;
    /// Set when reload() skips a daemon rulesChanged because a setAllRules
    /// push was in flight. onPushReply consumes it, and carries it into the
    /// second push of a save. A failed push changes nothing on the daemon
    /// side, so a skipped signal is a foreign write, or, after a failed
    /// second push, the echo of the first push. failPush re-latches the
    /// conflict from it, and fetches to compare the sets when no conflict
    /// was latched at dispatch. On a successful push, IPC FIFO ordering
    /// makes any signal inside the window our echo or a write that ours
    /// superseded, so it is dropped.
    bool m_reloadSkippedDuringCommit = false;
    /// Split lookups: monitorOverview's tile picks one by the assignment
    /// winner's engine mode (snapping layout vs tiling algorithm), so a
    /// SetSnappingLayout with a UUID-shaped value can't accidentally hit the
    /// tiling-algorithm path and vice versa.
    RuleModel::LabelLookup m_snappingLayoutLookup;
    RuleModel::LabelLookup m_tilingAlgorithmLookup;
    /// JS resolver supplied by the QML rules page (CurvePresets.curveLabel).
    /// Held so the model LabelLookup installed in setCurveLabelResolver can
    /// re-invoke it live on every summary rebuild.
    QJSValue m_curveResolver;
    /// Zone-name enumerator (see setZoneNamesProvider) and the last list it
    /// answered, cached so the QML picker rebinding reads a stored value rather
    /// than re-walking every layout, and compared on refresh so the NOTIFY only
    /// fires on a real change.
    std::function<QStringList()> m_zoneNamesProvider;
    QStringList m_zoneNames;
    /// Zone-option enumerator (see setZoneMatchOptionsProvider) and its last
    /// answer, cached and compared for the same reasons as the name list.
    std::function<QVariantList()> m_zoneMatchOptionsProvider;
    QVariantList m_zoneMatchOptions;
    /// See setColorSchemeProvider / setDefaultAssignmentProvider.
    std::function<QString()> m_colorSchemeProvider;
    std::function<PhosphorZones::AssignmentEntry()> m_defaultAssignmentProvider;

    /// Re-read one zone provider and publish its list if it changed; a
    /// cleared provider is skipped. refreshZoneLists() runs both, each setter
    /// only its own.
    void refreshZoneNames();
    void refreshZoneMatchOptions();
    void loadFromStore(bool fromRevert);
    void onStoreRulesChanged(bool persisted);

    PhosphorRules::RuleStore* m_ruleStore = nullptr;
    bool m_committingToStore = false;
    QString m_invalidDraftRuleId;
    QString m_invalidDraftMessage;
};

} // namespace PhosphorPlacementSettings
