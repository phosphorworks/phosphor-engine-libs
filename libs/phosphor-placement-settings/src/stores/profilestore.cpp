// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "profilestore.h"
#include <PhosphorEngineRuntime/ConfigMigrationHost.h>
#include <PhosphorEngineRuntime/ConfigLogging.h>
#include "placementsettingsnamespace.h"

#include <PhosphorEngineRuntime/Utils.h>
#include <PhosphorEngineRuntime/ConfigKeys.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/SettingsSchema.h>
#include "config/settingsvaluelabels.h"
#include <PhosphorEngineRuntime/Logging.h>
#include "placementi18n.h"

#include <QCryptographicHash>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QJsonValue>
#include <QSaveFile>
#include <QUrl>

#include <algorithm>

namespace PhosphorPlacementSettings {

namespace {

/// Walk the dot-path segments of a group name (e.g. "Snapping.Behavior") in a
/// nested config root and return the leaf object, or an empty object when a
/// segment is missing.
QJsonObject groupObjectAtPath(const QJsonObject& root, const QString& dotPath)
{
    QJsonObject obj = root;
    for (const QString& segment : dotPath.split(QLatin1Char('.'), Qt::SkipEmptyParts)) {
        obj = obj.value(segment).toObject();
    }
    return obj;
}

/// Set the nested object at @p segments within @p root to @p value, reading
/// out, mutating, and writing back each level so sibling sub-groups at any
/// ancestor are preserved and intermediate objects are created on demand.
void setGroupAtSegments(QJsonObject& root, const QStringList& segments, const QJsonObject& value)
{
    // Empty-segment guard: the chain logic below assumes at least one
    // segment (chain.last()/segments.last() on an empty list read out of
    // bounds in release builds). ProfileStore feeds this user-editable
    // dot-path keys, so the contract must be defensive, not assert-only.
    if (segments.isEmpty()) {
        return;
    }
    // Materialize the chain of ancestor objects top-down so each can be
    // rewritten bottom-up with its mutated child (QJsonObject is a value type;
    // value() returns copies, so we must reassign back up the chain).
    QList<QJsonObject> chain;
    chain.reserve(segments.size());
    QJsonObject node = root;
    for (int i = 0; i < segments.size() - 1; ++i) {
        chain.append(node);
        node = node.value(segments.at(i)).toObject();
    }
    chain.append(node);

    // Bottom-up rebuild: place the value at the leaf, then fold each level
    // back into its parent.
    chain.last()[segments.last()] = value;
    for (int i = segments.size() - 2; i >= 0; --i) {
        chain[i][segments.at(i)] = chain.at(i + 1);
    }
    root = chain.first();
}

constexpr QLatin1String kProfIdKey{"id"};
constexpr QLatin1String kProfNameKey{"name"};
constexpr QLatin1String kProfDescriptionKey{"description"};
constexpr QLatin1String kProfParentKey{"parent"};
constexpr QLatin1String kProfConfigKey{"config"};
constexpr QLatin1String kProfRulesKey{"rules"};
constexpr QLatin1String kProfActiveKey{"active"};
constexpr QLatin1String kProfOrderKey{"order"};
constexpr QLatin1String kProfUpsertsKey{"upserts"};
constexpr QLatin1String kProfRemovedIdsKey{"removedIds"};

QList<QUuid> parseUuidArray(const QJsonArray& arr)
{
    QList<QUuid> out;
    for (const QJsonValue& v : arr) {
        const QUuid id(v.toString());
        if (!id.isNull()) {
            out.append(id);
        }
    }
    return out;
}

QJsonArray uuidArray(const QList<QUuid>& ids)
{
    QJsonArray arr;
    for (const QUuid& id : ids) {
        arr.append(id.toString());
    }
    return arr;
}

} // namespace

ProfileStore::ProfileStore(Config config, QObject* parent)
    : QObject(parent)
    , m_config(std::move(config))
{
}

// ── Paths ────────────────────────────────────────────────────────────────────

QString ProfileStore::profilesDirectory() const
{
    return m_config.profilesDir ? m_config.profilesDir() : QString();
}

QString ProfileStore::profileFilePath(const QUuid& id) const
{
    const QString dir = profilesDirectory();
    if (dir.isEmpty() || id.isNull()) {
        return QString();
    }
    // Filesystem paths use the brace-less UUID form (CLAUDE.md convention).
    return dir + QLatin1Char('/') + id.toString(QUuid::WithoutBraces) + QStringLiteral(".json");
}

QString ProfileStore::indexFilePath() const
{
    const QString dir = profilesDirectory();
    return dir.isEmpty() ? QString() : dir + QStringLiteral("/index.json");
}

// ── File I/O ──────────────────────────────────────────────────────────────────

bool ProfileStore::readProfileFile(const QString& path, Record* out) const
{
    // isFile() BEFORE open: the profiles dir is user-writable and
    // openProfilesDirectory() invites hand-placed files, so guard against a
    // fifo/device (which would block or report size 0) the same way the shader
    // set store does.
    const QFileInfo info(path);
    if (!info.isFile()) {
        qCWarning(lcConfig) << "ProfileStore: refusing to read a non-regular file" << path;
        return false;
    }
    if (info.size() > kMaxProfileFileBytes) {
        qCWarning(lcConfig) << "ProfileStore: profile file" << path << "is" << info.size() << "bytes, over the"
                            << kMaxProfileFileBytes << "byte cap — refusing";
        return false;
    }
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        qCWarning(lcConfig) << "ProfileStore: cannot open profile file:" << path;
        return false;
    }
    QJsonParseError err{};
    const auto doc = QJsonDocument::fromJson(f.readAll(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        qCWarning(lcConfig) << "ProfileStore: failed to parse profile file" << path << ":" << err.errorString();
        return false;
    }
    QJsonObject root = doc.object();

    // Refuse a file stamped with an UNKNOWN schema version, because the shape
    // of its keys can differ from the current one. A file stamped with an
    // older version that the host's migration reads (oldestReadableVersion,
    // ConfigMigrationHost::oldestProfileVersion) is migrated forward in
    // memory, and the store serves the migrated record. The profile's next
    // save writes the file again.
    //
    // The host's migrateProfile changes only the config, and it keeps two
    // contracts on this path. The file stores the delta FLAT (dot-path group
    // names as top-level keys, the Store export shape). The migration walks
    // NESTED objects (the config.json shape), so the code below translates
    // the delta before and after the call. The delta is SPARSE. A removed key
    // means "inherit from the parent", not "take the default", so a step that
    // retires a value writes the new default explicitly.
    const QJsonValue versionVal = root.value(ConfigKeys::versionKey());
    const int fileVersion = versionVal.isDouble() ? versionVal.toInt() : -1;
    if (fileVersion < m_config.oldestReadableVersion || fileVersion > m_config.formatVersion) {
        qCWarning(lcConfig) << "ProfileStore: profile file" << path << "has version" << versionVal
                            << "but this build reads versions" << m_config.oldestReadableVersion << "through"
                            << m_config.formatVersion << "— refusing";
        return false;
    }
    if (fileVersion < m_config.formatVersion) {
        // The schema-group filter below is what turns the migrated nested
        // blob back into a delta; without the defaults blob it would emit an
        // EMPTY delta and silently erase the profile's config. Refuse the
        // migration path outright when the wiring is absent (test harnesses;
        // every production composition root supplies it).
        if (!m_config.defaultConfig) {
            qCWarning(lcConfig) << "ProfileStore: cannot migrate profile file" << path
                                << "without a defaultConfig source — refusing";
            return false;
        }

        QJsonObject flat = root.value(kProfConfigKey).toObject();

        // Translate the flat delta into the nested config.json shape the
        // migration walks, run it, then flatten back through the
        // schema's group list. Keeping only schema-declared keys on the way
        // back doubles as a stale-key sweep (import would drop them anyway)
        // and keeps sub-group objects from masquerading as key values.
        QJsonObject nested;
        for (auto it = flat.constBegin(); it != flat.constEnd(); ++it) {
            if (!it.value().isObject()) {
                continue;
            }
            // A hand-edited empty or dot-only group key splits to NO
            // segments; the segment walkers assume at least one and would
            // read past the front of their chain in release builds.
            const QStringList segments = it.key().split(QLatin1Char('.'), Qt::SkipEmptyParts);
            if (segments.isEmpty()) {
                continue;
            }
            setGroupAtSegments(nested, segments, it.value().toObject());
        }
        nested[ConfigKeys::versionKey()] = fileVersion;
        // This root is a profile's sparse DELTA, not the live config. The
        // host's migration reads no other file (the contract of
        // migrateProfile), so the migrating machine's own state never enters
        // a profile. A child's delta is relative to its parent, which a step
        // may need to know.
        const bool hasParent = !QUuid(root.value(kProfParentKey).toString()).isNull();
        if (!configMigrationHost().migrateProfile) {
            qCWarning(lcConfig) << "ProfileStore: profile file" << path << "has version" << fileVersion
                                << "and the host has no profile migration — refusing";
            return false;
        }
        if (!migrateHostProfile(nested, hasParent)) {
            qCWarning(lcConfig) << "ProfileStore: the migration of profile file" << path << "failed — refusing";
            return false;
        }
        // The migration advances to the host's schema version. A store
        // configured for a DIFFERENT target cannot use the result, and with no
        // migration at all the version stays where it was.
        if (nested.value(ConfigKeys::versionKey()).toInt() != m_config.formatVersion) {
            qCWarning(lcConfig) << "ProfileStore: profile file" << path << "migrated to version"
                                << nested.value(ConfigKeys::versionKey()).toInt() << "but this store expects"
                                << m_config.formatVersion << "— refusing";
            return false;
        }
        QJsonObject migrated;
        const QJsonObject schemaGroups = m_config.defaultConfig();
        for (auto it = schemaGroups.constBegin(); it != schemaGroups.constEnd(); ++it) {
            if (!it.value().isObject()) {
                continue; // the defaults blob's own top-level _version stamp
            }
            const QJsonObject defGroup = it.value().toObject();
            const QJsonObject migratedGroup = groupObjectAtPath(nested, it.key());
            QJsonObject keptGroup;
            for (auto kit = migratedGroup.constBegin(); kit != migratedGroup.constEnd(); ++kit) {
                if (defGroup.contains(kit.key())) {
                    keptGroup.insert(kit.key(), kit.value());
                }
            }
            if (!keptGroup.isEmpty()) {
                migrated.insert(it.key(), keptGroup);
            }
        }
        root[kProfConfigKey] = migrated;
    }

    const QUuid id(root.value(kProfIdKey).toString());
    if (id.isNull()) {
        qCWarning(lcConfig) << "ProfileStore: profile file" << path << "has no valid id — refusing";
        return false;
    }

    out->id = id;
    out->name = root.value(kProfNameKey).toString();
    out->description = root.value(kProfDescriptionKey).toString();
    out->parent = QUuid(root.value(kProfParentKey).toString()); // null for a root profile
    // After any migration above, so a key a migration step produced is
    // stripped too. A profile file is user-reachable (hand-placed in the
    // profiles folder, or imported), and nothing else stops it from carrying
    // a machine-scoped key into activation or back out through an export.
    QJsonObject configDelta = root.value(kProfConfigKey).toObject();
    Settings::stripMachineScopedKeys(configDelta);
    out->configDelta = configDelta;

    const QJsonObject rules = root.value(kProfRulesKey).toObject();
    out->ruleOrder = parseUuidArray(rules.value(kProfOrderKey).toArray());
    out->ruleRemovedIds = parseUuidArray(rules.value(kProfRemovedIdsKey).toArray());
    out->ruleUpserts.clear();
    const QJsonArray upserts = rules.value(kProfUpsertsKey).toArray();
    for (const QJsonValue& v : upserts) {
        if (auto rule = PhosphorRules::Rule::fromJson(v.toObject())) {
            out->ruleUpserts.append(*rule);
        }
    }
    return true;
}

QJsonObject ProfileStore::recordToJson(const Record& rec, int formatVersion)
{
    QJsonObject root;
    // The envelope deliberately reuses the config schema's version-key
    // spelling so one accessor names both stamps.
    root.insert(ConfigKeys::versionKey(), formatVersion);
    root.insert(kProfIdKey, rec.id.toString());
    root.insert(kProfNameKey, rec.name);
    root.insert(kProfDescriptionKey, rec.description);
    // A root profile stores null so the field is always present and explicit.
    root.insert(kProfParentKey, rec.parent.isNull() ? QJsonValue(QJsonValue::Null) : QJsonValue(rec.parent.toString()));
    root.insert(kProfConfigKey, rec.configDelta);

    QJsonArray upserts;
    for (const PhosphorRules::Rule& rule : rec.ruleUpserts) {
        upserts.append(rule.toJson());
    }
    root.insert(kProfRulesKey,
                QJsonObject{
                    {kProfOrderKey, uuidArray(rec.ruleOrder)},
                    {kProfUpsertsKey, upserts},
                    {kProfRemovedIdsKey, uuidArray(rec.ruleRemovedIds)},
                });
    return root;
}

bool ProfileStore::writeProfileRecord(const Record& rec)
{
    const QString dir = profilesDirectory();
    const QString path = profileFilePath(rec.id);
    if (path.isEmpty() || dir.isEmpty() || !QDir().mkpath(dir)) {
        qCWarning(lcConfig) << "ProfileStore: cannot create the profiles folder" << dir;
        Q_EMIT toastRequested(PlacementI18n::tr("Could not create the profiles folder."));
        return false;
    }
    QSaveFile file(path);
    const QByteArray payload = QJsonDocument(recordToJson(rec, m_config.formatVersion)).toJson(QJsonDocument::Indented);
    const bool written =
        file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(payload) == payload.size() && file.commit();
    if (!written) {
        qCWarning(lcConfig) << "ProfileStore: could not write" << path << ":" << file.errorString();
        Q_EMIT toastRequested(PlacementI18n::tr("Could not write the profile to disk."));
        return false;
    }
    return true;
}

QHash<QUuid, ProfileStore::Record> ProfileStore::loadAll() const
{
    if (m_recordCache) {
        return *m_recordCache;
    }
    QHash<QUuid, Record> result;
    const QString dirPath = profilesDirectory();
    if (dirPath.isEmpty()) {
        return result;
    }
    const QDir dir(dirPath);
    const QStringList files = dir.entryList({QStringLiteral("*.json")}, QDir::Files);
    for (const QString& name : files) {
        if (name == QLatin1String("index.json")) {
            continue;
        }
        Record rec;
        if (!readProfileFile(dir.absoluteFilePath(name), &rec)) {
            continue;
        }
        // Identity comes from the file's `id`, but every write and delete
        // resolves the path FROM that id, so the two have to agree or the
        // record is unreachable: `removeProfile` would delete a path that does
        // not exist and still report success, leaving the profile to reappear
        // on the next load, and a rename would write a SECOND file claiming the
        // same id. A hand-placed or hand-renamed file is exactly how that
        // happens, and the profiles directory is one the user can open.
        //
        // The shader set store refuses the same class for the same reason (see
        // its slug round-trip check in availableSets).
        if (QFileInfo(name).completeBaseName() != rec.id.toString(QUuid::WithoutBraces)) {
            qCWarning(lcConfig) << "ProfileStore: skipping" << name << "— its filename does not match its id"
                                << rec.id.toString(QUuid::WithoutBraces)
                                << ", so it could be listed but never saved or deleted";
            continue;
        }
        result.insert(rec.id, rec);
    }
    m_recordCache = result;
    return result;
}

// ── Inheritance resolution / delta ────────────────────────────────────────────

namespace {

// Machine-scoped keys (Settings::isMachineScopedKey, which the host's
// HostSettingsExtension extends) describe THIS machine rather than a set of
// preferences: a GPU choice names hardware that another machine cannot
// satisfy, and a consent records what this machine's user agreed to. No
// profile may carry one: importing one authored elsewhere must not grant a
// consent or repoint the render GPU, and switching profiles must not silently
// withdraw or move them.
//
// Enforced at three points, each with the shared Settings predicate:
//   * on capture, diffConfig skips them, so a saved delta never holds one;
//   * on read, readProfileFile strips them from the stored delta, so a
//     hand-placed or imported file cannot smuggle one in, and an export
//     (which re-serializes the read record) never re-emits one;
//   * on resolve, resolveConfig strips them from the returned blob. NOT
//     inside overlayConfig: the resolve seed comes from defaultConfig(), which
//     carries EVERY declared key including these at their defaults, so a skip
//     during overlay would let that seeded default survive into the resolved
//     blob and RESET the user's live value on every profile activation.
//     Removing the key from the resolved blob instead leaves the live value
//     untouched, because Store::importFromJson only writes keys present in the
//     blob.

/// @p value as the settings store would hold it: converted to the KeyDef's
/// expectedType the way Store::importFromJson converts an incoming JSON
/// number, then passed through the KeyDef's validator, the coercion
/// Store::write and Store::exportToJson both apply. An undeclared key passes
/// through unconverted.
QVariant coercedConfigValue(const QString& group, const QString& key, const QJsonValue& value)
{
    QVariant v = value.toVariant();
    const PhosphorConfig::KeyDef* def = cachedSettingsSchema().findKey(group, key);
    if (!def) {
        return v;
    }
    if (def->expectedType != QMetaType::UnknownType && v.typeId() != static_cast<int>(def->expectedType)) {
        QVariant converted = v;
        if (converted.convert(QMetaType(def->expectedType))) {
            v = converted;
        }
    }
    return def->validator ? def->validator(v) : v;
}

/// Whether applying a profile's @p profileValue would leave the live
/// @p liveValue where it is. A raw match settles it. Otherwise both sides go
/// through the schema's coercion, so a value the profile captured before a
/// clamp tightened (Windows.Opacity 0.05 under a 0.1 floor) matches the
/// clamped value the live store reports, while any real divergence still
/// differs after coercion.
bool configValuesEquivalent(const QString& group, const QString& key, const QJsonValue& profileValue,
                            const QJsonValue& liveValue)
{
    if (profileValue == liveValue) {
        return true;
    }
    // A key the live blob does not carry is a divergence, never a coercion
    // match: an invalid QVariant can validate to the same floor a stale
    // profile value clamps to.
    if (liveValue.isUndefined()) {
        return false;
    }
    return coercedConfigValue(group, key, profileValue) == coercedConfigValue(group, key, liveValue);
}

} // namespace

void ProfileStore::overlayConfig(QJsonObject& base, const QJsonObject& delta)
{
    for (auto git = delta.constBegin(); git != delta.constEnd(); ++git) {
        // Skip non-object members the way diffConfig's capture side does: a
        // hand-edited scalar at a group slot would otherwise read as {} and
        // wipe the whole base group out of the resolved blob.
        if (!git.value().isObject()) {
            continue;
        }
        const QJsonObject deltaGroup = git.value().toObject();
        QJsonObject baseGroup = base.value(git.key()).toObject();
        for (auto kit = deltaGroup.constBegin(); kit != deltaGroup.constEnd(); ++kit) {
            baseGroup.insert(kit.key(), kit.value());
        }
        base.insert(git.key(), baseGroup);
    }
}

QJsonObject ProfileStore::diffConfig(const QJsonObject& full, const QJsonObject& base)
{
    QJsonObject delta;
    for (auto git = full.constBegin(); git != full.constEnd(); ++git) {
        // Skip the top-level `_version` marker — only group objects are walked.
        if (!git.value().isObject()) {
            continue;
        }
        const QJsonObject fullGroup = git.value().toObject();
        const QJsonObject baseGroup = base.value(git.key()).toObject();
        QJsonObject deltaGroup;
        for (auto kit = fullGroup.constBegin(); kit != fullGroup.constEnd(); ++kit) {
            if (Settings::isMachineScopedKey(git.key(), kit.key())) {
                continue;
            }
            if (baseGroup.value(kit.key()) != kit.value()) {
                deltaGroup.insert(kit.key(), kit.value());
            }
        }
        if (!deltaGroup.isEmpty()) {
            delta.insert(git.key(), deltaGroup);
        }
    }
    return delta;
}

QJsonObject ProfileStore::resolveConfig(const QUuid& id, const QHash<QUuid, Record>& all) const
{
    // Collect the chain root → … → id so deltas overlay in inheritance order
    // (a child overrides its ancestors). A broken parent link (missing id) or a
    // cycle stops the walk; the accumulated chain is still applied.
    QList<QUuid> chain;
    QUuid cursor = id;
    QSet<QUuid> seen;
    while (!cursor.isNull() && all.contains(cursor) && !seen.contains(cursor)) {
        seen.insert(cursor);
        chain.prepend(cursor);
        cursor = all.value(cursor).parent;
    }

    QJsonObject resolved = m_config.defaultConfig ? m_config.defaultConfig() : QJsonObject();
    for (const QUuid& node : chain) {
        overlayConfig(resolved, all.value(node).configDelta);
    }
    // The resolve-side machine-scoped exclusion (see the note at the top of
    // this section): every consumer of a resolved blob (activation
    // staging, the active-modified compare, the profile signature, and the
    // parent-resolved diff baselines) sees a blob with no machine-scoped keys,
    // and an absent key is a no-op on apply. The null-parent diff baseline is
    // the raw defaultConfig() and stays deliberately unstripped: diffConfig's
    // own skip enforces the invariant on that path.
    Settings::stripMachineScopedKeys(resolved);
    return resolved;
}

bool ProfileStore::rulesSemanticallyEqual(const PhosphorRules::Rule& a, const PhosphorRules::Rule& b)
{
    // Rule::operator== compares every field including the list-order-derived
    // `priority`, which renormalizePriorities re-stamps. Neutralize priority so
    // two rules that differ only by re-stamped priority read as equal (id /
    // managed already match by construction of the caller).
    PhosphorRules::Rule normalized = a;
    normalized.priority = b.priority;
    return normalized == b;
}

QList<PhosphorRules::Rule> ProfileStore::resolveRules(const QUuid& id, const QHash<QUuid, Record>& all) const
{
    // Chain root → … → id, so each profile's delta applies over its ancestors'.
    QList<QUuid> chain;
    QUuid cursor = id;
    QSet<QUuid> seen;
    while (!cursor.isNull() && all.contains(cursor) && !seen.contains(cursor)) {
        seen.insert(cursor);
        chain.prepend(cursor);
        cursor = all.value(cursor).parent;
    }

    // Resolve the user rule set by id, applying each level's removals + upserts,
    // then ordering per the deepest level that specifies an order.
    QHash<QUuid, PhosphorRules::Rule> byId;
    QList<QUuid> order; // insertion order fallback
    for (const QUuid& node : chain) {
        const Record& rec = all.value(node);
        for (const QUuid& removed : rec.ruleRemovedIds) {
            byId.remove(removed);
            order.removeAll(removed);
        }
        for (const PhosphorRules::Rule& rule : rec.ruleUpserts) {
            if (!byId.contains(rule.id)) {
                order.append(rule.id);
            }
            byId.insert(rule.id, rule);
        }
        // A stored order for this level wins (captures the user's reordering).
        if (!rec.ruleOrder.isEmpty()) {
            QList<QUuid> reordered;
            for (const QUuid& oid : rec.ruleOrder) {
                if (byId.contains(oid) && !reordered.contains(oid)) {
                    reordered.append(oid);
                }
            }
            for (const QUuid& oid : order) {
                if (byId.contains(oid) && !reordered.contains(oid)) {
                    reordered.append(oid);
                }
            }
            order = reordered;
        }
    }

    QList<PhosphorRules::Rule> out;
    for (const QUuid& oid : order) {
        if (byId.contains(oid)) {
            out.append(byId.value(oid));
        }
    }
    return out;
}

void ProfileStore::computeRuleDelta(const QList<PhosphorRules::Rule>& full, const QList<PhosphorRules::Rule>& base,
                                    Record& rec)
{
    QHash<QUuid, PhosphorRules::Rule> baseById;
    for (const PhosphorRules::Rule& r : base) {
        baseById.insert(r.id, r);
    }
    QSet<QUuid> fullIds;

    rec.ruleUpserts.clear();
    rec.ruleOrder.clear();
    rec.ruleRemovedIds.clear();
    for (const PhosphorRules::Rule& r : full) {
        fullIds.insert(r.id);
        rec.ruleOrder.append(r.id);
        // New id, or present in the parent but semantically changed → store it.
        if (!baseById.contains(r.id) || !rulesSemanticallyEqual(r, baseById.value(r.id))) {
            rec.ruleUpserts.append(r);
        }
    }
    // Parent rules the profile drops.
    for (const PhosphorRules::Rule& r : base) {
        if (!fullIds.contains(r.id)) {
            rec.ruleRemovedIds.append(r.id);
        }
    }
}

bool ProfileStore::isSelfOrAncestor(const QUuid& maybeAncestor, const QUuid& id, const QHash<QUuid, Record>& all) const
{
    QUuid cursor = id;
    QSet<QUuid> seen;
    while (!cursor.isNull() && !seen.contains(cursor)) {
        if (cursor == maybeAncestor) {
            return true;
        }
        seen.insert(cursor);
        if (!all.contains(cursor)) {
            break;
        }
        cursor = all.value(cursor).parent;
    }
    return false;
}

QString ProfileStore::uniqueName(const QString& desired, const QHash<QUuid, Record>& all, const QUuid& excludeId) const
{
    const QString trimmed = desired.trimmed();
    if (trimmed.isEmpty()) {
        return QString();
    }
    const auto taken = [&](const QString& candidate) {
        for (auto it = all.constBegin(); it != all.constEnd(); ++it) {
            if (it.key() != excludeId && it.value().name.compare(candidate, Qt::CaseInsensitive) == 0) {
                return true;
            }
        }
        return false;
    };
    QString candidate = trimmed;
    for (int suffix = 2; taken(candidate); ++suffix) {
        if (suffix > 999) {
            return QString();
        }
        candidate = QStringLiteral("%1 (%2)").arg(trimmed).arg(suffix);
    }
    return candidate;
}

// ── index.json (active pointer + display order) ───────────────────────────────

QJsonObject ProfileStore::readIndex() const
{
    if (m_indexCache) {
        return *m_indexCache;
    }
    const QString path = indexFilePath();
    if (path.isEmpty()) {
        return QJsonObject();
    }
    // Same prologue as readProfileFile, for the same reason: this directory is
    // user-writable and openProfilesDirectory() invites hand-placed files, so
    // a fifo/device (which would block) or an oversized file must be refused
    // before the open/readAll.
    const QFileInfo info(path);
    if (!info.isFile() || info.size() > kMaxProfileFileBytes) {
        return QJsonObject();
    }
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        return QJsonObject();
    }
    const QByteArray bytes = f.readAll();
    f.close();
    QJsonParseError parseErr{};
    const auto doc = QJsonDocument::fromJson(bytes, &parseErr);
    if (!bytes.trimmed().isEmpty() && (parseErr.error != QJsonParseError::NoError || !doc.isObject())) {
        // A corrupt index must not be treated as an empty one: the next
        // appendToOrder/writeActiveId would commit that emptiness over the
        // surviving order and active pointer. Quarantine the bytes (the
        // sibling readProfileFile refuses instead, but the index is
        // degradable state, so starting fresh is the better failure mode):
        // profiles stay visible through depthFirstOrder's name-sorted
        // leftovers, the sibling order degrades to alphabetical until the
        // next writeIndex commit re-records it, and the committed active
        // pointer is lost (the staged one is unaffected).
        const QString quarantine = path + QStringLiteral(".corrupt.bak");
        QFile::remove(quarantine);
        QFile::rename(path, quarantine);
        qCWarning(lcConfig) << "ProfileStore: index.json is not valid JSON (" << parseErr.errorString()
                            << ") — moved to" << quarantine << "and starting with a fresh index";
        m_indexCache = QJsonObject();
        return QJsonObject();
    }
    QJsonObject index = doc.isObject() ? doc.object() : QJsonObject();
    m_indexCache = index;
    return index;
}

