// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "placementsettingsnamespace.h"

#include <QHash>
#include <QString>
#include <QStringList>
#include <QVariantList>

#include <functional>
#include <optional>

namespace PhosphorEngineRuntime {
class Settings;
} // namespace PhosphorEngineRuntime

namespace PhosphorPlacementSettings {

/// Owns the "staged-but-not-yet-saved" state that the Settings app
/// accumulates between `load()` and `save()`.
///
/// Covers two staging categories:
///   1. **Assignments**: per-(screen × desktop × activity) engine mode with
///      its snapping / tiling layouts, staged atomically by the Overview page,
///      plus the scrolling template slot which stages on its own.
///   2. **Quick-layout slots**: the snapping, tiling and scrolling slot
///      writes all go to the daemon's mode-keyed LayoutRegistry via D-Bus
///      (after `notifyReload`), flushed together by
///      `flushQuickSlotsToDaemon()`.
///
/// Orchestrated by the save lifecycle of SettingsSession. Callers are
/// expected to invoke the flush methods in the right order (persistence
/// phase → Settings::save() → D-Bus delivery phase → notifyReload →
/// remaining D-Bus phase). The staged virtual screen splits are owned by
/// VirtualScreenStaging (pages/virtualscreenstaging.h). Ordering-staged state
/// (snapping / tiling layout order) is PlacementOrder's (pages/placementorder.h).
class StagingService
{
public:
    /// A single entry in the assignment staging map. `stagedMode` is set by
    /// stageAssignmentEntry (the Overview page's atomic write) and the
    /// snapping / tiling fields are its payload rather than an alternative
    /// route. An entry with no staged mode was created by
    /// stageScrollingTemplate and carries the template slot only.
    struct StagedAssignment
    {
        QString screenId;
        int virtualDesktop = 0;
        QString activityId;
        std::optional<QString> snappingLayoutId;
        std::optional<QString> tilingAlgorithmId;
        /// The scrolling template slot. Unlike its two siblings this one is
        /// NOT carried by setAssignmentEntry (the daemon writes it through
        /// its own per-slot setter), so the flush issues a second call for it
        /// after the entry write. Three values, matching the field it lands
        /// in: a template UUID, an empty string (inherit the default), and
        /// PhosphorZones::NoScrollingTemplate (explicitly none). Engaged only
        /// when the user actually touched the control, so a mode toggle on a
        /// scrolling screen never rewrites the template slot.
        std::optional<QString> scrollingTemplateId;
        std::optional<int> stagedMode;
    };

    StagingService() = default;

    /// Reset all staged state. Called from SettingsSession::load() +
    /// defaults(). The reload that follows repopulates any saved
    /// values from Settings/D-Bus.
    void clearAll();

    // ── Assignment staging ────────────────────────────────────────────

    /// Remove any staged entry for the (screen × desktop × activity)
    /// context entirely (a true unstage). After this, the flush leaves the
    /// context's daemon-side assignment untouched. No-op when nothing is
    /// staged for the context.
    void removeStagedAssignment(const QString& screen, int desktop, const QString& activity);

    /// Atomic mode+layout staging used by the Overview page. The only way in:
    /// the flush's one live path is this entry's explicit-mode branch.
    void stageAssignmentEntry(const QString& screen, int desktop, const QString& activity, int mode,
                              const QString& snappingLayoutId, const QString& tilingAlgorithmId);

    /// Stage the scrolling template slot for a context. Independent of the
    /// mode/layout staging above: the Overview page calls this alongside
    /// `stageAssignmentEntry` when the template dropdown was touched, and
    /// omits it otherwise so an untouched slot is never rewritten.
    void stageScrollingTemplate(const QString& screen, int desktop, const QString& activity, const QString& templateId);

    /// Raw staged-assignment lookup for callers that need the full entry
    /// (e.g., Q_INVOKABLE getStagedAssignment returns a variant-map
    /// projection). Returns nullptr if no entry is staged for the
    /// context.
    const StagedAssignment* stagedAssignmentFor(const QString& screen, int desktop, const QString& activity) const;

    bool hasPendingAssignments() const
    {
        return !m_assignments.isEmpty();
    }

    /// Move the staged assignments with their desktops after the virtual
    /// desktops were renumbered (a desktop removed, inserted or moved), so
    /// that an unsaved edit still lands on the desktop it was made for.
    /// @p position answers the new number of the desktop that had an old
    /// number, or 0 when the desktop was removed. The staged edits of a
    /// removed desktop go. An edit for every desktop (desktop 0) stays.
    /// Returns true when an entry moved or went.
    bool renumberDesktops(const std::function<int(int)>& position);

