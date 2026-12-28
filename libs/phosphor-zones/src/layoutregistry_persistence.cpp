// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Layout file I/O + assignment persistence.
// Part of LayoutRegistry — split from layoutregistry.cpp for SRP.

#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/LayoutSettingsStore.h>
#include <PhosphorZones/LayoutUtils.h>
#include <PhosphorZones/ZoneJsonKeys.h>

#include "zoneslogging.h"

#include <PhosphorFsLoader/FileLock.h>
#include <PhosphorFsLoader/IScanStrategy.h>
#include <PhosphorFsLoader/SchemaValidator.h>
#include <PhosphorFsLoader/WatchedDirectorySet.h>
#include <PhosphorFsLoader/WatchedFileSet.h>

#include <PhosphorLayoutApi/AspectRatioClass.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QScopeGuard>
#include <QScopedValueRollback>
#include <QSet>
#include <QSignalBlocker>
#include <QStandardPaths>
#include <QTimer>

#include <algorithm>
#include <array>
#include <memory>
#include <utility>

namespace PhosphorZones {

namespace {

/// More than any layout has.
constexpr qint64 MaxLayoutFileBytes = 16 * 1024 * 1024;

// Process-wide layout schema validator, compiled once on first use from the
// RCC-embedded schema (see qt6_add_resources in CMakeLists). Always available,
// never depends on an installed data path. validate() is const and only reads
// the compiled schema, so reusing this single instance across the load loop
// (and across threads) is safe.
const PhosphorFsLoader::SchemaValidator& layoutSchemaValidator()
{
    static const PhosphorFsLoader::SchemaValidator validator = PhosphorFsLoader::SchemaValidator::fromResource(
        QStringLiteral(":/phosphorzones/schemas/layout.schema.json"), lcZonesLib());
    return validator;
}

/// Give the file the content @p before again, or remove it when it had none.
bool restoreFile(const QString& path, const std::optional<QByteArray>& before)
{
    if (!before) {
        return QFile::remove(path);
    }
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(*before) == before->size() && file.commit();
}

/// Open @p file and write @p doc into its staging file WITHOUT committing, so
/// the caller can decide later whether the rename happens. Cancels the staging
/// file and returns false when the open or the write fails; on success the
/// caller owns the commit (or a cancelWriting). @p path names the destination
/// in log output only.
bool stageJson(QSaveFile& file, const QJsonDocument& doc, const QString& path)
{
    if (!file.open(QIODevice::WriteOnly)) {
        qCWarning(lcZonesLib) << "Failed to open file for writing:" << path << "Error:" << file.errorString();
        return false;
    }
    const QByteArray payload = doc.toJson(QJsonDocument::Indented);
    if (file.write(payload) != payload.size()) {
        qCWarning(lcZonesLib) << "Failed to write file:" << path << "Error:" << file.errorString();
        file.cancelWriting();
        return false;
    }
    return true;
}

constexpr qint64 kMaxQuickLayoutsFileBytes = 8 * 1024 * 1024;

enum class QuickLayoutsRead {
    Missing,
    Ok,
    Blank,
    Unreadable,
};

using QuickSlotsArray = std::array<QHash<int, QString>, 3>;

bool hasAnySlots(const QHash<int, QString> (&slots)[3])
{
    return !slots[0].isEmpty() || !slots[1].isEmpty() || !slots[2].isEmpty();
}

QJsonObject quickSlotsToJson(const QHash<int, QString>& quickSlots)
{
    QJsonObject json;
    for (auto it = quickSlots.constBegin(); it != quickSlots.constEnd(); ++it) {
        json.insert(QString::number(it.key()), it.value());
    }
    return json;
}

QJsonObject quickLayoutsDocument(const QuickSlotsArray& quickSlots)
{
    return {{LayoutRegistry::QuickSlotsSnappingKey, quickSlotsToJson(quickSlots[0])},
            {LayoutRegistry::QuickSlotsAutotileKey, quickSlotsToJson(quickSlots[1])},
            {LayoutRegistry::QuickSlotsScrollingKey, quickSlotsToJson(quickSlots[2])}};
}

/// @p outRoot is the file as it is. In @p outSlots, a slot with a wrong value has the layout that it has in @p current.
QuickLayoutsRead readQuickLayoutsDocument(const QString& path, const QuickSlotsArray& current, QJsonObject& outRoot,
                                          QuickSlotsArray& outSlots, QList<WrongSetting>& outWrong)
{
    QFile file(path);
    if (!file.exists()) {
        return QuickLayoutsRead::Missing;
    }
    if (!file.open(QIODevice::ReadOnly)) {
        qCWarning(lcZonesLib) << "LayoutRegistry: cannot open quick layouts" << path << file.errorString();
        return QuickLayoutsRead::Unreadable;
    }
    if (file.size() > kMaxQuickLayoutsFileBytes) {
        qCWarning(lcZonesLib) << "LayoutRegistry: quick layouts file exceeds byte cap:" << path
                              << "size:" << file.size();
        return QuickLayoutsRead::Unreadable;
    }
    const QByteArray bytes = file.readAll();
    file.close();

    if (bytes.trimmed().isEmpty()) {
        return QuickLayoutsRead::Blank;
    }

    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(bytes, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        qCWarning(lcZonesLib) << "LayoutRegistry: failed to parse quick layouts" << path << err.errorString();
        return QuickLayoutsRead::Unreadable;
    }

    outRoot = doc.object();
    outWrong = WrongSetting::inQuickLayouts(outRoot);
    const QJsonObject root = WrongSetting::corrected(outRoot, outWrong, quickLayoutsDocument(current));
    QuickSlotsArray parsed;

    const auto readModeSlots = [](const QJsonObject& obj, QHash<int, QString>& out) {
        for (int i = 1; i <= LayoutRegistry::QuickSlotCount; ++i) {
            const QString key = QString::number(i);
            if (!obj.contains(key)) {
                continue;
            }
            const QString stored = obj.value(key).toString();
            if (stored.isEmpty()) {
                continue;
            }
            const QUuid parsedUuid = QUuid::fromString(stored);
            out[i] = parsedUuid.isNull() ? stored : parsedUuid.toString();
        }
    };

    readModeSlots(root.value(LayoutRegistry::QuickSlotsSnappingKey).toObject(), parsed[0]);
    readModeSlots(root.value(LayoutRegistry::QuickSlotsAutotileKey).toObject(), parsed[1]);
    readModeSlots(root.value(LayoutRegistry::QuickSlotsScrollingKey).toObject(), parsed[2]);

    outSlots = std::move(parsed);
    return QuickLayoutsRead::Ok;
}

QuickSlotsArray mergeQuickSlots3Way(const QHash<int, QString> (&base)[3], const QHash<int, QString> (&ours)[3],
                                    const QuickSlotsArray& disk)
{
    QuickSlotsArray merged;
    for (int m = 0; m < 3; ++m) {
        for (int slot = 1; slot <= LayoutRegistry::QuickSlotCount; ++slot) {
            const QString b = base[m].value(slot);
            const QString o = ours[m].value(slot);
            const QString d = disk[m].value(slot);
            // Our change (add, edit, or deletion of a slot that existed in
            // base) wins. Untouched slots keep disk to preserve concurrent
            // additions, edits, and deletions by another writer.
            const QString chosen = (o != b) ? o : d;
            if (!chosen.isEmpty()) {
                merged[m].insert(slot, chosen);
            }
        }
    }
    return merged;
}

QString normalizeWatchPath(const QString& path)
{
    if (path.isEmpty()) {
        return QString();
    }
    return QDir::cleanPath(QFileInfo(path).absoluteFilePath());
}

/// @p now with the change from @p from to @p to. A setting that is in neither stays, for example one that the file of
/// a layout has itself.
QJsonObject withChange(QJsonObject now, const QJsonObject& from, const QJsonObject& to)
{
    for (auto it = from.constBegin(); it != from.constEnd(); ++it) {
        if (!to.contains(it.key())) {
            now.remove(it.key());
        }
    }
    for (auto it = to.constBegin(); it != to.constEnd(); ++it) {
        const QJsonValue before = from.value(it.key());
        const QJsonValue current = now.value(it.key());
        if (it.value().isObject() && current.isObject()) {
            now.insert(it.key(), withChange(current.toObject(), before.toObject(), it.value().toObject()));
        } else if (it.value() != before || !now.contains(it.key())) {
            now.insert(it.key(), it.value());
        }
    }
    return now;
}

bool isSameLayout(const Layout* a, const Layout* b)
{
    if (a == b) {
        return true;
    }
    return a && b && a->id() == b->id() && a->sourcePath() == b->sourcePath()
        && a->systemSourcePath() == b->systemSourcePath() && a->defaultOrder() == b->defaultOrder()
        && a->toJson() == b->toJson();
}

bool layoutsEquivalent(const QVector<Layout*>& a, const QVector<Layout*>& b)
{
    return std::ranges::equal(a, b, isSameLayout);
}

/// @p layouts in the order of @p files. A layout that is not in @p files stays at the end.
QVector<Layout*> inOrderOf(QVector<Layout*> layouts, const QVector<Layout*>& files)
{
    QHash<QUuid, qsizetype> places;
    for (qsizetype i = 0; i < files.size(); ++i) {
        if (files.at(i)) {
            places.insert(files.at(i)->id(), i);
        }
    }
    const auto place = [&](const Layout* layout) {
        return layout ? places.value(layout->id(), files.size()) : files.size();
    };
    std::stable_sort(layouts.begin(), layouts.end(), [&place](const Layout* a, const Layout* b) {
        return place(a) < place(b);
    });
    return layouts;
}

} // namespace

class LayoutRegistry::LayoutScanStrategy final : public PhosphorFsLoader::IScanStrategy
{
public:
    explicit LayoutScanStrategy(LayoutRegistry* owner)
        : m_owner(owner)
    {
    }