bool ProfileStore::writeIndex(const QJsonObject& index)
{
    const QString dir = profilesDirectory();
    const QString path = indexFilePath();
    if (path.isEmpty() || dir.isEmpty() || !QDir().mkpath(dir)) {
        qCWarning(lcConfig) << "ProfileStore: cannot write index.json under" << dir;
        return false;
    }
    QSaveFile file(path);
    const QByteArray payload = QJsonDocument(index).toJson(QJsonDocument::Indented);
    if (!(file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(payload) == payload.size()
          && file.commit())) {
        qCWarning(lcConfig) << "ProfileStore: could not write index.json:" << file.errorString();
        return false;
    }
    m_indexCache = index;
    return true;
}

QList<QUuid> ProfileStore::readOrder() const
{
    QList<QUuid> order;
    const QJsonArray arr = readIndex().value(kProfOrderKey).toArray();
    for (const QJsonValue& v : arr) {
        const QUuid id(v.toString());
        if (!id.isNull()) {
            order.append(id);
        }
    }
    return order;
}

void ProfileStore::appendToOrder(const QUuid& id)
{
    QJsonObject index = readIndex();
    QJsonArray order = index.value(kProfOrderKey).toArray();
    for (const QJsonValue& v : order) {
        if (QUuid(v.toString()) == id) {
            return; // already present
        }
    }
    order.append(id.toString());
    index.insert(kProfOrderKey, order);
    writeIndex(index);
}

