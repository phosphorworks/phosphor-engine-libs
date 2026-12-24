// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorzones_export.h"

#include <PhosphorZones/ScrollingTemplate.h>

#include <QHash>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QUuid>

#include <functional>
#include <memory>

namespace PhosphorFsLoader {
class WatchedDirectorySet;
}

namespace PhosphorZones {

/**
 * @brief Load/save store for scrolling templates
 *
 * The persistence peer of LayoutRegistry's layout loading, for the
 * ScrollingTemplate object: JSON files in the app's template subdirectory
 * (for example "phosphor-works/scrolling-templates") under every
 * GenericDataLocation. System directories load first and the
 * user directory last, so a user file sharing a bundled template's id
 * SHADOWS it (edit-a-bundled-template writes a user copy; deleting that
 * copy resurfaces the original). Templates get their own directory rather
 * than sharing the layouts directory, so the layout loader's sidecar
 * skip-list stays untouched.
 *
 * Mutations write the USER directory only and re-announce via
 * @ref templatesChanged. The store is process-local: the daemon owns the
 * authoritative instance behind the D-Bus CRUD verbs, and the settings/KCM
 * processes instantiate their own read view exactly as they do for the
 * local LayoutRegistry.
 */
class PHOSPHORZONES_EXPORT ScrollingTemplateStore : public QObject
{
    Q_OBJECT

public:
    /// @p templateSubdirectory is where the app keeps its templates, relative
    /// to every QStandardPaths::GenericDataLocation directory, no leading
    /// slash, the way LayoutRegistry takes its layout subdirectory. Empty
    /// disables the store: it loads nothing and refuses every save.
    explicit ScrollingTemplateStore(QString templateSubdirectory, QObject* parent = nullptr);
    ~ScrollingTemplateStore() override;

    /// Start watching template directories for external additions, edits, and
    /// deletions. Enabled by default when @ref loadTemplates runs.
    void startWatching();
    /// Stop directory watching (for example during shutdown).
    void stopWatching();
    /// Enable or disable automatic directory watching on @ref loadTemplates.
    void setLiveReload(bool enabled);
    /// While @p held is true, a file that changes is not read. The watcher stays, and
    /// it still follows the files. A release reads nothing: call reloadChangedFiles().
    void setReloadHeld(bool held);
    /// Read the templates again now, also without a watcher or while the reload is
    /// held. Emits only a change.
    void reloadChangedFiles();
    /// Override the directory watcher debounce interval in tests.
    void setWatchDebounceForTest(int ms);

    /// The data-location subdirectory templates live in, relative to
    /// GenericDataLocation, as the constructor received it. UI code that opens
    /// the folder must use this rather than inlining the path.
    QString templateSubdirectory() const
    {
        return m_templateSubdirectory;
    }

    /// Absolute path of the USER template directory (GenericDataLocation +
    /// templateSubdirectory()). UI code that has to open or create the folder
    /// must use this rather than re-joining the two parts itself. Empty when
    /// the store has no subdirectory.
    QString userTemplateDirectory() const;

    /// Rescan every data location (system first, user last). Emits
    /// templatesChanged when the loaded set differs.
    void loadTemplates();

    /// All templates, name-sorted (case-insensitive) for stable UI order.
    QList<ScrollingTemplate> templates() const;
    /// The template with @p id, or an invalid template.
    ScrollingTemplate templateById(const QUuid& id) const;
    bool contains(const QUuid& id) const
    {
        return m_templates.contains(id);
    }
    int count() const
    {
        return m_templates.size();
    }

    /// Persist @p templ (create or update). A null id is assigned a fresh
    /// UUID. Normalizes first; refuses (returns null id) when the template
    /// is invalid after normalization or the write fails. A save that would
    /// store a byte-identical entry writes nothing and emits nothing, and
    /// still returns the stored id. Writes to &lt;id&gt;.json in the user
    /// directory and retires every other user file declaring the same id, so a
    /// hand-placed duplicate cannot win the next rescan and revert the save.
    /// Returns the stored id.
    QUuid saveTemplate(ScrollingTemplate templ);

    /// Delete the USER files for @p id. Both candidates are removed: the
    /// entry's own sourcePath when that path lies inside the user directory (a
    /// hand-placed user file need not be named after its id) and the id-derived
    /// path, since those can be two different files carrying the same id.
    /// A bundled (system) template shadowed by a user file resurfaces on the
    /// rescan this triggers; a template whose loaded entry came from a system
    /// location is refused (returns false) — the UI disables delete for those.
    /// Returns true when no user file for @p id remains afterwards, which
    /// includes the case where the files were already gone: the requested
    /// state holds either way. Returns false when there was no user file to
    /// target at all, and when a file cannot be deleted. Each file then has its
    /// old content again.
    ///
    /// @p finish runs when no template has @p id any more, for what the caller
    /// must save with the removal. When it returns false, the files come back too.
    bool removeTemplate(const QUuid& id, const std::function<bool()>& finish = {});

    /// Store a copy of @p id under a fresh UUID with @p newName (or a
    /// "name (Copy)" derivative when empty). Returns the new id, null on
    /// failure.
    QUuid duplicateTemplate(const QUuid& id, const QString& newName = QString());

Q_SIGNALS:
    /// The loaded template set changed (load, save, remove, duplicate).
    void templatesChanged();

private:
    class TemplateScanStrategy;

    QStringList templateSearchDirectories() const;
    QStringList scanTemplates(QHash<QUuid, ScrollingTemplate>& outLoaded) const;
    QStringList reloadTemplatesFromWatcher();
    void ensureDirWatcher();
    QString userTemplateFilePath(const QUuid& id) const;
    /// Whether the file has another template now, or had it at the last load.
    bool isFileOfAnother(const QString& path, const QUuid& id) const;
    /// The files of the user that have the ID now, in the order of the load, without
    /// the ones of another template.
    QStringList userFilesWithId(const QUuid& id) const;
    bool writeTemplateFile(const ScrollingTemplate& templ);
    /// Deletes the files and loads the templates again, or leaves all as it was.
    bool removeFiles(const QUuid& id, const QStringList& paths, const std::function<bool()>& finish);

    QString m_templateSubdirectory;
    QHash<QUuid, ScrollingTemplate> m_templates;
    bool m_liveReload = true;
    bool m_suppressWatcherScan = false;
    bool m_reloadHeld = false;
    bool m_reloadRequested = false;
    int m_watchDebounceOverrideMs = -1;
    QStringList m_lastScannedFiles;
    std::unique_ptr<TemplateScanStrategy> m_scanStrategy;
    std::unique_ptr<PhosphorFsLoader::WatchedDirectorySet> m_dirWatcher;
};

} // namespace PhosphorZones