    QStringList performScan(const QStringList& /*directoriesInScanOrder*/) override
    {
        if (m_owner->m_suppressWatcherScan || (m_owner->m_reloadHeld && !m_owner->m_reloadRequested)) {
            return m_owner->m_lastScannedLayoutFiles;
        }
        return m_owner->reloadLayoutsFromWatcher();
    }

private:
    LayoutRegistry* m_owner;
};

LayoutRegistry::LayoutRegistry(PhosphorRules::RuleStore* ruleStore, QString layoutSubdirectory, QObject* parent)
    : IZoneLayoutRegistry(parent)
    , m_ruleStore(ruleStore)
    , m_layoutSubdirectory(std::move(layoutSubdirectory))
{
    // qFatal, not Q_ASSERT: initCommon() unconditionally dereferences
    // m_ruleStore (->ruleSet()), so a null store is a developer composition-root
    // error that would otherwise segfault in release where Q_ASSERT compiles
    // out. Matches the layoutSubdirectory invariants below.
    if (m_ruleStore == nullptr) {
        qFatal("LayoutRegistry: ruleStore is required — assignment resolution dereferences it");
    }
    // qFatal, not Q_ASSERT_X: an empty subdirectory concatenates to the bare XDG
    // data root (a trailing slash), so — like the absolute / ".." checks in
    // initCommon — it must fail in release too, not compile out.
    if (m_layoutSubdirectory.isEmpty()) {
        qFatal("LayoutRegistry: layoutSubdirectory is required");
    }
    initCommon();
    m_saveRetryTimer.setSingleShot(true);
    connect(&m_saveRetryTimer, &QTimer::timeout, this, [this] {
        const PhosphorFsLoader::FileLock::ScopedTimeout noWait(std::chrono::milliseconds::zero());
        (void)savePending();
    });
}

LayoutRegistry::~LayoutRegistry()
{
    stopWatching();
    // No qDeleteAll: addLayout() parents every Layout to this registry, so
    // ~QObject destroys them. The manual sweep was redundant and read against
    // the parent-ownership rule the rest of this file follows (deleteLater
    // everywhere else).
}

bool LayoutRegistry::isLayoutJsonValid(const QJsonObject& json, const QString& context)
{
    const auto errors = layoutSchemaValidator().validate(json);
    if (!errors) {
        return true;
    }
    qCWarning(lcZonesLib) << "Rejecting layout failing schema validation:" << context;
    PhosphorFsLoader::logSchemaErrors(lcZonesLib(), *errors);
    return false;
}

QStringList LayoutRegistry::layoutSearchDirectories() const
{
    // Load from ALL data locations (system directories first, then user).
    // locateAll() returns paths in priority order: user first, system last.
    // Reverse to load system first, so user layouts can override.
    QStringList allDirs = QStandardPaths::locateAll(QStandardPaths::GenericDataLocation, m_layoutSubdirectory,
                                                    QStandardPaths::LocateDirectory);
    std::reverse(allDirs.begin(), allDirs.end());

    // Ensure the configured user layout directory is included at highest
    // priority (covers setLayoutDirectory() overrides and fresh installs before
    // the directory appears in locateAll).
    if (!m_layoutDirectory.isEmpty()) {
        const QString cleanUser = QDir::cleanPath(QFileInfo(m_layoutDirectory).absoluteFilePath());
        const QString canonicalUser = QDir(m_layoutDirectory).canonicalPath();
        bool alreadyPresent = false;
        for (const QString& dir : std::as_const(allDirs)) {
            if (QDir::cleanPath(QFileInfo(dir).absoluteFilePath()) == cleanUser
                || (!canonicalUser.isEmpty() && QDir(dir).canonicalPath() == canonicalUser)) {
                alreadyPresent = true;
                break;
            }
        }
        if (!alreadyPresent) {
            allDirs.append(m_layoutDirectory);
        }
    }
    return allDirs;
}

QStringList LayoutRegistry::scanLayoutsFromDirectories(const QStringList& directories, QVector<Layout*>& outLayouts,
                                                       QSet<QString>& outFailedPaths,
                                                       QVector<QPair<Layout*, QString>>* outReissued) const
{
    QStringList watchedFiles;
    auto* nonConstThis = const_cast<LayoutRegistry*>(this);
    const QString userClean = QDir::cleanPath(QFileInfo(m_layoutDirectory).absoluteFilePath());
    const QString userCanonical = QDir(m_layoutDirectory).canonicalPath();

    const auto findById = [&outLayouts](const QUuid& id) -> Layout* {
        for (Layout* l : outLayouts) {
            if (l && l->id() == id) {
                return l;
            }
        }
        return nullptr;
    };

    for (const QString& directory : directories) {
        QDir dir(directory);
        if (!dir.exists() || !dir.isReadable()) {
            continue;
        }
        const bool isUserDir = (QDir::cleanPath(QFileInfo(directory).absoluteFilePath()) == userClean)
            || (!userCanonical.isEmpty() && dir.canonicalPath() == userCanonical);
        const auto entries = dir.entryList({QStringLiteral("*.json")}, QDir::Files, QDir::Name);

        for (const auto& entry : entries) {
            if (entry == QStringLiteral("assignments.json") || entry == QStringLiteral("rules.json")
                || entry == QStringLiteral("quicklayouts.json") || entry == QStringLiteral("layout-settings.json")) {
                continue;
            }

            const QString filePath = dir.absoluteFilePath(entry);
            watchedFiles.append(filePath);

            QFile file(filePath);
            if (!file.exists()) {
                qCWarning(lcZonesLib) << "Layout file does not exist:" << filePath;
                outFailedPaths.insert(filePath);
                continue;
            }
            if (!file.open(QIODevice::ReadOnly)) {
                qCWarning(lcZonesLib) << "Failed to open layout file:" << filePath << "Error:" << file.errorString();
                outFailedPaths.insert(filePath);
                continue;
            }

            const QByteArray data = file.readAll();
            if (data.trimmed().isEmpty()) {
                qCWarning(lcZonesLib) << "Layout file is empty:" << filePath;
                outFailedPaths.insert(filePath);
                continue;
            }

            QJsonParseError parseError;
            const auto doc = QJsonDocument::fromJson(data, &parseError);
            if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
                qCWarning(lcZonesLib) << "Failed to parse layout file:" << filePath
                                      << "Error:" << parseError.errorString() << "at offset" << parseError.offset;
                outFailedPaths.insert(filePath);
                continue;
            }

            const QJsonObject structural = doc.object();
            if (!isLayoutJsonValid(structural, filePath)) {
                outFailedPaths.insert(filePath);
                continue;
            }

            const QString layoutId = structural.value(::PhosphorZones::ZoneJsonKeys::Id).toString();
            QJsonObject merged = LayoutSettingsStore::mergeSettings(structural, m_layoutSettings.settingsFor(layoutId));
            if (!isLayoutJsonValid(merged, filePath + QStringLiteral(" (merged with layout-settings sidecar)"))) {
                outFailedPaths.insert(filePath);
                continue;
            }

            const int reissued = LayoutUtils::reissueTakenZoneIds(merged, outLayouts);
            auto* layout = PhosphorZones::Layout::fromJson(merged, nonConstThis);
            if (!layout) {
                qCWarning(lcZonesLib) << "Failed to create layout from JSON:" << filePath;
                outFailedPaths.insert(filePath);
                continue;
            }

            layout->setSourcePath(filePath);

            if (reissued > 0) {
                if (layout->isSystemLayout()) {
                    qCDebug(lcZonesLib) << "System layout file" << filePath << "reused or lacked" << reissued
                                        << "zone id(s) - derived ids of its own";
                } else {
                    qCWarning(lcZonesLib) << "Layout file" << filePath << "reused or lacked" << reissued
                                          << "zone id(s) - gave them ids of its own";
                }
            }

            if (!layout->name().isEmpty() && layout->zoneCount() > 0) {
                Layout* existing = findById(layout->id());
                if (!existing) {
                    outLayouts.append(layout);
                } else if ((!layout->isSystemLayout() || isUserDir) && existing->isSystemLayout()) {
                    if (layout->systemSourcePath().isEmpty()) {
                        layout->setSystemSourcePath(existing->sourcePath());
                    }
                    if (layout->defaultOrder() == PhosphorZones::Layout::DefaultOrderUnset
                        && existing->defaultOrder() != PhosphorZones::Layout::DefaultOrderUnset) {
                        layout->setDefaultOrder(existing->defaultOrder());
                    }
                    const int index = outLayouts.indexOf(existing);
                    outLayouts.replace(index, layout);
                    existing->deleteLater();
                } else {
                    qCInfo(lcZonesLib) << "Skipping duplicate layout name=" << layout->name() << "id=" << layout->id();
                    layout->deleteLater();
                }
                if (reissued > 0 && outReissued && outLayouts.contains(layout) && !layout->isSystemLayout()) {
                    outReissued->append({layout, filePath});
                }
            } else {
                qCWarning(lcZonesLib) << "Skipping invalid layout entry=" << entry << "reason=empty name or no zones";
                outFailedPaths.insert(filePath);
                layout->deleteLater();
            }
        }
    }

    // Preserve any already-loaded layout whose backing file hit a transient
    // read/parse/schema failure (for example an editor mid-write truncation)
    // unless a valid replacement with the same id loaded from another file.
    if (!outFailedPaths.isEmpty() && !m_layouts.isEmpty()) {
        for (Layout* prior : m_layouts) {
            if (!prior || !outFailedPaths.contains(prior->sourcePath())) {
                continue;
            }
            Layout* existing = findById(prior->id());
            if (!existing) {
                qCWarning(lcZonesLib) << "Keeping previously loaded layout" << prior->name()
                                      << "after transient read failure of" << prior->sourcePath();
                outLayouts.append(prior);
            } else if (!prior->isSystemLayout() && existing->isSystemLayout()) {
                qCWarning(lcZonesLib) << "Keeping previously loaded user layout" << prior->name()
                                      << "over system copy after transient read failure of" << prior->sourcePath();
                const int index = outLayouts.indexOf(existing);
                outLayouts.replace(index, prior);
                existing->deleteLater();
            }
        }
    }

    std::stable_sort(outLayouts.begin(), outLayouts.end(), [](PhosphorZones::Layout* a, PhosphorZones::Layout* b) {
        return (a ? a->defaultOrder() : PhosphorZones::Layout::DefaultOrderUnset)
            < (b ? b->defaultOrder() : PhosphorZones::Layout::DefaultOrderUnset);
    });
    return watchedFiles;
}

void LayoutRegistry::announceGoneLayouts(const QVector<Layout*>& before)
{
    for (Layout* layout : before) {
        if (layout && !layoutById(layout->id())) {
            Q_EMIT layoutRemoved(layout);
        }
    }
}