void ProfileStore::removeFromOrder(const QUuid& id)
{
    QJsonObject index = readIndex();
    const QJsonArray order = index.value(kProfOrderKey).toArray();
    QJsonArray kept;
    for (const QJsonValue& v : order) {
        if (QUuid(v.toString()) != id) {
            kept.append(v);
        }
    }
    index.insert(kProfOrderKey, kept);
    writeIndex(index);
}

QString ProfileStore::committedActiveId() const
{
    return readIndex().value(kProfActiveKey).toString();
}

bool ProfileStore::writeActiveId(const QString& id)
{
    const bool changed = committedActiveId() != id;
    QJsonObject index = readIndex();
    index.insert(kProfActiveKey, id.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(id));
    if (!writeIndex(index)) {
        return false;
    }
    if (changed) {
        Q_EMIT committedActiveIdChanged(id);
    }
    return true;
}

// ── Query ─────────────────────────────────────────────────────────────────────

QString ProfileStore::activeProfileId() const
{
    return m_config.stagedActiveId ? m_config.stagedActiveId() : QString();
}

void ProfileStore::refresh()
{
    notifyProfilesChanged();
}

void ProfileStore::notifyProfilesChanged()
{
    m_signatureCache.clear();
    m_recordCache.reset();
    Q_EMIT profilesChanged();
}

