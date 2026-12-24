// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorZones/ScrollingTemplateStore.h>

#include <PhosphorZones/LayoutRegistry.h>

#include <PhosphorFsLoader/FileLock.h>
#include <PhosphorFsLoader/IScanStrategy.h>
#include <PhosphorFsLoader/WatchedDirectorySet.h>

#include "zoneslogging.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QScopedValueRollback>
#include <QSet>
#include <QSignalBlocker>
#include <QStandardPaths>

#include <algorithm>
#include <utility>

namespace PhosphorZones {

namespace {

/// The ID that the file has now, or a null one when it cannot be read.
QUuid idInFile(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    return QUuid::fromString(QJsonDocument::fromJson(file.readAll()).object().value(TemplateJsonKeys::Id).toString());
}

/// Every *.json file directly under @p dirPath whose stored template id is
/// @p id, excluding the file whose canonical path is @p keepCanonical.
///
/// loadTemplates keys entries by the id INSIDE the file and keeps exactly one
/// entry per id, so a second file declaring the same id is invisible to the
/// store: it holds no entry, no sourcePath records it, and the only thing it
/// can do is win the next rescan's name-ordered collision and revert whatever
/// the surviving file says. Finding those needs the ids off disk, because the
/// in-memory map cannot name a file it dropped.
QStringList filesWithId(const QString& dirPath, const QUuid& id)
{
    QStringList out;
    const QDir dir(dirPath);
    const QStringList files = dir.entryList({QStringLiteral("*.json")}, QDir::Files, QDir::Name);
    for (const QString& fileName : files) {
        const QString path = dir.absoluteFilePath(fileName);
        if (idInFile(path) == id) {
            out.append(path);
        }
    }
    return out;
}

} // namespace

class ScrollingTemplateStore::TemplateScanStrategy final : public PhosphorFsLoader::IScanStrategy
{
public:
    explicit TemplateScanStrategy(ScrollingTemplateStore* owner)
        : m_owner(owner)
    {
    }