void LayoutRegistry::loadLayouts()
{
    (void)savePending();
    // All layouts get the settings below.
    const LayoutSettingsStore settingsBefore =
        std::exchange(m_settingsBeforeAbsorb, std::nullopt).value_or(m_layoutSettings);
    m_layoutsLoaded = true;
    ensureLayoutDirectory();

    const QUuid activeIdBefore = m_activeLayout ? m_activeLayout->id() : QUuid();
    const QUuid previousIdBefore = m_previousLayout ? m_previousLayout->id() : QUuid();

    // Load the per-layout settings sidecar once up front so each layout's
    // settings can be merged back onto its structural JSON as it loads.
    // Preserves prior sidecar state on missing/blank/corrupt reload.
    readLayoutSettingsFile();

    const QStringList allDirs = layoutSearchDirectories();
    QVector<Layout*> loaded;
    QSet<QString> failedPaths;
    QVector<QPair<Layout*, QString>> reissuedLayouts;
    m_lastScannedLayoutFiles = scanLayoutsFromDirectories(allDirs, loaded, failedPaths, &reissuedLayouts);
    keepLayoutsWithoutFile(loaded, settingsBefore);
    keepWaitingLayouts(loaded, settingsBefore);

    // Track which old layouts were retained verbatim across transient read
    // failures or without a file so we neither deleteLater() them nor double-connect layoutModified.
    QSet<Layout*> retained;
    for (Layout* l : std::as_const(loaded)) {
        if (m_layouts.contains(l)) {
            retained.insert(l);
        }
    }

    const QVector<PhosphorZones::Layout*> retired = m_layouts;
    m_layouts = std::move(loaded);
    m_activeLayout = nullptr;
    m_previousLayout = nullptr;

    for (PhosphorZones::Layout* layout : retired) {
        if (!layout || retained.contains(layout)) {
            continue;
        }
        disconnect(layout, &PhosphorZones::Layout::layoutModified, this, nullptr);
        layout->deleteLater();
    }

    for (PhosphorZones::Layout* layout : std::as_const(m_layouts)) {
        if (!layout || retained.contains(layout)) {
            continue;
        }
        connect(layout, &PhosphorZones::Layout::layoutModified, this, [this, layout]() {
            saveLayout(layout);
        });
    }

    // Write back reissued zone IDs for user layouts and retire copied source
    // files saved under a non-canonical name.
    for (const auto& [layout, originalPath] : std::as_const(reissuedLayouts)) {
        if (!m_layouts.contains(layout) || layout->isSystemLayout()) {
            continue;
        }
        layout->markDirty();
        saveLayout(layout);
        if (!layout->isDirty() && layout->sourcePath() != originalPath) {
            const auto removeLock = PhosphorFsLoader::FileLock::acquire(originalPath);
            if (removeLock.isLocked() && QFile::remove(originalPath)) {
                qCInfo(lcZonesLib) << "Removed the copied layout file" << originalPath << "- the layout now lives in"
                                   << layout->sourcePath();
            }
        }
    }

    qCInfo(lcZonesLib) << "Total layouts=" << m_layouts.size();

    // Re-seat the active / previous pointers onto the freshly-built objects.
    const bool hadActive = !activeIdBefore.isNull();
    m_activeLayout = hadActive ? layoutById(activeIdBefore) : nullptr;
    m_previousLayout = previousIdBefore.isNull() ? nullptr : layoutById(previousIdBefore);
    announceGoneLayouts(retired);

    if (!m_activeLayout && !m_layouts.isEmpty()) {
        PhosphorZones::Layout* initial = defaultLayout();
        if (initial) {
            qCInfo(lcZonesLib) << "Active layout name=" << initial->name() << "id=" << initial->id().toString()
                               << "zones=" << initial->zoneCount();
            setActiveLayout(initial); // emits activeLayoutChanged itself
        } else if (hadActive) {
            Q_EMIT activeLayoutChanged(nullptr);
        }
    } else if (m_activeLayout || hadActive) {
        Q_EMIT activeLayoutChanged(m_activeLayout);
    }

    if (m_liveReload) {
        ensureSidecarWatcher();
        ensureLayoutDirWatcher();
    }

    Q_EMIT layoutsLoaded();
    Q_EMIT layoutsChanged();
}

QVector<Layout*> LayoutRegistry::layoutsWithNewSettings(const LayoutSettingsStore& before)
{
    QVector<Layout*> layouts;
    layouts.reserve(m_layouts.size());
    for (Layout* const layout : std::as_const(m_layouts)) {
        layouts.append(withNewSettings(layout, before));
    }
    return layouts;
}

Layout* LayoutRegistry::withNewSettings(Layout* layout, const LayoutSettingsStore& before)
{
    const QString id = layout ? layout->id().toString() : QString();
    const QJsonObject from = before.settingsFor(id);
    const QJsonObject to = m_layoutSettings.settingsFor(id);
    if (!layout || from == to) {
        return layout;
    }
    const QJsonObject full = layout->toJson();
    const QJsonObject own = LayoutSettingsStore::extractSettings(full);
    // A change whose save waits counts, as it does in the save.
    const QJsonObject settings = m_waitingSaves.contains(layout->id()) && layout->isDirty()
        ? LayoutSettingsStore::mergeChanges(from, own, to)
        : withChange(own, from, to);
    const QJsonObject merged = LayoutSettingsStore::mergeSettings(LayoutSettingsStore::stripSettings(full), settings);
    // No file can hold a layout without zones, but its settings still change.
    if (merged == full || (layout->zoneCount() > 0 && !isLayoutJsonValid(merged, layout->sourcePath()))) {
        return layout;
    }
    Layout* const changed = Layout::fromJson(merged, this);
    if (!changed) {
        return layout;
    }
    changed->setSourcePath(layout->sourcePath());
    changed->setDefaultOrder(layout->defaultOrder());
    layout->isDirty() ? changed->markDirty() : changed->clearDirty();
    return changed;
}

void LayoutRegistry::keepLayoutsWithoutFile(QVector<Layout*>& read, const LayoutSettingsStore& before)
{
    for (Layout* const layout : std::as_const(m_layouts)) {
        if (layout && layout->sourcePath().isEmpty()
            && !std::ranges::contains(read, layout->id(), [](const Layout* other) {
                   return other ? other->id() : QUuid();
               })) {
            read.append(withNewSettings(layout, before));
        }
    }
}

bool LayoutRegistry::isFileGone(const Layout& layout) const
{
    // The user can rename a file at any time.
    return !layout.sourcePath().isEmpty() && !QFile::exists(layout.sourcePath())
        && userFilesWithId(layout.id()).isEmpty();
}

void LayoutRegistry::keepWaitingLayouts(QVector<Layout*>& read, const LayoutSettingsStore& before)
{
    for (Layout* const own : std::as_const(m_layouts)) {
        if (!own) {
            continue;
        }
        const bool isWaiting = (m_waitingSaves.contains(own->id()) && own->isDirty())
            || m_movesInUse.contains(QFileInfo(own->sourcePath()).absoluteFilePath());
        if (!isWaiting || isFileGone(*own)) {
            continue;
        }
        const auto same = std::ranges::find_if(read, [own](const Layout* other) {
            return other && other->id() == own->id();
        });
        if (same == read.end()) {
            read.append(withNewSettings(own, before));
        } else if (*same != own) {
            (*same)->deleteLater();
            *same = withNewSettings(own, before);
        }
    }
}

void LayoutRegistry::setRetryInterval(std::chrono::milliseconds interval)
{
    m_saveRetryTimer.setInterval(interval);
    if (interval <= std::chrono::milliseconds::zero()) {
        m_saveRetryTimer.stop();
        m_waitingSaves.clear();
        m_movesInUse.clear();
    }
}

bool LayoutRegistry::savePending()
{
    m_lockTimedOut = false;
    std::optional<PhosphorFsLoader::FileLock::ScopedTimeout> noWait;
    // One wait is enough. The files of the others can be free.
    const auto waitOnce = [this, &noWait] {
        if (m_lockTimedOut && !noWait) {
            noWait.emplace(std::chrono::milliseconds::zero());
        }
    };
    const QHash<QString, QList<LayoutFileEdit>> moves = std::exchange(m_unmovedLayoutFiles, {});
    for (auto it = moves.cbegin(); it != moves.cend(); ++it) {
        waitOnce();
        if (!editLayoutFile(it.key(), it.value())) {
            m_unmovedLayoutFiles.insert(it.key(), it.value());
        }
    }
    bool isSaved = true;
    for (const QUuid& id : std::exchange(m_waitingSaves, {})) {
        Layout* const layout = layoutById(id);
        if (!layout || !layout->isDirty()) {
            continue;
        }
        if (isFileGone(*layout)) {
            qCWarning(lcZonesLib) << "Another program deleted" << layout->sourcePath()
                                  << "- its last change is not saved";
            layout->clearDirty();
            continue;
        }
        if (!m_ruleStore->maySave()) {
            // The host keeps all saves back for now, and the layout still waits.
            m_waitingSaves.insert(id);
            m_saveRetryTimer.start();
            isSaved = false;
            continue;
        }
        waitOnce();
        isSaved = saveLayout(layout) && isSaved;
    }
    return isSaved && m_unmovedLayoutFiles.isEmpty();
}

void LayoutRegistry::absorbLayoutSettings(LayoutSettingsStore merged)
{
    LayoutSettingsStore before = std::exchange(m_layoutSettings, std::move(merged));
    if (!m_settingsBeforeAbsorb) {
        m_settingsBeforeAbsorb = std::move(before);
    }
}