void ProfileStore::depthFirstOrder(const QHash<QUuid, Record>& all, QList<QUuid>& orderOut,
                                   QHash<QUuid, int>& depthOut) const
{
    orderOut.clear();
    depthOut.clear();

    // Sibling order: index.json order first (for ids still present), then any
    // profiles not in the order (hand-placed / freshly imported), by name.
    QList<QUuid> flat;
    for (const QUuid& id : readOrder()) {
        if (all.contains(id) && !flat.contains(id)) {
            flat.append(id);
        }
    }
    QList<QUuid> leftovers;
    for (auto it = all.constBegin(); it != all.constEnd(); ++it) {
        if (!flat.contains(it.key())) {
            leftovers.append(it.key());
        }
    }
    std::sort(leftovers.begin(), leftovers.end(), [&](const QUuid& a, const QUuid& b) {
        return all.value(a).name.compare(all.value(b).name, Qt::CaseInsensitive) < 0;
    });
    flat.append(leftovers);

    // Children of each node, in sibling (flat) order. A profile whose parent is
    // null or missing is a root.
    const auto isRoot = [&](const QUuid& id) {
        const QUuid p = all.value(id).parent;
        return p.isNull() || !all.contains(p);
    };
    QHash<QUuid, QList<QUuid>> childrenOf;
    for (const QUuid& id : flat) {
        if (!isRoot(id)) {
            childrenOf[all.value(id).parent].append(id);
        }
    }

    // Depth-first walk from each root, cycle-guarded.
    QSet<QUuid> visited;
    std::function<void(const QUuid&, int)> visit = [&](const QUuid& id, int depth) {
        if (visited.contains(id)) {
            return;
        }
        visited.insert(id);
        orderOut.append(id);
        depthOut.insert(id, depth);
        for (const QUuid& child : childrenOf.value(id)) {
            visit(child, depth + 1);
        }
    };
    for (const QUuid& id : flat) {
        if (isRoot(id)) {
            visit(id, 0);
        }
    }
    // Any node not reached (part of a cycle) is appended at depth 0 so it stays
    // visible and editable.
    for (const QUuid& id : flat) {
        if (!visited.contains(id)) {
            visit(id, 0);
        }
    }
}

