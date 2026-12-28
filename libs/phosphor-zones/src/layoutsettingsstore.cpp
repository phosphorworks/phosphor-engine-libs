// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Per-layout settings sidecar (layout-settings.json) — split/merge + I/O.

#include <PhosphorZones/LayoutSettingsStore.h>
#include <PhosphorZones/ZoneJsonKeys.h>

#include "layoutsettingskeys.h"
#include "zoneslogging.h"

#include <PhosphorFsLoader/FileLock.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QSet>

#include <algorithm>
#include <array>

namespace PhosphorZones {

namespace {

// Root key holding the schema-version stamp in layout-settings.json.
constexpr QLatin1String kVersionKey{"_version"};

constexpr QLatin1String kZoneAppearanceMapKey = LayoutSettingsKeys::ZoneAppearanceMap;

// Upper bound matching RuleStore::kMaxFileBytes so corrupt or hostile files
// are refused before reading into memory.
constexpr qint64 kMaxSettingsFileBytes = 8 * 1024 * 1024;

enum class DiskRead {
    Missing,
    Ok,
    Blank,
    Unreadable,
};

QHash<QString, QJsonObject> layoutsIn(const QJsonObject& root)
{
    QHash<QString, QJsonObject> layouts;
    for (auto it = root.constBegin(); it != root.constEnd(); ++it) {
        // Skip the version stamp, non-object values, and an empty key (which a
        // hand-edited/corrupt file could carry) — settingsFor("") must never
        // resolve to a stored object.
        if (it.key().isEmpty() || it.key() == kVersionKey || !it.value().isObject()) {
            continue;
        }
        layouts.insert(it.key(), it.value().toObject());
    }
    return layouts;
}

QJsonObject documentOf(const QHash<QString, QJsonObject>& layouts)
{
    QJsonObject root;
    for (auto it = layouts.constBegin(); it != layouts.constEnd(); ++it) {
        root.insert(it.key(), it.value());
    }
    return root;
}

DiskRead readSettingsDocument(const QString& path, QJsonObject& outRoot)
{
    QFile file(path);
    if (!file.exists()) {
        return DiskRead::Missing;
    }
    if (!file.open(QIODevice::ReadOnly)) {
        qCWarning(lcZonesLib) << "LayoutSettingsStore: cannot open" << path << file.errorString();
        return DiskRead::Unreadable;
    }
    if (file.size() > kMaxSettingsFileBytes) {
        qCWarning(lcZonesLib) << "LayoutSettingsStore: file exceeds byte cap, refusing to load:" << path
                              << "size:" << file.size();
        return DiskRead::Unreadable;
    }
    const QByteArray bytes = file.readAll();
    file.close();

    if (bytes.trimmed().isEmpty()) {
        return DiskRead::Blank;
    }

    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(bytes, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        qCWarning(lcZonesLib) << "LayoutSettingsStore: failed to parse" << path << err.errorString();
        return DiskRead::Unreadable;
    }

    outRoot = doc.object();
    return DiskRead::Ok;
}

/// Recursive key-by-key 3-way merge of JSON objects across @p base (last
/// loaded/saved snapshot), @p ours (in-memory value), and @p disk (current
/// on-disk value). Untouched keys take @p disk (preserving concurrent additions,
/// edits, and deletions). Keys modified or explicitly deleted by @p ours take
/// @p ours. Nested objects (such as `zoneAppearance`) merge recursively.
QJsonObject mergeJsonObject3Way(const QJsonObject& base, const QJsonObject& ours, const QJsonObject& disk)
{
    QSet<QString> allKeys;
    allKeys.reserve(base.size() + ours.size() + disk.size());
    for (auto it = base.constBegin(); it != base.constEnd(); ++it) {
        allKeys.insert(it.key());
    }
    for (auto it = ours.constBegin(); it != ours.constEnd(); ++it) {
        allKeys.insert(it.key());
    }
    for (auto it = disk.constBegin(); it != disk.constEnd(); ++it) {
        allKeys.insert(it.key());
    }

    QJsonObject merged;
    for (const QString& key : std::as_const(allKeys)) {
        const bool inBase = base.contains(key);
        const bool inOurs = ours.contains(key);
        const bool inDisk = disk.contains(key);
        const QJsonValue b = base.value(key);
        const QJsonValue o = ours.value(key);
        const QJsonValue d = disk.value(key);

        const bool oursChanged = (inOurs != inBase) || (inOurs && o != b);
        if (!oursChanged) {
            if (inDisk) {
                merged.insert(key, d);
            }
            continue;
        }
        if (!inOurs) {
            // If ours cleared a nested object (such as zoneAppearance) that
            // still exists on disk, recurse against an empty object so sibling
            // keys added concurrently by another writer survive while keys
            // present in base are removed.
            if (inBase && b.isObject() && inDisk && d.isObject()) {
                const QJsonObject rest = mergeJsonObject3Way(b.toObject(), QJsonObject{}, d.toObject());
                if (!rest.isEmpty()) {
                    merged.insert(key, rest);
                }
            }
            continue;
        }
        if (inDisk && o.isObject() && d.isObject() && (!inBase || b.isObject())) {
            const QJsonObject child =
                mergeJsonObject3Way(inBase ? b.toObject() : QJsonObject{}, o.toObject(), d.toObject());
            if (!child.isEmpty()) {
                merged.insert(key, child);
            }
            continue;
        }
        merged.insert(key, o);
    }
    return merged;
}

QHash<QString, QJsonObject> mergeLayoutSettings3Way(const QHash<QString, QJsonObject>& base,
                                                    const QHash<QString, QJsonObject>& ours,
                                                    const QHash<QString, QJsonObject>& disk,
                                                    const QSet<QString>& explicitlyRemoved)
{
    if (disk == base) {
        return ours;
    }

    QSet<QString> allIds;
    allIds.reserve(base.size() + ours.size() + disk.size());
    for (auto it = base.constBegin(); it != base.constEnd(); ++it) {
        allIds.insert(it.key());
    }
    for (auto it = ours.constBegin(); it != ours.constEnd(); ++it) {
        allIds.insert(it.key());
    }
    for (auto it = disk.constBegin(); it != disk.constEnd(); ++it) {
        allIds.insert(it.key());
    }

    QHash<QString, QJsonObject> merged;
    merged.reserve(allIds.size());
    for (const QString& layoutId : std::as_const(allIds)) {
        const bool inBase = base.contains(layoutId);
        const bool inOurs = ours.contains(layoutId);
        const bool inDisk = disk.contains(layoutId);
        const QJsonObject b = base.value(layoutId);
        const QJsonObject o = ours.value(layoutId);
        const QJsonObject d = disk.value(layoutId);

        const bool oursChanged = (inOurs != inBase) || (inOurs && o != b);
        if (!oursChanged) {
            if (inDisk && !d.isEmpty()) {
                merged.insert(layoutId, d);
            }
            continue;
        }
        if (!inOurs) {
            if (explicitlyRemoved.contains(layoutId)) {
                // Explicit layout deletion purges the whole entry.
                continue;
            }
            if (inDisk) {
                // Clearing the last setting erases layoutId from ours. Merge
                // against an empty object so sibling keys added concurrently on
                // disk survive while keys that existed in base are removed.
                const QJsonObject rest = mergeJsonObject3Way(b, QJsonObject{}, d);
                if (!rest.isEmpty()) {
                    merged.insert(layoutId, rest);
                }
            }
            continue;
        }
        const QJsonObject combined = inDisk ? mergeJsonObject3Way(b, o, d) : o;
        if (!combined.isEmpty()) {
            merged.insert(layoutId, combined);
        }
    }
    return merged;
}

// The per-LAYOUT setting keys that move out of the layout file. The per-ZONE
// appearance block is handled separately (see extract/strip/merge below).
//
// hiddenFromSelector is a user preference (which layouts the curated picker
// shows), not part of the structural layout definition — so it lives here in
// the sidecar, keyed by id, the same way the curated defaults are seeded. The
// same store also holds autotile entries keyed by "autotile:<id>".
// CTAD (no explicit size) so removing a key can never leave value-initialized
// null entries behind — a null QLatin1String converts to the empty JSON key,
// which the extract/strip/merge loops below would then match.
const std::array layoutSettingKeys{
    ZoneJsonKeys::ZonePadding,   ZoneJsonKeys::OuterGap,           ZoneJsonKeys::UsePerSideOuterGap,
    ZoneJsonKeys::OuterGapTop,   ZoneJsonKeys::OuterGapBottom,     ZoneJsonKeys::OuterGapLeft,
    ZoneJsonKeys::OuterGapRight, ZoneJsonKeys::ShowZoneNumbers,    ZoneJsonKeys::OverlayDisplayMode,
    ZoneJsonKeys::AutoAssign,    ZoneJsonKeys::HiddenFromSelector, ZoneJsonKeys::UseFullScreenGeometry,
};

} // namespace

QJsonObject LayoutSettingsStore::mergeChanges(const QJsonObject& base, const QJsonObject& ours,
                                              const QJsonObject& theirs)
{
    return mergeJsonObject3Way(base, ours, theirs);
}

QJsonObject LayoutSettingsStore::extractSettings(const QJsonObject& fullLayout)
{
    QJsonObject settings;
    for (const QLatin1String key : layoutSettingKeys) {
        if (fullLayout.contains(key)) {
            settings.insert(key, fullLayout.value(key));
        }
    }

    QJsonObject zoneAppearance;
    const QJsonArray zones = fullLayout.value(ZoneJsonKeys::Zones).toArray();
    for (const QJsonValue& zoneVal : zones) {
        const QJsonObject zone = zoneVal.toObject();
        const QString zoneId = zone.value(ZoneJsonKeys::Id).toString();
        if (!zoneId.isEmpty() && zone.contains(ZoneJsonKeys::Appearance)) {
            zoneAppearance.insert(zoneId, zone.value(ZoneJsonKeys::Appearance));
        }
    }
    if (!zoneAppearance.isEmpty()) {
        settings.insert(kZoneAppearanceMapKey, zoneAppearance);
    }
    return settings;
}

QJsonObject LayoutSettingsStore::updatedSettings(QJsonObject stored, const QJsonObject& fullLayout)
{
    for (const QLatin1String key : layoutSettingKeys) {
        stored.remove(key);
    }
    stored.remove(kZoneAppearanceMapKey);
    const QJsonObject settings = extractSettings(fullLayout);
    for (auto it = settings.constBegin(); it != settings.constEnd(); ++it) {
        stored.insert(it.key(), it.value());
    }
    return stored;
}

QJsonObject LayoutSettingsStore::stripSettings(const QJsonObject& fullLayout)
{
    QJsonObject structural = fullLayout;
    for (const QLatin1String key : layoutSettingKeys) {
        structural.remove(key);
    }

    // Only touch the zones array if it actually exists, so stripSettings is the
    // identity on a settings-free object rather than synthesising an empty
    // "zones": [].
    if (structural.contains(ZoneJsonKeys::Zones)) {
        QJsonArray zones = structural.value(ZoneJsonKeys::Zones).toArray();
        for (int i = 0; i < zones.size(); ++i) {
            QJsonObject zone = zones.at(i).toObject();
            // Mirror extractSettings: only an id-bearing zone's appearance is
            // moved to the sidecar (the map is keyed by zone id), so only those
            // are stripped here. An id-less zone keeps its inline appearance —
            // it has no sidecar key to be restored from.
            if (!zone.value(ZoneJsonKeys::Id).toString().isEmpty()) {
                zone.remove(ZoneJsonKeys::Appearance);
                zones.replace(i, zone);
            }
        }
        structural.insert(QString(ZoneJsonKeys::Zones), zones);
    }
    return structural;
}

QJsonObject LayoutSettingsStore::mergeSettings(QJsonObject structural, const QJsonObject& settings)
{
    // Insert only the keys extractSettings is allowed to move out, so merge is
    // the exact inverse of extract. Iterating the sidecar object instead would
    // let a hand-edited entry insert ANY key over the structural JSON — the id
    // included, which would give the constructed Layout an id disagreeing with
    // the file it came from and send a later save to a different path. Anything
    // else the sidecar carries is not ours and is dropped here.
    for (const QLatin1String key : layoutSettingKeys) {
        if (settings.contains(key)) {
            structural.insert(key, settings.value(key));
        }
    }

    const QJsonObject zoneAppearance = settings.value(kZoneAppearanceMapKey).toObject();
    if (!zoneAppearance.isEmpty()) {
        QJsonArray zones = structural.value(ZoneJsonKeys::Zones).toArray();
        for (int i = 0; i < zones.size(); ++i) {
            QJsonObject zone = zones.at(i).toObject();
            const QString zoneId = zone.value(ZoneJsonKeys::Id).toString();
            if (zoneAppearance.contains(zoneId)) {
                zone.insert(QString(ZoneJsonKeys::Appearance), zoneAppearance.value(zoneId));
                zones.replace(i, zone);
            }
        }
        structural.insert(QString(ZoneJsonKeys::Zones), zones);
    }
    return structural;
}

bool LayoutSettingsStore::loadFromFile(const QString& path, bool* changed)
{
    if (changed) {
        *changed = false;
    }

    QJsonObject diskRoot;
    const DiskRead read = readSettingsDocument(path, diskRoot);
    m_blankFile = (read == DiskRead::Blank);

    const bool hasPrior = !m_byLayout.isEmpty() || !m_baseSettings.isEmpty();

    switch (read) {
    case DiskRead::Missing:
        if (hasPrior) {
            // A temporarily missing sidecar on reload must not wipe loaded
            // per-layout settings. Clear loadFailed so deleting a corrupt file
            // un-wedges subsequent saves.
            m_loadFailed = false;
            m_blankFile = false;
            m_wrongSettings.clear();
            qCWarning(lcZonesLib) << "LayoutSettingsStore:" << path
                                  << "is missing, keeping prior settings (count:" << m_byLayout.size() << ")";
            return false;
        }
        m_loadFailed = false;
        m_wrongSettings.clear();
        m_baseSettings.clear();
        m_explicitlyRemovedLayouts.clear();
        m_pendingMerged.reset();
        return true;
    case DiskRead::Unreadable:
        m_loadFailed = true;
        qCWarning(lcZonesLib) << "LayoutSettingsStore: unreadable" << path
                              << "— keeping prior settings (count:" << m_byLayout.size()
                              << ") and refusing writes until repaired";
        return false;
    case DiskRead::Blank:
        // Another process can still run with the settings that the file held. So an empty file also refuses writes
        // when this store read no settings yet.
        m_loadFailed = true;
        qCWarning(lcZonesLib) << "LayoutSettingsStore:" << path
                              << "is blank, keeping prior settings (count:" << m_byLayout.size()
                              << ") and refusing writes until valid JSON returns";
        return false;
    case DiskRead::Ok:
        m_loadFailed = false;
        break;
    }

    // An entry that restoreLayout() could not write yet counts as one of the file.
    for (const QString& layoutId : m_restoredEntries.keys()) {
        if (diskRoot.contains(layoutId)) {
            m_restoredEntries.remove(layoutId);
        } else {
            diskRoot.insert(layoutId, m_restoredEntries.value(layoutId));
        }
    }
    m_wrongSettings = WrongSetting::inLayoutSettings(diskRoot);
    // The base has the values from before too. So a save sees no change of a wrong value, and leaves it in the file.
    QHash<QString, QJsonObject> parsed =
        layoutsIn(WrongSetting::corrected(diskRoot, m_wrongSettings, documentOf(m_byLayout)));
    const bool diff = (parsed != m_byLayout);
    m_baseSettings = parsed;
    m_byLayout = std::move(parsed);
    m_explicitlyRemovedLayouts.clear();
    m_pendingMerged.reset();
    if (changed) {
        *changed = diff;
    }
    return true;
}

QJsonObject LayoutSettingsStore::toJson() const
{
    QJsonObject root;
    root.insert(QString(kVersionKey), SchemaVersion);
    for (auto it = m_byLayout.constBegin(); it != m_byLayout.constEnd(); ++it) {
        if (!it.value().isEmpty()) {
            root.insert(it.key(), it.value());
        }
    }
    return root;
}

std::optional<QJsonObject> LayoutSettingsStore::prepareMergedJson(const QString& path)
{
    if (m_loadFailed) {
        qCWarning(lcZonesLib) << "LayoutSettingsStore: refusing to overwrite" << path
                              << "because the last load found an unreadable or truncated file";
        return std::nullopt;
    }

    QJsonObject diskRoot;
    const DiskRead read = readSettingsDocument(path, diskRoot);
    if (read == DiskRead::Unreadable) {
        m_loadFailed = true;
        m_blankFile = false;
        qCWarning(lcZonesLib) << "LayoutSettingsStore: refusing to overwrite unreadable" << path;
        return std::nullopt;
    }
    if (read == DiskRead::Blank) {
        m_loadFailed = true;
        m_blankFile = true;
        qCWarning(lcZonesLib) << "LayoutSettingsStore: refusing to overwrite truncated" << path;
        return std::nullopt;
    }

    for (auto it = m_restoredEntries.constBegin(); it != m_restoredEntries.constEnd(); ++it) {
        if (!diskRoot.contains(it.key())) {
            diskRoot.insert(it.key(), it.value());
        }
    }
    for (const QStringList& zone : std::as_const(m_missingZones)) {
        diskRoot = WrongSetting::corrected(std::move(diskRoot), {{.path = zone}}, {});
    }
    if (!m_explicitlyRemovedLayouts.isEmpty()) {
        m_removedEntries = {};
        for (const QString& layoutId : std::as_const(m_explicitlyRemovedLayouts)) {
            if (diskRoot.contains(layoutId)) {
                m_removedEntries.insert(layoutId, diskRoot.value(layoutId));
            }
        }
    }

    const QHash<QString, QJsonObject> merged = (read == DiskRead::Ok)
        ? mergeLayoutSettings3Way(m_baseSettings, m_byLayout, layoutsIn(diskRoot), m_explicitlyRemovedLayouts)
        : m_byLayout;

    // Preserve unknown non-object top-level keys from disk (for example future
    // metadata keys), while rewriting `_version` and every layout entry from
    // the merged map.
    QJsonObject root;
    if (read == DiskRead::Ok) {
        for (auto it = diskRoot.constBegin(); it != diskRoot.constEnd(); ++it) {
            const bool isCleared = m_explicitlyRemovedLayouts.contains(it.key())
                || (m_baseSettings.contains(it.key()) && !m_byLayout.contains(it.key()));
            if (it.key() != kVersionKey && !it.value().isObject() && !isCleared) {
                root.insert(it.key(), it.value());
            }
        }
    }
    root.insert(QString(kVersionKey), SchemaVersion);
    for (auto it = merged.constBegin(); it != merged.constEnd(); ++it) {
        if (!it.value().isEmpty()) {
            root.insert(it.key(), it.value());
        }
    }
    m_pendingMerged =
        layoutsIn(WrongSetting::corrected(root, WrongSetting::inLayoutSettings(root), documentOf(m_byLayout)));
    m_pendingDocument = root;
    return root;
}

void LayoutSettingsStore::commitBaseline()
{
    if (m_pendingMerged) {
        m_byLayout = std::move(*m_pendingMerged);
        m_pendingMerged.reset();
        m_writtenDocument = std::exchange(m_pendingDocument, {});
        m_wrongSettings = WrongSetting::inLayoutSettings(m_writtenDocument);
    }
    m_baseSettings = m_byLayout;
    m_explicitlyRemovedLayouts.clear();
    m_missingZones.clear();
    m_restoredEntries = {};
    m_blankFile = false;
}

bool LayoutSettingsStore::saveToFile(const QString& path)
{
    if (path.isEmpty()) {
        return false;
    }
    if (m_loadFailed) {
        qCWarning(lcZonesLib) << "LayoutSettingsStore: refusing to overwrite" << path
                              << "because the last load found an unreadable or truncated file";
        return false;
    }

    const auto lock = PhosphorFsLoader::FileLock::acquire(path);
    if (!lock.isLocked()) {
        qCWarning(lcZonesLib) << "LayoutSettingsStore: failed to acquire lock for" << path;
        return false;
    }

    const std::optional<QJsonObject> root = prepareMergedJson(path);
    if (!root) {
        return false;
    }

    const QDir dir = QFileInfo(path).absoluteDir();
    if (!dir.exists() && !dir.mkpath(QStringLiteral("."))) {
        qCWarning(lcZonesLib) << "LayoutSettingsStore: failed to create directory" << dir.absolutePath();
        return false;
    }

    // QSaveFile gives atomic temp-write + rename — a crash mid-write never
    // leaves a truncated sidecar behind.
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        qCWarning(lcZonesLib) << "LayoutSettingsStore: failed to open for writing" << path << file.errorString();
        return false;
    }
    const QByteArray payload = QJsonDocument(*root).toJson(QJsonDocument::Indented);
    if (file.write(payload) != payload.size()) {
        qCWarning(lcZonesLib) << "LayoutSettingsStore: failed to write" << path << file.errorString();
        file.cancelWriting();
        return false;
    }
    if (!file.commit()) {
        qCWarning(lcZonesLib) << "LayoutSettingsStore: failed to commit" << path << file.errorString();
        return false;
    }