QStringList LayoutRegistry::reloadLayoutsFromWatcher(bool reloadSettings, bool settingsAlreadyChanged)
{
    // A write of the runtime took the settings of others from the file that they share. While the reload is held, the
    // files of the layouts still wait, so only the settings of the layouts in memory change.
    const LayoutSettingsStore before = std::exchange(m_settingsBeforeAbsorb, std::nullopt).value_or(m_layoutSettings);
    const bool onlySettings = m_reloadHeld && !m_reloadRequested && !reloadSettings;
    if (!onlySettings) {
        (void)savePending();
    }
    bool settingsChanged = settingsAlreadyChanged;
    if (reloadSettings) {
        readLayoutSettingsFile(&settingsChanged);
    }

    const QStringList allDirs = layoutSearchDirectories();
    QVector<Layout*> candidate;
    QSet<QString> failedPaths;
    QVector<QPair<Layout*, QString>> reissuedLayouts;
    QStringList watchedFiles = m_lastScannedLayoutFiles;
    if (onlySettings) {
        candidate = layoutsWithNewSettings(before);
    } else {
        watchedFiles = scanLayoutsFromDirectories(allDirs, candidate, failedPaths, &reissuedLayouts);
        m_lastScannedLayoutFiles = watchedFiles;
    }

    keepLayoutsWithoutFile(candidate, before);
    if (!onlySettings) {
        keepWaitingLayouts(candidate, before);
    }
    // toJson() writes the relative geometry of a fixed zone for the screen of the last recalculation, and a layout that
    // was just read has none.
    for (Layout* const read : std::as_const(candidate)) {
        const Layout* const known = read ? layoutById(read->id()) : nullptr;
        if (known && known != read) {
            read->setLastRecalcGeometry(known->lastRecalcGeometry(), known->lastRecalcScale());
        }
    }

    // A new layout is the last one until its file is read. Its place can be another one then, and
    // that alone must not replace the layouts, because others hold pointers to them.
    const QVector<Layout*> ordered = inOrderOf(m_layouts, candidate);
    if (reissuedLayouts.isEmpty() && layoutsEquivalent(ordered, candidate)) {
        // Self-write echo or no-op rescan: discard candidate objects without
        // disturbing existing pointers or emitting spurious signals.
        for (Layout* l : std::as_const(candidate)) {
            if (l && !m_layouts.contains(l)) {
                l->deleteLater();
            }
        }
        const bool isMoved = ordered != m_layouts;
        m_layouts = ordered;
        if (settingsChanged) {
            Q_EMIT layoutSettingsChanged();
        }
        if (isMoved) {
            Q_EMIT layoutsChanged();
        }
        return watchedFiles;
    }

    const QUuid activeIdBefore = m_activeLayout ? m_activeLayout->id() : QUuid();
    const QUuid previousIdBefore = m_previousLayout ? m_previousLayout->id() : QUuid();

    const Layout* const activeBefore = m_activeLayout;

    // For the same reason, a change of one layout keeps the objects of the others.
    QSet<Layout*> retained;
    for (Layout*& read : candidate) {
        const auto same = std::ranges::find_if(m_layouts, [read](const Layout* layout) {
            return layout && isSameLayout(layout, read);
        });
        if (same == m_layouts.end()) {
            continue;
        }
        if (*same != read) {
            for (auto& [reissued, path] : reissuedLayouts) {
                if (reissued == read) {
                    reissued = *same;
                }
            }
            read->deleteLater();
            read = *same;
        }
        retained.insert(read);
    }

    const QVector<Layout*> retired = m_layouts;
    m_layouts = std::move(candidate);
    m_activeLayout = nullptr;
    m_previousLayout = nullptr;

    for (Layout* layout : retired) {
        if (!layout || retained.contains(layout)) {
            continue;
        }
        disconnect(layout, &Layout::layoutModified, this, nullptr);
        layout->deleteLater();
    }

    for (Layout* layout : std::as_const(m_layouts)) {
        if (!layout || retained.contains(layout)) {
            continue;
        }
        connect(layout, &Layout::layoutModified, this, [this, layout]() {
            saveLayout(layout);
        });
    }

    for (const auto& [layout, originalPath] : std::as_const(reissuedLayouts)) {
        if (!m_layouts.contains(layout) || layout->isSystemLayout()) {
            continue;
        }
        layout->markDirty();
        saveLayout(layout);
        if (!layout->isDirty() && layout->sourcePath() != originalPath) {
            const auto removeLock = PhosphorFsLoader::FileLock::acquire(originalPath);
            if (removeLock.isLocked() && QFile::remove(originalPath)) {
                qCInfo(lcZonesLib) << "Removed the copied layout file" << originalPath << "- the layout now lives in"
                                   << layout->sourcePath();
            }
        }
    }

    const bool hadActive = !activeIdBefore.isNull();
    m_activeLayout = hadActive ? layoutById(activeIdBefore) : nullptr;
    m_previousLayout = previousIdBefore.isNull() ? nullptr : layoutById(previousIdBefore);
    announceGoneLayouts(retired);

    if (!m_activeLayout && !m_layouts.isEmpty()) {
        PhosphorZones::Layout* initial = defaultLayout();
        if (initial) {
            setActiveLayout(initial);
        } else if (hadActive) {
            Q_EMIT activeLayoutChanged(nullptr);
        }
    } else if (m_activeLayout != activeBefore) {
        Q_EMIT activeLayoutChanged(m_activeLayout);
    }

    if (settingsChanged) {
        Q_EMIT layoutSettingsChanged();
    }
    Q_EMIT layoutsChanged();
    return watchedFiles;
}

void LayoutRegistry::startWatching()
{
    m_liveReload = true;
    ensureSidecarWatcher();
    ensureLayoutDirWatcher();
}

void LayoutRegistry::stopWatching()
{
    m_liveReload = false;
    m_sidecarWatcher.reset();
    m_layoutDirWatcher.reset();
    m_layoutScanStrategy.reset();
}

void LayoutRegistry::setLiveReload(bool enabled)
{
    m_liveReload = enabled;
    if (!enabled) {
        m_sidecarWatcher.reset();
        m_layoutDirWatcher.reset();
        m_layoutScanStrategy.reset();
    }
}

void LayoutRegistry::setReloadHeld(bool held)
{
    m_reloadHeld = held;
}

void LayoutRegistry::reloadChangedFiles(bool onlyWhileReleased)
{
    if (!m_layoutsLoaded) {
        return;
    }
    // The quick slots name layouts, so they come second. A slot of the first step can hold the reload again.
    readLayoutFilesNow();
    if ((!m_reloadHeld || !onlyWhileReleased) && readQuickLayouts()) {
        Q_EMIT quickLayoutSlotsChanged();
    }
}

void LayoutRegistry::finishLayoutMoves(const QList<MovedLayout>& moved, const LayoutFileEdit& moveFile)
{
    if (!m_reloadHeld || !m_layoutsLoaded) {
        for (const MovedLayout& move : moved) {
            if (move.layout) {
                move.layout->endBatchModify();
            }
        }
        // A save above wrote the moved values into its file, and that file waits no more.
        for (QList<LayoutFileEdit>& edits : m_unmovedLayoutFiles) {
            edits.append(moveFile);
        }
        return;
    }
    // The files first: a layout of the system gets its file of the user below, with the moved values already.
    const QFileInfoList files = QDir(m_layoutDirectory).entryInfoList({QStringLiteral("*.json")}, QDir::Files);
    for (const QFileInfo& info : files) {
        const QString path = info.absoluteFilePath();
        QList<LayoutFileEdit> edits = m_unmovedLayoutFiles.take(path);
        edits.append(moveFile);
        if (!editLayoutFile(path, edits)) {
            m_unmovedLayoutFiles.insert(path, edits);
        }
    }
    const QScopedValueRollback<bool> own(m_filesMoveApart, true);
    for (const MovedLayout& move : moved) {
        if (!move.layout) {
            continue;
        }
        const bool hasOwnFile = hasUserFile(*move.layout);
        move.layout->endBatchModify();
        if (hasOwnFile && move.layout && !move.wasDirty) {
            move.layout->clearDirty();
        }
    }
}

bool LayoutRegistry::hasUserFile(const Layout& layout) const
{
    // Another program can have made the user file of a layout of the system.
    return !layout.isSystemLayout() || QFile::exists(userFilePath(layout));
}

bool LayoutRegistry::editLayoutFile(const QString& path, const QList<LayoutFileEdit>& edits)
{
    const auto edit = [&edits](QJsonObject& layout) {
        bool changed = false;
        for (const LayoutFileEdit& one : edits) {
            changed = one(layout) || changed;
        }
        return changed;
    };
    // A reload reports a file that is broken. A layout without a valid file stays as it is.
    const auto read = [&path](QJsonObject& layout) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            return !file.exists();
        }
        layout = QJsonDocument::fromJson(file.readAll()).object();
        return true;
    };
    m_movesInUse.remove(path);
    // Most files need no edit, and then this takes no lock.
    QJsonObject layout;
    bool ok = read(layout);
    if (ok && (layout.isEmpty() || !edit(layout))) {
        return true;
    }
    if (ok) {
        const auto lock = PhosphorFsLoader::FileLock::acquire(path);
        if (lock.timedOut()) {
            m_lockTimedOut = true;
            if (m_saveRetryTimer.intervalAsDuration() > std::chrono::milliseconds::zero()) {
                m_movesInUse.insert(path);
                m_saveRetryTimer.start();
            }
        }
        layout = {};
        ok = lock.isLocked() && read(layout);
        if (ok && (layout.isEmpty() || !edit(layout))) {
            return true;
        }
        QSaveFile out(path);
        ok = ok && stageJson(out, QJsonDocument(layout), path) && out.commit();
    }
    if (!ok) {
        qCWarning(lcZonesLib) << "Could not move the screens and desktops in" << path;
    }
    return ok;
}

void LayoutRegistry::readLayoutFilesNow()
{
    if (!m_layoutDirWatcher) {
        reloadLayoutsFromWatcher(/*reloadSettings=*/true, /*settingsAlreadyChanged=*/false);
        return;
    }
    // Through the watcher, so that it also follows the files that are new.
    const QScopedValueRollback<bool> requested(m_reloadRequested, true);
    m_layoutDirWatcher->rescanNow();
}

void LayoutRegistry::setWatchDebounceForTest(int ms)
{
    m_watchDebounceOverrideMs = ms;
    if (m_sidecarWatcher) {
        m_sidecarWatcher->setDebounceInterval(ms);
    }
    if (m_layoutDirWatcher) {
        m_layoutDirWatcher->setDebounceIntervalForTest(ms);
    }
}

void LayoutRegistry::ensureSidecarWatcher()
{
    if (!m_sidecarWatcher) {
        m_sidecarWatcher = std::make_unique<PhosphorFsLoader::WatchedFileSet>(this);
        if (m_watchDebounceOverrideMs >= 0) {
            m_sidecarWatcher->setDebounceInterval(m_watchDebounceOverrideMs);
        }
        connect(m_sidecarWatcher.get(), &PhosphorFsLoader::WatchedFileSet::filesChanged, this,
                &LayoutRegistry::onSidecarFilesChanged);
    }
    const QStringList desired = {quickLayoutsFilePath(), layoutSettingsFilePath()};
    const QStringList normalizedDesired = {normalizeWatchPath(desired.at(0)), normalizeWatchPath(desired.at(1))};
    if (m_sidecarWatcher->paths() != normalizedDesired) {
        m_sidecarWatcher->setPaths(desired);
    }
}

