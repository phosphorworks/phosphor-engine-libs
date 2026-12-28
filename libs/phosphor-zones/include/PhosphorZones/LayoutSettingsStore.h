// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorzones_export.h"

#include <PhosphorZones/WrongSetting.h>

#include <QHash>
#include <QJsonObject>
#include <QSet>
#include <QString>
#include <QStringList>

#include <optional>
#include <utility>

namespace PhosphorZones {

/**
 * @brief Persists per-layout SETTINGS in a sidecar, keyed by layout UUID,
 *        separately from the structural layout files.
 *
 * A layout file should describe the layout — its zones and geometry, identity,
 * and matching rules. The user-preference SETTINGS that can be tuned per layout
 * (per-zone appearance, gap/padding overrides, showZoneNumbers, overlay display
 * mode, auto-assign, full-screen geometry mode, shader binding — the canonical
 * set is `layoutSettingKeys` in the .cpp) are NOT part of that structural
 * definition and no longer live inside the layout `.json`. They live here, in a
 * single `layout-settings.json` sidecar keyed by layout UUID — the same
 * sibling-store pattern used by rules.json / quicklayouts.json.
 *
 * The split happens only at the file boundary. The in-memory Layout/Zone model
 * still carries every setting (so the editor, D-Bus wire format, and runtime
 * consumers are unchanged): @ref stripSettings is applied to Layout::toJson on
 * write, and @ref mergeSettings re-applies the stored values before
 * Layout::fromJson on read.
 */
class PHOSPHORZONES_EXPORT LayoutSettingsStore
{
public:
    /// On-disk schema version for layout-settings.json. Independent of the
    /// application config schema version.
    static constexpr int SchemaVersion = 1;

    // ── Pure split/merge helpers (no I/O) ──────────────────────────────────
    // These operate on the FULL layout JSON as produced by Layout::toJson and
    // consumed by Layout::fromJson. They are the single definition of "which
    // keys are settings vs structural".

    /// Pull the settings out of a full layout JSON. Returns a settings object
    /// (the per-layout setting keys plus a per-zone appearance map keyed by zone
    /// UUID). Returns an empty object when the layout carries no settings.
    static QJsonObject extractSettings(const QJsonObject& fullLayout);

    /// The settings of @p fullLayout with the keys of @p stored that are no settings of a layout. Those keys belong to
    /// the host, such as an entry of an older version that still waits for its migration.
    static QJsonObject updatedSettings(QJsonObject stored, const QJsonObject& fullLayout);

    /// Return the structural-only layout JSON: the full layout minus every
    /// settings key (and minus each zone's appearance block). This is what gets
    /// written to the layout `.json`.
    static QJsonObject stripSettings(const QJsonObject& fullLayout);

    /// Overlay a settings object (as produced by @ref extractSettings) back onto
    /// a structural layout JSON, yielding a full layout JSON for Layout::fromJson.
    /// Keys already present in @p structural are preserved when @p settings does
    /// not override them — so a not-yet-split (full-format) layout file still
    /// round-trips correctly even with an empty store entry.
    static QJsonObject mergeSettings(QJsonObject structural, const QJsonObject& settings);

    /// The settings of @p theirs with each change that @p ours made since @p base. For the same key, ours counts. The
    /// save of the file merges in the same way.
    static QJsonObject mergeChanges(const QJsonObject& base, const QJsonObject& ours, const QJsonObject& theirs);

    // ── Sidecar persistence ────────────────────────────────────────────────

    /// Parse @p path into a temporary map and replace the in-memory map on a
    /// clean read. A missing file on an empty store starts empty and returns
    /// true. An unreadable or blank file, or a missing file over a previously
    /// populated store, preserves the prior in-memory map and returns false.
    /// Unreadable and blank files also set @ref loadFailed() so saves cannot
    /// overwrite them. A wrong value keeps the one from before (wrongSettings()).
    /// When @p changed is
    /// non-null, writes whether the in-memory map actually changed.
    bool loadFromFile(const QString& path, bool* changed = nullptr);