QString ProfileStore::profileSignature(const QUuid& id, const QHash<QUuid, Record>& all) const
{
    // Hash the RESOLVED cascade, not this profile's delta: two profiles that end
    // up at the same settings should carry the same signature. QJsonObject keys
    // serialize in sorted order, so the Compact form is a canonical encoding.
    //
    // Cached until the next mutation (notifyProfilesChanged clears): the
    // signature depends only on the profile files, and this runs per row on
    // every availableProfiles() call.
    if (const auto it = m_signatureCache.constFind(id); it != m_signatureCache.constEnd()) {
        return *it;
    }
    QByteArray payload = QJsonDocument(resolveConfig(id, all)).toJson(QJsonDocument::Compact);
    for (const PhosphorRules::Rule& rule : resolveRules(id, all)) {
        payload += QJsonDocument(rule.toJson()).toJson(QJsonDocument::Compact);
    }
    const QString signature = QString::fromLatin1(QCryptographicHash::hash(payload, QCryptographicHash::Sha1).toHex());
    m_signatureCache.insert(id, signature);
    return signature;
}

QVariantList ProfileStore::availableProfiles() const
{
    const QHash<QUuid, Record> all = loadAll();
    const QString stagedActive = activeProfileId();
    const bool activeModified = isActiveModified(all);

    QList<QUuid> ordered;
    QHash<QUuid, int> depth;
    depthFirstOrder(all, ordered, depth);

    QVariantList rows;
    for (const QUuid& id : ordered) {
        const Record& rec = all.value(id);
        const QString idStr = rec.id.toString();
        QVariantMap row;
        row.insert(QStringLiteral("id"), idStr);
        row.insert(QStringLiteral("name"), rec.name);
        row.insert(QStringLiteral("description"), rec.description);
        row.insert(QStringLiteral("parentId"), rec.parent.isNull() ? QString() : rec.parent.toString());
        row.insert(QStringLiteral("parentName"),
                   rec.parent.isNull() || !all.contains(rec.parent) ? QString() : all.value(rec.parent).name);
        row.insert(QStringLiteral("isRoot"), rec.parent.isNull() || !all.contains(rec.parent));
        row.insert(QStringLiteral("depth"), depth.value(id, 0));
        const bool active = idStr == stagedActive;
        row.insert(QStringLiteral("active"), active);
        row.insert(QStringLiteral("modified"), active && activeModified);
        row.insert(QStringLiteral("signature"), profileSignature(id, all));
        rows.append(row);
    }
    return rows;
}