    /// Flush all staged assignments to the daemon via D-Bus. SettingsSession
    /// wraps this with `setSaveBatchMode(true)` + `applyAssignmentChanges` +
    /// `setSaveBatchMode(false)` to amortize the broadcast cost.
    ///
    /// Returns false when ANY per-entry call came back as a D-Bus error, and in
    /// that case the staging map is RETAINED. Clearing it on a failed flush was
    /// the bug this contract exists to prevent: the retry Save found nothing
    /// staged, did nothing, and cleared the unsaved badge while the daemon had
    /// never applied the edits. Every call this method makes is an idempotent
    /// setter, so re-flushing the whole retained map on the next Save is safe.
    /// @param templateExists Optional predicate answering whether a scrolling
    /// template UUID still names a live template. Supplied because the
    /// daemon's `setScrollingTemplateLayout` is a VOID slot: it refuses an
    /// unknown id with a warning and a bare return, which on the wire is an
    /// ordinary successful reply, so the flush's transport check cannot see
    /// the refusal. Without this the staged pick was discarded, the map
    /// cleared and the unsaved badge dropped as though it had saved. And the
    /// refusal is reachable in one session, by deleting a template on the
    /// Layouts page while a Monitors-page pick is still staged. Left unset
    /// (fixtures, embedders) the pre-check is skipped and the old behavior
    /// stands.
    ///
    /// What a refusal does, precisely, because two earlier readings of this
    /// doc got it wrong. The pre-check runs BEFORE the entry write, and only
    /// the template call is skipped: the `setAssignmentEntry` carrying the
    /// user's mode and layout switch still goes out, because dropping that too
    /// would silently discard an edit the daemon can perfectly well accept.
    /// The verdict goes false so the badge stays lit, and the refused id is
    /// ERASED from the retained entry so the next Save is not doomed to refuse
    /// forever. A deleted template never comes back, so retrying it is not a
    /// retry but a deadlock. The staged mode and layouts survive that erase
    /// and re-flush normally.
    ///
    /// @param refusedTemplateIds Optional sink for the ids the pre-check
    /// refused. StagingService is not a QObject and cannot raise a signal, so
    /// the caller owns telling the user; SettingsSession::save() turns a
    /// non-empty list into `layoutOperationFailed`. Untouched when nothing was
    /// refused.
    [[nodiscard]] bool flushAssignmentsToDaemon(const std::function<bool(const QString&)>& templateExists = {},
                                                QStringList* refusedTemplateIds = nullptr);

    // ── Quick layout slots ────────────────────────────────────────────

    // Each takes the wire mode of the slot map (QuickSlotMode* in
    // pages/pagekeys.h). An unknown mode has no slots: a write
    // to it does nothing, with a warning.

    void stageQuickSlot(int mode, int slotNumber, const QString& layoutId);

    /// Returns true if slot has a staged value. Fills @p out with the
    /// staged layout ID (possibly empty).
    bool stagedQuickSlot(int mode, int slotNumber, QString& out) const;

    /// True if any quick-slot edit is staged for the mode. Backs the per-page
    /// dirty check for the Quick Shortcuts pages.
    bool hasStagedQuickSlots(int mode) const;

    /// Drop all staged quick-slot edits for the mode (per-page Discard reverts
    /// to the daemon's saved slots; the getters fall back to the daemon when a
    /// slot is not staged).
    void clearQuickSlots(int mode);

    /// Push staged quick-layout slots (snapping, tiling and scrolling modes)
    /// to the daemon's mode-keyed LayoutRegistry via D-Bus. Runs AFTER
    /// `notifyReload` so the daemon has the fresh config.
    ///
    /// Same failure contract as `flushAssignmentsToDaemon`: false when any
    /// per-slot call errored, and the staging map for the failing mode is
    /// retained. All three modes are attempted regardless of the others'
    /// outcome.
    [[nodiscard]] bool flushQuickSlotsToDaemon();

private:
    StagedAssignment& assignmentEntry(const QString& screen, int desktop, const QString& activity);
    const StagedAssignment* assignmentEntryConst(const QString& screen, int desktop, const QString& activity) const;

    static QString assignmentCacheKey(const QString& screen, int desktop, const QString& activity);

    /// The staged slots of the wire mode @p mode, or nullptr for an unknown
    /// mode.
    QHash<int, QString>* quickSlotsFor(int mode);
    const QHash<int, QString>* quickSlotsFor(int mode) const;

    QHash<QString, StagedAssignment> m_assignments;
    QHash<int, QString> m_snappingQuickSlots;
    QHash<int, QString> m_tilingQuickSlots;
    QHash<int, QString> m_scrollingQuickSlots;
};

} // namespace PhosphorPlacementSettings