    QStringList performScan(const QStringList& /*directoriesInScanOrder*/) override
    {
        if (m_owner->m_suppressWatcherScan || (m_owner->m_reloadHeld && !m_owner->m_reloadRequested)) {
            return m_owner->m_lastScannedFiles;
        }
        return m_owner->reloadTemplatesFromWatcher();
    }

private:
    ScrollingTemplateStore* m_owner;
};

ScrollingTemplateStore::ScrollingTemplateStore(QString templateSubdirectory, QObject* parent)
    : QObject(parent)
    , m_templateSubdirectory(std::move(templateSubdirectory))
{
}

ScrollingTemplateStore::~ScrollingTemplateStore()
{
    stopWatching();
}

void ScrollingTemplateStore::startWatching()
{
    m_liveReload = true;
    ensureDirWatcher();
}

void ScrollingTemplateStore::stopWatching()
{
    m_liveReload = false;
    m_dirWatcher.reset();
    m_scanStrategy.reset();
}

void ScrollingTemplateStore::setLiveReload(bool enabled)
{
    m_liveReload = enabled;
    if (!enabled) {
        m_dirWatcher.reset();
        m_scanStrategy.reset();
    }
}

void ScrollingTemplateStore::setReloadHeld(bool held)
{
    m_reloadHeld = held;
}

void ScrollingTemplateStore::reloadChangedFiles()
{
    if (m_templateSubdirectory.isEmpty()) {
        return;
    }
    if (!m_dirWatcher) {
        reloadTemplatesFromWatcher();
        return;
    }
    // Through the watcher, so that it also follows the files that are new.
    const QScopedValueRollback<bool> requested(m_reloadRequested, true);
    m_dirWatcher->rescanNow();
}

void ScrollingTemplateStore::setWatchDebounceForTest(int ms)
{
    m_watchDebounceOverrideMs = ms;
    if (m_dirWatcher) {
        m_dirWatcher->setDebounceIntervalForTest(ms);
    }
}

QStringList ScrollingTemplateStore::templateSearchDirectories() const
{
    // locateAll answers user first, system last; reverse so system loads
    // first and a user file sharing an id SHADOWS the bundled one — the
    // same precedence the layout loader uses. With no subdirectory there is
    // nothing to locate: locateAll would answer every data dir's root.
    QStringList allDirs = m_templateSubdirectory.isEmpty()
        ? QStringList()
        : QStandardPaths::locateAll(QStandardPaths::GenericDataLocation, m_templateSubdirectory,
                                    QStandardPaths::LocateDirectory);
    std::reverse(allDirs.begin(), allDirs.end());

    const QString userDir = userTemplateDirectory();
    if (!userDir.isEmpty()) {
        const QString cleanUser = QDir::cleanPath(QFileInfo(userDir).absoluteFilePath());
        const QString canonicalUser = QDir(userDir).canonicalPath();
        bool present = false;
        for (const QString& dir : std::as_const(allDirs)) {
            if (QDir::cleanPath(QFileInfo(dir).absoluteFilePath()) == cleanUser
                || (!canonicalUser.isEmpty() && QDir(dir).canonicalPath() == canonicalUser)) {
                present = true;
                break;
            }
        }
        if (!present) {
            allDirs.append(userDir);
        }
    }
    return allDirs;
}

QStringList ScrollingTemplateStore::scanTemplates(QHash<QUuid, ScrollingTemplate>& outLoaded) const
{
    const QStringList allDirs = templateSearchDirectories();
    const QString userCanonical = QDir(userTemplateDirectory()).canonicalPath();
    QStringList watchedFiles;
    QSet<QString> failedPaths;

    for (const QString& dirPath : allDirs) {
        const QDir dir(dirPath);
        if (!dir.exists() || !dir.isReadable()) {
            continue;
        }
        const bool isUserDir = !userCanonical.isEmpty() && dir.canonicalPath() == userCanonical;
        const QStringList files = dir.entryList({QStringLiteral("*.json")}, QDir::Files, QDir::Name);
        for (const QString& fileName : files) {
            const QString filePath = dir.absoluteFilePath(fileName);
            watchedFiles.append(filePath);
            QFile file(filePath);
            if (!file.open(QIODevice::ReadOnly)) {
                qCWarning(lcZonesLib) << "ScrollingTemplateStore: cannot read" << file.fileName();
                failedPaths.insert(filePath);
                continue;
            }
            const QByteArray data = file.readAll();
            if (data.trimmed().isEmpty()) {
                qCWarning(lcZonesLib) << "ScrollingTemplateStore: empty template" << file.fileName();
                failedPaths.insert(filePath);
                continue;
            }
            QJsonParseError parseError;
            const QJsonDocument doc = QJsonDocument::fromJson(data, &parseError);
            if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
                qCWarning(lcZonesLib) << "ScrollingTemplateStore: malformed template" << file.fileName() << ":"
                                      << parseError.errorString();
                failedPaths.insert(filePath);
                continue;
            }
            ScrollingTemplate templ = ScrollingTemplate::fromJson(doc.object());
            if (!templ.isValid()) {
                qCWarning(lcZonesLib) << "ScrollingTemplateStore: refusing invalid template" << file.fileName();
                failedPaths.insert(filePath);
                continue;
            }
            templ.isSystem = !isUserDir;
            templ.sourcePath = filePath;
            templ.hasSystemOrigin = isUserDir && outLoaded.contains(templ.id) && outLoaded.value(templ.id).isSystem;
            outLoaded.insert(templ.id, templ);
        }
    }

    // Preserve any already-loaded template whose backing file hit a transient
    // read or parse error unless another valid user file loaded for the same id
    // (or, for a system template, another valid file loaded for that id).
    if (!failedPaths.isEmpty() && !m_templates.isEmpty()) {
        for (auto it = m_templates.constBegin(); it != m_templates.constEnd(); ++it) {
            if (!it->sourcePath.isEmpty() && failedPaths.contains(it->sourcePath)
                && (!outLoaded.contains(it.key()) || (!it->isSystem && outLoaded.value(it.key()).isSystem))) {
                qCWarning(lcZonesLib) << "ScrollingTemplateStore: keeping previously loaded template" << it->name
                                      << "after transient read failure of" << it->sourcePath;
                outLoaded.insert(it.key(), it.value());
            }
        }
    }

    return watchedFiles;
}