bool ProfileStore::isActiveModified(const QHash<QUuid, Record>& all) const
{
    const QUuid uid(activeProfileId());
    if (uid.isNull() || !all.contains(uid)) {
        return false;
    }

    // Config: compare the profile's resolved blob to the live config, key by
    // key over the RESOLVED blob's keys. The resolved blob carries every
    // declared key EXCEPT the machine-scoped ones stripped by resolveConfig,
    // so a wholesale group compare would read a live GPU pin as a permanent
    // modification; comparing only the keys the blob carries tolerates the
    // machine-scoped extras while still catching every real divergence.
    //
    // Each value is compared through the schema's coercion
    // (configValuesEquivalent), not raw: a profile delta stores what was
    // captured, while the live blob is Store::exportToJson's validated read.
    // A raw compare made a profile captured before a clamp tightened read as
    // modified forever, since activating it stages the stale value and the
    // store clamps it straight back.
    //
    // A key the defaults blob does not declare is skipped: the config no
    // longer holds it (a retired setting a current-version profile file still
    // carries), so activating the profile cannot apply it, and the live blob,
    // which carries declared keys only, could never match it.
    if (m_config.currentConfig) {
        const QJsonObject resolved = resolveConfig(uid, all);
        const QJsonObject current = m_config.currentConfig();
        const QJsonObject defaults = m_config.defaultConfig ? m_config.defaultConfig() : QJsonObject();
        for (auto git = resolved.constBegin(); git != resolved.constEnd(); ++git) {
            if (!git.value().isObject()) {
                continue;
            }
            const QJsonObject resolvedGroup = git.value().toObject();
            const QJsonObject currentGroup = current.value(git.key()).toObject();
            const QJsonObject defaultGroup = defaults.value(git.key()).toObject();
            for (auto kit = resolvedGroup.constBegin(); kit != resolvedGroup.constEnd(); ++kit) {
                if (m_config.defaultConfig && !defaultGroup.contains(kit.key())) {
                    continue;
                }
                if (!configValuesEquivalent(git.key(), kit.key(), kit.value(), currentGroup.value(kit.key()))) {
                    return true;
                }
            }
        }
    }

    // Rules: compare resolved user rules to the live user rules, order-sensitive,
    // ignoring the renormalized priority (rulesSemanticallyEqual).
    if (m_config.currentUserRules) {
        const QList<PhosphorRules::Rule> resolved = resolveRules(uid, all);
        const QList<PhosphorRules::Rule> current = m_config.currentUserRules();
        if (resolved.size() != current.size()) {
            return true;
        }
        for (int i = 0; i < resolved.size(); ++i) {
            if (resolved[i].id != current[i].id || !rulesSemanticallyEqual(resolved[i], current[i])) {
                return true;
            }
        }
    }
    return false;
}

bool ProfileStore::updateProfileFromCurrent(const QString& id)
{
    QHash<QUuid, Record> all = loadAll();
    const QUuid uid(id);
    if (!all.contains(uid)) {
        return false;
    }
    Record rec = all.value(uid);
    const QUuid parent = rec.parent;

    // Recompute the config + rule delta from the current live settings, against
    // the same parent-resolved baseline createProfile uses.
    const QJsonObject parentResolved = parent.isNull() || !all.contains(parent)
        ? (m_config.defaultConfig ? m_config.defaultConfig() : QJsonObject())
        : resolveConfig(parent, all);
    const QJsonObject current = m_config.currentConfig ? m_config.currentConfig() : QJsonObject();
    rec.configDelta = diffConfig(current, parentResolved);

    if (m_config.currentUserRules) {
        const QList<PhosphorRules::Rule> parentRules =
            parent.isNull() || !all.contains(parent) ? QList<PhosphorRules::Rule>() : resolveRules(parent, all);
        computeRuleDelta(m_config.currentUserRules(), parentRules, rec);
    }

    if (!writeProfileRecord(rec)) {
        return false;
    }
    notifyProfilesChanged();
    return true;
}

// ── CRUD ──────────────────────────────────────────────────────────────────────

QString ProfileStore::createProfile(const QString& name, const QString& description, const QString& parentId)
{
    const QHash<QUuid, Record> all = loadAll();

    const QString finalName = uniqueName(name, all);
    if (finalName.isEmpty()) {
        Q_EMIT toastRequested(PlacementI18n::tr("Please enter a name for the profile."));
        return QString();
    }

    const QUuid parent(parentId); // null when empty
    if (!parent.isNull() && !all.contains(parent)) {
        qCWarning(lcConfig) << "ProfileStore::createProfile: unknown parent" << parentId;
        return QString();
    }

    Record rec;
    rec.id = QUuid::createUuid();
    rec.name = finalName;
    rec.description = description.trimmed();
    rec.parent = parent;
    // Capture the current live config as a delta against the parent's resolved
    // config (schema defaults for a root profile).
    const QJsonObject parentResolved = parent.isNull()
        ? (m_config.defaultConfig ? m_config.defaultConfig() : QJsonObject())
        : resolveConfig(parent, all);
    const QJsonObject current = m_config.currentConfig ? m_config.currentConfig() : QJsonObject();
    rec.configDelta = diffConfig(current, parentResolved);

    // Capture the current user rules as a delta against the parent-resolved set.
    if (m_config.currentUserRules) {
        const QList<PhosphorRules::Rule> parentRules =
            parent.isNull() ? QList<PhosphorRules::Rule>() : resolveRules(parent, all);
        computeRuleDelta(m_config.currentUserRules(), parentRules, rec);
    }

    if (!writeProfileRecord(rec)) {
        return QString();
    }
    appendToOrder(rec.id);

    // The new profile matches the current settings, so it becomes the staged
    // active one without staging any config change.
    if (m_config.setStagedActiveId) {
        m_config.setStagedActiveId(rec.id.toString());
    }
    notifyProfilesChanged();
    return rec.id.toString();
}