    /// The on-disk document for the current in-memory map: stamped with
    /// SchemaVersion, layouts with empty settings omitted.
    QJsonObject toJson() const;

    /// Prepare the 3-way merged JSON document for @p path against the last
    /// loaded or saved snapshot (merging by layout ID and by individual setting
    /// field, preserving unknown top-level keys). Caller must hold a
    /// @c PhosphorFsLoader::FileLock on @p path. Returns std::nullopt when
    /// @ref loadFailed() is set or when @p path became unreadable or blank.
    [[nodiscard]] std::optional<QJsonObject> prepareMergedJson(const QString& path);

    /// Advance the 3-way merge baseline to the current in-memory map after an
    /// external caller commits the document produced by @ref prepareMergedJson.
    void commitBaseline();

    /// Lock @p path, re-read disk, perform a 3-way merge against the last
    /// loaded or saved snapshot by layout ID and setting field, write
    /// atomically via @c QSaveFile, and advance the merge baseline. Refuses
    /// when @ref loadFailed() is set or disk became unreadable or blank.
    bool saveToFile(const QString& path);

    /// Settings for a layout (empty object if none stored).
    QJsonObject settingsFor(const QString& layoutId) const;

    /// Store (or, when @p settings is empty, clear) the settings for a layout.
    void setSettingsFor(const QString& layoutId, const QJsonObject& settings);

    /// The next save removes the entries with wrong values of the zones that are not in @p settings, which are all
    /// settings of the layout. Returns whether there are any. No other save removes a wrong value.
    bool removeMissingZones(const QString& layoutId, const QJsonObject& settings);

    /// Drop a layout's settings entry (e.g. when the layout is deleted).
    void removeLayout(const QString& layoutId);

    /// Undo removeLayout() after its save. The next save writes the entry as it was in the file, with @p settings in
    /// use, which settingsFor() gave before the removal.
    void restoreLayout(const QString& layoutId, const QJsonObject& settings);
    /// Whether restoreLayout() still waits for that save
    bool hasEntriesToRestore() const
    {
        return !m_restoredEntries.isEmpty();
    }

    bool isEmpty() const
    {
        return m_byLayout.isEmpty();
    }

    bool loadFailed() const
    {
        return m_loadFailed;
    }

    bool blankFile() const
    {
        return m_blankFile;
    }

    /// The wrong values in the file, as of the last good read or save
    const QList<WrongSetting>& wrongSettings() const
    {
        return m_wrongSettings;
    }
    bool hasWrongSettings(const QString& layoutId) const;

    /// What this store wrote since the last call, or an empty object. A watcher of the file knows its own save by it.
    QJsonObject takeWrittenDocument()
    {
        return std::exchange(m_writtenDocument, {});
    }

    bool operator==(const LayoutSettingsStore& other) const
    {
        return m_byLayout == other.m_byLayout;
    }
    bool operator!=(const LayoutSettingsStore& other) const
    {
        return m_byLayout != other.m_byLayout;
    }

private:
    QHash<QString, QJsonObject> m_byLayout;
    QHash<QString, QJsonObject> m_baseSettings;
    QSet<QString> m_explicitlyRemovedLayouts;
    std::optional<QHash<QString, QJsonObject>> m_pendingMerged;
    /// The document that belongs to m_pendingMerged
    QJsonObject m_pendingDocument;
    QJsonObject m_writtenDocument;
    QList<WrongSetting> m_wrongSettings;
    /// The paths of the entries that the next save removes
    QList<QStringList> m_missingZones;
    /// What the last save that removed layouts took from the file
    QJsonObject m_removedEntries;
    /// What the next save puts back in the file
    QJsonObject m_restoredEntries;
    bool m_loadFailed = false;
    bool m_blankFile = false;
};

} // namespace PhosphorZones