void ScrollingTemplateStore::ensureDirWatcher()
{
    if (m_templateSubdirectory.isEmpty()) {
        return;
    }
    if (!m_scanStrategy) {
        m_scanStrategy = std::make_unique<TemplateScanStrategy>(this);
    }
    if (!m_dirWatcher) {
        m_dirWatcher = std::make_unique<PhosphorFsLoader::WatchedDirectorySet>(*m_scanStrategy, this);
        if (m_watchDebounceOverrideMs >= 0) {
            m_dirWatcher->setDebounceIntervalForTest(m_watchDebounceOverrideMs);
        }
    }
    const QStringList dirs = templateSearchDirectories();
    const QScopedValueRollback<bool> suppress(m_suppressWatcherScan, true);
    m_dirWatcher->setDirectories(dirs, PhosphorFsLoader::LiveReload::On,
                                 PhosphorFsLoader::RegistrationOrder::LowestPriorityFirst);
}

QStringList ScrollingTemplateStore::reloadTemplatesFromWatcher()
{
    QHash<QUuid, ScrollingTemplate> loaded;
    const QStringList watchedFiles = scanTemplates(loaded);
    m_lastScannedFiles = watchedFiles;
    if (loaded == m_templates) {
        return watchedFiles;
    }
    m_templates = std::move(loaded);
    qCInfo(lcZonesLib) << "ScrollingTemplateStore: reloaded" << m_templates.size() << "templates";
    Q_EMIT templatesChanged();
    return watchedFiles;
}

void ScrollingTemplateStore::loadTemplates()
{
    QHash<QUuid, ScrollingTemplate> loaded;
    m_lastScannedFiles = scanTemplates(loaded);
    if (m_liveReload) {
        ensureDirWatcher();
    }

    if (loaded == m_templates) {
        return;
    }
    m_templates = std::move(loaded);
    qCInfo(lcZonesLib) << "ScrollingTemplateStore: loaded" << m_templates.size() << "templates";
    Q_EMIT templatesChanged();
}

QList<ScrollingTemplate> ScrollingTemplateStore::templates() const
{
    QList<ScrollingTemplate> out = m_templates.values();
    std::sort(out.begin(), out.end(), [](const ScrollingTemplate& a, const ScrollingTemplate& b) {
        const int byName = QString::compare(a.name, b.name, Qt::CaseInsensitive);
        if (byName != 0) {
            return byName < 0;
        }
        // Name ties break on id so the order is total and stable across
        // processes (both pickers render this list).
        return a.id < b.id;
    });
    return out;
}

ScrollingTemplate ScrollingTemplateStore::templateById(const QUuid& id) const
{
    return m_templates.value(id);
}

QUuid ScrollingTemplateStore::saveTemplate(ScrollingTemplate templ)
{
    if (templ.id.isNull()) {
        templ.id = QUuid::createUuid();
    }
    if (!templ.normalize()) {
        qCWarning(lcZonesLib) << "ScrollingTemplateStore: refusing to save invalid template" << templ.id;
        return QUuid();
    }
    // A save always produces a USER file, whatever the source of the
    // in-memory entry was — editing a bundled template shadows it, and the
    // shadow keeps its system-origin mark so the UI can say the built-in
    // one still exists underneath.
    const auto existing = m_templates.constFind(templ.id);
    templ.hasSystemOrigin = existing != m_templates.constEnd() && (existing->isSystem || existing->hasSystemOrigin);
    templ.isSystem = false;
    templ.sourcePath = userTemplateFilePath(templ.id);
    // The load takes the last file with the ID, also when the save cannot delete it.
    if (const QStringList files = userFilesWithId(templ.id);
        !files.isEmpty() && QFileInfo(files.last()).fileName() > QFileInfo(templ.sourcePath).fileName()) {
        templ.sourcePath = files.last();
    }
    // Only emit when the value actually changed. The settings pages re-save on
    // every field commit, and an unchanged save otherwise rewrote the file and
    // fanned templatesChanged out to every picker and layout source.
    if (existing != m_templates.constEnd() && *existing == templ) {
        return templ.id;
    }
    if (!writeTemplateFile(templ)) {
        return QUuid();
    }
    // Retire every OTHER user file carrying this id. A user template
    // hand-placed under a name other than <id>.json would otherwise DUPLICATE
    // on save. The sweep is by file CONTENT rather than
    // by the entry's recorded sourcePath, because the store keeps one entry per
    // id and therefore cannot name a second file holding the same id. It runs
    // AFTER the write commits, so the kept file exists and canonicalFilePath is
    // well defined for it — comparing canonical paths keeps a symlink or a
    // non-normalized spelling from making the removal wrong in the dangerous
    // direction. Scoped to the user directory: a system file is never removed,
    // and a shadowed bundled template still resurfaces on delete.
    const QString writtenCanonical = QFileInfo(templ.sourcePath).canonicalFilePath();
    QStringList stalePaths = writtenCanonical.isEmpty() ? QStringList() : userFilesWithId(templ.id);
    stalePaths.removeIf([&writtenCanonical](const QString& path) {
        return QFileInfo(path).canonicalFilePath() == writtenCanonical;
    });
    for (const QString& stalePath : stalePaths) {
        const auto lock = PhosphorFsLoader::FileLock::acquire(stalePath);
        if (!lock.isLocked() || !QFile::remove(stalePath)) {
            qCWarning(lcZonesLib) << "ScrollingTemplateStore: failed to retire stale file" << stalePath;
        }
    }
    m_templates.insert(templ.id, templ);
    Q_EMIT templatesChanged();
    return templ.id;
}