bool ProfileStore::renameProfile(const QString& id, const QString& newName, const QString& description)
{
    QHash<QUuid, Record> all = loadAll();
    const QUuid uid(id);
    if (!all.contains(uid)) {
        return false;
    }
    const QString finalName = uniqueName(newName, all, uid);
    if (finalName.isEmpty()) {
        Q_EMIT toastRequested(PlacementI18n::tr("Please enter a name for the profile."));
        return false;
    }
    // Create/duplicate/import auto-suffix silently, but a rename is the user
    // typing an exact target name; say so when it had to be adjusted.
    if (finalName != newName.trimmed()) {
        Q_EMIT toastRequested(PlacementI18n::tr("Another profile is named “%1”, so this one is now “%2”.")
                                  .arg(newName.trimmed(), finalName));
    }
    Record rec = all.value(uid);
    if (rec.name == finalName && rec.description == description.trimmed()) {
        return true; // no-op, like setParent's same-parent guard
    }
    rec.name = finalName;
    rec.description = description.trimmed();
    if (!writeProfileRecord(rec)) {
        return false;
    }
    notifyProfilesChanged();
    return true;
}

QString ProfileStore::duplicateProfile(const QString& id)
{
    const QHash<QUuid, Record> all = loadAll();
    const QUuid uid(id);
    if (!all.contains(uid)) {
        return QString();
    }
    Record rec = all.value(uid);
    rec.id = QUuid::createUuid();
    // ruleUpserts is copied verbatim, so the clone shares Rule::ids with the
    // original. Intentional: each profile resolves its own independent chain,
    // and the shared id is what lets the clone keep overriding the same parent
    // rule its source did.
    rec.name = uniqueName(PlacementI18n::tr("%1 (copy)").arg(rec.name), all);
    if (rec.name.isEmpty()) {
        return QString();
    }
    if (!writeProfileRecord(rec)) {
        return QString();
    }
    appendToOrder(rec.id);
    notifyProfilesChanged();
    return rec.id.toString();
}

bool ProfileStore::setParent(const QString& id, const QString& parentId)
{
    QHash<QUuid, Record> all = loadAll();
    const QUuid uid(id);
    const QUuid parent(parentId); // null → root
    if (!all.contains(uid)) {
        return false;
    }
    if (!parent.isNull() && !all.contains(parent)) {
        return false;
    }
    // Reject a cycle: the new parent must not be the profile itself or one of
    // its descendants.
    if (!parent.isNull() && isSelfOrAncestor(uid, parent, all)) {
        Q_EMIT toastRequested(
            PlacementI18n::tr("A profile cannot inherit from itself or from a profile that inherits from it."));
        return false;
    }

    Record rec = all.value(uid);
    if (rec.parent == parent) {
        return true; // no-op
    }
    // Re-flatten the delta so the RESOLVED config is unchanged after reparenting.
    const QJsonObject resolvedSelf = resolveConfig(uid, all);
    const QJsonObject newParentResolved = parent.isNull()
        ? (m_config.defaultConfig ? m_config.defaultConfig() : QJsonObject())
        : resolveConfig(parent, all);
    // Re-flatten rules the same way, keeping the resolved user rule set unchanged.
    const QList<PhosphorRules::Rule> resolvedRulesSelf = resolveRules(uid, all);
    const QList<PhosphorRules::Rule> newParentRules =
        parent.isNull() ? QList<PhosphorRules::Rule>() : resolveRules(parent, all);
    rec.parent = parent;
    rec.configDelta = diffConfig(resolvedSelf, newParentResolved);
    computeRuleDelta(resolvedRulesSelf, newParentRules, rec);
    if (!writeProfileRecord(rec)) {
        return false;
    }
    notifyProfilesChanged();
    return true;
}

QStringList ProfileStore::selfAndDescendantIds(const QString& id) const
{
    const QHash<QUuid, Record> all = loadAll();
    const QUuid uid(id);
    QStringList out;
    if (!all.contains(uid)) {
        return out;
    }
    // The same test setParent's cycle guard applies to a candidate parent, so
    // the picker and the refusal can never disagree about which ids are out.
    for (auto it = all.constBegin(); it != all.constEnd(); ++it) {
        if (isSelfOrAncestor(uid, it.key(), all)) {
            out.append(it.key().toString());
        }
    }
    return out;
}

bool ProfileStore::removeProfile(const QString& id)
{
    QHash<QUuid, Record> all = loadAll();
    const QUuid uid(id);
    if (!all.contains(uid)) {
        return false;
    }
    const QUuid grandparent = all.value(uid).parent;

    // Rebind each direct child to the deleted node's parent, re-flattening its
    // delta so its resolved config is unchanged. Compute every child's resolved
    // config against the CURRENT tree before mutating anything. The new
    // parent's resolution depends only on the grandparent, so it is computed
    // once, not per child.
    const QJsonObject newParentResolved = grandparent.isNull()
        ? (m_config.defaultConfig ? m_config.defaultConfig() : QJsonObject())
        : resolveConfig(grandparent, all);
    const QList<PhosphorRules::Rule> newParentRules =
        grandparent.isNull() ? QList<PhosphorRules::Rule>() : resolveRules(grandparent, all);
    for (auto it = all.constBegin(); it != all.constEnd(); ++it) {
        if (it.value().parent != uid) {
            continue;
        }
        const QUuid childId = it.key();
        const QJsonObject childResolved = resolveConfig(childId, all);
        const QList<PhosphorRules::Rule> childRules = resolveRules(childId, all);
        Record child = it.value();
        child.parent = grandparent;
        child.configDelta = diffConfig(childResolved, newParentResolved);
        computeRuleDelta(childRules, newParentRules, child);
        if (!writeProfileRecord(child)) {
            // Children rewritten so far ARE reparented on disk; announce the
            // partial state rather than leaving the view showing the old tree.
            notifyProfilesChanged();
            return false;
        }
    }

    const QString path = profileFilePath(uid);
    if (!path.isEmpty() && QFile::exists(path) && !QFile::remove(path)) {
        qCWarning(lcConfig) << "ProfileStore::removeProfile: could not delete" << path;
        Q_EMIT toastRequested(PlacementI18n::tr("Could not delete the profile."));
        // Children rewritten above ARE reparented on disk; announce the
        // partial state (same contract as the loop-failure branch) so the
        // record cache does not keep serving the pre-reparent tree.
        notifyProfilesChanged();
        return false;
    }
    removeFromOrder(uid);

    // Clear BOTH active pointers if they referenced the deleted profile. The
    // staged one drives the UI; the committed one lives in index.json, and left
    // dangling it would be re-adopted as the staged id on next launch (or on
    // Discard), pointing the page at a profile that no longer exists.
    // The two clears are separate notifications, so the controller passes
    // through a one-call transient where only one pointer is cleared and the
    // page reads dirty; the second clear lands synchronously right after, so
    // no UI frame ever observes it.
    if (m_config.stagedActiveId && m_config.setStagedActiveId && QUuid(m_config.stagedActiveId()) == uid) {
        m_config.setStagedActiveId(QString());
    }
    if (QUuid(committedActiveId()) == uid) {
        writeActiveId(QString());
    }
    notifyProfilesChanged();
    return true;
}