    commitBaseline();
    return true;
}

bool LayoutSettingsStore::hasWrongSettings(const QString& layoutId) const
{
    return std::ranges::any_of(m_wrongSettings, [&layoutId](const WrongSetting& setting) {
        return setting.path.constFirst() == layoutId;
    });
}

QJsonObject LayoutSettingsStore::settingsFor(const QString& layoutId) const
{
    return m_byLayout.value(layoutId);
}

void LayoutSettingsStore::setSettingsFor(const QString& layoutId, const QJsonObject& settings)
{
    m_pendingMerged.reset();
    m_explicitlyRemovedLayouts.remove(layoutId);
    if (settings.isEmpty()) {
        m_byLayout.remove(layoutId);
    } else {
        m_byLayout.insert(layoutId, settings);
    }
}

bool LayoutSettingsStore::removeMissingZones(const QString& layoutId, const QJsonObject& settings)
{
    const QJsonObject zones = settings.value(kZoneAppearanceMapKey).toObject();
    for (const WrongSetting& setting : std::as_const(m_wrongSettings)) {
        if (setting.path.size() > 2 && setting.path.at(0) == layoutId && setting.path.at(1) == kZoneAppearanceMapKey
            && !zones.contains(setting.path.at(2))) {
            m_missingZones.append(setting.path.first(3));
        }
    }
    return !m_missingZones.isEmpty();
}

void LayoutSettingsStore::restoreLayout(const QString& layoutId, const QJsonObject& settings)
{
    setSettingsFor(layoutId, settings);
    if (m_removedEntries.contains(layoutId)) {
        const QJsonValue entry = m_removedEntries.value(layoutId);
        m_restoredEntries.insert(layoutId, entry);
        // For the time until that save
        m_wrongSettings += WrongSetting::inLayoutSettings({{layoutId, entry}});
        // So the save sees no change, and takes the entry as it is.
        m_baseSettings.insert(layoutId, settings);
        if (settings.isEmpty()) {
            m_baseSettings.remove(layoutId);
        }
    }
}

void LayoutSettingsStore::removeLayout(const QString& layoutId)
{
    m_pendingMerged.reset();
    m_byLayout.remove(layoutId);
    m_explicitlyRemovedLayouts.insert(layoutId);
}

} // namespace PhosphorZones