bool ScrollingTemplateStore::removeTemplate(const QUuid& id, const std::function<bool()>& finish)
{
    const auto it = m_templates.constFind(id);
    if (it == m_templates.constEnd()) {
        return false;
    }
    if (it->isSystem) {
        // Pure system template: nothing user-owned to delete. The UI disables
        // delete for these; refusing here keeps the contract even for direct
        // D-Bus callers. Branching on the entry's own origin flag rather than
        // the user file's existence keeps the refusal aimed at bundled
        // templates only — a user template whose file vanished underneath us
        // is a missing file, not a bundled one.
        qCWarning(lcZonesLib) << "ScrollingTemplateStore: refusing to delete bundled template" << id;
        return false;
    }
    // Delete EVERY user file that can carry this id, not just one of them.
    // loadTemplates stamps sourcePath from the real filename and a hand-placed
    // user file need not be named <id>.json, so the entry's own path and the
    // id-derived path can be two different files both holding this id (the
    // name-sorted load order picks one; the other would survive the delete and
    // resurface on the next rescan). The canonical-directory compare keeps the
    // delete inside the user directory: a sourcePath pointing anywhere else is
    // never a target. An empty canonical user directory means the directory
    // does not exist at all, so nothing there can be user-owned.
    const QString userCanonical = QDir(userTemplateDirectory()).canonicalPath();
    const QString idFile = userTemplateFilePath(id);
    QStringList candidates;
    if (!it->sourcePath.isEmpty() && !userCanonical.isEmpty()
        && QFileInfo(it->sourcePath).canonicalPath() == userCanonical) {
        // A user can have changed the ID in it since the last load.
        const QUuid now = idInFile(it->sourcePath);
        if (now.isNull() || now == id) {
            candidates.append(it->sourcePath);
        }
    }
    // Also when it is broken. It is never the file of another template.
    if (!candidates.contains(idFile)) {
        candidates.append(idFile);
    }
    // The next load would take the template from a third file.
    const QStringList copies = userFilesWithId(id);
    for (const QString& path : copies) {
        if (!candidates.contains(path)) {
            candidates.append(path);
        }
    }
    // Listeners hear of the end alone. They would lay windows out without a template
    // that comes back.
    const auto before = m_templates;
    const bool isRemoved = [&] {
        const QSignalBlocker silent(this);
        return removeFiles(id, candidates, finish);
    }();
    // No load gives a template back whose file is broken.
    if (!isRemoved && !m_templates.contains(id)) {
        m_templates.insert(id, before.value(id));
    }
    if (m_templates != before) {
        Q_EMIT templatesChanged();
    }
    return isRemoved;
}

bool ScrollingTemplateStore::removeFiles(const QUuid& id, const QStringList& paths, const std::function<bool()>& finish)
{
    QList<std::pair<QString, QByteArray>> removed;
    const auto putBack = [&removed, this] {
        for (const auto& [path, content] : std::as_const(removed)) {
            const auto lock = PhosphorFsLoader::FileLock::acquire(path);
            QSaveFile file(path);
            if (!file.open(QIODevice::WriteOnly) || file.write(content) != content.size() || !file.commit()) {
                qCWarning(lcZonesLib) << "ScrollingTemplateStore: failed to put the file back:" << path;
            }
        }
        loadTemplates();
    };
    for (const QString& path : paths) {
        // A file that is gone already is as the caller wants it.
        if (!QFile::exists(path)) {
            continue;
        }
        const auto lock = PhosphorFsLoader::FileLock::acquire(path);
        QFile file(path);
        const bool isRead = lock.isLocked() && file.open(QIODevice::ReadOnly);
        const QByteArray content = isRead ? file.readAll() : QByteArray();
        file.close();
        if (!isRead || !file.remove()) {
            qCWarning(lcZonesLib) << "ScrollingTemplateStore: failed to delete" << path << "- keeping template" << id;
            putBack();
            return false;
        }
        removed.append({path, content});
    }
    // Rescan rather than erase: deleting a user file that shadowed a
    // bundled template must resurface the bundled original, and only the
    // directories know.
    loadTemplates();
    if (finish && !m_templates.contains(id) && !finish()) {
        putBack();
        return false;
    }
    return true;
}