void LayoutRegistry::ensureLayoutDirWatcher()
{
    if (!m_layoutScanStrategy) {
        m_layoutScanStrategy = std::make_unique<LayoutScanStrategy>(this);
    }
    if (!m_layoutDirWatcher) {
        m_layoutDirWatcher = std::make_unique<PhosphorFsLoader::WatchedDirectorySet>(*m_layoutScanStrategy, this);
        if (m_watchDebounceOverrideMs >= 0) {
            m_layoutDirWatcher->setDebounceIntervalForTest(m_watchDebounceOverrideMs);
        }
    }
    const QStringList dirs = layoutSearchDirectories();
    const QScopedValueRollback<bool> suppress(m_suppressWatcherScan, true);
    m_layoutDirWatcher->setDirectories(dirs, PhosphorFsLoader::LiveReload::On,
                                       PhosphorFsLoader::RegistrationOrder::LowestPriorityFirst);
}

void LayoutRegistry::onSidecarFilesChanged(const QStringList& paths)
{
    if (m_reloadHeld) {
        return;
    }
    const QString quickPath = normalizeWatchPath(quickLayoutsFilePath());
    const QString settingsPath = normalizeWatchPath(layoutSettingsFilePath());
    if (paths.contains(quickPath)) {
        if (readQuickLayouts()) {
            Q_EMIT quickLayoutSlotsChanged();
        }
    }
    // A slot of quickLayoutSlotsChanged can hold the reload.
    if (paths.contains(settingsPath) && !m_reloadHeld) {
        reloadLayoutSettingsFromWatcher();
    }
}

void LayoutRegistry::reloadLayoutSettingsFromWatcher()
{
    bool settingsChanged = false;
    readLayoutSettingsFile(&settingsChanged);
    if (!settingsChanged) {
        // Self-write echo or unreadable/blank file: emit nothing.
        return;
    }
    // Re-apply sidecar settings onto loaded layouts (diffing against current
    // in-memory state so layoutsChanged fires only if any layout's merged view
    // actually moved). Pass reloadSettings=false since loadFromFile() already
    // ran above, and settingsAlreadyChanged=true so layoutSettingsChanged()
    // emits once m_layouts is updated and strictly before layoutsChanged().
    if (!m_layouts.isEmpty()) {
        reloadLayoutsFromWatcher(/*reloadSettings=*/false, /*settingsAlreadyChanged=*/true);
    } else {
        Q_EMIT layoutSettingsChanged();
    }
}

void LayoutRegistry::scheduleDeferredSettingsReload()
{
    if (m_deferredSettingsReloadScheduled || m_layouts.isEmpty()) {
        return;
    }
    m_deferredSettingsReloadScheduled = true;
    QTimer::singleShot(0, this, [this]() {
        m_deferredSettingsReloadScheduled = false;
        if (!m_layouts.isEmpty()) {
            reloadLayoutsFromWatcher(/*reloadSettings=*/false, /*settingsAlreadyChanged=*/true);
        }
    });
}

void LayoutRegistry::rereadLayoutSettingsAfterFailure()
{
    if (!m_layoutSettings.loadFailed()) {
        return;
    }
    LayoutSettingsStore repaired = m_layoutSettings;
    bool isChanged = false;
    repaired.loadFromFile(layoutSettingsFilePath(), &isChanged);
    if (!repaired.loadFailed()) {
        Q_EMIT layoutSettingsFileRead(repaired.wrongSettings());
    }
    if (!isChanged || m_layouts.isEmpty()) {
        m_layoutSettings = std::move(repaired);
        return;
    }
    absorbLayoutSettings(std::move(repaired));
    reloadLayoutsFromWatcher(/*reloadSettings=*/false, /*settingsAlreadyChanged=*/true);
}

bool LayoutRegistry::updateLayoutSettings(const QUuid& id, const LayoutFlags& flags)
{
    rereadLayoutSettingsAfterFailure();
    Layout* layout = layoutById(id);
    if (!layout) {
        return false;
    }

    const auto hasValues = [&flags](const Layout* candidate) {
        return flags.hidden.value_or(candidate->hiddenFromSelector()) == candidate->hiddenFromSelector()
            && flags.autoAssign.value_or(candidate->autoAssign()) == candidate->autoAssign();
    };
    if (hasValues(layout)) {
        return true;
    }
    // Earlier edits whose save failed get another try. The save below can
    // load the layouts anew, which drops what is not in the files.
    for (Layout* const edited : std::as_const(m_layouts)) {
        saveLayout(edited);
    }

    const QString idStr = id.toString();
    LayoutSettingsStore candidate = m_layoutSettings;
    QJsonObject settings = candidate.settingsFor(idStr);
    const auto setFlag = [&settings](QLatin1String key, const std::optional<bool>& value) {
        if (value && *value) {
            settings.insert(key, true);
        } else if (value) {
            settings.remove(key);
        }
    };
    setFlag(ZoneJsonKeys::HiddenFromSelector, flags.hidden);
    setFlag(ZoneJsonKeys::AutoAssign, flags.autoAssign);
    candidate.setSettingsFor(idStr, settings);
    const LayoutSettingsStore intended = candidate;

    if (!writeLayoutSettings(candidate)) {
        qCWarning(lcZonesLib) << "Failed to persist the layout settings of" << idStr;
        return false;
    }

    const bool absorbedExternal = (candidate != intended);
    if (!absorbedExternal) {
        m_layoutSettings = std::move(candidate);
    } else {
        absorbLayoutSettings(std::move(candidate));
        // Reload in-memory layouts so concurrent settings absorbed from disk
        // during the 3-way merge apply to every affected Layout instance.
        reloadLayoutsFromWatcher(/*reloadSettings=*/false, /*settingsAlreadyChanged=*/true);
        // A layout whose file cannot be read stays as it was, without the new values.
        layout = layoutById(id);
        if (!layout || hasValues(layout)) {
            return true;
        }
    }

    {
        // Update the in-memory Layout without triggering layoutModified ->
        // saveLayout(), which would unnecessarily copy a system layout file.
        const QSignalBlocker blocker(layout);
        // An edit that could not be saved still waits for the next save.
        const bool waitsForSave = layout->isDirty();
        layout->setHiddenFromSelector(flags.hidden.value_or(layout->hiddenFromSelector()));
        layout->setAutoAssign(flags.autoAssign.value_or(layout->autoAssign()));
        if (!waitsForSave) {
            layout->clearDirty();
        }
    }
    Q_EMIT layoutSettingsChanged();
    Q_EMIT layoutsChanged();
    return true;
}

bool LayoutRegistry::setLayoutHidden(const QUuid& id, bool hidden)
{
    return updateLayoutSettings(id, {.hidden = hidden, .autoAssign = {}, .aspectRatioClass = {}});
}

bool LayoutRegistry::setLayoutAutoAssign(const QUuid& id, bool enabled)
{
    return updateLayoutSettings(id, {.hidden = {}, .autoAssign = enabled, .aspectRatioClass = {}});
}

bool LayoutRegistry::setLayoutFlags(const QUuid& id, const LayoutFlags& flags)
{
    rereadLayoutSettingsAfterFailure();
    const Layout* const layout = layoutById(id);
    if (!layout) {
        return false;
    }
    const auto aspectRatio =
        PhosphorLayout::ScreenClassification::fromJsonValue(QJsonValue(flags.aspectRatioClass.value_or(0)));
    if (!flags.aspectRatioClass || aspectRatio == layout->aspectRatioClass()) {
        return updateLayoutSettings(id, flags);
    }
    const bool changesSettings = flags.hidden.value_or(layout->hiddenFromSelector()) != layout->hiddenFromSelector()
        || flags.autoAssign.value_or(layout->autoAssign()) != layout->autoAssign();
    if (!changeLayout(id, [&flags, aspectRatio](Layout& changed) {
            changed.setAspectRatioClass(aspectRatio);
            changed.setHiddenFromSelector(flags.hidden.value_or(changed.hiddenFromSelector()));
            changed.setAutoAssign(flags.autoAssign.value_or(changed.autoAssign()));
        })) {
        return false;
    }
    if (changesSettings) {
        Q_EMIT layoutSettingsChanged();
    }
    Q_EMIT layoutsChanged();
    return true;
}

bool LayoutRegistry::setLayoutAspectRatioClass(const QUuid& id, int aspectRatioClass)
{
    rereadLayoutSettingsAfterFailure();
    Layout* layout = layoutById(id);
    if (!layout) {
        return false;
    }
    const int previous = static_cast<int>(layout->aspectRatioClass());
    const int normalized =
        static_cast<int>(PhosphorLayout::ScreenClassification::fromJsonValue(QJsonValue(aspectRatioClass)));
    if (previous == normalized) {
        return true;
    }
    const bool waitsForSave = layout->isDirty();
    layout->setAspectRatioClassInt(normalized);
    // setAspectRatioClassInt emits layoutModified -> saveLayout(layout), which
    // clears dirty only once the locked atomic write succeeds.
    if (layout->isDirty()) {
        saveLayout(layout);
    }
    if (!layout->isDirty()) {
        Q_EMIT layoutsChanged();
        return true;
    }
    {
        const QSignalBlocker blocker(layout);
        layout->setAspectRatioClassInt(previous);
        if (!waitsForSave) {
            layout->clearDirty();
        }
    }
    // The listeners of layoutModified saw the value that did not last.
    Q_EMIT layoutsChanged();
    return false;
}

