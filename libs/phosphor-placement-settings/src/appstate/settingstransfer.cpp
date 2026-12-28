// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The export and import of the whole config: the JSON dump and restore, the
// conversion of an earlier format by the host, the schema-version and
// rule-store checks, and the backup and its restore.

#include "settingstransfer.h"

#include "config/jsongrouppath.h"
#include "placementi18n.h"
#include "utils/animationfileutils.h"

#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/ConfigMigrationHost.h>
#include <PhosphorEngineRuntime/Logging.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/Utils.h>
#include <PhosphorFsLoader/FileLock.h>
#include <PhosphorFsLoader/SettingsFile.h>
#include <PhosphorRules/RuleSet.h>

#include <cmath>
#include <limits>
#include <optional>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

namespace PhosphorPlacementSettings {
namespace {

/// Whether this build can migrate an imported settings document forward to
/// the current schema.
///
/// The migration of the host cannot answer this alone. A document stamped
/// above the current version reads as every moved key absent, load() takes
/// the defaults, and the first Save stamps this version over the user's
/// settings, with the backup of the import already removed.
///
/// An absent version stamp can be migrated: that is a config from before the
/// stamp, which the migration exists to lift. A stamp that is present but is
/// not a whole number from 0 to INT_MAX is neither. The schema of such a document is unknown, and a
/// migration from version 1 would rewrite each group that is already current.
enum class BlobSchema {
    Upgradable, ///< At or below the current schema, or with no stamp.
    Newer, ///< Stamped above the current schema. It cannot be migrated down.
    Unreadable, ///< A stamp that is not a whole number from 0 to INT_MAX. The schema is unknown.
};

BlobSchema importedBlobSchema(const QJsonObject& root, int schemaVersion)
{
    const QJsonValue version = root.value(ConfigDefaults::versionKey());
    if (version.isUndefined()) {
        return BlobSchema::Upgradable;
    }
    if (!version.isDouble()) {
        return BlobSchema::Unreadable;
    }
    // A stamp is a whole number. toInt() reads 0 for a fraction and for a
    // number out of the int range, which would make such a file look old.
    const double stamp = version.toDouble();
    if (stamp != std::trunc(stamp) || stamp < 0 || stamp > std::numeric_limits<int>::max()) {
        return BlobSchema::Unreadable;
    }
    return version.toInt() <= schemaVersion ? BlobSchema::Upgradable : BlobSchema::Newer;
}

/// The version of an imported document for the rule-store check. A document
/// with no stamp, and a file in an earlier format, count as version 1.
int importedVersion(const QJsonObject& root)
{
    const QJsonValue version = root.value(ConfigDefaults::versionKey());
    return version.isDouble() ? version.toInt() : 1;
}

/// Whether a document of @p version is older than the rule store, so that
/// its migration would drop what it holds for the rule store
/// (ConfigMigrationHost::oldestImportOverRules).
bool olderThanRuleStore(int version, bool allowHostMigration)
{
    if (!allowHostMigration) {
        return false;
    }
    const int oldest = configMigrationHost().oldestImportOverRules;
    return oldest > 0 && version < oldest;
}

/// Whether the rule store at @p rulesPath holds rules. See the refusal in
/// importAll for why an older document over such a store loses data.
bool haveValidRuleStore(const QString& rulesPath)
{
    // Not empty, not only parseable: an empty store has nothing that an
    // import could drop, and a refusal over it would send the user to a new
    // profile for no reason.
    const auto rules = PhosphorRules::RuleSet::loadFromFile(rulesPath);
    return rules.has_value() && rules->count() > 0;
}

/// The rule store takes nothing from a larger file.
constexpr qint64 MAX_RULE_STORE_BYTES = 8 * 1024 * 1024;

/// Why the rule store at @p rulesPath does not load. Empty when it does, or when there is none.
std::optional<PhosphorFsLoader::SettingsFileMistake> ruleStoreMistake(const QString& rulesPath)
{
    if (!QFile::exists(rulesPath)) {
        return std::nullopt;
    }
    // As the store, which checks the size before the content.
    if (QFileInfo(rulesPath).size() > MAX_RULE_STORE_BYTES) {
        return PhosphorFsLoader::SettingsFileMistake{.reason = PlacementI18n::tr("the file is too large")};
    }
    const auto document = PhosphorFsLoader::readSettingsFile(rulesPath);
    if (!document) {
        return document.error();
    }
    // A wrong rule stops no load, so only the mistakes of the document count. loadFromFile() is not enough: it takes a
    // "rules" that is no list as an empty one, but the rule store refuses it.
    QJsonObject head = *document;
    if (head.value(QLatin1String("rules")).isArray()) {
        head.insert(QStringLiteral("rules"), QJsonArray());
    }
    const QStringList mistakes = PhosphorRules::RuleSet::mistakes(head);
    if (!mistakes.isEmpty()) {
        return PhosphorFsLoader::SettingsFileMistake{.reason = mistakes.constFirst()};
    }
    if (!PhosphorRules::RuleSet::loadFromFile(rulesPath)) {
        return PhosphorFsLoader::SettingsFileMistake{.reason = PlacementI18n::tr("the file cannot be read")};
    }
    return std::nullopt;
}

/// The canonical identity of @p info, to compare two files.
///
/// canonicalFilePath() is empty for a file that does not exist yet, which on
/// a new profile is the live config path, and two empty strings compare
/// equal. The canonical parent directory with the file name answers that
/// case, and also catches `<link-to-config-dir>/config.json`. The cleaned
/// path is the last resort, for when the parent is missing too.
QString canonicalIdentity(const QFileInfo& info)
{
    if (info.exists()) {
        return info.canonicalFilePath();
    }
    const QString parentCanonical = info.dir().canonicalPath();
    if (parentCanonical.isEmpty()) {
        return QDir::cleanPath(info.filePath());
    }
    return parentCanonical + QLatin1Char('/') + info.fileName();
}

/// @p bytes without a leading UTF-8 BOM. The JSON parser of Qt treats a BOM
/// as a syntax error, so every byte array that goes to
/// QJsonDocument::fromJson comes through here first. The sniff of the head
/// and the parse of the whole file share it, so they agree on where the
/// content starts.
QByteArray withoutUtf8Bom(const QByteArray& bytes)
{
    static const QByteArray kUtf8Bom("\xEF\xBB\xBF", 3);
    return bytes.startsWith(kUtf8Bom) ? bytes.mid(kUtf8Bom.size()) : bytes;
}

/// The config document at @p path as an object, or an empty object when the
/// file is missing, cannot be read or is not a JSON object.
QJsonObject readConfigDocument(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    const QJsonDocument doc = QJsonDocument::fromJson(withoutUtf8Bom(file.readAll()));
    return doc.isObject() ? doc.object() : QJsonObject();
}

/// Every (group, key) that Settings::isMachineScopedKey names, from the
/// document of the schema defaults (`{group: {key: value}}`, every declared
/// key), so that the predicate stays the one source of the set.
Settings::ConfigKeyList machineScopedConfigKeys(const QJsonObject& defaultsBlob)
{
    Settings::ConfigKeyList keys;
    for (auto groupIt = defaultsBlob.constBegin(); groupIt != defaultsBlob.constEnd(); ++groupIt) {
        if (!groupIt.value().isObject()) {
            continue;
        }
        const QJsonObject group = groupIt.value().toObject();
        for (auto keyIt = group.constBegin(); keyIt != group.constEnd(); ++keyIt) {
            if (Settings::isMachineScopedKey(groupIt.key(), keyIt.key())) {
                keys.append({groupIt.key(), keyIt.key()});
            }
        }
    }
    return keys;
}

/// Give the imported config file at @p path this machine's own values of the
/// machine-scoped @p keys. The values of the imported document are dropped,
/// and those of @p liveRoot (the config before the import, in the same nested
/// shape) are carried over. A key that is absent there stays absent, so its
/// default applies. An import then neither grants nor withdraws a consent of
/// this machine. Returns false when the file cannot be read or written.
bool carryMachineScopedKeys(const QString& path, const QJsonObject& liveRoot, const Settings::ConfigKeyList& keys)
{
    const auto lock = PhosphorFsLoader::FileLock::acquire(path);
    if (!lock.isLocked()) {
        return false;
    }
    QFile in(path);
    if (!in.open(QIODevice::ReadOnly)) {
        return false;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(in.readAll());
    in.close();
    if (!doc.isObject()) {
        return false;
    }
    QJsonObject root = doc.object();
    bool changed = false;
    for (const Settings::ConfigKey& groupKey : keys) {
        const QString& group = groupKey.first;
        const QString& key = groupKey.second;
        const QJsonValue live = groupObjectAtPath(liveRoot, group).value(key);
        QJsonObject importedGroup = groupObjectAtPath(root, group);
        if (importedGroup.value(key) == live) {
            continue;
        }
        if (live.isUndefined()) {
            importedGroup.remove(key);
        } else {
            importedGroup.insert(key, live);
        }
        const QStringList segments = group.split(QLatin1Char('.'), Qt::SkipEmptyParts);
        if (importedGroup.isEmpty()) {
            removeGroupAtSegments(root, segments);
        } else {
            setGroupAtSegments(root, segments, importedGroup);
        }
        changed = true;
    }
    if (!changed) {
        return true;
    }
    QSaveFile out(path);
    const QByteArray bytes = QJsonDocument(root).toJson(QJsonDocument::Indented);
    return out.open(QIODevice::WriteOnly) && out.write(bytes) == bytes.size() && out.commit();
}

/// Validate an embedded `quickLayouts` value from an imported settings file.
/// Must be a JSON object whose optional `snapping`, `autotile`, and `scrolling`
/// entries are JSON objects mapping slot-number keys ("1".."9") to string
/// layout IDs.
bool isValidImportedQuickLayouts(const QJsonValue& value)
{
    if (!value.isObject()) {
        return false;
    }
    const QJsonObject root = value.toObject();
    static constexpr QLatin1String modeKeys[] = {
        QLatin1String("snapping"),
        QLatin1String("autotile"),
        QLatin1String("scrolling"),
    };
    for (const QLatin1String modeKey : modeKeys) {
        if (!root.contains(modeKey)) {
            continue;
        }
        const QJsonValue modeVal = root.value(modeKey);
        if (!modeVal.isObject()) {
            return false;
        }
        const QJsonObject slotsObj = modeVal.toObject();
        for (auto it = slotsObj.constBegin(); it != slotsObj.constEnd(); ++it) {
            bool slotOk = false;
            const int slot = it.key().toInt(&slotOk);
            if (!slotOk || slot < 1 || slot > 9 || !it.value().isString()) {
                return false;
            }
        }
    }
    return true;
}

/// The words of the refusal of an import that is older than the rule store.
QString olderThanRulesReason()
{
    return PlacementI18n::tr(
        "That settings file is older than the window rules this profile already has, and "
        "importing it would drop them. Set up a new settings profile and import it there. "
        "Your window rules and quick layout slots are not part of an export, so copy them "
        "over by hand afterwards.");
}

} // namespace

SettingsTransfer::SettingsTransfer(Settings& settings, QObject* parent)
    : QObject(parent)
    , m_settings(settings)
{
}

/// Write the whole settings store to @p filePath.
///
/// The export holds the config file only. It does not hold the rule store,
/// with every window rule, or the quick layout slots. The daemon owns both,
/// and an export that carried them would need an import that merges two rule
/// sets, which nothing here can do. The words of the refusal in importAll say
/// the same to the user. "Set up a new profile and import there" is honest
/// advice only when the user knows that the rules and the quick slots do not
/// travel with the file.
bool SettingsTransfer::exportAll(const QString& filePath)
{
    // FileUrl.toLocalFile gives an empty string for a URL that is not a
    // local file, so a remote destination comes here as an empty path.
    if (filePath.isEmpty()) {
        Q_EMIT failed(PlacementI18n::tr("Settings can only be exported to a local file."));
        return false;
    }
    // The same check as the import and export of a layout. A path with `..`
    // segments, an embedded NUL or a leading `~` is refused.
    const QString safeFilePath = Utils::sanitizeIOPath(filePath);
    if (safeFilePath.isEmpty()) {
        qCWarning(lcCore) << "exportAll: refusing unsafe path" << filePath;
        Q_EMIT failed(PlacementI18n::tr("That export path is not allowed."));
        return false;
    }
    // The file of the config backend of the store, which a host can open in
    // a folder other than the default one.
    const QString configPath = m_settings.configFilePath();
    // An export onto the live config is refused. It would write the current
    // settings into the file that the app uses, which is a Save of the
    // pending edits, and that file would then differ from the baseline that a
    // Discard of a page goes back to. The file picker can reach the config
    // folder. canonicalIdentity resolves a file that is not on disk yet
    // through its parent, so a link, a `.` segment or the unwritten config of
    // a new profile compare correctly.
    if (canonicalIdentity(QFileInfo(safeFilePath)) == canonicalIdentity(QFileInfo(configPath))) {
        qCWarning(lcCore) << "exportAll: destination is the live config file, refusing" << safeFilePath;
        Q_EMIT failed(PlacementI18n::tr("That is the settings file this app is using. Export to a different file."));
        return false;
    }
    // Write the current settings to the destination. A Save first would
    // write the unsaved edits to the live file and move the baseline, so
    // that a later Discard of a page has nothing to go back to. exportTo
    // writes the same values (the setters keep the in-memory root of the
    // backend current) without the live file or the baseline. It writes
    // atomically, so a failed export leaves the destination as it was.
    if (!m_settings.exportTo(safeFilePath)) {
        // exportTo writes nothing while the config file cannot be read, even
        // after a second look. The store then holds a stand-in, and its
        // export would be a file of defaults or of an old state that looks
        // valid. That is another fault than a destination that cannot be
        // written.
        if (m_settings.configUnreadable()) {
            qCWarning(lcCore) << "exportAll: config file unreadable, nothing exported:" << m_settings.configFilePath();
            if (m_settings.configWaitsForConversion()) {
                Q_EMIT failed(PlacementI18n::tr(
                    "Your old settings could not be converted yet. Log out and log in again to try again."));
                return false;
            }
            Q_EMIT failed(PlacementI18n::tr("Nothing was exported because %1 cannot be read. Repair that file, then "
                                            "try again.")
                              .arg(m_settings.configFilePath()));
            return false;
        }
        qCWarning(lcCore) << "Failed to export settings to:" << safeFilePath;
        Q_EMIT failed(PlacementI18n::tr("Could not write the export. Check that the folder is writable."));
        return false;
    }
    return true;
}

bool SettingsTransfer::importAll(const QString& filePath)
{
    // As for the export, an empty path is a URL that is not a local file,
    // which a user can pick.
    if (filePath.isEmpty()) {
        Q_EMIT failed(PlacementI18n::tr("Settings can only be imported from a local file."));
        return false;
    }
    // A refused path and a missing file are the same false to a caller, but
    // other words to a user, and the log keeps them apart too.
    const QString safeFilePath = Utils::sanitizeIOPath(filePath);
    if (safeFilePath.isEmpty()) {
        qCWarning(lcCore) << "importAll: refusing unsafe path" << filePath;
        Q_EMIT failed(PlacementI18n::tr("That file path is not allowed."));
        return false;
    }
    // isFile, not exists: a folder, a FIFO or a device node pass exists(), and
    // the reads below run on the GUI thread, where a FIFO would block the
    // window. The size limit is the one of every other file reader of the
    // module. An export is a few kilobytes, and the copy of the parse has no
    // limit without it.
    const QFileInfo importInfo(safeFilePath);
    if (!importInfo.isFile()) {
        qCWarning(lcCore) << "importAll: not a regular file" << filePath;
        Q_EMIT failed(PlacementI18n::tr("That settings file is no longer there."));
        return false;
    }
    if (importInfo.size() > animfileutil::kMaxJsonFileBytes) {
        qCWarning(lcCore) << "importAll: refusing" << importInfo.size() << "bytes from" << filePath;
        Q_EMIT failed(PlacementI18n::tr("That file is too large to be a settings file."));
        return false;
    }

    // The file of the config backend of the store, and the rule store beside
    // it. A host can open its config file in a folder other than the default
    // one, so neither comes from ConfigDefaults.
    const QString configPath = m_settings.configFilePath();
    const QString rulesPath = ConfigDefaults::rulesFilePathBeside(configPath);

    // An import of the live config onto itself changes nothing. The backup,
    // the write and the reload below would only do work for nothing, and a
    // file in an earlier format would be removed before its conversion reads
    // it. Refuse it before anything happens. The comparison is the one of the
    // export, so a source reached through a linked config folder is caught
    // too.
    if (canonicalIdentity(QFileInfo(safeFilePath)) == canonicalIdentity(QFileInfo(configPath))) {
        qCWarning(lcCore) << "importAll: source is the live config file, refusing" << safeFilePath;
        Q_EMIT failed(
            PlacementI18n::tr("Those are the settings this app is already using. Pick a different file to import."));
        return false;
    }

    // Whether the file is in an earlier format of the host, which is not
    // JSON. The host converts such a file (convertLegacyConfig).
    bool isLegacy = false;
    {
        QFile f(safeFilePath);
        if (f.open(QIODevice::ReadOnly | QIODevice::Text)) {
            // Enough bytes to find the first character that is not white
            // space. A config file starts with '{'.
            QByteArray head = f.peek(256);
            // A UTF-16 or UTF-32 file is not JSON of this format and not an
            // earlier format either. Taken as an earlier format, its
            // conversion would damage data, so refuse it here.
            const auto byte = [&head](int i) {
                return static_cast<unsigned char>(head.at(i));
            };
            if (head.size() >= 4 && byte(0) == 0x00 && byte(1) == 0x00 && byte(2) == 0xFE && byte(3) == 0xFF) {
                qCWarning(lcCore) << "Import file has UTF-32 BE BOM, refusing:" << filePath;
                Q_EMIT failed(PlacementI18n::tr("That is not a settings file this app can read."));
                return false;
            }
            if (head.size() >= 4 && byte(0) == 0xFF && byte(1) == 0xFE && byte(2) == 0x00 && byte(3) == 0x00) {
                qCWarning(lcCore) << "Import file has UTF-32 LE BOM, refusing:" << filePath;
                Q_EMIT failed(PlacementI18n::tr("That is not a settings file this app can read."));
                return false;
            }
            if (head.size() >= 2 && ((byte(0) == 0xFE && byte(1) == 0xFF) || (byte(0) == 0xFF && byte(1) == 0xFE))) {
                qCWarning(lcCore) << "Import file has UTF-16 BOM, refusing:" << filePath;
                Q_EMIT failed(PlacementI18n::tr("That is not a settings file this app can read."));
                return false;
            }
            // Skip a UTF-8 BOM. trimmed() strips only ASCII white space.
            head = withoutUtf8Bom(head.trimmed()).trimmed();
            // A leading '[' can start a group header of an earlier format,
            // and also a JSON array. The array is valid JSON but never a
            // settings file, because the config root is an object. Parse the
            // whole file to tell them apart. Valid JSON is refused with the
            // correct words, and a parse failure is a group header.
            if (!head.isEmpty() && head.at(0) == '[') {
                // Parse the body as `head` was normalized. peek() left the
                // read position at 0, so readAll() reads the BOM again, and
                // the parser refuses a leading BOM.
                if (!QJsonDocument::fromJson(withoutUtf8Bom(f.readAll().trimmed())).isNull()) {
                    qCWarning(lcCore) << "Import file is a JSON array, not a settings object, refusing:" << filePath;
                    Q_EMIT failed(PlacementI18n::tr("That is not a settings file this app can read."));
                    return false;
                }
            }
            isLegacy = !head.isEmpty() && head.at(0) != '{';
        }
    }
    const int targetSchemaVersion = m_settings.configSchemaVersion();
    const bool allowHostMigration = m_settings.usesConfigMigrationHost();
    const bool canConvertLegacy = allowHostMigration && configMigrationHost().convertLegacyConfig != nullptr;
    const bool canMigrateImported = allowHostMigration && configMigrationHost().migrateImportedConfig != nullptr;

    if (isLegacy && !canConvertLegacy) {
        // The host has no earlier format, so the file is not a settings
        // file. Refuse it before the backup.
        qCWarning(lcCore) << "Import file is not JSON and the host converts no earlier format, refusing:" << filePath;
        Q_EMIT failed(PlacementI18n::tr("That is not a settings file this app can read."));
        return false;
    }

    // The migration of the host moves data into the rule store. It must not replace one that does not load, and an
    // empty file counts as one too: the daemon can still run with the rules that it held. Refuse before anything
    // changes, and name the file that the user must repair.
    if (canMigrateImported || isLegacy) {
        if (const auto mistake = ruleStoreMistake(rulesPath)) {
            qCWarning(lcCore) << "importAll: the rule store does not load, refusing:" << rulesPath;
            Q_EMIT failed(PhosphorFsLoader::settingsFileMessage(rulesPath, *mistake,
                                                                PhosphorFsLoader::SettingsFallback::Current));
            return false;
        }
    }

    // Whether this profile had settings before the import. A new profile has
    // nothing to back up, so a later failure has no backup to restore, and
    // what this import wrote would stay as the live config. The failure path
    // below uses this to remove it.
    const bool hadExistingConfig = QFile::exists(configPath);
    // The config of this machine, read before anything writes over it. The
    // machine-scoped keys are carried over from it once the imported
    // document is in place (carryMachineScopedKeys). A config that is
    // missing or cannot be read gives an empty object, so those keys take
    // their defaults, which grant nothing.
    const QJsonObject preImportRoot = readConfigDocument(configPath);

    // Back up the current config.
    const QString backupPath = configPath + QStringLiteral(".bak");
    // An old backup that cannot be removed stops the import. The copy below
    // is skipped on a new profile, so the failure path would take that
    // leftover for the backup of this import, and rename it over the config:
    // the settings of an earlier profile would become the settings of this
    // one.
    if (QFile::exists(backupPath) && !QFile::remove(backupPath)) {
        qCWarning(lcCore) << "importAll: could not remove the stale backup at" << backupPath;
        Q_EMIT failed(
            PlacementI18n::tr("An old backup at %1 is in the way and could not be removed, so nothing was imported.")
                .arg(backupPath));
        return false;
    }
    if (QFile::exists(configPath) && !QFile::copy(configPath, backupPath)) {
        qCWarning(lcCore) << "Failed to backup config to:" << backupPath;
        Q_EMIT failed(PlacementI18n::tr("Could not back up your current settings, so nothing was imported."));
        return false;
    }

    bool ok = false;
    // Whether a branch below wrote the config file. A refusal before the
    // write leaves the live config as it was, and the restore below must not
    // remove and rename a file that nothing changed. That round trip would
    // leave a moment where the config exists only as the backup.
    bool configWritten = false;
    std::optional<QJsonObject> importedQuickLayouts;
    if (isLegacy) {
        // A file in an earlier format converts to version 1, so it is older
        // than every rule store, with the loss of data that the JSON branch
        // below explains. Refuse it for the same reason, with the same words.
        if (olderThanRuleStore(1, allowHostMigration) && haveValidRuleStore(rulesPath)) {
            qCWarning(lcCore) << "importAll: refusing an import in an earlier format over an existing rule store:"
                              << safeFilePath;
            Q_EMIT failed(olderThanRulesReason());
            ok = false;
        } else {
            if (QFile::exists(configPath)) {
                QFile::remove(configPath);
            }
            configWritten = true;
            ok = convertLegacyHostConfig(safeFilePath, configPath);
            if (!ok) {
                qCWarning(lcCore) << "Failed to convert the import file in an earlier format:" << safeFilePath;
                Q_EMIT failed(PlacementI18n::tr("Could not read that older settings file."));
            }
        }
    } else {
        // Check the JSON before it replaces the current config.
        QFile importFile(safeFilePath);
        if (!importFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
            qCWarning(lcCore) << "Failed to open import file:" << safeFilePath;
            Q_EMIT failed(PlacementI18n::tr("Could not read that settings file."));
            ok = false;
        } else {
            QJsonParseError parseErr;
            // Strip a leading UTF-8 BOM, as the sniff of the head above did.
            // These bytes are what goes to the config below, so the file that
            // the app then loads parses too.
            const QByteArray importBytes = withoutUtf8Bom(importFile.readAll());
            const QJsonDocument importDoc = QJsonDocument::fromJson(importBytes, &parseErr);
            if (parseErr.error != QJsonParseError::NoError || !importDoc.isObject()) {
                qCWarning(lcCore) << "Invalid JSON in import file:" << safeFilePath << parseErr.errorString();
                Q_EMIT failed(PlacementI18n::tr("That is not a settings file this app can read."));
                ok = false;
            } else if (importedBlobSchema(importDoc.object(), targetSchemaVersion) == BlobSchema::Newer) {
                // A document newer than this build cannot be migrated down.
                // Checked before anything is written: on a new profile there
                // is no backup, so a refusal after the write would leave the
                // newer document as the live config.
                qCWarning(lcCore) << "Imported settings are from a newer schema:" << safeFilePath;
                Q_EMIT failed(PlacementI18n::tr("That settings file is from a newer version of this app."));
                ok = false;
            } else if (importedBlobSchema(importDoc.object(), targetSchemaVersion) == BlobSchema::Unreadable) {
                // Other words than for a newer schema, because it is another
                // fault: the file can be a current settings file with a
                // damaged stamp. A guess of version 1 would run the whole
                // migration over a current document and destroy it.
                qCWarning(lcCore) << "Imported settings carry an unreadable version stamp:" << safeFilePath;
                Q_EMIT failed(PlacementI18n::tr("That settings file does not say which version of this app wrote it."));
                ok = false;
            } else if (importedVersion(importDoc.object()) < targetSchemaVersion && !canMigrateImported) {
                // An older document needs the host's migration, and this host
                // gives none. migrateImportedHostConfig would then report
                // success with the file unchanged. The document would read as
                // every moved key absent, and the first Save would stamp the
                // current version over the defaults. Refuse it before the
                // write, as for a newer document. A document with no stamp
                // counts as version 1.
                qCWarning(lcCore) << "Imported settings are from an older schema and the host migrates no import:"
                                  << safeFilePath;
                Q_EMIT failed(PlacementI18n::tr(
                    "That settings file is from an older version of this app, which this version cannot upgrade."));
                ok = false;
            } else if (olderThanRuleStore(importedVersion(importDoc.object()), allowHostMigration)
                       && haveValidRuleStore(rulesPath)) {
                // A document older than the rule store still holds data that
                // its migration moves into a new rule store. With a rule store
                // on disk, the migration keeps that store and drops the data,
                // and reports success. There is no merge of two rule sets, so
                // refuse, and point the user at a new profile, where the
                // migration builds the rule store.
                qCWarning(lcCore) << "importAll: refusing a document older than the rule store over an existing one:"
                                  << safeFilePath;
                Q_EMIT failed(olderThanRulesReason());
                ok = false;
            } else {
                // Validate and extract any embedded quickLayouts object before
                // writing anything to disk.
                QJsonObject configObj = importDoc.object();
                bool quickValid = true;
                if (configObj.contains(QLatin1String("quickLayouts"))) {
                    const QJsonValue quickVal = configObj.value(QLatin1String("quickLayouts"));
                    if (!isValidImportedQuickLayouts(quickVal)) {
                        qCWarning(lcCore) << "importAll: malformed quickLayouts section in" << safeFilePath;
                        Q_EMIT failed(PlacementI18n::tr("That is not a settings file this app can read."));
                        quickValid = false;
                        ok = false;
                    } else {
                        importedQuickLayouts = quickVal.toObject();
                        configObj.remove(QLatin1String("quickLayouts"));
                    }
                }
                if (quickValid) {
                    const QByteArray configPayload =
                        importedQuickLayouts ? QJsonDocument(configObj).toJson(QJsonDocument::Indented) : importBytes;

                    configWritten = true;
                    {
                        const auto lock = PhosphorFsLoader::FileLock::acquire(configPath);
                        if (!lock.isLocked()) {
                            ok = false;
                        } else {
                            QSaveFile out(configPath);
                            ok = out.open(QIODevice::WriteOnly)
                                && out.write(configPayload) == static_cast<qint64>(configPayload.size())
                                && out.commit();
                        }
                    }
                    if (!ok) {
                        qCWarning(lcCore) << "Failed to import settings from:" << safeFilePath;
                        // Says what failed, not what the restore below does. The
                        // restore runs after this and can fail too.
                        Q_EMIT failed(PlacementI18n::tr("Could not replace your settings with that file."));
                    } else if (canMigrateImported && !migrateImportedHostConfig(configPath)) {
                        // An imported document can be of any older version, and
                        // the migration at the start of the host has already run,
                        // so nothing else migrates it. A document that is not
                        // migrated reads as every moved key absent, and the first
                        // Save stamps the current version over the defaults.
                        //
                        // The document is parsed, an object and of a known version
                        // by now, so this branch is a write failure of the host's
                        // migration (a full disk, a read-only config folder),
                        // which the words name.
                        qCWarning(lcCore) << "Imported settings could not be migrated:" << safeFilePath;
                        Q_EMIT failed(
                            PlacementI18n::tr("Your settings file was read but the upgrade could not be saved."));
                        ok = false;
                    }
                }
            }
        }
    }

    // Whichever branch wrote the file, the document on disk is the sender's,
    // migrated to this schema. Its machine-scoped keys belong to the sender's
    // machine (Settings::isMachineScopedKey). Replace them with the values of
    // this machine before writing quicklayouts.json or letting anything read
    // the file. A failure here leaves quicklayouts.json untouched and restores
    // the config backup below.
    if (ok && configWritten
        && !carryMachineScopedKeys(configPath, preImportRoot,
                                   machineScopedConfigKeys(m_settings.defaultConfigJson()))) {
        qCWarning(lcCore) << "importAll: could not keep this machine's own values of the machine-scoped keys in"
                          << configPath;
        Q_EMIT failed(PlacementI18n::tr("Could not replace your settings with that file."));
        ok = false;
    }

    // Write embedded quickLayouts last, only after config.json, migration, and
    // carryMachineScopedKeys all succeeded. QSaveFile keeps any existing
    // quicklayouts.json intact if this write fails, and config.json rolls back
    // from backupPath below.
    if (ok && importedQuickLayouts) {
        const QString quickLayoutsPath = QFileInfo(configPath).absolutePath() + QStringLiteral("/quicklayouts.json");
        const auto quickLock = PhosphorFsLoader::FileLock::acquire(quickLayoutsPath);
        const QByteArray quickPayload = QJsonDocument(*importedQuickLayouts).toJson(QJsonDocument::Indented);
        bool quickOk = false;
        if (quickLock.isLocked()) {
            QSaveFile quickOut(quickLayoutsPath);
            quickOk = quickOut.open(QIODevice::WriteOnly)
                && quickOut.write(quickPayload) == static_cast<qint64>(quickPayload.size()) && quickOut.commit();
        }
        if (!quickOk) {
            qCWarning(lcCore) << "importAll: failed to write imported quick layouts to" << quickLayoutsPath;
            Q_EMIT failed(PlacementI18n::tr("Could not replace your settings with that file."));
            ok = false;
        }
    }

    if (!ok && !configWritten) {
        // A refusal that wrote nothing changed nothing. The live config is as
        // it was, so remove the copy of the backup and stop.
        QFile::remove(backupPath);
    } else if (!ok) {
        // Restore the backup. QFile::rename does not overwrite an existing
        // destination, so remove the config first. Between the two calls the
        // config does not exist for a moment, which is better than a rename
        // that fails without a word.
        if (QFile::exists(backupPath)) {
            // Both branches leave the user without their settings, which the
            // failure above does not say: it says that the import failed,
            // not that the restore failed too and the backup is the only
            // copy. Name the file, because a restore by hand is the one
            // action left.
            if (QFile::exists(configPath) && !QFile::remove(configPath)) {
                qCWarning(lcCore) << "Failed to remove configPath before restore. Backup remains at:" << backupPath;
                Q_EMIT failed(
                    PlacementI18n::tr("Your settings could not be put back. A copy is saved at %1.").arg(backupPath));
            } else if (!QFile::rename(backupPath, configPath)) {
                qCWarning(lcCore) << "Failed to restore config from backup after failed import. Backup remains at:"
                                  << backupPath;
                Q_EMIT failed(
                    PlacementI18n::tr("Your settings could not be put back. A copy is saved at %1.").arg(backupPath));
            }
        } else if (!hadExistingConfig && QFile::exists(configPath)) {
            // A new profile has no backup, so the config holds only what this
            // failed import wrote. Kept, a document that the import refused
            // would become the live settings. Remove it, and the next start
            // writes the defaults.
            if (!QFile::remove(configPath)) {
                qCWarning(lcCore) << "Failed to remove the refused import left at:" << configPath;
            }
        }
    } else {
        // Remove the backup after a success. The daemon watches config.json,
        // rules.json, and quicklayouts.json directly on disk, so it adopts the
        // imported files automatically without blocking D-Bus reload calls.
        QFile::remove(backupPath);
        Q_EMIT imported();
    }
    if (configWritten) {
        Q_EMIT filesWritten();
    }
    return ok;
}

} // namespace PhosphorPlacementSettings