QUuid ScrollingTemplateStore::duplicateTemplate(const QUuid& id, const QString& newName)
{
    ScrollingTemplate copy = templateById(id);
    if (!copy.isValid()) {
        return QUuid();
    }
    copy.id = QUuid::createUuid();
    // The layout duplicate flow's suffix, taken from its one authority so the
    // two flows cannot drift in the UI.
    copy.name = newName.isEmpty() ? copy.name + LayoutRegistry::duplicateNameSuffix() : newName;
    return saveTemplate(copy);
}

QString ScrollingTemplateStore::userTemplateDirectory() const
{
    if (m_templateSubdirectory.isEmpty()) {
        return QString();
    }
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QLatin1Char('/')
        + m_templateSubdirectory;
}

bool ScrollingTemplateStore::isFileOfAnother(const QString& path, const QUuid& id) const
{
    // A user can have given the template in that file another ID, before the last load
    // or after it.
    const QUuid now = idInFile(path);
    if (!now.isNull() && now != id) {
        return true;
    }
    const QString canonical = QFileInfo(path).canonicalFilePath();
    return !canonical.isEmpty()
        && std::any_of(m_templates.cbegin(), m_templates.cend(), [&](const ScrollingTemplate& other) {
               return other.id != id && !other.sourcePath.isEmpty()
                   && QFileInfo(other.sourcePath).canonicalFilePath() == canonical;
           });
}

QStringList ScrollingTemplateStore::userFilesWithId(const QUuid& id) const
{
    QStringList paths = filesWithId(userTemplateDirectory(), id);
    paths.removeIf([&](const QString& path) {
        return isFileOfAnother(path, id);
    });
    return paths;
}

QString ScrollingTemplateStore::userTemplateFilePath(const QUuid& id) const
{
    // WithoutBraces: filesystem paths drop the braces by convention.
    const QString name = userTemplateDirectory() + QLatin1Char('/') + id.toString(QUuid::WithoutBraces);
    QString path = name + QLatin1String(".json");
    for (int i = 2; isFileOfAnother(path, id); ++i) {
        path = QStringLiteral("%1-%2.json").arg(name).arg(i);
    }
    return path;
}

bool ScrollingTemplateStore::writeTemplateFile(const ScrollingTemplate& templ)
{
    const QString dirPath = userTemplateDirectory();
    if (dirPath.isEmpty()) {
        qCWarning(lcZonesLib) << "ScrollingTemplateStore: no template subdirectory, refusing to save" << templ.id;
        return false;
    }
    if (!QDir().mkpath(dirPath)) {
        qCWarning(lcZonesLib) << "ScrollingTemplateStore: cannot create" << dirPath;
        return false;
    }
    const QString& filePath = templ.sourcePath;
    const auto lock = PhosphorFsLoader::FileLock::acquire(filePath);
    if (!lock.isLocked()) {
        qCWarning(lcZonesLib) << "ScrollingTemplateStore: failed to acquire lock for" << filePath;
        return false;
    }
    QSaveFile file(filePath);
    if (!file.open(QIODevice::WriteOnly)) {
        qCWarning(lcZonesLib) << "ScrollingTemplateStore: cannot write" << file.fileName();
        return false;
    }
    const QByteArray payload = QJsonDocument(templ.toJson()).toJson(QJsonDocument::Indented);
    if (file.write(payload) != payload.size()) {
        qCWarning(lcZonesLib) << "ScrollingTemplateStore: short write for" << file.fileName();
        file.cancelWriting();
        return false;
    }
    if (!file.commit()) {
        qCWarning(lcZonesLib) << "ScrollingTemplateStore: write failed for" << file.fileName();
        return false;
    }
    return true;
}

} // namespace PhosphorZones