bool LayoutRegistry::saveLayout(PhosphorZones::Layout* layout)
{
    if (!layout || !layout->isDirty()) {
        return true;
    }
    if (m_filesMoveApart && hasUserFile(*layout)) {
        return false;
    }

    // Don't persist invalid layouts (empty name or no zones) — they would be
    // skipped on reload anyway, creating orphaned files on disk.
    if (layout->name().isEmpty() || layout->zoneCount() == 0) {
        qCDebug(lcZonesLib) << "saveLayout: skipping invalid layout (name empty or no zones)" << layout->id();
        return true;
    }
    if (m_ruleStore && !m_ruleStore->maySave()) {
        // The old layouts and their settings can still wait for their move, which keeps files that exist.
        qCWarning(lcZonesLib) << "saveLayout: not saving" << layout->id()
                              << "yet, because the conversion of older settings is still due";
        return false;
    }

    ensureLayoutDirectory();

    // If this is a system layout being saved to user dir for the first time,
    // capture the system origin path before toJson/sourcePath changes
    const bool isFirstSave = layout->isSystemLayout() && !layout->hasSystemOrigin();
    if (isFirstSave) {
        layout->setSystemSourcePath(layout->sourcePath());
        qCInfo(lcZonesLib) << "Captured system origin for" << layout->name() << "from=" << layout->sourcePath();
    }
    // Without its file the layout is still the one of the system.
    auto undoOrigin = qScopeGuard([layout, isFirstSave] {
        if (isFirstSave) {
            layout->setSystemSourcePath(QString());
        }
    });

    // Split the full layout JSON: the per-layout SETTINGS go to the sidecar
    // (keyed by layout UUID), and only the structural definition is written to
    // the layout file. toJson() includes systemSourcePath so it persists across
    // daemon restarts.
    const QJsonObject full = layout->toJson();

    // The sidecar entry lands on a CANDIDATE copy of the store, not on the
    // shared one. m_layoutSettings is whole-file state: every saveLayout /
    // removeLayout writes all of it, so mutating it before the write that can
    // reject it would let a later successful save for a DIFFERENT layout flush
    // this layout's new settings while this layout's file still held the old
    // structure. The candidate is committed into the shared store only once
    // both files are down.
    LayoutSettingsStore candidateSettings = m_layoutSettings;
    const QString idStr = layout->id().toString();
    const QJsonObject storedSettings = m_layoutSettings.settingsFor(idStr);
    QJsonObject newSettings = LayoutSettingsStore::updatedSettings(storedSettings, full);
    if (m_layoutSettings.hasWrongSettings(idStr)) {
        const std::unique_ptr<Layout> unchanged(Layout::fromJson(
            LayoutSettingsStore::mergeSettings(LayoutSettingsStore::stripSettings(full), storedSettings)));
        if (unchanged) {
            newSettings = WrongSetting::withoutUnchanged(
                newSettings, m_layoutSettings.wrongSettings(), idStr,
                LayoutSettingsStore::updatedSettings(storedSettings, unchanged->toJson()), storedSettings);
        }
    }
    candidateSettings.setSettingsFor(idStr, newSettings);
    const LayoutSettingsStore intendedSettings = candidateSettings;
    const bool hasMissingZones =
        candidateSettings.removeMissingZones(idStr, LayoutSettingsStore::extractSettings(full));

    // The sidecar and the layout file are ONE unit, so both are STAGED through
    // QSaveFile (temp-write, no rename) before either is committed. Everything
    // that can realistically fail — open, write, disk-full — happens during
    // staging, and any failure there cancels both stagings and leaves the
    // last-good pair from the previous save untouched. What is left is the two
    // renames: the layout file commits first, and only its success unlocks the
    // sidecar's commit.
    //
    // That leaves exactly one non-atomic window: the sidecar's rename failing
    // after the layout file's rename succeeded, which lands new structure
    // against old settings. That path puts the old layout file back, and leaves
    // the layout dirty and the shared store un-advanced, so memory still matches
    // the files. saveLayouts and the layoutModified connection retry the pair.
    //
    // Writing the settings inline to the layout file as a fallback does NOT
    // work: mergeSettings gives the SIDECAR precedence on key conflict at load
    // (QJsonObject::insert overwrites the file's inline value), so a stale
    // sidecar would shadow the fresh inline value and the newer setting would
    // sit on disk unreachable.
    const QString filePath = userFilePath(*layout);
    const QString settingsPath = layoutSettingsFilePath();
    const bool writeSidecar = newSettings != storedSettings || hasMissingZones || m_layoutSettings.hasEntriesToRestore()
        || !QFile::exists(settingsPath);

    const auto isLocked = [this, layout](const PhosphorFsLoader::FileLock& lock) {
        m_lockTimedOut = m_lockTimedOut || lock.timedOut();
        // The caller of a save of its own copy gets the failure.
        if (lock.timedOut() && m_layouts.contains(layout)
            && m_saveRetryTimer.intervalAsDuration() > std::chrono::milliseconds::zero()) {
            m_waitingSaves.insert(layout->id());
            m_saveRetryTimer.start();
        }
        return lock.isLocked();
    };

    // Acquire locks in a fixed total order (sidecar before layout file) so
    // concurrent writers across layouts cannot deadlock.
    std::optional<PhosphorFsLoader::FileLock> sidecarLock;
    std::optional<QJsonObject> mergedSidecarRoot;
    if (writeSidecar) {
        sidecarLock.emplace(PhosphorFsLoader::FileLock::acquire(settingsPath));
        if (!isLocked(*sidecarLock)) {
            qCWarning(lcZonesLib) << "Failed to acquire lock for layout settings sidecar:" << settingsPath
                                  << "- layout stays dirty for retry";
            return false;
        }
        mergedSidecarRoot = candidateSettings.prepareMergedJson(settingsPath);
        if (!mergedSidecarRoot) {
            qCWarning(lcZonesLib) << "Refusing to overwrite layout settings sidecar:" << settingsPath
                                  << "- layout stays dirty for retry";
            return false;
        }
    }

    const auto layoutLock = PhosphorFsLoader::FileLock::acquire(filePath);
    if (!isLocked(layoutLock)) {
        qCWarning(lcZonesLib) << "Failed to acquire lock for layout file:" << filePath
                              << "- layout stays dirty for retry";
        return false;
    }

    // For the undo after a failed commit of the sidecar
    std::optional<QByteArray> before;
    if (QFile old(filePath); writeSidecar && old.exists()) {
        if (!old.open(QIODevice::ReadOnly)) {
            qCWarning(lcZonesLib) << "Refusing to replace the layout file" << filePath
                                  << "because it cannot be read:" << old.errorString();
            return false;
        }
        before = old.readAll();
    }

    QSaveFile layoutFile(filePath);
    if (!stageJson(layoutFile, QJsonDocument(LayoutSettingsStore::stripSettings(full)), filePath)) {
        return false;
    }

    QSaveFile sidecarFile(settingsPath);
    if (writeSidecar) {
        QDir().mkpath(QFileInfo(settingsPath).absolutePath());
        if (!stageJson(sidecarFile, QJsonDocument(*mergedSidecarRoot), settingsPath)) {
            qCWarning(lcZonesLib) << "Abandoning save of layout" << idStr << "- layout stays dirty for retry";
            layoutFile.cancelWriting();
            return false;
        }
    }

    if (!layoutFile.commit()) {
        qCWarning(lcZonesLib) << "Failed to commit layout file:" << filePath << "Error:" << layoutFile.errorString();
        if (writeSidecar) {
            sidecarFile.cancelWriting();
        }
        return false;
    }
    bool absorbedExternalSettings = false;
    if (writeSidecar) {
        if (!sidecarFile.commit()) {
            qCWarning(lcZonesLib) << "Failed to commit layout settings sidecar:" << settingsPath
                                  << "Error:" << sidecarFile.errorString() << "- the layout stays dirty for retry";
            if (!restoreFile(filePath, before)) {
                qCWarning(lcZonesLib) << "Failed to put the old layout file back:" << filePath;
            }
            return false;
        }
        candidateSettings.commitBaseline();
        absorbedExternalSettings = (candidateSettings != intendedSettings);
        if (absorbedExternalSettings) {
            absorbLayoutSettings(std::move(candidateSettings));
        } else {
            m_layoutSettings = std::move(candidateSettings);
        }
    }

    // Update sourcePath so isSystemLayout() returns correctly after saving
    undoOrigin.dismiss();
    layout->setSourcePath(filePath);
    m_unmovedLayoutFiles.remove(QFileInfo(filePath).absoluteFilePath());
    m_movesInUse.remove(QFileInfo(filePath).absoluteFilePath());
    m_waitingSaves.remove(layout->id());
    layout->clearDirty();

    // Defer reloading m_layouts until the outer caller (such as saveLayouts())
    // finishes iterating existing Layout pointers.
    if (absorbedExternalSettings) {
        scheduleDeferredSettingsReload();
    }
    return true;
}

void LayoutRegistry::saveLayouts()
{
    for (auto* layout : m_layouts) {
        saveLayout(layout);
    }

    // Not emitting layoutsChanged() — disk persistence doesn't change the layout list
    Q_EMIT layoutsSaved();
}

QString LayoutRegistry::quickLayoutsFilePath() const
{
    // Quick-layout slots are NOT rules — they persist to a sibling
    // JSON file next to the RuleStore file (so the location is stable
    // and independent of any later setLayoutDirectory() call).
    return QFileInfo(m_ruleStore->filePath()).absolutePath() + QStringLiteral("/quicklayouts.json");
}

void LayoutRegistry::readLayoutSettingsFile(bool* changed)
{
    m_layoutSettings.loadFromFile(layoutSettingsFilePath(), changed);
    if (!m_layoutSettings.loadFailed()) {
        Q_EMIT layoutSettingsFileRead(m_layoutSettings.wrongSettings());
    }
}

QString LayoutRegistry::layoutSettingsFilePath() const
{
    // Per-layout settings persist to a sibling JSON file next to the
    // RuleStore file — same stable, layout-dir-independent location as
    // the quick-layout sidecar.
    return QFileInfo(m_ruleStore->filePath()).absolutePath() + QStringLiteral("/layout-settings.json");
}