bool ProfileStore::activateProfile(const QString& id)
{
    const QHash<QUuid, Record> all = loadAll();
    const QUuid uid(id);
    if (!all.contains(uid)) {
        return false;
    }
    // Re-activating the clean active profile would stage nothing new but WOULD
    // renormalize rule priorities and dirty the Rules page. When the user has
    // edited away from it, activation is the "re-apply, discarding my edits"
    // action and must run.
    if (uid == QUuid(activeProfileId()) && !isActiveModified(all)) {
        return true;
    }
    // Resolve the full config and stage it into the settings store (uncommitted,
    // lights the Save footer). The controller's Save commits it. The store
    // refuses a blob from a mismatched schema version; abort the whole
    // activation then, or the rules and active pointer would flip while the
    // config silently stayed put.
    if (m_config.applyConfig && !m_config.applyConfig(resolveConfig(uid, all))) {
        Q_EMIT toastRequested(
            PlacementI18n::tr("Could not apply this profile. Its settings do not match this version."));
        return false;
    }
    // Stage the resolved user rules into the Rules page the same way.
    if (m_config.applyUserRules) {
        m_config.applyUserRules(resolveRules(uid, all));
    }
    if (m_config.setStagedActiveId) {
        m_config.setStagedActiveId(id);
    }
    notifyProfilesChanged();
    return true;
}

// ── Import / export ────────────────────────────────────────────────────────────

bool ProfileStore::exportProfile(const QString& id, const QString& destLocalPath)
{
    // Every other user-path boundary of the settings module funnels through this
    // before opening. FileUrl.toLocalFile yields an empty string for a non-local
    // save target, and the sanitizer rejects a relative or traversing one.
    const QString destPath = Utils::sanitizeIOPath(destLocalPath);
    if (destPath.isEmpty()) {
        Q_EMIT toastRequested(PlacementI18n::tr("Could not write to that location."));
        return false;
    }
    const QUuid uid(id);
    // Export the RECORD, not the raw file bytes: a pre-current profile is
    // migrated forward in memory by loadAll, and exporting the stale bytes
    // would hand out a file that stops being importable the moment a future
    // build raises the version floor. readProfileFile stripped every
    // machine-scoped key from the record's delta, so re-serializing keeps the
    // export free of them even for a hand-placed file that carried one.
    // An unparseable id or an unresolvable profiles folder finds no record
    // either. The toast matters: the Profiles page shows no failure banner of
    // its own, so a silent return would read as nothing happening.
    const QHash<QUuid, Record> all = loadAll();
    if (!all.contains(uid)) {
        Q_EMIT toastRequested(PlacementI18n::tr("Could not read that profile."));
        return false;
    }
    const QByteArray payload =
        QJsonDocument(recordToJson(all.value(uid), m_config.formatVersion)).toJson(QJsonDocument::Indented);
    QSaveFile dest(destPath);
    if (!(dest.open(QIODevice::WriteOnly | QIODevice::Truncate) && dest.write(payload) == payload.size()
          && dest.commit())) {
        Q_EMIT toastRequested(PlacementI18n::tr("Could not write to %1.").arg(destPath));
        return false;
    }
    // A save dialog closes on accept, so without this a successful export
    // leaves nothing on screen to say it happened.
    Q_EMIT toastRequested(PlacementI18n::tr("Exported the profile “%1”.").arg(all.value(uid).name));
    return true;
}

QString ProfileStore::importProfile(const QString& sourcePathOrUrl)
{
    // Every refusal below toasts its reason. The Profiles page relies on that
    // and shows no failure banner of its own, so a silent return here would
    // leave a failed import with no feedback at all. An empty argument is what
    // FileUrl.toLocalFile hands over for a file dialog pick that is not a local file.
    if (sourcePathOrUrl.isEmpty()) {
        Q_EMIT toastRequested(PlacementI18n::tr("That file is not a readable profile."));
        return QString();
    }
    // The drop zone hands over raw file:// URLs; the file dialog hands over
    // local paths. Accept both.
    QString sourcePath = sourcePathOrUrl;
    const QUrl url(sourcePathOrUrl);
    if (url.isLocalFile()) {
        sourcePath = url.toLocalFile();
    }
    sourcePath = Utils::sanitizeIOPath(sourcePath);
    if (sourcePath.isEmpty()) {
        Q_EMIT toastRequested(PlacementI18n::tr("That file is not a readable profile."));
        return QString();
    }

    Record rec;
    if (!readProfileFile(sourcePath, &rec)) {
        Q_EMIT toastRequested(PlacementI18n::tr("That file is not a readable profile."));
        return QString();
    }

    QHash<QUuid, Record> all = loadAll();
    // Always mint a FRESH id so an import never overwrites an existing profile.
    rec.id = QUuid::createUuid();
    // Drop a dangling parent reference (the parent is not in this install).
    if (!rec.parent.isNull() && !all.contains(rec.parent)) {
        rec.parent = QUuid();
    }
    QString desiredName = rec.name;
    if (desiredName.trimmed().isEmpty()) {
        desiredName = QFileInfo(sourcePath).completeBaseName();
    }
    rec.name = uniqueName(desiredName, all);
    if (rec.name.isEmpty()) {
        rec.name = uniqueName(PlacementI18n::tr("Imported profile"), all);
    }
    if (rec.name.isEmpty()) {
        Q_EMIT toastRequested(PlacementI18n::tr("Could not find a free name for the imported profile."));
        return QString();
    }
    // writeProfileRecord toasts its own failure.
    if (!writeProfileRecord(rec)) {
        return QString();
    }
    appendToOrder(rec.id);
    notifyProfilesChanged();
    return rec.id.toString();
}

void ProfileStore::openProfilesDirectory()
{
    const QString dir = profilesDirectory();
    if (dir.isEmpty() || !QDir().mkpath(dir)) {
        qCWarning(lcConfig) << "ProfileStore::openProfilesDirectory: cannot create" << dir;
        Q_EMIT toastRequested(PlacementI18n::tr("Could not create the profiles folder."));
        return;
    }
    if (!QDesktopServices::openUrl(QUrl::fromLocalFile(dir))) {
        qCWarning(lcConfig) << "ProfileStore::openProfilesDirectory: no handler for" << dir;
        Q_EMIT toastRequested(PlacementI18n::tr("Could not open the profiles folder."));
    }
}

} // namespace PhosphorPlacementSettings