bool LayoutRegistry::readQuickLayouts()
{
    const QString path = quickLayoutsFilePath();
    QJsonObject diskRoot;
    QuickSlotsArray parsed;
    QList<WrongSetting> wrong;
    const QuickSlotsArray current{m_quickLayoutSlots[slotIndexFor(AssignmentEntry::Snapping)],
                                  m_quickLayoutSlots[slotIndexFor(AssignmentEntry::Autotile)],
                                  m_quickLayoutSlots[slotIndexFor(AssignmentEntry::Scrolling)]};
    const QuickLayoutsRead read = readQuickLayoutsDocument(path, current, diskRoot, parsed, wrong);
    m_quickLayoutsBlankFile = (read == QuickLayoutsRead::Blank);

    const bool hasPrior = hasAnySlots(m_quickLayoutSlots) || hasAnySlots(m_baseQuickLayouts);

    switch (read) {
    case QuickLayoutsRead::Missing:
        if (hasPrior) {
            // A temporarily missing quicklayouts.json on reload must not wipe
            // loaded quick-layout slots. Clear loadFailed so deleting a corrupt
            // file un-wedges subsequent saves.
            m_quickLayoutsLoadFailed = false;
            m_quickLayoutsBlankFile = false;
            qCWarning(lcZonesLib) << "LayoutRegistry:" << path << "is missing, keeping prior quick layout slots";
            Q_EMIT quickLayoutsFileRead({});
            return false;
        }
        m_quickLayoutsLoadFailed = false;
        for (auto& base : m_baseQuickLayouts) {
            base.clear();
        }
        Q_EMIT quickLayoutsFileRead({});
        return false;
    case QuickLayoutsRead::Unreadable:
        m_quickLayoutsLoadFailed = true;
        qCWarning(lcZonesLib) << "LayoutRegistry: unreadable" << path
                              << "— keeping prior quick layout slots and refusing writes until repaired";
        return false;
    case QuickLayoutsRead::Blank:
        if (hasPrior || m_quickLayoutsLoadFailed) {
            m_quickLayoutsLoadFailed = true;
            qCWarning(lcZonesLib) << "LayoutRegistry:" << path
                                  << "is blank, keeping prior quick layout slots and refusing writes until repaired";
            return false;
        }
        m_quickLayoutsLoadFailed = false;
        for (auto& base : m_baseQuickLayouts) {
            base.clear();
        }
        return false;
    case QuickLayoutsRead::Ok:
        m_quickLayoutsLoadFailed = false;
        Q_EMIT quickLayoutsFileRead(wrong);
        break;
    }

    const int snapIdx = slotIndexFor(AssignmentEntry::Snapping);
    const int tileIdx = slotIndexFor(AssignmentEntry::Autotile);
    const int scrollIdx = slotIndexFor(AssignmentEntry::Scrolling);

    const bool changed = m_quickLayoutSlots[snapIdx] != parsed[0] || m_quickLayoutSlots[tileIdx] != parsed[1]
        || m_quickLayoutSlots[scrollIdx] != parsed[2];

    m_baseQuickLayouts[snapIdx] = parsed[0];
    m_baseQuickLayouts[tileIdx] = parsed[1];
    m_baseQuickLayouts[scrollIdx] = parsed[2];

    if (!changed) {
        return false;
    }

    m_quickLayoutSlots[snapIdx] = std::move(parsed[0]);
    m_quickLayoutSlots[tileIdx] = std::move(parsed[1]);
    m_quickLayoutSlots[scrollIdx] = std::move(parsed[2]);
    return true;
}

bool LayoutRegistry::writeQuickLayouts()
{
    m_quickLayoutsLockTimedOut = false;
    const QString path = quickLayoutsFilePath();
    // The conversion that makes rules.json makes this file too, and it keeps an existing one.
    if (m_ruleStore && !m_ruleStore->maySave()) {
        qCWarning(lcZonesLib) << "LayoutRegistry: not writing" << path << "yet, because its conversion is still due";
        return false;
    }
    if (m_quickLayoutsLoadFailed) {
        qCWarning(lcZonesLib) << "LayoutRegistry: refusing to overwrite" << path
                              << "because the last load found an unreadable or truncated file";
        return false;
    }

    const auto lock = PhosphorFsLoader::FileLock::acquire(path);
    if (!lock.isLocked()) {
        m_quickLayoutsLockTimedOut = lock.timedOut();
        qCWarning(lcZonesLib) << "LayoutRegistry: failed to acquire lock for" << path;
        return false;
    }

    QJsonObject diskRoot;
    QuickSlotsArray diskSlots;
    QList<WrongSetting> wrong;
    const QuickSlotsArray current{m_quickLayoutSlots[slotIndexFor(AssignmentEntry::Snapping)],
                                  m_quickLayoutSlots[slotIndexFor(AssignmentEntry::Autotile)],
                                  m_quickLayoutSlots[slotIndexFor(AssignmentEntry::Scrolling)]};
    const QuickLayoutsRead read = readQuickLayoutsDocument(path, current, diskRoot, diskSlots, wrong);
    if (read == QuickLayoutsRead::Unreadable) {
        m_quickLayoutsLoadFailed = true;
        m_quickLayoutsBlankFile = false;
        qCWarning(lcZonesLib) << "LayoutRegistry: refusing to overwrite unreadable" << path;
        return false;
    }
    if (read == QuickLayoutsRead::Blank && hasAnySlots(m_baseQuickLayouts)) {
        m_quickLayoutsLoadFailed = true;
        m_quickLayoutsBlankFile = true;
        qCWarning(lcZonesLib) << "LayoutRegistry: refusing to overwrite truncated" << path;
        return false;
    }

    const int snapIdx = slotIndexFor(AssignmentEntry::Snapping);
    const int tileIdx = slotIndexFor(AssignmentEntry::Autotile);
    const int scrollIdx = slotIndexFor(AssignmentEntry::Scrolling);

    QuickSlotsArray merged;
    if (read == QuickLayoutsRead::Ok) {
        // Align indices with slotIndexFor (0=Snapping, 1=Autotile, 2=Scrolling).
        const QHash<int, QString> orderedBase[3] = {m_baseQuickLayouts[snapIdx], m_baseQuickLayouts[tileIdx],
                                                    m_baseQuickLayouts[scrollIdx]};
        const QHash<int, QString> orderedOurs[3] = {m_quickLayoutSlots[snapIdx], m_quickLayoutSlots[tileIdx],
                                                    m_quickLayoutSlots[scrollIdx]};
        merged = mergeQuickSlots3Way(orderedBase, orderedOurs, diskSlots);
    } else {
        merged[0] = m_quickLayoutSlots[snapIdx];
        merged[1] = m_quickLayoutSlots[tileIdx];
        merged[2] = m_quickLayoutSlots[scrollIdx];
    }

    QDir().mkpath(QFileInfo(path).absolutePath());
    QJsonObject obj = (read == QuickLayoutsRead::Ok) ? diskRoot : QJsonObject{};
    const QJsonObject mergedDocument = quickLayoutsDocument(merged);
    for (auto it = mergedDocument.constBegin(); it != mergedDocument.constEnd(); ++it) {
        obj.insert(it.key(), it.value());
    }
    // A wrong value stays in the file for the user, unless this save changes the same slot.
    const QuickSlotsArray base{m_baseQuickLayouts[snapIdx], m_baseQuickLayouts[tileIdx], m_baseQuickLayouts[scrollIdx]};
    const QJsonObject before = quickLayoutsDocument(base);
    const QJsonObject now = quickLayoutsDocument(current);
    erase_if(wrong, [&before, &now](const WrongSetting& setting) {
        const QJsonObject modeBefore = before.value(setting.path.constFirst()).toObject();
        const QJsonObject modeNow = now.value(setting.path.constFirst()).toObject();
        return setting.path.size() == 1 ? modeBefore != modeNow
                                        : modeBefore.value(setting.path.at(1)) != modeNow.value(setting.path.at(1));
    });
    obj = WrongSetting::corrected(std::move(obj), wrong, diskRoot);

    // QSaveFile gives atomic temp-write + rename — a crash mid-write never
    // leaves a truncated quicklayouts.json behind.
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        qCWarning(lcZonesLib) << "Failed to save quick layouts:" << file.errorString();
        return false;
    }
    const QByteArray payload = QJsonDocument(obj).toJson();
    if (file.write(payload) != payload.size()) {
        qCWarning(lcZonesLib) << "Failed to write quick layouts:" << file.errorString();
        file.cancelWriting();
        return false;
    }
    if (!file.commit()) {
        qCWarning(lcZonesLib) << "Failed to commit quick layouts:" << file.errorString();
        return false;
    }

    // Advance the merge baseline to this registry's own in-memory snapshot so
    // subsequent saves before a reload still preserve concurrent disk entries.
    m_baseQuickLayouts[snapIdx] = m_quickLayoutSlots[snapIdx];
    m_baseQuickLayouts[tileIdx] = m_quickLayoutSlots[tileIdx];
    m_baseQuickLayouts[scrollIdx] = m_quickLayoutSlots[scrollIdx];
    m_quickLayoutsBlankFile = false;
    m_writtenQuickLayouts = obj;

    qCInfo(lcZonesLib) << "Saved quickShortcuts: snapping=" << merged[0].size() << "autotile=" << merged[1].size()
                       << "scrolling=" << merged[2].size();
    return true;
}

void LayoutRegistry::loadAssignments()
{
    // Assignments live in the unified RuleStore — (re)load it from disk
    // so cross-process deltas surface, then read the quick-layout sidecar.
    m_ruleStore->load();
    const bool slotsChanged = readQuickLayouts();
    if (m_liveReload) {
        ensureSidecarWatcher();
    }
    if (slotsChanged) {
        Q_EMIT quickLayoutSlotsChanged();
    }

    qCInfo(lcZonesLib) << "Loaded rules=" << m_ruleStore->count() << "quickShortcuts: snapping="
                       << m_quickLayoutSlots[slotIndexFor(AssignmentEntry::Snapping)].size()
                       << "autotile=" << m_quickLayoutSlots[slotIndexFor(AssignmentEntry::Autotile)].size()
                       << "scrolling=" << m_quickLayoutSlots[slotIndexFor(AssignmentEntry::Scrolling)].size();
}

void LayoutRegistry::saveAssignments()
{
    // The RuleStore persists on every mutation — no separate flush is
    // needed for the rule set. Only the quick-layout sidecar is written here.
    writeQuickLayouts();
}

std::expected<QJsonObject, QString> LayoutRegistry::readJsonFile(const QString& filePath)
{
    // A FIFO or a device has no size, and a read of it can block or never end.
    if (!QFileInfo(filePath).isFile()) {
        return std::unexpected(QStringLiteral("'%1' is not a file").arg(filePath));
    }
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        return std::unexpected(file.errorString());
    }
    if (file.size() > MaxLayoutFileBytes) {
        return std::unexpected(QStringLiteral("'%1' is too large").arg(filePath));
    }
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        return std::unexpected(QStringLiteral("%1 at offset %2").arg(parseError.errorString()).arg(parseError.offset));
    }
    if (!doc.isObject()) {
        return std::unexpected(QStringLiteral("'%1' has no object").arg(filePath));
    }
    return doc.object();
}

bool LayoutRegistry::writeJsonFile(const QString& filePath, const QJsonObject& json)
{
    // The user picked the destination, which may already hold something they
    // want. A temp-write plus rename replaces it only once the whole document
    // is down.
    QSaveFile file(filePath);
    // stageJson() logs why it fails, and commit() is the point at which the
    // file is known to have landed.
    if (!stageJson(file, QJsonDocument(json), filePath)) {
        return false;
    }
    if (!file.commit()) {
        qCWarning(lcZonesLib) << "Failed to commit" << filePath << "Error:" << file.errorString();
        return false;
    }
    return true;
}

PhosphorZones::Layout* LayoutRegistry::importLayout(const QString& filePath)
{
    const std::expected<QJsonObject, QString> json = readJsonFile(filePath);
    if (!json) {
        qCWarning(lcZonesLib) << "Cannot import layout" << filePath << ":" << json.error();
        return nullptr;
    }
    return importLayoutJson(*json);
}

PhosphorZones::Layout* LayoutRegistry::importLayoutJson(QJsonObject json,
                                                        const std::function<void(PhosphorZones::Layout&)>& adjust)
{
    // Import is an untrusted-input load path (a user-picked file), so gate it on
    // the same schema as the directory scan rather than letting a malformed file
    // reach fromJson and produce broken zones.
    if (!isLayoutJsonValid(json, QStringLiteral("import"))) {
        return nullptr;
    }

    // It can load more layouts, and the checks of the IDs need all of them.
    rereadLayoutSettingsAfterFailure();

    // Where the exported layout came from means nothing here. A layout with an
    // origin goes back to that file when it is removed.
    json.remove(ZoneJsonKeys::SystemSourcePath);

    // Zone ids another layout holds are replaced, as the directory scan does
    // (F552). A layout-id collision below clones, which replaces them all.
    if (const int reissued = LayoutUtils::reissueTakenZoneIds(json, m_layouts); reissued > 0) {
        qCInfo(lcZonesLib) << "importLayoutJson:" << reissued
                           << "zone id(s) that another layout held or that were missing given ids of their own";
    }

    std::unique_ptr<PhosphorZones::Layout> layout(PhosphorZones::Layout::fromJson(json));

    // Regenerate IDs if UUID collides with an existing layout
    if (layoutById(layout->id())) {
        qCInfo(lcZonesLib) << "importLayoutJson: UUID collision, regenerating IDs";
        layout.reset(layout->clone());
    }

    // Reset visibility restrictions since screen/desktop/activity names are machine-specific
    layout->setHiddenFromSelector(false);
    layout->setAllowedScreens({});
    layout->setAllowedDesktops({});
    layout->setAllowedActivities({});
    if (adjust) {
        adjust(*layout);
    }
    if (layout->name().isEmpty() || layout->zoneCount() == 0) {
        qCWarning(lcZonesLib) << "importLayoutJson: the layout has no name or no zones";
        return nullptr;
    }

    return addSavedLayout(std::move(layout));
}

/// An exported layout carries its zones and its own settings, and NOT the
/// zone-overlay shader assigned to it. That is a decision, not an omission.
///
/// Since schema v8 the assignment lives in the user's config, in the
/// OverlayShaderTree, keyed by layout UUID. It is not a property of the layout
/// document, and the import side has no migration hop that could lift one back
/// out of a document into the tree. Writing the resolved assignment into the
/// export would also make an export lie in the common case: a layout with no
/// override resolves to the global BASELINE, so the file would claim a
/// per-layout assignment the exporting user never made, and importing it
/// elsewhere would stamp exactly that.
///
/// Overlay sets are the mechanism for moving assignments between machines, and
/// they are built for it: they carry the baseline and the per-layout overrides
/// together, and they skip the layouts the receiving machine does not have
/// rather than inventing them.
bool LayoutRegistry::exportLayout(PhosphorZones::Layout* layout, const QString& filePath)
{
    if (!layout || filePath.isEmpty()) {
        qCWarning(lcZonesLib) << "Cannot export layout: no layout or no file path";
        return false;
    }
    return writeJsonFile(filePath, layout->toJson());
}

std::optional<QJsonObject> LayoutRegistry::readSystemLayout(const QUuid& id, const QString& systemPath)
{
    if (systemPath.isEmpty()) {
        return std::nullopt;
    }
    const std::expected<QJsonObject, QString> json = readJsonFile(systemPath);
    if (!json) {
        qCWarning(lcZonesLib) << "No system layout:" << json.error();
        return std::nullopt;
    }
    // Gate on the same schema as the scan/import paths so a corrupt system file
    // is refused rather than restored as broken zones.
    if (!isLayoutJsonValid(*json, systemPath) || QUuid::fromString(json->value(ZoneJsonKeys::Id).toString()) != id) {
        return std::nullopt;
    }
    return *json;
}

PhosphorZones::Layout* LayoutRegistry::restoreSystemLayout(const QUuid& id, const QString& systemPath)
{
    if (layoutById(id)) {
        return nullptr;
    }
    const std::optional<QJsonObject> json = readSystemLayout(id, systemPath);
    if (!json) {
        return nullptr;
    }

    // The same zone ids the directory scan gave this file, so the restored
    // layout's zones keep the ids rules and remembered snaps name: a zone the
    // file holds no id for is derived from its position as the scan derives
    // it, where a bare fromJson would mint it a random one.
    QJsonObject restoredJson = *json;
    if (const int reissued = LayoutUtils::reissueTakenZoneIds(restoredJson, m_layouts); reissued > 0) {
        qCDebug(lcZonesLib) << "restoreSystemLayout:" << reissued
                            << "zone id(s) that another layout held or that were missing given ids of their own";
    }

    auto* layout = PhosphorZones::Layout::fromJson(restoredJson, this);
    if (!layout || layout->id() != id) {
        if (layout) {
            // deleteLater, not delete — see the override branch in loadLayouts().
            layout->deleteLater();
        }
        return nullptr;
    }

    layout->setSourcePath(systemPath);
    m_layouts.append(layout);
    connect(layout, &PhosphorZones::Layout::layoutModified, this, [this, layout]() {
        saveLayout(layout);
    });
    Q_EMIT layoutAdded(layout);
    qCInfo(lcZonesLib) << "Restored system layout name=" << layout->name() << "from=" << systemPath;
    return layout;
}

void LayoutRegistry::ensureLayoutDirectory()
{
    QDir dir(m_layoutDirectory);
    if (!dir.exists()) {
        dir.mkpath(QStringLiteral("."));
    }
}

bool LayoutRegistry::isFileOfAnother(const QString& path, const QUuid& id) const
{
    // A user can change the ID in a file at any time, so both the layouts here and the
    // file have a say.
    const bool isSource = std::any_of(m_layouts.cbegin(), m_layouts.cend(), [&](const Layout* other) {
        return other->id() != id && !other->sourcePath().isEmpty()
            && QDir::cleanPath(QFileInfo(other->sourcePath()).absoluteFilePath()) == path;
    });
    if (isSource) {
        return true;
    }
    const std::expected<QJsonObject, QString> json =
        QFile::exists(path) ? readJsonFile(path) : std::expected<QJsonObject, QString>(QJsonObject());
    const QUuid idInFile = json ? QUuid::fromString(json->value(ZoneJsonKeys::Id).toString()) : QUuid();
    return !idInFile.isNull() && idInFile != id;
}

QStringList LayoutRegistry::userFilesWithId(const QUuid& id) const
{
    QStringList paths;
    const QDir directory(QDir::cleanPath(QFileInfo(m_layoutDirectory).absoluteFilePath()));
    const QStringList names = directory.entryList({QStringLiteral("*.json")}, QDir::Files, QDir::Name);
    for (const QString& name : names) {
        const QString path = directory.absoluteFilePath(name);
        const std::expected<QJsonObject, QString> json = readJsonFile(path);
        if (json && QUuid::fromString(json->value(ZoneJsonKeys::Id).toString()) == id && !isFileOfAnother(path, id)) {
            paths.append(path);
        }
    }
    return paths;
}

QString LayoutRegistry::userSourcePath(const Layout& layout) const
{
    if (layout.sourcePath().isEmpty()) {
        return {};
    }
    const QString source = QDir::cleanPath(QFileInfo(layout.sourcePath()).absoluteFilePath());
    const QString directory = QDir::cleanPath(QFileInfo(m_layoutDirectory).absoluteFilePath());
    return QFileInfo(source).absolutePath() == directory && !isFileOfAnother(source, layout.id()) ? source : QString();
}

QString LayoutRegistry::userFilePath(const Layout& layout) const
{
    // The load takes the first file with the ID, and that one can be another than the
    // source: the user can rename or copy a file at any time.
    if (const QStringList files = userFilesWithId(layout.id()); !files.isEmpty()) {
        return files.first();
    }
    // It can be broken now.
    if (const QString source = userSourcePath(layout); !source.isEmpty()) {
        return source;
    }
    const QDir directory(QDir::cleanPath(QFileInfo(m_layoutDirectory).absoluteFilePath()));
    // Strip braces only for filesystem path (avoid { } in filenames). Everywhere else we use default (with braces).
    const QString name = layout.id().toString(QUuid::WithoutBraces);
    QString path = directory.absoluteFilePath(name + QStringLiteral(".json"));
    for (int i = 2; isFileOfAnother(path, layout.id()); ++i) {
        path = directory.absoluteFilePath(QStringLiteral("%1-%2.json").arg(name).arg(i));
    }
    return path;
}

std::optional<QList<LayoutRegistry::RemovedFile>> LayoutRegistry::removeUserFiles(const Layout& layout)
{
    QStringList paths;
    // Its own file goes also when it is broken now.
    if (const QString path = userFilePath(layout); QFile::exists(path)) {
        paths.append(path);
    }
    if (const QString path = userSourcePath(layout); QFile::exists(path) && !paths.contains(path)) {
        paths.append(path);
    }
    // A copy with another name would come back with the next load.
    const QStringList copies = userFilesWithId(layout.id());
    for (const QString& path : copies) {
        if (!paths.contains(path)) {
            paths.append(path);
        }
    }

    QList<RemovedFile> removed;
    for (const QString& path : std::as_const(paths)) {
        const auto lock = PhosphorFsLoader::FileLock::acquire(path);
        QFile file(path);
        const bool isRead = lock.isLocked() && file.open(QIODevice::ReadOnly);
        const QByteArray content = isRead ? file.readAll() : QByteArray();
        file.close();
        if (!isRead || !file.remove()) {
            qCWarning(lcZonesLib) << "Failed to delete the layout file" << path << "- keeping layout" << layout.id();
            restoreUserFiles(removed);
            return std::nullopt;
        }
        removed.append({.path = path, .content = content});
    }
    return removed;
}

void LayoutRegistry::restoreUserFiles(const QList<RemovedFile>& files)
{
    for (const RemovedFile& file : files) {
        const auto lock = PhosphorFsLoader::FileLock::acquire(file.path);
        if (!restoreFile(file.path, file.content)) {
            qCWarning(lcZonesLib) << "Failed to put the layout file back:" << file.path;
        }
    }
}

} // namespace PhosphorZones
