// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRuntime/ConfigMistakes.h>
#include "config/configmistakes_p.h"
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/ConfigLogging.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/ConfigBackends.h>
#include <PhosphorEngineRuntime/ConfigMigrationHost.h>
#include <PhosphorEngineRuntime/PerScreenResolver.h>
#include <PhosphorEngineRuntime/PlacementCoreSettings.h>
#include <PhosphorEngineRuntime/ScrollingSettings.h>
#include <PhosphorEngineRuntime/SnappingSettings.h>
#include <PhosphorEngineRuntime/TilingSettings.h>
#include "config/settings/settings_detail.h"
#include "config/settings/settingspreview.h"
#include "config/settings/settingsstore.h"
#include "config/settingsfacade_p.h"
#include <PhosphorEngineRuntime/SettingsSchema.h>

#include <PhosphorAnimation/CurveRegistry.h>
#include <PhosphorConfig/JsonBackend.h>
#include <PhosphorEngineRules/ContextRuleBridge.h>
#include <PhosphorLayoutApi/ModeId.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorRules/Rule.h>
#include <PhosphorEngineRules/ActionTypes.h>
#include <PhosphorFsLoader/FileLock.h>

#include <QDir>
#include <QFile>
#include <QJsonObject>
#include <QMetaMethod>
#include <QMetaProperty>
#include <QPointer>
#include <QScopeGuard>
#include <QScopedValueRollback>
#include <QSet>
#include <QSignalBlocker>
#include <QUuid>

#include <algorithm>
#include <chrono>
#include <optional>

namespace PhosphorEngineRuntime {

using namespace settings_detail;

// ── Constructor ──────────────────────────────────────────────────────────────

namespace {
/// A named-workspace entry's name, as the store's validator wrote it.
QString namedEntryName(const QVariantMap& entry)
{
    return entry.value(ConfigDefaults::namedEntryNameField()).toString();
}

/// Identity → entry, plus the identities in list order.
struct NamedEntryIndex
{
    QHash<QString, QVariantMap> byIdentity;
    QStringList order;
};

/// The identity of an id-less entry nothing pairs with: its name.
QString nameIdentity(const QString& name)
{
    return QLatin1String("name:") + name;
}

/// Index @p list by identity: an entry's persistent id, or for an entry that
/// has none yet (a hand-edited list never re-saved) the identity
/// @p idlessIdentities gives its name, else its name.
NamedEntryIndex indexNamedEntries(const QVariantList& list, const QHash<QString, QString>& idlessIdentities)
{
    NamedEntryIndex index;
    for (const QVariant& value : list) {
        const QVariantMap entry = value.toMap();
        QString identity = entry.value(ConfigDefaults::namedEntryIdField()).toString();
        if (identity.isEmpty()) {
            const QString name = namedEntryName(entry);
            identity = idlessIdentities.value(name, nameIdentity(name));
        }
        if (!index.byIdentity.contains(identity)) {
            index.byIdentity.insert(identity, entry);
            index.order.append(identity);
        }
    }
    return index;
}

/// The identity each id-less entry of @p side continues from the baseline,
/// keyed by its name. @p baselineIdless holds the baseline's id-less entries
/// in list order as (name, identity). An entry keeps the identity of the
/// baseline entry with its name. When the entries left over on both sides are
/// equally many, they pair up in list order: that is how entries that never
/// had an id read after the daemon renamed them in place (renames made in
/// KWin), which no name can match. List order is sound here, unlike in
/// Settings::setWorkspacesNamedEntries' stamp pairing, because both lists come
/// from disk: the daemon's rewrites (namedWorkspaceRenamedInKWin,
/// namedWorkspaceMoved) edit an entry in place and never reorder, add or
/// remove one, and the settings page stamps an id on every entry whenever it
/// writes the list, so any add, remove or reorder it makes leaves nothing
/// id-less.
QHash<QString, QString> continuedIdlessIdentities(const QList<std::pair<QString, QString>>& baselineIdless,
                                                  const QVariantList& side)
{
    QHash<QString, QString> identities;
    QHash<QString, QString> baseByName;
    for (const auto& [name, identity] : baselineIdless) {
        baseByName.insert(name, identity);
    }
    QStringList unmatchedSide;
    QSet<QString> matchedBase;
    for (const QVariant& value : side) {
        const QVariantMap entry = value.toMap();
        if (!entry.value(ConfigDefaults::namedEntryIdField()).toString().isEmpty()) {
            continue;
        }
        const QString name = namedEntryName(entry);
        const auto it = baseByName.constFind(name);
        if (it != baseByName.cend()) {
            identities.insert(name, *it);
            matchedBase.insert(name);
        } else {
            unmatchedSide.append(name);
        }
    }
    QStringList unmatchedBaseIdentities;
    for (const auto& [name, identity] : baselineIdless) {
        if (!matchedBase.contains(name)) {
            unmatchedBaseIdentities.append(identity);
        }
    }
    if (unmatchedSide.size() == unmatchedBaseIdentities.size()) {
        for (qsizetype i = 0; i < unmatchedSide.size(); ++i) {
            identities.insert(unmatchedSide.at(i), unmatchedBaseIdentities.at(i));
        }
    }
    return identities;
}

/// Whether @p mine differs from @p base in anything but the id. A local copy
/// whose only change is an id the settings page stamped on an id-less entry
/// is not an edit the user made.
bool namedEntryEditedBeyondId(const QVariantMap& base, const QVariantMap& mine)
{
    QVariantMap a = base;
    QVariantMap b = mine;
    a.remove(ConfigDefaults::namedEntryIdField());
    b.remove(ConfigDefaults::namedEntryIdField());
    return a != b;
}

/// Three-way merge of the Workspaces.Named entry list for a preserving reload
/// (F637). The daemon rewrites single declarations on its own (a pinned
/// workspace moved or reordered by a verb, a rename made in KWin), so putting
/// the settings app's whole unsaved list back over the reparsed file would
/// revert those rewrites on its next Save.
///
/// Identity is the entry id. The settings page stamps a fresh id on every
/// id-less entry when it writes the list, while the file still holds that
/// entry id-less, so a stamped local entry has to be matched to its id-less
/// self in the baseline and on disk. Without that, the stamp read as
/// "removed and re-added", which lost a daemon rewrite of the entry or kept a
/// copy of it beside its renamed self.
///  - Baseline: @p stampOrigins (Settings::m_namedEntryStampOrigins) names
///    the baseline entry each stamped id replaced, recorded when the stamp was
///    written, so a rename made in the same write, or names swapped over
///    several writes, cannot mislead it. A stamped id with no recorded origin
///    falls back to the baseline id-less entry of its current name.
///  - Disk: an id-less disk entry continues the id-less baseline entry of its
///    name, or the leftovers pair up in list order when equally many
///    (continuedIdlessIdentities), which catches renames made in KWin. Both
///    lists come from disk, whose id-less entries only the daemon rewrites,
///    in place. The stamp pairing at write time pairs one leftover at most,
///    because its two lists need not come from the same writer.
///
/// Per identity:
///  - removed locally: stays removed.
///  - on both sides: merged per field, so a local chord edit keeps a daemon
///    move of the same entry, and a field both sides changed keeps the local
///    value. The output and the position are one field here, because a
///    position is a slice index on one monitor and means nothing apart from
///    it: a local edit to either keeps the pair the user saw, else both come
///    from disk.
///  - gone from disk: removed elsewhere, so it stays gone, unless the user
///    edited it (an id stamp alone is not an edit), which keeps the local one.
///  - added on either side: kept.
///
/// The result carries the stamp origins re-homed onto disk's names, the
/// baseline the next preserving reload merges against.
///
/// Row order follows the local list when the user reordered rows, else disk,
/// with each local addition after the entry it follows locally.
///
/// Last, a name the merge left on two entries is settled for the entry whose
/// name disk gave (C21): a local addition that collides is dropped, and a
/// local rename that collides goes back to the entry's name on disk. An entry
/// disk no longer has goes back to its name before the edit, and one whose
/// name is still taken after that is dropped. The store's
/// validator would otherwise keep whichever comes first in the list, which
/// can drop a declaration that exists on disk.
struct NamedEntriesMerge
{
    QVariantList entries;
    QHash<QString, QString> stampOrigins;
};

NamedEntriesMerge mergeNamedEntriesForReload(const QVariantList& baseline, const QVariantList& local,
                                             const QVariantList& disk, const QHash<QString, QString>& stampOrigins)
{
    // Nothing moved on disk since the edit was made: the local list is the
    // answer exactly, its row order included, and the baseline the origins
    // name stays the baseline.
    if (disk == baseline) {
        return {local, stampOrigins};
    }

    // The baseline's id-less entries, by name, and the ids it carries.
    QSet<QString> baseIds;
    QSet<QString> baseIdlessNames;
    for (const QVariant& value : baseline) {
        const QVariantMap entry = value.toMap();
        const QString id = entry.value(ConfigDefaults::namedEntryIdField()).toString();
        if (id.isEmpty()) {
            baseIdlessNames.insert(namedEntryName(entry));
        } else {
            baseIds.insert(id);
        }
    }
    // Ids the settings page stamped since the baseline (a local id the
    // baseline does not carry), keyed by the name of the id-less baseline
    // entry each replaced: the recorded origin, else the entry's current name.
    QHash<QString, QString> stampedIds;
    QList<std::pair<QString, QString>> unrecorded; // (id, current name)
    for (const QVariant& value : local) {
        const QVariantMap entry = value.toMap();
        const QString id = entry.value(ConfigDefaults::namedEntryIdField()).toString();
        if (id.isEmpty() || baseIds.contains(id)) {
            continue;
        }
        const auto origin = stampOrigins.constFind(id);
        if (origin != stampOrigins.cend()) {
            if (baseIdlessNames.contains(*origin) && !stampedIds.contains(*origin)) {
                stampedIds.insert(*origin, id);
            }
        } else {
            unrecorded.append({id, namedEntryName(entry)});
        }
    }
    for (const auto& [id, name] : std::as_const(unrecorded)) {
        if (baseIdlessNames.contains(name) && !stampedIds.contains(name)) {
            stampedIds.insert(name, id);
        }
    }

    QList<std::pair<QString, QString>> baselineIdless;
    for (const QVariant& value : baseline) {
        const QVariantMap entry = value.toMap();
        if (entry.value(ConfigDefaults::namedEntryIdField()).toString().isEmpty()) {
            const QString name = namedEntryName(entry);
            baselineIdless.append({name, stampedIds.value(name, nameIdentity(name))});
        }
    }

    const NamedEntryIndex base = indexNamedEntries(baseline, stampedIds);
    const NamedEntryIndex mine = indexNamedEntries(local, {});
    const NamedEntryIndex theirs = indexNamedEntries(disk, continuedIdlessIdentities(baselineIdless, disk));

    // A stamped entry disk still holds id-less now answers to disk's name for
    // it, which is the baseline the next merge sees.
    QHash<QString, QString> rehomedOrigins;
    for (const QString& id : std::as_const(stampedIds)) {
        const auto it = theirs.byIdentity.constFind(id);
        if (it != theirs.byIdentity.cend() && it->value(ConfigDefaults::namedEntryIdField()).toString().isEmpty()) {
            rehomedOrigins.insert(id, namedEntryName(*it));
        }
    }

    QStringList baseCommon;
    for (const QString& identity : base.order) {
        if (mine.byIdentity.contains(identity)) {
            baseCommon.append(identity);
        }
    }
    QStringList mineCommon;
    for (const QString& identity : mine.order) {
        if (base.byIdentity.contains(identity)) {
            mineCommon.append(identity);
        }
    }
    const bool reordered = baseCommon != mineCommon;

    QStringList order;
    if (reordered) {
        order = mine.order;
        for (const QString& identity : theirs.order) {
            if (!order.contains(identity)) {
                order.append(identity);
            }
        }
    } else {
        // Disk order, with each local addition placed right after the entry
        // it follows in the local list (first when it leads the list).
        order = theirs.order;
        qsizetype insertAt = 0;
        for (const QString& identity : mine.order) {
            const qsizetype at = order.indexOf(identity);
            if (at >= 0) {
                insertAt = at + 1;
                continue;
            }
            order.insert(insertAt, identity);
            ++insertAt;
        }
    }

    const QStringList placementFields{ConfigDefaults::namedEntryOutputField(),
                                      ConfigDefaults::namedEntryPositionField()};

    // The merged entries, each with where its name came from: the local list
    // (an addition, or a rename the user made) or disk.
    struct Merged
    {
        QVariantMap entry;
        bool localAddition = false;
        bool localName = false;
        QString fallbackName; // a renamed entry's name on disk, else before the edit
    };
    QList<Merged> merged;
    for (const QString& identity : std::as_const(order)) {
        const auto baseIt = base.byIdentity.constFind(identity);
        const auto mineIt = mine.byIdentity.constFind(identity);
        const auto theirsIt = theirs.byIdentity.constFind(identity);
        const bool inBase = baseIt != base.byIdentity.cend();
        const bool inMine = mineIt != mine.byIdentity.cend();
        const bool inTheirs = theirsIt != theirs.byIdentity.cend();
        if (inBase && !inMine) {
            continue; // removed locally
        }
        if (!inMine) {
            merged.append({*theirsIt, false, false, {}}); // added on disk
            continue;
        }
        if (!inBase) {
            merged.append({*mineIt, true, true, {}}); // added locally
            continue;
        }
        if (!inTheirs) {
            // Removed on disk. An edit the user made keeps the entry, with a
            // name disk no longer vouches for.
            if (namedEntryEditedBeyondId(*baseIt, *mineIt)) {
                merged.append({*mineIt, false, true, namedEntryName(*baseIt)});
            }
            continue;
        }
        // On both sides: disk's fields, with every field the user changed
        // taken from the local copy. The output and the position are one
        // field (see above), so a local edit to either takes both.
        QVariantMap entry = *theirsIt;
        bool placementEdited = false;
        for (const QString& field : placementFields) {
            placementEdited = placementEdited || mineIt->value(field) != baseIt->value(field);
        }
        for (auto field = mineIt->cbegin(); field != mineIt->cend(); ++field) {
            if (placementFields.contains(field.key())) {
                continue;
            }
            if (field.value() != baseIt->value(field.key())) {
                entry.insert(field.key(), field.value());
            }
        }
        if (placementEdited) {
            for (const QString& field : placementFields) {
                entry.insert(field, mineIt->value(field));
            }
        }
        const bool renamed = namedEntryName(*mineIt) != namedEntryName(*baseIt);
        merged.append({entry, false, renamed, namedEntryName(*theirsIt)});
    }

    // Settle name collisions for the name disk gave.
    QSet<QString> taken;
    for (const Merged& m : std::as_const(merged)) {
        if (!m.localName) {
            taken.insert(namedEntryName(m.entry));
        }
    }
    QVariantList out;
    out.reserve(merged.size());
    for (Merged& m : merged) {
        if (m.localName) {
            if (taken.contains(namedEntryName(m.entry))) {
                if (m.localAddition || taken.contains(m.fallbackName)) {
                    continue;
                }
                m.entry.insert(ConfigDefaults::namedEntryNameField(), m.fallbackName);
            }
            taken.insert(namedEntryName(m.entry));
        }
        out.append(m.entry);
    }
    return {out, rehomedOrigins};
}

std::unique_ptr<PhosphorConfig::IBackend> migrateAndCreateOwnedBackend()
{
    // Defensive: ensure the host's config migration has run before we open
    // the backend. A host's entry points already call it; routing it through
    // the owning ctor makes tests and one-off tools safe too. The host's
    // migration must be cheap to call again.
    ensureHostConfig();
    return createDefaultConfigBackend();
}

/// The Editor.* settings, which Settings deliberately leaves without a
/// Q_PROPERTY (EditorPageController is their property surface, see there),
/// so the meta-object NOTIFY snapshot does not cover them. Each entry pairs a
/// read with the signal that announces it, for snapshotEditorSettings /
/// emitChangedEditorSettings. A setting added to the Editor groups belongs
/// here too, or a reload that changes only it stays silent and an open
/// editor never hears about a change made in the settings app;
/// test_settings_core's schema sweep fails for any Editor.* key missing.
struct EditorSettingEntry
{
    QVariant (*read)(const Settings&);
    void (ISettings::*changed)();
};

const QVector<EditorSettingEntry>& editorSettingEntries()
{
    static const QVector<EditorSettingEntry> entries = {
        {[](const Settings& s) {
             return QVariant(s.editorDuplicateShortcut());
         },
         &ISettings::editorDuplicateShortcutChanged},
        {[](const Settings& s) {
             return QVariant(s.editorSplitHorizontalShortcut());
         },
         &ISettings::editorSplitHorizontalShortcutChanged},
        {[](const Settings& s) {
             return QVariant(s.editorSplitVerticalShortcut());
         },
         &ISettings::editorSplitVerticalShortcutChanged},
        {[](const Settings& s) {
             return QVariant(s.editorFillShortcut());
         },
         &ISettings::editorFillShortcutChanged},
        {[](const Settings& s) {
             return QVariant(s.editorGridSnappingEnabled());
         },
         &ISettings::editorGridSnappingEnabledChanged},
        {[](const Settings& s) {
             return QVariant(s.editorEdgeSnappingEnabled());
         },
         &ISettings::editorEdgeSnappingEnabledChanged},
        {[](const Settings& s) {
             return QVariant(s.editorSnapIntervalX());
         },
         &ISettings::editorSnapIntervalXChanged},
        {[](const Settings& s) {
             return QVariant(s.editorSnapIntervalY());
         },
         &ISettings::editorSnapIntervalYChanged},
        {[](const Settings& s) {
             return QVariant(s.editorSnapOverrideModifier());
         },
         &ISettings::editorSnapOverrideModifierChanged},
        {[](const Settings& s) {
             return QVariant(s.fillOnDropEnabled());
         },
         &ISettings::fillOnDropEnabledChanged},
        {[](const Settings& s) {
             return QVariant(s.fillOnDropModifier());
         },
         &ISettings::fillOnDropModifierChanged},
        {[](const Settings& s) {
             return QVariant(s.editorBackgroundOpacity());
         },
         &ISettings::editorBackgroundOpacityChanged},
    };
    return entries;
}

QString rulesFilePathForBackend(const PhosphorConfig::IBackend* backend)
{
    if (const auto* json = dynamic_cast<const PhosphorConfig::JsonBackend*>(backend);
        json != nullptr && !json->filePath().isEmpty()) {
        return ConfigDefaults::rulesFilePathBeside(json->filePath());
    }
    return ConfigDefaults::rulesFilePath();
}

PhosphorConfig::Schema buildSettingsSchemaForBackend(const PhosphorConfig::IBackend* backend)
{
    PhosphorConfig::Schema schema = buildSettingsSchema();
    if (backend != nullptr) {
        const auto [stampKey, stampVersion] = backend->versionStamp();
        if (!stampKey.isEmpty() && stampKey == schema.versionKey && stampVersion >= 1) {
            schema.version = stampVersion;
        }
    }
    return schema;
}
} // namespace

Settings::Settings(PhosphorConfig::IBackend* backend, PhosphorAnimation::CurveRegistry* curveRegistry,
                   PhosphorRules::RuleStore* ruleStore, QObject* parent)
    : ISettings(parent)
    , m_configBackend(backend)
    , m_preview(std::make_unique<SettingsPreview>(m_configBackend))
    , m_store(std::make_unique<SettingsStore>(backend, buildSettingsSchemaForBackend(backend), *m_preview, this))
    , m_ownedRuleStore(ruleStore ? nullptr
                                 : std::make_unique<PhosphorRules::RuleStore>(rulesFilePathForBackend(backend), this))
    , m_ruleStore(ruleStore ? ruleStore : m_ownedRuleStore.get())
    , m_curveRegistry(curveRegistry)
{
    // Contract: @p backend MUST already be pointing at a migrated config
    // file. A host's entry points run the host's config migration exactly once at
    // startup, before instantiating the backend. The non-owning ctor is
    // used when callers share one backend across Settings + PhosphorZones::LayoutRegistry
    // + other components, so the migration responsibility lives with them.
    //
    // The curve registry is taken at construction (before load()) so the
    // initial property snapshot parses Profile blobs through the caller's
    // registry and preserves `shared_ptr<const Curve>` identity end-to-end.
    // setCurveRegistry() exists for composition roots that only have a
    // loaded registry later; Profile reads reparse on every call, so it
    // applies from the next read on.
    //
    // (The owning ctor below routes through migrateAndCreateOwnedBackend
    // which performs the migration itself for standalone tools and tests.)
    // Every write of a key, through any path, reaches valueChanged. A reload
    // writes no key, so reloadFromDisk announces the keys that it moved.
    connect(m_store.get(), &PhosphorConfig::Store::changed, this, &Settings::announceValue);
    load();
    connectRuleStoreGapReactivity();
    trackSystemPaletteChanges();
}

Settings::Settings(QObject* parent)
    : ISettings(parent)
    , m_ownedBackend(migrateAndCreateOwnedBackend())
    , m_configBackend(m_ownedBackend.get())
    , m_preview(std::make_unique<SettingsPreview>(m_configBackend))
    , m_store(std::make_unique<SettingsStore>(m_configBackend, buildSettingsSchemaForBackend(m_configBackend),
                                              *m_preview, this))
    , m_ownedRuleStore(std::make_unique<PhosphorRules::RuleStore>(ConfigDefaults::rulesFilePath(), this))
    , m_ruleStore(m_ownedRuleStore.get())
{
    // m_curveRegistry is left null; `animationProfile()` /
    // `setAnimationEasingCurve()` fall back to
    // `ConfigDefaults::fallbackCurveRegistry()`. That fallback is a
    // process-static CurveRegistry — NOT the daemon's
    // injected instance — so `shared_ptr<const Curve>` identity is not
    // preserved across the Settings ↔ daemon boundary when this ctor is
    // used. The standalone settings app and tests both communicate with
    // the daemon via disk / D-Bus config round-trips where identity was
    // never going to survive anyway, so this is the expected path.
    // qCDebug rather than qCWarning to avoid log-spam on every test
    // fixture and standalone-settings launch.
    qCDebug(lcConfig) << "Settings constructed without explicit CurveRegistry — using process-static fallback.";
    // Every write of a key, through any path, reaches valueChanged. A reload
    // writes no key, so reloadFromDisk announces the keys that it moved.
    connect(m_store.get(), &PhosphorConfig::Store::changed, this, &Settings::announceValue);
    load();
    connectRuleStoreGapReactivity();
    trackSystemPaletteChanges();
}

Settings::Settings(PhosphorRules::RuleStore* ruleStore, QObject* parent)
    : ISettings(parent)
    , m_ownedBackend(migrateAndCreateOwnedBackend())
    , m_configBackend(m_ownedBackend.get())
    , m_preview(std::make_unique<SettingsPreview>(m_configBackend))
    , m_store(std::make_unique<SettingsStore>(m_configBackend, buildSettingsSchemaForBackend(m_configBackend),
                                              *m_preview, this))
    // Borrow the caller's store when provided; degrade to owning one when null
    // (mirrors the backend-injecting ctor's defensive borrow-or-own so a stray
    // null still yields a usable store rather than a null deref).
    , m_ownedRuleStore(ruleStore ? nullptr
                                 : std::make_unique<PhosphorRules::RuleStore>(ConfigDefaults::rulesFilePath(), this))
    , m_ruleStore(ruleStore ? ruleStore : m_ownedRuleStore.get())
{
    // Standalone backend + process-static curve fallback (m_curveRegistry left
    // null), exactly like Settings(QObject*); the only difference is the
    // borrowed window-rule store. See that ctor's note on why identity is not
    // preserved across the Settings ↔ daemon boundary in this configuration.
    qCDebug(lcConfig) << "Settings constructed without explicit CurveRegistry — using process-static fallback.";
    // Every write of a key, through any path, reaches valueChanged. A reload
    // writes no key, so reloadFromDisk announces the keys that it moved.
    connect(m_store.get(), &PhosphorConfig::Store::changed, this, &Settings::announceValue);
    load();
    connectRuleStoreGapReactivity();
    trackSystemPaletteChanges();
}

Settings::~Settings() = default;

bool Settings::hasOwnedFacades() const
{
    return m_coreSettings || m_snappingSettings || m_tilingSettings || m_scrollingSettings;
}

void Settings::ensureFacadeSyncSnapshot() const
{
    if (!m_facadeSyncSnapshot.has_value()) {
        m_facadeSyncSnapshot = FacadeSyncSnapshot{captureKeyWriteState(), schemaValues()};
    }
}

void Settings::syncOwnedFacadesFromBackend()
{
    if (m_syncingOwnedFacades || !hasOwnedFacades()) {
        return;
    }
    const QScopedValueRollback<bool> guard(m_syncingOwnedFacades, true);
    m_facadeSyncSnapshot = FacadeSyncSnapshot{captureKeyWriteState(), schemaValues()};
    if (m_coreSettings) {
        m_coreSettings->syncFromBackend();
    }
    if (m_snappingSettings) {
        m_snappingSettings->syncFromBackend();
    }
    if (m_tilingSettings) {
        m_tilingSettings->syncFromBackend();
    }
    if (m_scrollingSettings) {
        m_scrollingSettings->syncFromBackend();
    }
}

void Settings::syncFromOwnedFacade(QObject* source)
{
    if (m_syncingOwnedFacades || !m_facadeSyncSnapshot.has_value()) {
        return;
    }
    const QScopedValueRollback<bool> guard(m_syncingOwnedFacades, true);
    const FacadeSyncSnapshot before = *m_facadeSyncSnapshot;
    const bool endedPreview = hasPreview() && !m_preview->isPaused();
    if (endedPreview) {
        m_preview->setValues({});
    }
    const QHash<QString, QVariantMap> valuesBeforeRepair = schemaValues();
    {
        QSignalBlocker silent(m_store.get());
        normalizeScrollingColumnWidthValue();
        reconcileEnabledModes();
    }
    const QHash<QString, QVariantMap> valuesAfterRepair = schemaValues();
    const bool repairMutated = valuesAfterRepair != valuesBeforeRepair;
    m_facadeSyncSnapshot = FacadeSyncSnapshot{captureKeyWriteState(), valuesAfterRepair};

    const bool syncSource = endedPreview || repairMutated;
    if (m_coreSettings && (syncSource || m_coreSettings.get() != source)) {
        m_coreSettings->syncFromBackend();
    }
    if (m_snappingSettings && (syncSource || m_snappingSettings.get() != source)) {
        m_snappingSettings->syncFromBackend();
    }
    if (m_tilingSettings && (syncSource || m_tilingSettings.get() != source)) {
        m_tilingSettings->syncFromBackend();
    }
    if (m_scrollingSettings && (syncSource || m_scrollingSettings.get() != source)) {
        m_scrollingSettings->syncFromBackend();
    }

    emitChangedValues(before.values);
    (void)announceKeyWrites(before.keyState, /*asSetter=*/true);
}

PlacementCoreSettings* Settings::coreSettings() const
{
    if (!m_coreSettings) {
        ensureFacadeSyncSnapshot();
        m_coreSettings = std::make_unique<PlacementCoreSettings>(m_configBackend);
        auto* self = const_cast<Settings*>(this);
        QObject::connect(m_coreSettings.get(), &PlacementCoreSettings::settingsChanged, self,
                         [self, source = m_coreSettings.get()] {
                             self->syncFromOwnedFacade(source);
                         });
    }
    return m_coreSettings.get();
}

SnappingSettings* Settings::snappingSettings() const
{
    if (!m_snappingSettings) {
        ensureFacadeSyncSnapshot();
        m_snappingSettings = std::make_unique<SnappingSettings>(m_configBackend);
        auto* self = const_cast<Settings*>(this);
        QObject::connect(m_snappingSettings.get(), &SnappingSettings::settingsChanged, self,
                         [self, source = m_snappingSettings.get()] {
                             self->syncFromOwnedFacade(source);
                         });
    }
    return m_snappingSettings.get();
}

TilingSettings* Settings::tilingSettings() const
{
    if (!m_tilingSettings) {
        ensureFacadeSyncSnapshot();
        m_tilingSettings = std::make_unique<TilingSettings>(m_configBackend);
        auto* self = const_cast<Settings*>(this);
        QObject::connect(m_tilingSettings.get(), &TilingSettings::settingsChanged, self,
                         [self, source = m_tilingSettings.get()] {
                             self->syncFromOwnedFacade(source);
                         });
    }
    return m_tilingSettings.get();
}

ScrollingSettings* Settings::scrollingSettings() const
{
    if (!m_scrollingSettings) {
        ensureFacadeSyncSnapshot();
        m_scrollingSettings = std::make_unique<ScrollingSettings>(m_configBackend);
        auto* self = const_cast<Settings*>(this);
        QObject::connect(m_scrollingSettings.get(), &ScrollingSettings::settingsChanged, self,
                         [self, source = m_scrollingSettings.get()] {
                             self->syncFromOwnedFacade(source);
                         });
    }
    return m_scrollingSettings.get();
}

QMap<QString, bool> Settings::captureEffectiveModes() const
{
    return settings_facade_detail::captureEffectiveModeStates(enabledModes(), [this](const QString& modeId) {
        return isModeEnabled(modeId, true);
    });
}

bool Settings::emitChangedEffectiveModes(const QMap<QString, bool>& before)
{
    const QMap<QString, bool> after = captureEffectiveModes();
    return settings_facade_detail::emitChangedEffectiveModeStates(before, after,
                                                                  [this](const QString& modeId, bool enabled) {
                                                                      Q_EMIT modeEnabledChanged(modeId, enabled);
                                                                  });
}

void Settings::reconcileEnabledModes()
{
    const SettingsPreview::Pause pause(*m_preview);
    const QVariantMap map =
        m_store->read<QVariantMap>(ConfigDefaults::placementGroup(), ConfigDefaults::enabledModesKey());
    const SettingsPreview::Key mapKey{ConfigDefaults::placementGroup(), ConfigDefaults::enabledModesKey()};
    for (const QLatin1StringView mode :
         {PhosphorLayout::ModeId::Snapping, PhosphorLayout::ModeId::Autotile, PhosphorLayout::ModeId::Scrolling}) {
        const QString modeId(mode);
        const auto it = map.constFind(modeId);
        if (it == map.constEnd() || it.value().typeId() != QMetaType::Bool) {
            continue;
        }
        const bool mapVal = it.value().toBool();
        const auto legacy = settings_facade_detail::legacyModeSwitchFor(modeId);
        if (!legacy.has_value()) {
            continue;
        }
        if (m_store->read<bool>(legacy->group, legacy->key) == mapVal) {
            continue;
        }
        const SettingsPreview::Key legacyKey{legacy->group, legacy->key};
        QMap<SettingsPreview::Key, QJsonValue> kept = m_preview->kept();
        if (kept.contains(legacyKey) || kept.contains(mapKey)) {
            kept.insert(legacyKey, mapVal);
            m_preview->setKept(kept);
        } else {
            m_store->write(legacy->group, legacy->key, mapVal);
        }
    }
}

void Settings::setBuiltInModeLegacySwitch(QLatin1StringView mode, const QString& group, const QString& key, bool value,
                                          void (Settings::*legacySignal)())
{
    endPreview();
    const QString modeId(mode);
    const bool effectiveBefore = isModeEnabled(modeId, true);
    const bool legacyBefore = m_store->read<bool>(group, key);
    QVariantMap map = enabledModes();
    const bool mapHasEntry = map.contains(modeId) && map.value(modeId).typeId() == QMetaType::Bool;
    const bool mapNeedsSync = mapHasEntry && map.value(modeId).toBool() != value;

    const bool hasWrongEntry = m_preview->kept().contains({group, key});
    const bool legacyNeedsWrite = legacyBefore != value || hasWrongEntry;

    if (!legacyNeedsWrite && !mapNeedsSync) {
        return;
    }

    {
        const QScopedValueRollback<bool> guard(m_syncingOwnedFacades, true);
        {
            QSignalBlocker silent(m_store.get());
            if (legacyNeedsWrite) {
                m_store->write(group, key, value);
            }
            if (mapNeedsSync) {
                map.insert(modeId, value);
                m_store->write(ConfigDefaults::placementGroup(), ConfigDefaults::enabledModesKey(), map);
            }
        }
        if (m_store->read<bool>(group, key) != legacyBefore) {
            announceValue(group, key);
        }
        if (mapNeedsSync) {
            announceValue(ConfigDefaults::placementGroup(), ConfigDefaults::enabledModesKey());
        }
    }

    syncOwnedFacadesFromBackend();

    const bool legacyMoved = m_store->read<bool>(group, key) != legacyBefore;
    const bool effectiveAfter = isModeEnabled(modeId, true);
    if (!legacyMoved && !mapNeedsSync && effectiveAfter == effectiveBefore) {
        return;
    }
    if (effectiveAfter != effectiveBefore) {
        Q_EMIT(this->*legacySignal)();
    }
    if (mapNeedsSync) {
        Q_EMIT enabledModesChanged();
    }
    if (effectiveAfter != effectiveBefore) {
        Q_EMIT modeEnabledChanged(modeId, effectiveAfter);
    }
    Q_EMIT settingsChanged();
}

QVariantMap Settings::enabledModes() const
{
    return m_store->read<QVariantMap>(ConfigDefaults::placementGroup(), ConfigDefaults::enabledModesKey());
}

bool Settings::isModeEnabled(const QString& modeId, bool defaultEnabled) const
{
    if (!PhosphorLayout::ModeId::isValid(modeId)) {
        return false;
    }
    const QVariantMap map = enabledModes();
    const auto it = map.constFind(modeId);
    if (it != map.constEnd() && it.value().typeId() == QMetaType::Bool) {
        return it.value().toBool();
    }
    if (modeId == PhosphorLayout::ModeId::Snapping) {
        return snappingEnabled();
    }
    if (modeId == PhosphorLayout::ModeId::Autotile) {
        return autotileEnabled();
    }
    if (modeId == PhosphorLayout::ModeId::Scrolling) {
        return scrollingEnabled();
    }
    return defaultEnabled;
}

void Settings::setModeEnabled(const QString& modeId, bool enabled)
{
    if (!PhosphorLayout::ModeId::isValid(modeId)) {
        return;
    }
    endPreview();
    QVariantMap map = enabledModes();
    const bool hadEntry = map.contains(modeId) && map.value(modeId).typeId() == QMetaType::Bool;
    const auto legacy = settings_facade_detail::legacyModeSwitchFor(modeId);
    const bool previousEffective = isModeEnabled(modeId, true);
    const bool legacyBefore = legacy.has_value() ? m_store->read<bool>(legacy->group, legacy->key) : enabled;
    const bool legacyNeedsWrite = legacy.has_value() && legacyBefore != enabled;

    // Keep sparse configs minimal: for a built-in mode with no explicit map
    // override whose effective and legacy values already match, do nothing.
    if (legacy.has_value() && !hadEntry && previousEffective == enabled && !legacyNeedsWrite) {
        return;
    }

    const bool mapNeedsWrite = !hadEntry || map.value(modeId).toBool() != enabled;
    if (!mapNeedsWrite && !legacyNeedsWrite) {
        return;
    }

    {
        const QScopedValueRollback<bool> guard(m_syncingOwnedFacades, true);
        {
            QSignalBlocker silent(m_store.get());
            if (mapNeedsWrite) {
                map.insert(modeId, enabled);
                m_store->write(ConfigDefaults::placementGroup(), ConfigDefaults::enabledModesKey(), map);
            }
            if (legacyNeedsWrite) {
                m_store->write(legacy->group, legacy->key, enabled);
            }
        }
        if (mapNeedsWrite) {
            announceValue(ConfigDefaults::placementGroup(), ConfigDefaults::enabledModesKey());
        }
        if (legacyNeedsWrite) {
            announceValue(legacy->group, legacy->key);
        }
    }

    syncOwnedFacadesFromBackend();

    if (legacy.has_value() && previousEffective != enabled) {
        if (modeId == PhosphorLayout::ModeId::Snapping) {
            Q_EMIT snappingEnabledChanged();
        } else if (modeId == PhosphorLayout::ModeId::Autotile) {
            Q_EMIT autotileEnabledChanged();
        } else if (modeId == PhosphorLayout::ModeId::Scrolling) {
            Q_EMIT scrollingEnabledChanged();
        }
    }
    if (mapNeedsWrite) {
        Q_EMIT enabledModesChanged();
    }
    if (previousEffective != enabled || (!legacy.has_value() && !hadEntry)) {
        Q_EMIT modeEnabledChanged(modeId, enabled);
    }
    Q_EMIT settingsChanged();
}

// ── Helper Methods ───────────────────────────────────────────────────────────

QString Settings::normalizeUuidString(const QString& uuidStr)
{
    return settings_facade_detail::normalizeUuidString(uuidStr);
}

// ── load() dispatcher ────────────────────────────────────────────────────────

void Settings::setRetryInterval(std::chrono::milliseconds interval)
{
    m_retryTimer.setSingleShot(true);
    disconnect(&m_retryTimer, nullptr, this, nullptr);
    connect(&m_retryTimer, &QTimer::timeout, this, [this] {
        const PhosphorFsLoader::FileLock::ScopedTimeout noWait(std::chrono::milliseconds::zero());
        (void)save();
    });
    m_retryTimer.setInterval(interval);
    if (interval <= std::chrono::milliseconds::zero()) {
        m_retryTimer.stop();
    }
}

void Settings::load()
{
    // Changes that wait for the lock of the file are no edits that a load may drop.
    reloadFromDisk(m_retryTimer.isActive() && !save());
    qCInfo(lcConfig) << "Settings loaded";
}

void Settings::reloadPreservingLocalEdits()
{
    reloadFromDisk(true);
    qCDebug(lcConfig) << "Settings reloaded with unsaved edits kept";
}

namespace {

/// Whether both have the same splits, with the float tolerance of the setter.
bool sameSplits(const QHash<QString, PhosphorScreens::VirtualScreenConfig>& a,
                const QHash<QString, PhosphorScreens::VirtualScreenConfig>& b)
{
    if (a.size() != b.size()) {
        return false;
    }
    for (auto it = a.constBegin(); it != a.constEnd(); ++it) {
        const auto other = b.constFind(it.key());
        if (other == b.constEnd() || !other.value().approxEqual(it.value())) {
            return false;
        }
    }
    return true;
}

} // namespace

bool Settings::adoptExternalChanges()
{
    const QHash<QString, QVariantMap> baselineBefore = m_baseline;
    const MemberState memberBaseBefore = m_memberBase;
    const bool unreadableBefore = configUnreadable();
    reloadFromDisk(true);
    return m_baseline != baselineBefore || memberBaseBefore != m_memberBase || configUnreadable() != unreadableBefore;
}

Settings::AnnouncedState Settings::captureAnnouncedState(bool withDisableLists) const
{
    AnnouncedState state;
    state.properties = snapshotNotifyProperties();
    // The animation Profile blob is not a Q_PROPERTY, and unlike the per-mode
    // lists below it is not merely a stale-reader problem: the daemon picks the
    // registry layer for the global profile from its explicit-ness, so a reload
    // that changes it without saying so leaves the layer wrong for the life of
    // the process. See animationProfileState.
    state.animationProfile = animationProfileState();
    // The Editor.* settings have no Q_PROPERTY either (see
    // editorSettingEntries). Without this, the settings app's Save of an
    // editor-only change reloaded silently, and the open editor kept its stale
    // copy.
    state.editor = snapshotEditorSettings();
    state.members = captureMemberState();
    // The host's keys have no Q_PROPERTY here; their owner announces them
    // from hostValueChanged.
    state.hostValues = snapshotHostValues();
    state.values = schemaValues();
    state.effectiveModes = captureEffectiveModes();
    // Per-mode disable lists are NOT Q_PROPERTYs (their getters take a Mode
    // argument, which Q_PROPERTY can't express), so they are captured per Mode,
    // in canonical form (see the comparison in reloadFromDisk). Iterating
    // PhosphorZones::allModes() keeps the capture in lockstep with the enum.
    state.hasDisableLists = withDisableLists;
    if (withDisableLists) {
        for (const PhosphorZones::AssignmentEntry::Mode mode : PhosphorZones::allModes()) {
            state.disabledMonitors.insert(mode, canonicalDisableEntries(DisableAxis::Monitor, disabledMonitors(mode)));
            state.disabledDesktops.insert(mode, canonicalDisableEntries(DisableAxis::Desktop, disabledDesktops(mode)));
            state.disabledActivities.insert(mode,
                                            canonicalDisableEntries(DisableAxis::Activity, disabledActivities(mode)));
        }
    }
    return state;
}

bool Settings::announceDisableListsIfMoved(const AnnouncedState& before)
{
    using Mode = PhosphorZones::AssignmentEntry::Mode;
    // A screen rename compares the lists at its end and says each change once
    // (endScreenRename).
    const bool announce = m_screenRenameDepth == 0;
    bool moved = false;
    for (const Mode mode : PhosphorZones::allModes()) {
        if (canonicalDisableEntries(DisableAxis::Monitor, disabledMonitors(mode))
            != before.disabledMonitors.value(mode)) {
            if (announce) {
                Q_EMIT disabledMonitorsChanged(mode);
            }
            moved = true;
        }
        if (canonicalDisableEntries(DisableAxis::Desktop, disabledDesktops(mode))
            != before.disabledDesktops.value(mode)) {
            if (announce) {
                Q_EMIT disabledDesktopsChanged(mode);
            }
            moved = true;
        }
        if (canonicalDisableEntries(DisableAxis::Activity, disabledActivities(mode))
            != before.disabledActivities.value(mode)) {
            if (announce) {
                Q_EMIT disabledActivitiesChanged(mode);
            }
            moved = true;
        }
    }
    return moved;
}

void Settings::reloadFromDisk(bool preserveLocalEdits, const AnnouncedState* before)
{
    // The full load is wrapped in the settings app's own loading flag by its
    // caller; the preserving one also runs from inside composite setters,
    // where no caller can, so it tags itself.
    const QScopedValueRollback<bool> announcing(m_announcingReload, m_announcingReload || preserveLocalEdits);
    // Capture everything this reload announces (every NOTIFY-able Q_PROPERTY,
    // the animation Profile state, the Editor.* settings, the per-screen
    // members and, for a full reload, the per-mode disable lists), so the
    // matching change signals can fire once the backing state is reloaded.
    // Without them QML bindings bound to, say, `settings.borderWidth` would not
    // update when the discard path reloads the on-disk values.
    //
    // CRITICAL ORDERING: the capture MUST be taken BEFORE
    // reparseConfiguration() and before the per-screen / virtual-screen
    // loaders mutate members. Store-backed properties read on demand through
    // m_store, so once reparseConfiguration() overwrites the backend's
    // in-memory state, a post-reparse capture would see the already-reloaded
    // value and the comparisons below would never detect a change, silently
    // breaking the discard-changes UX flow. reset() hands in a capture it took
    // before deleting anything, for the same reason one step earlier.
    //
    // The preserving mode does not reload the rule store the disable lists
    // live in (see below), so they cannot move there and are not captured. A
    // reset that failed hands them in, because they can stay reset.
    std::optional<AnnouncedState> ownCapture;
    if (!before) {
        ownCapture = captureAnnouncedState(!preserveLocalEdits);
        before = &*ownCapture;
    }

    // Until the signals. The parts below compare with the file.
    std::optional<SettingsPreview::Pause> pause(std::in_place, *m_preview);
    const QHash<QString, QVariantMap> previewedBefore =
        m_preview->isActive() ? schemaValues() : QHash<QString, QVariantMap>();

    // The unsaved edits to keep, read BEFORE the reparse drops them. Only the
    // schema keys are read here. Per-screen and virtual-screen state lives in
    // members that the reparse does not touch, and reloadMembersKeepingEdits
    // merges them below. A clean
    // backend has no unsaved write, so every key equals its baseline and the
    // sweep would find nothing; skipping it keeps the composite setters'
    // clean-backend refresh cheap.
    const QList<LocalEdit> localEdits =
        (preserveLocalEdits && m_configBackend->isDirty()) ? collectLocalEdits() : QList<LocalEdit>{};
    const auto replacedValues = preserveLocalEdits ? replacedWrongValues() : decltype(replacedWrongValues()){};
    // The named-workspace list merges per entry rather than coming back whole
    // (reapplyLocalEdits), which needs the baseline the local edit was made
    // against, so it is read before captureBaseline moves it.
    const QVariantList namedBaseline = namedEntriesBaseline();

    m_configBackend->reparseConfiguration();
    const auto* const jsonBackend = dynamic_cast<const PhosphorConfig::JsonBackend*>(m_configBackend);
    const QJsonObject content = jsonBackend ? jsonBackend->jsonRootSnapshot() : QJsonObject();
    keepValuesOfWrongEntries();

    // Whatever the reparse just brought in may have bypassed the kind-aware
    // width setter, and the schema clamp cannot catch it (its bounds span both
    // kinds). Coerce before anything reads the pair.
    //
    // The store is silent until the edits are back. The comparison at the end
    // tells each value that moved. A write here would tell a value of a state
    // in between, or tell the same one a second time.
    QSignalBlocker silent(m_store.get());
    normalizeScrollingColumnWidthValue();
    reconcileEnabledModes();

    if (preserveLocalEdits) {
        // The baseline is "what disk holds", so it moves to the reparsed
        // document BEFORE the edits go back on top. A per-page Discard then
        // reverts to the external value, and the edits still read as unsaved.
        captureBaseline();
        reapplyLocalEdits(localEdits, namedBaseline);
        replaceWrongEntries(replacedValues);
        // A kept edit to one half of the width pair can disagree with the
        // other half just adopted from disk.
        normalizeScrollingColumnWidthValue();
        reconcileEnabledModes();
    }
    // The file has another value for one of its keys, so the preview ends.
    const QList<SettingsPreview::Key> previewed = m_preview->keys();
    const bool isPreviewMoved = std::any_of(previewed.cbegin(), previewed.cend(), [&](const auto& key) {
        return m_store->readVariant(key.first, key.second) != previewedBefore.value(key.first).value(key.second);
    });
    if (isPreviewMoved) {
        m_preview->setValues({});
    }
    // Before the signals: a listener can read the file again.
    if (jsonBackend) {
        m_readFile = {.hash = jsonBackend->loadedFileHash(),
                      .content = content,
                      .values = preserveLocalEdits ? m_baseline : schemaValues(),
                      .isUnreadable = jsonBackend->loadFailed() || jsonBackend->blankFile()};
    }
    silent.unblock();
    pause.reset();

    // Per-mode disable lists live in rules.json, a separate file the
    // config backend's reparseConfiguration() does not touch. Reload the
    // rule store explicitly so a cross-process write (daemon shortcut, KCM
    // D-Bus call) surfaces — the per-mode signal re-emission below compares
    // against the pre-reload snapshot taken above.
    //
    // Only reload when WE own the store. When the store is borrowed (the
    // daemon shares its single store with us, or the settings app's
    // SettingsController owns it and lends it here), the OWNER is the writer
    // and a load() here would clobber unflushed in-memory edits — exactly the
    // dual-store race this borrow pattern exists to avoid. The borrowed-store
    // path relies on the owner to drive reloads (the daemon via its on-startup
    // load + RuleAdaptor; the settings app via
    // SettingsController::reloadLocalRuleStore on the daemon's rulesChanged
    // D-Bus signal and on Discard, plus a RuleStoreWatcher that reloads
    // on external file writes when no daemon is running).
    //
    // Not when preserving local edits: the rule store keeps no baseline, so a
    // reload there could not tell an unsaved rule edit from a stale one.
    if (m_ownedRuleStore && !preserveLocalEdits) {
        m_ownedRuleStore->load();
    }

    // Every schema-declared, store-backed group (the full set buildSettingsSchema
    // registers, e.g. Windows, Gaps, Decorations, Shaders, Animations, ...) needs no
    // explicit load call — their getters read through m_store on demand. Enumerating the
    // groups here just drifts as new ones are added, so it is left to the schema.

    // A full load reads the members from the file. A preserving reload merges
    // them with the file, because the reparse above moved the backend to what
    // the file holds now. The next save writes the members back. A member left
    // at its old value would then remove or revert the new value of the file.
    // The merge keeps what was changed in memory since the last read or save
    // (reloadMembersKeepingEdits). It does not run while the file does not
    // read. The backend then holds a stand-in, and the first clean reload
    // merges.
    if (!preserveLocalEdits) {
        m_clearedScreenMistakes.clear();
        m_clearedSplitMistakes.clear();
        m_perScreenRenames.clear();
        m_splitRenames.clear();
        loadPerScreenOverrides(m_configBackend);
        loadVirtualScreenConfigs(m_configBackend);
        // What the members now hold is what this process last read for them,
        // so it is the base of the next merge.
        m_memberBase = captureMemberState();
        if (m_configBackend->loadFailed()) {
            m_standInMembers = m_memberBase;
        } else {
            m_standInMembers.reset();
        }
    } else if (!m_configBackend->loadFailed()) {
        reloadMembersKeepingEdits();
    }

    // A listener can write rules, so the converted ones come first.
    followConversion();
    announceMoved(*before);

    // The store now mirrors disk, so refresh the committed baseline that
    // per-page Discard reverts to and isKeyModified() compares against. The
    // preserving mode captured it before re-applying the kept edits. With no
    // edit left, no stamped id is unsaved, so no stamp origin is needed.
    if (!preserveLocalEdits) {
        captureBaseline();
        m_namedEntryStampOrigins.clear();
    }
    announceConfigUnreadableIfMoved();
    Q_EMIT configFileRead();
}

void Settings::announceMoved(const AnnouncedState& before)
{
    // Per-screen override maps are not Q_PROPERTYs, so the NOTIFY loop below
    // doesn't cover them. They are compared against the capture so
    // settingsChanged() can fire when a reload (e.g. the daemon's
    // reloadSettings after a Save) brings in new per-screen gap / selector
    // overrides. Without this the daemon reloads the maps but its
    // settingsChanged-driven retile never runs, so per-monitor gaps never take
    // effect on save (discussion #661).
    const MemberState& membersBefore = before.members;
    const bool perScreenZoneSelectorChanged = membersBefore.zoneSelector != m_perScreenZoneSelectorSettings;
    const bool perScreenScrollingZoneSelectorChanged =
        membersBefore.scrollingZoneSelector != m_perScreenScrollingZoneSelectorSettings;
    const bool perScreenAutotileChanged = membersBefore.autotile != m_perScreenAutotileSettings;
    const bool perScreenScrollingChanged = membersBefore.scrolling != m_perScreenScrollingSettings;
    // Per-monitor gaps are config-backed and live in the per-screen autotile store.
    // A gap change must resnap already-snapped windows, the same way a global gap
    // change or a context gap rule does; the daemon binds that resnap to
    // perScreenSnappingSettingsChanged. Fire it only when the gap-dimension subset
    // changed, so an algorithm/split-only per-screen edit doesn't trigger a spurious
    // gap resnap.
    const bool perScreenGapChanged =
        Settings::perScreenGapDimensionsDiffer(membersBefore.autotile, m_perScreenAutotileSettings);
    const bool perScreenChanged = perScreenZoneSelectorChanged || perScreenScrollingZoneSelectorChanged
        || perScreenAutotileChanged || perScreenScrollingChanged;
    // The virtual-screen configs reach the screen manager through
    // virtualScreenConfigsChanged. Compared with the float tolerance of the
    // setter, so a value that only went through a JSON round trip is no change.
    const bool virtualScreensChanged = !sameSplits(membersBefore.virtualScreens, m_virtualScreenConfigs);

    // Emit NOTIFY signals for every Q_PROPERTY whose value changed. load()
    // sets members directly (not via setters), so without this loop QML
    // bindings would never see reloaded values after discard / reset.
    const bool anyChanged = emitChangedNotifyProperties(before.properties);
    emitAnimationProfileChangeIfMoved(before.animationProfile);

    // Per-mode disable lists: emit one signal per Mode whose list changed.
    // Mirrors the Q_PROPERTY loop above but keyed by (signal, mode) instead
    // of by property index. Iterates allModes so future enum extensions
    // automatically participate without touching this block. Compared in
    // canonical form, as captured: the getters return entries in rule order,
    // and setAllRules rewrites the whole rule list, so a reload can hand back
    // the same disable set in a different order for reasons that have nothing
    // to do with these lists. A raw compare would read that as a change and
    // fire disabled*Changed + settingsChanged, which on the daemon side means
    // a retile nobody asked for.
    const bool anyDisableChanged = before.hasDisableLists && announceDisableListsIfMoved(before);

    // Per-screen override maps are not Q_PROPERTYs, so the NOTIFY loop above
    // doesn't cover them. Emit their change signals here, gated on the
    // before/after comparison, so QML per-screen helpers refresh on Discard /
    // Reset and the daemon resnaps on a per-screen gap change — without firing
    // on reloads that left the maps untouched.
    // A screen rename holds them with its own (beginScreenRename): they lay
    // the outputs out, and the stores of the renamed output have not moved
    // yet.
    if (m_screenRenameDepth > 0) {
        m_heldRenameSignals.zoneSelector |= perScreenZoneSelectorChanged;
        m_heldRenameSignals.stripSelector |= perScreenScrollingZoneSelectorChanged;
        m_heldRenameSignals.autotile |= perScreenAutotileChanged;
        m_heldRenameSignals.scrolling |= perScreenScrollingChanged;
        m_heldRenameSignals.snapping |= perScreenGapChanged;
    } else {
        if (perScreenZoneSelectorChanged)
            Q_EMIT perScreenZoneSelectorSettingsChanged();
        if (perScreenScrollingZoneSelectorChanged)
            Q_EMIT perScreenScrollingZoneSelectorSettingsChanged();
        if (perScreenAutotileChanged)
            Q_EMIT perScreenAutotileSettingsChanged();
        if (perScreenScrollingChanged)
            Q_EMIT perScreenScrollingSettingsChanged();
        if (perScreenGapChanged)
            Q_EMIT perScreenSnappingSettingsChanged();
    }
    // Held during a screen rename, as the per-screen signals above. The
    // screen manager has re-keyed its cache already, and the configs here
    // move to the new id only before the rename ends.
    if (virtualScreensChanged) {
        if (m_screenRenameDepth > 0) {
            m_heldRenameSignals.virtualScreens = true;
        } else {
            Q_EMIT virtualScreenConfigsChanged();
        }
    }

    // The Editor.* settings announce themselves on their own aggregate, not
    // on settingsChanged: see ISettings::editorSettingsChanged.
    emitChangedEditorSettings(before.editor);

    // Aggregate signal: fires when any Q_PROPERTY, any per-mode disable list,
    // any per-screen override map or the virtual-screen configs changed. Each
    // of those has its own signal above, and the aggregate keeps a
    // cross-process write (daemon shortcut, D-Bus call) consistent with the
    // direct setter path, which always ends in settingsChanged
    // (`writeDisableEntries` included).
    const bool anyHostChanged = emitChangedHostValues(before.hostValues);
    const bool anyModeChanged = emitChangedEffectiveModes(before.effectiveModes);
    emitChangedValues(before.values);
    // As announceKeyWrites() does for a write.
    const QVariantMap tabsBefore = before.values.value(ConfigDefaults::scrollingTabIndicatorGroup());
    const bool tabsMoved = storedTabNumbers()
        != std::pair{tabsBefore.value(ConfigDefaults::widthKey()).toInt(),
                     tabsBefore.value(ConfigDefaults::cornerRadiusKey()).toInt()};

    syncOwnedFacadesFromBackend();

    if (anyChanged || anyModeChanged || tabsMoved || anyDisableChanged || perScreenChanged || virtualScreensChanged
        || anyHostChanged) {
        if (m_screenRenameDepth > 0) {
            m_heldRenameSignals.settings = true;
        } else {
            Q_EMIT settingsChanged();
        }
    }
}

// ── save() dispatcher ────────────────────────────────────────────────────────

// Groups that reset() deletes exhaustively. NOT used by save() — save()
// iterates the schema and lets purgeStaleKeys() handle cleanup. A group no
// schema key lives in any more (the legacy "Updates" group, for one) is not
// listed: purgeStaleKeys' second pass sweeps such husks on every save.
QStringList Settings::managedGroupNames()
{
    QStringList groups = {
        // "General" is deliberately ABSENT: it is the backend's root-group
        // CONTAINER (configbackends.cpp anchors setRootGroupName on it), the
        // reserved name groupList() never enumerates and purgeStaleKeys
        // documents as protected. Listing it here would have reset() delete
        // the root container wholesale. No schema group lives there.
        ConfigDefaults::placementGroup(), // "Placement" — per-mode enable map (Placement.EnabledModes)
        ConfigDefaults::snappingGroup(), // "Snapping"
        ConfigDefaults::tilingGroup(), // "Tiling"
        ConfigDefaults::scrollingGroup(), // "Scrolling"
        ConfigDefaults::displayGroup(), // "Display" — dead in v4 (per-mode disable lists moved to rules.json);
                                        // listed so reset() drops any husk a partial migration left in this group
        ConfigDefaults::exclusionsGroup(), // "Exclusions"
        ConfigDefaults::performanceGroup(), // "Performance"
        ConfigDefaults::shadersGroup(), // "Shaders"
        ConfigDefaults::shortcutsGroup(), // "Shortcuts" — covers Shortcuts.Global + Shortcuts.Tiling +
                                          // Shortcuts.Scrolling
        ConfigDefaults::animationsGroup(), // "Animations"
        ConfigDefaults::animationsWindowFilteringGroup(), // "Animations.WindowFiltering"
        ConfigDefaults::editorGroup(), // "Editor" — covers Editor.Shortcuts + Editor.Snapping + Editor.FillOnDrop
                                       // + Editor.Background
        ConfigDefaults::orderingGroup(), // "Ordering"
        ConfigDefaults::windowsAppearanceGroup(), // "Windows" — window border + title bar decoration
        ConfigDefaults::decorationsWindowFilteringGroup(), // "Decorations.WindowFiltering" — border-pass window filter
        ConfigDefaults::decorationsPerformanceGroup(), // "Decorations.Performance" — animation gating + blur density
        ConfigDefaults::gapsGroup(), // "Gaps" — shared inner/outer gap model
        ConfigDefaults::workspacesGroup(), // "Workspaces" — covers Workspaces.Behavior + Workspaces.Named +
                                           // Workspaces.Slots
        ConfigDefaults::decorationsGroup(), // "Decorations" — per-surface decoration tree (DecorationProfileTree blob)
                                            // + WindowFiltering + Performance sub-groups
        ConfigDefaults::overlaysGroup(), // "Overlays" — per-layout zone-overlay shader tree (OverlayShaderTree blob)
        ConfigDefaults::gesturesGroup(), // "Gestures" — touchpad gesture thresholds and per-mode bindings
    };
    // The host's own groups (HostSettingsExtension), unless a group above
    // already covers one as itself or its parent.
    for (const auto& [group, key] : hostSchemaKeys()) {
        const bool covered = std::any_of(groups.cbegin(), groups.cend(), [&group](const QString& listed) {
            return group == listed || group.startsWith(listed + QLatin1Char('.'));
        });
        if (!covered) {
            groups.append(group);
        }
    }
    return groups;
}

void Settings::deletePerScreenGroups(PhosphorConfig::IBackend* backend)
{
    const QStringList allGroups = backend->groupList();
    for (const QString& groupName : allGroups) {
        if (PerScreenPathResolver::isPerScreenPrefix(groupName)
            || groupName.startsWith(ConfigDefaults::virtualScreenGroupPrefix())) {
            backend->deleteGroup(groupName);
        }
    }
    // Explicitly remove the resolver's reserved container (e.g. the "PerScreen"
    // top-level object). groupList() hides this key entirely (it's filtered as
    // a reserved root), so the loop above never sees it — but when every
    // colon-form descendant has been individually deleted, an empty {} husk
    // can survive at the container path. Delete it directly via the raw JSON
    // path so it doesn't linger on disk after reset().
    backend->deleteGroup(PerScreenPathResolver::perScreenKey());
}

void Settings::purgeStaleKeys()
{
    // Root-level groups that must survive a save() cycle — written
    // independently of Settings::save(). Assignment rules live in
    // rules.json (rule-store sidecar) and QuickLayout slots live
    // in quicklayouts.json (separate sidecar) — neither is visible to
    // this purge after the v4 schema retired assignments.json.
    //
    // The backend's root container (where writeRootString / readRootString put
    // ungrouped keys) needs no entry here: IBackend::groupList()'s
    // reserved-name contract requires every backend to keep it out of the
    // enumeration, so Pass 2 cannot reach it. This holds against the interface
    // and not just the JsonBackend we happen to construct today.
    //
    // Root-level groups holding a host's migration scratch data must survive
    // Pass 2's blanket-delete loop. A host names such a key with a leading
    // underscore (see ConfigMigrationHost.h). A scratch value that is a JSON
    // OBJECT survives Pass 2 through the isMigrationScratch() check in the
    // loop body below (without it Pass 2's group iteration WOULD delete it). A
    // scratch ARRAY or scalar is also kept because Pass 2 does not enumerate
    // non-object root values (jsonbackend's `groupList()` filter). (The legacy
    // "Updates" group used to be carved out here too. Nothing writes or reads
    // it since the dismissed-update-version moved to the settings app's
    // QSettings, so Pass 2 now sweeps any stale husk of it like every other
    // unmanaged group.)
    const auto isMigrationScratch = [](const QString& topLevel) {
        return topLevel.startsWith(QLatin1Char('_'));
    };

    // Compute the set of paths the Store claims. These must not be
    // blanket-deleted: they hold the authoritative values Store::write
    // persisted, and nothing after the purge recreates a deleted one (save()'s
    // flush rewrites each declared key from the store's own read, which would
    // then answer the default). Their ancestor paths ("Snapping" for
    // "Snapping.Zones.Colors") must also survive as intermediate JSON nodes.
    //
    // `storeKeyPathPrefixes` covers schema keys that hold OBJECT values
    // (e.g. AnimationProfile / ShaderProfileTree under Animations).
    // JsonBackend's groupList() reports any nested object as a dot-path
    // group, so without this set pass 2 would treat the declared object
    // value as a stale group and wipe it on save.
    const auto& schema = m_store->schema();
    QSet<QString> storeGroups;
    QSet<QString> storeAncestors;
    QStringList storeKeyPathPrefixes;
    for (auto it = schema.groups.constBegin(); it != schema.groups.constEnd(); ++it) {
        const QString& groupName = it.key();
        storeGroups.insert(groupName);
        const QStringList segments = groupName.split(QLatin1Char('.'), Qt::SkipEmptyParts);
        QString ancestor;
        for (int i = 0; i + 1 < segments.size(); ++i) {
            ancestor = ancestor.isEmpty() ? segments[i] : (ancestor + QLatin1Char('.') + segments[i]);
            storeAncestors.insert(ancestor);
        }
        for (const auto& def : it.value()) {
            storeKeyPathPrefixes.append(groupName + QLatin1Char('.') + def.key);
        }
    }

    auto isStoreClaimed = [&](const QString& group) {
        if (storeGroups.contains(group) || storeAncestors.contains(group)) {
            return true;
        }
        for (const QString& prefix : storeKeyPathPrefixes) {
            if (group == prefix || group.startsWith(prefix + QLatin1Char('.'))) {
                return true;
            }
        }
        return false;
    };

    // Pass 1: per-key scalar purging inside Store-claimed paths.
    //
    // Store-declared groups: keep the declared key set, delete everything else
    // (evicts stale leftovers from renamed / removed keys).
    //
    // Store ancestor groups (e.g. "Snapping" when the schema declares
    // "Snapping.Zones.Colors"): declared set is empty, so every scalar
    // leaf key gets deleted, since no schema key lives there to keep;
    // sub-objects (the actual Store-claimed descendants) are preserved
    // because we only touch non-object children.
    auto purgeScalarsIn = [&](const QString& groupName, const QSet<QString>& declared) {
        auto g = m_configBackend->group(groupName);
        // IGroup::keyList returns scalar-leaf keys only; nested sub-groups are
        // filtered out by the backend so deleting undeclared keys here never
        // touches a Store-claimed descendant.
        const QStringList existingKeys = g->keyList();
        for (const QString& key : existingKeys) {
            // A group that the user wrote as something else stays, too.
            if (!declared.contains(key) && !m_wrongObjects.contains(groupName + QLatin1Char('.') + key)) {
                g->deleteKey(key);
            }
        }
    };

    for (auto it = schema.groups.constBegin(); it != schema.groups.constEnd(); ++it) {
        QSet<QString> declared;
        for (const auto& def : it.value()) {
            declared.insert(def.key);
        }
        purgeScalarsIn(it.key(), declared);
    }
    for (const QString& ancestor : std::as_const(storeAncestors)) {
        // Skip ancestors that are themselves Store-declared groups (e.g.
        // "Snapping.Behavior" carries its own declared keys AND hosts
        // declared descendants). The schema-loop pass above already
        // purged them with the right declared set; wiping with an empty
        // set here would delete those declared scalars.
        if (storeGroups.contains(ancestor)) {
            continue;
        }
        purgeScalarsIn(ancestor, {});
    }

    // Pass 2: anything else in the backend that isn't preserved, isn't
    // claimed by the Store, and isn't a per-screen / virtual-screen group
    // gets blanket-deleted. The per-screen and virtual-screen groups are
    // skipped because save() rewrites them from their members right after
    // (saveAllPerScreenOverrides, saveVirtualScreenConfigs).
    // One dedup set only: groupList() cannot repeat a name (JSON keys are
    // unique per object and resolver names exit at the per-screen continue),
    // so sub-paths need no tracking — the top-level set exists because many
    // sub-paths share one top level.
    QSet<QString> deletedTopLevels;
    for (const QString& groupName : m_configBackend->groupList()) {
        if (PerScreenPathResolver::isPerScreenPrefix(groupName)) {
            continue;
        }
        if (groupName.startsWith(ConfigDefaults::virtualScreenGroupPrefix())) {
            continue;
        }
        if (isStoreClaimed(groupName)) {
            continue;
        }
        const int dotIdx = groupName.indexOf(QLatin1Char('.'));
        const QString topLevel = (dotIdx >= 0) ? groupName.left(dotIdx) : groupName;
        if (deletedTopLevels.contains(topLevel) || isMigrationScratch(topLevel)) {
            continue;
        }
        // When the top-level itself is a Store ancestor, we can't delete
        // the whole thing — descend and delete only the non-claimed child.
        if (isStoreClaimed(topLevel)) {
            m_configBackend->deleteGroup(groupName);
        } else {
            m_configBackend->deleteGroup(topLevel);
            deletedTopLevels.insert(topLevel);
        }
    }
}

QList<Settings::LocalEdit> Settings::collectLocalEdits() const
{
    const SettingsPreview::Pause pause(*m_preview);
    QList<LocalEdit> edits;
    const auto& schema = m_store->schema();
    for (auto it = schema.groups.constBegin(); it != schema.groups.constEnd(); ++it) {
        for (const auto& def : it.value()) {
            if (isKeyModified(it.key(), def.key)) {
                edits.append({it.key(), def.key, m_store->readVariant(it.key(), def.key),
                              m_preview->changed().value({it.key(), def.key}) == SettingsPreview::Change::Reset});
            }
        }
    }
    return edits;
}

bool Settings::hasModifiedKeys() const
{
    return hasModifiedKeyOtherThan({});
}

bool Settings::hasUnsavedOwnEdits() const
{
    const auto replaced = replacedWrongValues();
    const bool isReplaced = std::ranges::any_of(replaced.keys(), [this](const auto& key) {
        return !m_hostKeys.contains(key);
    });
    return hasModifiedKeyOtherThan(m_hostKeys) || isReplaced || hasUnsavedScreenEdits();
}

bool Settings::hasUnsavedScreenEdits() const
{
    return captureMemberState() != m_memberBase || !m_clearedScreenMistakes.isEmpty()
        || !m_clearedSplitMistakes.isEmpty();
}

bool Settings::hasModifiedKeyOtherThan(const QList<std::pair<QString, QString>>& ignored) const
{
    const SettingsPreview::Pause pause(*m_preview);
    const auto& schema = m_store->schema();
    for (auto it = schema.groups.constBegin(); it != schema.groups.constEnd(); ++it) {
        for (const auto& def : it.value()) {
            if (isKeyModified(it.key(), def.key) && !ignored.contains(std::pair{it.key(), def.key})) {
                return true;
            }
        }
    }
    return false;
}

QVariantList Settings::namedEntriesBaseline() const
{
    return m_baseline.value(ConfigDefaults::workspacesNamedGroup()).value(ConfigDefaults::entriesKey()).toList();
}

void Settings::reapplyLocalEdits(const QList<LocalEdit>& edits, const QVariantList& namedBaseline)
{
    const QString namedGroup = ConfigDefaults::workspacesNamedGroup();
    const QString namedKey = ConfigDefaults::entriesKey();
    // Read before the edits go back, so it is what disk holds.
    const QVariantList namedOnDisk = m_store->readVariant(namedGroup, namedKey).toList();
    for (const LocalEdit& edit : edits) {
        if (edit.group == namedGroup && edit.key == namedKey) {
            NamedEntriesMerge merge =
                mergeNamedEntriesForReload(namedBaseline, edit.value.toList(), namedOnDisk, m_namedEntryStampOrigins);
            m_store->write(namedGroup, namedKey, merge.entries);
            m_namedEntryStampOrigins = std::move(merge.stampOrigins);
        } else {
            m_store->write(edit.group, edit.key, edit.value);
        }
        if (edit.isReset) {
            m_preview->addChanged({edit.group, edit.key}, SettingsPreview::Change::Reset);
        }
    }
}

bool Settings::MemberState::operator==(const MemberState& other) const
{
    return zoneSelector == other.zoneSelector && scrollingZoneSelector == other.scrollingZoneSelector
        && autotile == other.autotile && scrolling == other.scrolling
        && sameSplits(virtualScreens, other.virtualScreens);
}

Settings::MemberState Settings::captureMemberState() const
{
    return {m_perScreenZoneSelectorSettings, m_perScreenScrollingZoneSelectorSettings, m_perScreenAutotileSettings,
            m_perScreenScrollingSettings, m_virtualScreenConfigs};
}

QString Settings::configFilePath() const
{
    if (const auto* json = dynamic_cast<const PhosphorConfig::JsonBackend*>(m_configBackend)) {
        return json->filePath();
    }
    return ConfigDefaults::configFilePath();
}

int Settings::configSchemaVersion() const
{
    return m_store->schema().version;
}

bool Settings::usesConfigMigrationHost() const
{
    const ConfigMigrationHost& host = configMigrationHost();
    if (configSchemaVersion() != host.schemaVersion) {
        return false;
    }
    return host.configFilePath == nullptr || isMigrationHostConfigPath(configFilePath());
}

bool Settings::mayWriteRules()
{
    if (!m_holdsRules && !configWaitsForConversion()) {
        return true;
    }
    if (!m_isConversionReadQueued) {
        const auto file = createConfigBackend(configFilePath(), configSchemaVersion());
        const auto* const json = dynamic_cast<const PhosphorConfig::JsonBackend*>(file.get());
        // Not here, because a store asks this in the middle of a save or a load.
        m_isConversionReadQueued = json && !json->loadFailed()
            && QMetaObject::invokeMethod(
                                       this,
                                       [this] {
                                           m_isConversionReadQueued = false;
                                           reloadPreservingLocalEdits();
                                       },
                                       Qt::QueuedConnection);
    }
    return false;
}

void Settings::followConversion()
{
    if (configWaitsForConversion()) {
        m_holdsRules = true;
    } else if (configUnreadable()) {
        // Sources beside a faulty config file can wait too.
        const auto isDue = configMigrationHost().conversionIsDue;
        m_holdsRules = m_holdsRules
            || (isDue && configSchemaVersion() == configMigrationHost().schemaVersion
                && isMigrationHostConfigPath(configFilePath()) && !isConfigReadOnly(configFilePath()) && isDue({}));
    } else if (m_holdsRules) {
        m_holdsRules = false;
        m_ruleStore->load();
    }
}

void Settings::announceConfigUnreadableIfMoved()
{
    followConversion();
    const bool unreadable = configUnreadable();
    // A break found by a refused write (or a preserving reload) rather than a
    // full load leaves the members as they were, so the merge that runs when
    // the file reads cleanly again needs the base they were last read or
    // saved from. Recorded here, where every path that can find the file
    // unreadable passes.
    if (unreadable && !m_standInMembers) {
        m_standInMembers = m_memberBase;
    }
    // Held back while signals are blocked (the daemon's teardown and batch
    // paths), so the flip is announced by the next unblocked pass instead of
    // being lost to a listener.
    if (signalsBlocked()) {
        return;
    }
    const bool waits = configWaitsForConversion();
    if (m_announcedConfigUnreadable != unreadable || m_announcedConfigWaits != waits) {
        m_announcedConfigUnreadable = unreadable;
        m_announcedConfigWaits = waits;
        Q_EMIT configUnreadableChanged();
    }
}

bool Settings::configUnreadable() const
{
    return m_configBackend && m_configBackend->loadFailed();
}

bool Settings::configWaitsForConversion() const
{
    const auto* const json = dynamic_cast<const PhosphorConfig::JsonBackend*>(m_configBackend);
    return json && json->waitsForConversion();
}

bool Settings::save()
{
    // The flush can find the file broken since it was last read.
    const auto announceUnreadable = qScopeGuard([this]() {
        announceConfigUnreadableIfMoved();
    });
    // A config.json that could not be read refuses writes until a load reads
    // it cleanly again, and nothing else reparses a backend holding unsaved
    // edits. Look again here, keeping the edits, so a file the user repaired
    // since takes this save instead of refusing it until a restart.
    if (configUnreadable()) {
        reloadPreservingLocalEdits();
    }

    purgeStaleKeys();

    // Flush every Store-declared key through write() so clamp /
    // canonicalization applies to whatever the file holds. Persistence is
    // SPARSE: write() stores a default-equal value as absence, so this loop
    // also prunes frozen defaults (values an older version's save stamped
    // that still equal the current default) — a later default retune then
    // reaches existing installs instead of being shadowed. Only values that
    // differ from their schema default land on disk.
    //
    // INVARIANT: this loop iterates schema-declared keys only. Any key
    // present in the backing store but NOT in the schema is ignored here
    // and purged separately by @c purgeStaleKeys. @c Store::write rejects
    // writes to undeclared keys with a warning, so looping over
    // @c groupList() keys instead would fail closed but noisily.
    const auto& schema = m_store->schema();
    for (auto it = schema.groups.constBegin(); it != schema.groups.constEnd(); ++it) {
        for (const auto& def : it.value()) {
            // The wrong entry stays as the user wrote it.
            if (m_preview->kept().contains({it.key(), def.key})) {
                continue;
            }
            // The value of the file, not the one of a preview. The write can send a
            // signal, so the pause ends before it.
            const QVariant value = [&] {
                const SettingsPreview::Pause pause(*m_preview);
                return m_store->readVariant(it.key(), def.key);
            }();
            // The one of the base, because this is no change of a caller.
            m_store->PhosphorConfig::Store::write(it.key(), def.key, value);
        }
    }

    // Store-backed groups persist through setters on every write; the flush
    // loop above rewrites every declared key so clamp/canonicalization takes
    // effect during save(). Only the non-Store groups need explicit save calls.
    saveAllPerScreenOverrides(m_configBackend);
    saveVirtualScreenConfigs(m_configBackend);
    restoreWrongScreenEntries();

    // commit(), not sync(): the baseline moves below on a true return, so this
    // has to be a "the bytes landed" answer. sync() is allowed to return true
    // for a write it merely scheduled (JsonBackend's Deferred policy debounces
    // it), which would advance the baseline against a write that has not
    // happened and may still fail.
    const auto fileBytes = [this] {
        QFile file(configFilePath());
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    };
    const QByteArray bytesBefore = fileBytes();
    const bool isWritten = m_configBackend->commit();
    const auto* const file = dynamic_cast<const PhosphorConfig::JsonBackend*>(m_configBackend);
    if (!isWritten && file && file->lockTimedOut()
        && m_retryTimer.intervalAsDuration() > std::chrono::milliseconds::zero()) {
        m_retryTimer.start();
    } else {
        m_retryTimer.stop();
    }
    if (!isWritten) {
        // Nothing reached disk. The backend stays dirty and retries on the next
        // sync, so the values are not lost — but the baseline must NOT move:
        // it is the "what disk holds" reference per-page Discard reverts to and
        // isKeyModified() compares against. Advancing it here would tell the
        // user their unsaved edits were saved and take away their ability to
        // discard them.
        qCWarning(lcConfig) << "save: failed to write the configuration to disk — keeping the previous baseline so "
                               "the unsaved values stay discardable; the next save retries";
        return false;
    }

    // Disk now holds every change of the store. The just-saved values become
    // the new committed baseline for per-page Discard and the dirty checks.
    // The members just written become the base of the next member merge
    // (reloadMembersKeepingEdits). The file can also hold a change of another
    // process that the store reads only at its next reload.
    if (const auto* const json = dynamic_cast<const PhosphorConfig::JsonBackend*>(m_configBackend)) {
        const QJsonObject content = json->jsonRootSnapshot();
        // A commit without a change writes nothing, and then no event of the file follows.
        if (fileBytes() != bytesBefore) {
            m_ownFileContent = content;
            json->applyVersionStamp(m_ownFileContent);
        }
        // The file no longer has the entries that a change of the user replaced.
        const auto isReplaced = [&content](const ScreenMistake& mistake) {
            const QJsonValue written = ConfigMistakeDetail::entryAt(content, mistake.path);
            // The other objects beside a split are the splits of other screens.
            return mistake.entry.isObject()
                ? !ConfigMistakeDetail::hasEntries(written.toObject(), mistake.entry.toObject())
                : written != mistake.entry;
        };
        for (ScreenMistake& mistake : m_perScreenMistakes) {
            mistake.path = writtenScreenPath(mistake);
            mistake.screen = renamedScreen(mistake.screen, m_perScreenRenames);
        }
        for (ScreenMistake& mistake : m_virtualScreenMistakes) {
            mistake.path = writtenSplitPath(mistake);
        }
        m_perScreenMistakes.removeIf(isReplaced);
        m_virtualScreenMistakes.removeIf(isReplaced);
    }
    captureBaseline();
    m_memberBase = captureMemberState();
    m_clearedScreenMistakes.clear();
    m_clearedSplitMistakes.clear();
    m_perScreenRenames.clear();
    m_splitRenames.clear();
    // Disk now carries every id the settings page stamped.
    m_namedEntryStampOrigins.clear();
    return true;
}

bool Settings::exportTo(const QString& filePath)
{
    auto* json = dynamic_cast<PhosphorConfig::JsonBackend*>(m_configBackend);
    if (!json) {
        qCWarning(lcConfig) << "exportTo: backend is not JSON-backed, cannot export";
        return false;
    }

    // An unreadable config.json leaves the backend holding a stand-in: the
    // last document it read, or nothing at all for a process that started on
    // the broken file. Exporting that would write a version-stamped file that
    // imports cleanly and silently swaps the user's settings for defaults or
    // for an old state. Look again first, as save() does, so a file repaired
    // since is exported normally.
    const auto announceUnreadable = qScopeGuard([this]() {
        announceConfigUnreadableIfMoved();
    });
    if (configUnreadable()) {
        reloadPreservingLocalEdits();
        if (configUnreadable()) {
            qCWarning(lcConfig) << "exportTo: the configuration file cannot be read, so nothing was exported";
            return false;
        }
    }

    // Store-backed groups persist through their setters on every write, so the
    // backend's in-memory root already carries whatever the user currently has,
    // saved or not. The non-Store groups (per-screen overrides, virtual screen
    // configs) only reach it during save(), so write them in as well. The
    // helpers can only stage into the LIVE root, and anything left there would
    // be committed by a later sync() or the backend's flush-on-destruction.
    // So: snapshot the root and dirty flag first, stage, take the export
    // snapshot, then restore both — the staged groups reach the export
    // document only, never the live config.
    const QJsonObject liveRoot = json->jsonRootSnapshot();
    const bool wasDirty = json->isDirty();

    saveAllPerScreenOverrides(m_configBackend);
    saveVirtualScreenConfigs(m_configBackend);
    restoreWrongScreenEntries();
    QJsonObject exportRoot = json->jsonRootSnapshot();
    // sync() stamps the schema version on its way to disk, so a store that has
    // never synced carries no `_version` in memory. Apply the same stamp here
    // or the export reads back as version-less and re-runs the entire migration
    // chain when someone imports it.
    json->applyVersionStamp(exportRoot);

    json->replaceRoot(liveRoot);
    if (!wasDirty) {
        // replaceRoot marks dirty as a precaution; the root we put back is
        // exactly the one that matched disk, so restore the clean state.
        json->clearDirty();
    }

    // Deliberately no sync() and no captureBaseline(). Exporting must not
    // commit pending edits to the live config, and must not move the baseline
    // that per-page Discard reverts to.
    return PhosphorConfig::JsonBackend::writeJsonAtomically(filePath, exportRoot);
}

// ── Settings-profiles support ────────────────────────────────────────────────

bool Settings::isMachineScopedKey(const QString& group, const QString& key)
{
    const auto hostScoped = hostSettingsExtension().isMachineScopedKey;
    return hostScoped && hostScoped(group, key);
}

QVariant Settings::hostValue(const QString& group, const QString& key) const
{
    return m_store->readVariant(group, key);
}

bool Settings::setHostValue(const QString& group, const QString& key, const QVariant& value)
{
    if (!m_hostKeys.contains(std::pair{group, key})) {
        qCWarning(lcConfig) << "setHostValue: the host's settings extension does not declare" << group << key;
        return false;
    }
    // Compared after the write: the schema's coercion runs on it, so the
    // stored value may differ from the one passed in.
    const QVariant before = m_store->readVariant(group, key);
    m_store->write(group, key, value);
    if (m_store->readVariant(group, key) == before) {
        return false;
    }
    Q_EMIT hostValueChanged(group, key);
    Q_EMIT settingsChanged();
    return true;
}

void Settings::stripMachineScopedKeys(QJsonObject& config)
{
    for (auto groupIt = config.begin(); groupIt != config.end(); ++groupIt) {
        if (!groupIt.value().isObject()) {
            continue;
        }
        QJsonObject group = groupIt.value().toObject();
        bool changed = false;
        for (auto keyIt = group.begin(); keyIt != group.end();) {
            if (isMachineScopedKey(groupIt.key(), keyIt.key())) {
                keyIt = group.erase(keyIt);
                changed = true;
            } else {
                ++keyIt;
            }
        }
        if (changed) {
            groupIt.value() = group;
        }
    }
}

QJsonObject Settings::exportConfigToJson() const
{
    const SettingsPreview::Pause pause(*m_preview);
    return m_store->exportToJson();
}

QJsonObject Settings::defaultConfigJson() const
{
    // Store::defaultsToJson mirrors exportToJson's shape and version stamp;
    // delegating keeps the two snapshots field-for-field comparable, which the
    // profiles delta engine depends on. A local re-implementation here could
    // drift from exportToJson's serialization without anything noticing.
    return m_store->defaultsToJson();
}

bool Settings::applyConfigOverlayStaged(const QJsonObject& fullConfigBlob)
{
    endPreview();
    // Same snapshot / re-emit contract as load(), minus the disk round-trip:
    // snapshot the NOTIFY-able properties BEFORE mutating the store, overwrite
    // the declared keys in memory (no commit/sync), then fire the NOTIFY for
    // every property whose value actually changed. Deliberately NO
    // captureBaseline() — the store must diverge from the committed baseline so
    // the settings app reports the staged keys as unsaved edits.
    //
    // Zone colors need no special handling here: a profile captures the
    // STORED theme-fallback strings (concrete hex, or the empty
    // follow-the-palette sentinel), and the resolved getters re-read the live
    // palette on every call, so staged sentinel values track the current
    // theme immediately.
    const QVector<QVariant> propSnapshot = snapshotNotifyProperties();
    const AnimationProfileState animProfileSnapshot = animationProfileState();
    const QVector<QVariant> editorSnapshot = snapshotEditorSettings();
    const std::pair<int, int> tabNumbers = storedTabNumbers();
    const QMap<QString, bool> effectiveModesBefore = captureEffectiveModes();

    // importFromJson is additive/overwriting over declared keys: it writes
    // every key the blob carries and skips every key it does not. A
    // fully-resolved profile blob carries every declared key (defaults
    // included), so keys the profile leaves at default are written back to
    // default too. The exception is the machine-scoped keys
    // (isMachineScopedKey): the profile layer strips them from the resolved
    // blob, so the skip leaves this machine's live value, a consent latch
    // included, exactly as it was.
    // It REFUSES a blob stamped with a different schema version, writing
    // nothing — surface that instead of silently staging a no-op.
    {
        const QScopedValueRollback<bool> guard(m_syncingOwnedFacades, true);
        if (!m_store->importFromJson(fullConfigBlob)) {
            qCWarning(lcConfig) << "applyConfigOverlayStaged: store rejected the blob (schema version mismatch?)"
                                << "— nothing was staged";
            return false;
        }

        // Same repair load() runs, for the same reason and with the same
        // snapshot/re-emit contract: a shared or hand-edited profile blob can
        // carry an inconsistent width pair (kind=Fixed with value 0.5), and the
        // engine's Fixed branch would then compute qMax(1, qRound(0.5)) = ONE
        // PIXEL for every new column, for the whole session — the repair would
        // otherwise not land until the next restart or Discard. The normalizer
        // does not emit on its own, so it composes here unchanged.
        normalizeScrollingColumnWidthValue();
        reconcileEnabledModes();
    }

    syncOwnedFacadesFromBackend();

    const bool anyChanged = emitChangedNotifyProperties(propSnapshot);
    const bool anyModeChanged = emitChangedEffectiveModes(effectiveModesBefore);
    emitAnimationProfileChangeIfMoved(animProfileSnapshot);
    emitChangedEditorSettings(editorSnapshot);
    if (anyChanged || anyModeChanged || storedTabNumbers() != tabNumbers)
        Q_EMIT settingsChanged();
    return true;
}

// ── Per-page reset / discard support ────────────────────────────────────────

QVector<QVariant> Settings::snapshotNotifyProperties() const
{
    // Index-aligned to the metaobject property table so the paired
    // emitChangedNotifyProperties() can compare position-for-position.
    // Inherited QObject properties (objectName) are skipped — only Settings'
    // own NOTIFY-able readable properties participate.
    //
    // INVARIANT: every Q_PROPERTY on Settings must hold a type whose QVariant
    // comparison is meaningful (Qt builtins, POD enums, QVariantMap,
    // QStringList). Custom Q_GADGETs without a registered operator== will
    // silently miscompare here.
    const QMetaObject* mo = metaObject();
    const int propCount = mo->propertyCount();
    const int firstOwnProp = QObject::staticMetaObject.propertyCount();
    QVector<QVariant> snapshot;
    snapshot.resize(propCount);
    for (int i = firstOwnProp; i < propCount; ++i) {
        const QMetaProperty prop = mo->property(i);
        if (prop.hasNotifySignal() && prop.isReadable())
            snapshot[i] = prop.read(this);
    }
    return snapshot;
}

bool Settings::emitChangedNotifyProperties(const QVector<QVariant>& before)
{
    const QMetaObject* mo = metaObject();
    const int propCount = mo->propertyCount();
    const int firstOwnProp = QObject::staticMetaObject.propertyCount();
    bool anyChanged = false;
    for (int i = firstOwnProp; i < propCount; ++i) {
        const QMetaProperty prop = mo->property(i);
        if (!prop.hasNotifySignal() || !prop.isReadable())
            continue;
        const QVariant newValue = prop.read(this);
        if (newValue != before.value(i)) {
            anyChanged = true;
            const QMetaMethod notify = prop.notifySignal();
            notify.invoke(this, Qt::DirectConnection);
        }
    }
    return anyChanged;
}

QVector<QVariant> Settings::snapshotEditorSettings() const
{
    const QVector<EditorSettingEntry>& entries = editorSettingEntries();
    QVector<QVariant> snapshot;
    snapshot.reserve(entries.size());
    for (const EditorSettingEntry& entry : entries) {
        snapshot.append(entry.read(*this));
    }
    return snapshot;
}

bool Settings::emitChangedEditorSettings(const QVector<QVariant>& before, bool aggregate)
{
    const QVector<EditorSettingEntry>& entries = editorSettingEntries();
    bool anyChanged = false;
    for (qsizetype i = 0; i < entries.size(); ++i) {
        if (entries.at(i).read(*this) != before.value(i)) {
            Q_EMIT(this->*entries.at(i).changed)();
            anyChanged = true;
        }
    }
    if (anyChanged && aggregate) {
        Q_EMIT editorSettingsChanged();
    }
    return anyChanged;
}

QHash<QString, QVariantMap> Settings::schemaValues() const
{
    QHash<QString, QVariantMap> values;
    const auto& schema = m_store->schema();
    for (auto it = schema.groups.constBegin(); it != schema.groups.constEnd(); ++it) {
        QVariantMap groupMap;
        for (const auto& def : it.value()) {
            // readVariant returns the schema default for never-written keys, so
            // the capture always carries a concrete value per declared key.
            groupMap.insert(def.key, m_store->readVariant(it.key(), def.key));
        }
        values.insert(it.key(), groupMap);
    }
    return values;
}

void Settings::announceValue(const QString& group, const QString& key)
{
    if (!m_preview->isPaused() && m_preview->keys().contains({group, key})) {
        endPreview();
    }
    Q_EMIT valueChanged(group, key);
    if (group == ConfigDefaults::scrollingTabIndicatorGroup() && key == ConfigDefaults::styleKey()) {
        // These two move with the style, and the store writes no key for them.
        if (m_store->read<int>(group, ConfigDefaults::widthKey())
            == ConfigDefaults::scrollingTabIndicatorWidthOfStyle()) {
            Q_EMIT valueChanged(group, ConfigDefaults::widthKey());
        }
        if (m_store->read<int>(group, ConfigDefaults::cornerRadiusKey())
            == ConfigDefaults::scrollingTabIndicatorCornerRadiusOfStyle()) {
            Q_EMIT valueChanged(group, ConfigDefaults::cornerRadiusKey());
        }
    }
    syncOwnedFacadesFromBackend();
}

void Settings::emitChangedValues(const QHash<QString, QVariantMap>& before)
{
    const auto& schema = m_store->schema();
    const int styleBefore =
        before.value(ConfigDefaults::scrollingTabIndicatorGroup()).value(ConfigDefaults::styleKey()).toInt();
    for (auto it = schema.groups.constBegin(); it != schema.groups.constEnd(); ++it) {
        const QVariantMap groupBefore = before.value(it.key());
        for (const auto& def : it.value()) {
            const QVariant stored = groupBefore.value(def.key);
            // The second half is a value that moves with the style and is not
            // stored.
            if (m_store->readVariant(it.key(), def.key) != stored
                || (it.key() == ConfigDefaults::scrollingTabIndicatorGroup()
                    && value(it.key(), def.key) != tabIndicatorValueForStyle(it.key(), def.key, stored, styleBefore))) {
                Q_EMIT valueChanged(it.key(), def.key);
            }
        }
    }
}

void Settings::keepValuesOfWrongEntries()
{
    const auto* const json = dynamic_cast<const PhosphorConfig::JsonBackend*>(m_configBackend);
    if (!json) {
        return;
    }
    QMap<SettingsPreview::Key, QJsonValue> kept;
    m_wrongObjects.clear();
    for (const ConfigMistake& mistake : configMistakes(m_store->schema(), json->jsonRootSnapshot())) {
        m_wrongObjects.insert(mistake.path.join(QLatin1Char('.')));
        for (const auto& [group, key] : mistake.keys) {
            // The baseline is what the file gave before. There is none at the start.
            const QVariantMap before = m_baseline.value(group);
            kept.insert({group, key},
                        QJsonValue::fromVariant(before.contains(key) ? before.value(key)
                                                                     : m_store->schema().defaultFor(group, key)));
        }
    }
    m_preview->setKept(kept);
}

void Settings::captureBaseline()
{
    const SettingsPreview::Pause pause(*m_preview);
    m_baseline = schemaValues();
    m_baselineWrongEntries.clear();
    m_preview->setChanged({});
    const QMap<SettingsPreview::Key, QJsonValue>& kept = m_preview->kept();
    const auto* const json = dynamic_cast<const PhosphorConfig::JsonBackend*>(m_configBackend);
    if (kept.isEmpty() || !json) {
        return;
    }
    const QJsonObject root = json->jsonRootSnapshot();
    QList<SettingsPreview::Key> others = kept.keys();
    for (const ConfigMistake& mistake : configMistakes(m_store->schema(), root)) {
        m_baselineWrongEntries.append({mistake.path, ConfigMistakeDetail::entryAt(root, mistake.path), mistake.keys});
        others.removeIf([&mistake](const SettingsPreview::Key& key) {
            return mistake.keys.contains(key);
        });
    }
    // A good entry that does not suit the kept value of another one (normalizeScrollingColumnWidthValue).
    for (const SettingsPreview::Key& key : std::as_const(others)) {
        const QStringList path = key.first.split(QLatin1Char('.')) << key.second;
        m_baselineWrongEntries.append({path, ConfigMistakeDetail::entryAt(root, path), {key}});
    }
}

QMap<std::pair<QString, QString>, Settings::ReplacedValue> Settings::replacedWrongValues() const
{
    const SettingsPreview::Pause pause(*m_preview);
    QMap<std::pair<QString, QString>, ReplacedValue> values;
    for (const WrongEntry& wrong : m_baselineWrongEntries) {
        for (const auto& key : wrong.keys) {
            if (m_preview->changed().contains(key) && !m_preview->kept().contains(key)) {
                values.insert(key,
                              {m_store->readVariant(key.first, key.second),
                               m_preview->changed().value(key) == SettingsPreview::Change::Reset});
            }
        }
    }
    return values;
}

void Settings::replaceWrongEntries(const QMap<std::pair<QString, QString>, ReplacedValue>& values)
{
    for (auto it = values.cbegin(); it != values.cend(); ++it) {
        if (m_preview->kept().contains(it.key())) {
            m_store->write(it.key().first, it.key().second, it->value);
        }
        // The write of another key can have taken the entry away already.
        m_preview->addChanged(it.key(), it->isReset ? SettingsPreview::Change::Reset : SettingsPreview::Change::Write);
    }
}

void Settings::restoreWrongEntries(const ConfigKeyList& discarded)
{
    auto* const json = dynamic_cast<PhosphorConfig::JsonBackend*>(m_configBackend);
    auto changed = m_preview->changed();
    for (const auto& key : discarded) {
        changed.remove(key);
    }
    m_preview->setChanged(changed);
    for (const WrongEntry& wrong : std::as_const(m_baselineWrongEntries)) {
        QMap<SettingsPreview::Key, QJsonValue> kept = m_preview->kept();
        const bool isGone = std::ranges::any_of(wrong.keys, [&](const auto& key) {
            return discarded.contains(key) && !kept.contains(key);
        });
        // A reset of another key can equal the baseline.
        const bool isBaseline = std::ranges::none_of(wrong.keys, [&](const auto& key) {
            return changed.contains(key) || isKeyModified(key.first, key.second);
        });
        if (!isGone || !isBaseline) {
            continue;
        }
        json->replaceRoot(ConfigMistakeDetail::withEntry(json->jsonRootSnapshot(), wrong.path, wrong.entry));
        for (const auto& key : wrong.keys) {
            kept.insert(key, QJsonValue::fromVariant(m_baseline.value(key.first).value(key.second)));
        }
        m_preview->setKept(kept);
    }
}

bool Settings::isKeyModified(const QString& group, const QString& key) const
{
    const SettingsPreview::Pause pause(*m_preview);
    return m_store->readVariant(group, key) != m_baseline.value(group).value(key);
}

Settings::AnimationProfileState Settings::animationProfileState() const
{
    return {m_store->readVariant(ConfigDefaults::animationsGroup(), ConfigDefaults::animationProfileKey()),
            hasExplicitAnimationProfile()};
}

void Settings::emitAnimationProfileChangeIfMoved(const AnimationProfileState& before)
{
    if (animationProfileState() != before) {
        Q_EMIT animationProfileChanged();
    }
}

std::pair<int, int> Settings::storedTabNumbers() const
{
    const QString group = ConfigDefaults::scrollingTabIndicatorGroup();
    return {m_store->read<int>(group, ConfigDefaults::widthKey()),
            m_store->read<int>(group, ConfigDefaults::cornerRadiusKey())};
}

Settings::KeyWriteState Settings::captureKeyWriteState() const
{
    return {animationProfileState(), snapshotNotifyProperties(), snapshotEditorSettings(),
            snapshotHostValues(),    storedTabNumbers(),         captureEffectiveModes()};
}

bool Settings::announceKeyWrites(const KeyWriteState& before, bool asSetter)
{
    normalizeScrollingColumnWidthValue();
    const bool profileMoved = animationProfileState() != before.animationProfile;
    emitAnimationProfileChangeIfMoved(before.animationProfile);
    // The Editor.* settings announce on their own aggregate
    // (editorSettingsChanged), never on settingsChanged, unless the write
    // stands in for a setter: an Editor.* setter fires its own signal and
    // settingsChanged.
    const bool editorMoved = emitChangedEditorSettings(before.editor, /*aggregate=*/!asSetter);
    const bool hostMoved = emitChangedHostValues(before.hostValues);
    const bool propertyMoved = emitChangedNotifyProperties(before.properties);
    const bool modeMoved = emitChangedEffectiveModes(before.effectiveModes);
    // A number can replace the same number of the style. No property moves then,
    // but the key is an edit that the user can save.
    const bool tabsMoved = storedTabNumbers() != before.tabNumbers;
    syncOwnedFacadesFromBackend();
    const bool anyMoved = propertyMoved || modeMoved || hostMoved || editorMoved || profileMoved || tabsMoved;
    if (propertyMoved || modeMoved || hostMoved || tabsMoved || (asSetter && anyMoved)) {
        Q_EMIT settingsChanged();
    }
    return anyMoved;
}

void Settings::finishPartialDiscard(const ConfigKeyList& keys)
{
    // A path that went and came back is the last one of its tree. A setter also leaves out what no reader gets.
    const auto isSame = [this](const ConfigKey& key) {
        const QVariant value = m_store->readVariant(key.first, key.second);
        const QVariant before = m_baseline.value(key.first).value(key.second);
        if (value == before) {
            return true;
        }
        if (key == ConfigKey(ConfigDefaults::animationsGroup(), ConfigDefaults::shaderProfileTreeKey())) {
            return shaderProfileTree() == committedShaderProfileTree();
        }
        if (key == ConfigKey(ConfigDefaults::decorationsGroup(), ConfigDefaults::decorationProfileTreeKey())
            && settings_detail::isSameDecoration(decorationProfileTree(), committedDecorationProfileTree())) {
            return true;
        }
        const QString overridesKey = QStringLiteral("overrides");
        QVariantMap tree = value.toMap();
        QVariantMap treeBefore = before.toMap();
        return !tree.isEmpty()
            && std::ranges::is_permutation(tree.take(overridesKey).toList(), treeBefore.take(overridesKey).toList())
            && tree == treeBefore;
    };
    ConfigKeyList discarded;
    ConfigKeyList reset;
    {
        const SettingsPreview::Pause pause(*m_preview);
        for (const ConfigKey& key : keys) {
            if (isSame(key)) {
                const bool isReset =
                    m_preview->changed().value(key, SettingsPreview::Change::Write) == SettingsPreview::Change::Reset;
                (isReset ? reset : discarded).append(key);
            }
        }
    }
    discardKeys(discarded);
    // These get the committed value too, and their wrong entry does not come back.
    const KeyWriteState before = captureKeyWriteState();
    for (const ConfigKey& key : std::as_const(reset)) {
        if (isKeyModified(key.first, key.second)) {
            m_store->write(key.first, key.second, m_baseline.value(key.first).value(key.second));
        }
    }
    announceKeyWrites(before, /*asSetter=*/false);
}

void Settings::discardKeys(const ConfigKeyList& keys)
{
    endPreview();
    const KeyWriteState before = captureKeyWriteState();
    const QVariantMap beforeMap = enabledModes();
    bool discardedMap = false;
    {
        const QScopedValueRollback<bool> guard(m_syncingOwnedFacades, true);
        for (const ConfigKey& gk : keys) {
            if (gk.first == ConfigDefaults::placementGroup() && gk.second == ConfigDefaults::enabledModesKey()) {
                discardedMap = true;
            }
            // Only keys captured in the committed baseline (i.e. schema-declared) can
            // be reverted; a mistyped manifest entry would otherwise write a default-
            // constructed QVariant() over a live value. Skip it instead.
            const auto groupIt = m_baseline.constFind(gk.first);
            if (groupIt == m_baseline.constEnd())
                continue;
            const auto keyIt = groupIt->constFind(gk.second);
            if (keyIt == groupIt->constEnd())
                continue;
            // Revert to the committed baseline, but only when it actually differs, so
            // an unmodified key in the list is not needlessly re-written. write() runs
            // the schema validator, so the reverted value lands in its canonical form
            // (matching what a fresh load() would produce).
            if (m_store->readVariant(gk.first, gk.second) != *keyIt)
                m_store->write(gk.first, gk.second, *keyIt);
        }

        // Keep Placement.EnabledModes and legacy <Mode>.Enabled synchronized.
        if (discardedMap) {
            const QVariantMap revertedMap = enabledModes();
            for (const QLatin1StringView mode : {PhosphorLayout::ModeId::Snapping, PhosphorLayout::ModeId::Autotile,
                                                 PhosphorLayout::ModeId::Scrolling}) {
                const QString modeId(mode);
                const auto legacy = settings_facade_detail::legacyModeSwitchFor(modeId);
                if (!legacy.has_value()) {
                    continue;
                }
                if (revertedMap.contains(modeId) && revertedMap.value(modeId).typeId() == QMetaType::Bool) {
                    const bool mapVal = revertedMap.value(modeId).toBool();
                    if (m_store->read<bool>(legacy->group, legacy->key) != mapVal) {
                        m_store->write(legacy->group, legacy->key, mapVal);
                    }
                } else if (beforeMap.contains(modeId)) {
                    const QVariant baseVal = m_baseline.value(legacy->group).value(legacy->key, legacy->defaultValue);
                    if (m_store->readVariant(legacy->group, legacy->key) != baseVal) {
                        m_store->write(legacy->group, legacy->key, baseVal);
                    }
                }
            }
        }
        const QVariantMap baseMap =
            m_baseline.value(ConfigDefaults::placementGroup()).value(ConfigDefaults::enabledModesKey()).toMap();
        QVariantMap curMap = enabledModes();
        bool mapAdjusted = false;
        for (const ConfigKey& gk : keys) {
            const QString modeId = settings_facade_detail::modeIdForLegacySwitch(gk.first, gk.second);
            if (modeId.isEmpty()) {
                continue;
            }
            const bool baseHas = baseMap.contains(modeId) && baseMap.value(modeId).typeId() == QMetaType::Bool;
            const bool curHas = curMap.contains(modeId) && curMap.value(modeId).typeId() == QMetaType::Bool;
            if (baseHas) {
                if (!curHas || curMap.value(modeId).toBool() != baseMap.value(modeId).toBool()) {
                    curMap.insert(modeId, baseMap.value(modeId).toBool());
                    mapAdjusted = true;
                }
            } else if (curHas) {
                curMap.remove(modeId);
                mapAdjusted = true;
            }
        }
        if (mapAdjusted) {
            m_store->write(ConfigDefaults::placementGroup(), ConfigDefaults::enabledModesKey(), curMap);
        }
    }
    restoreWrongEntries(keys);
    announceKeyWrites(before, /*asSetter=*/false);
}

void Settings::resetKeys(const ConfigKeyList& keys)
{
    endPreview();
    const KeyWriteState before = captureKeyWriteState();
    const QVariantMap beforeMap = enabledModes();
    bool resetMap = false;
    {
        const QScopedValueRollback<bool> guard(m_syncingOwnedFacades, true);
        for (const ConfigKey& gk : keys) {
            if (gk.first == ConfigDefaults::placementGroup() && gk.second == ConfigDefaults::enabledModesKey()) {
                resetMap = true;
            }
            m_store->reset(gk.first, gk.second);
        }
        if (resetMap) {
            for (const QLatin1StringView mode : {PhosphorLayout::ModeId::Snapping, PhosphorLayout::ModeId::Autotile,
                                                 PhosphorLayout::ModeId::Scrolling}) {
                const QString modeId(mode);
                if (!beforeMap.contains(modeId)) {
                    continue;
                }
                const auto legacy = settings_facade_detail::legacyModeSwitchFor(modeId);
                if (legacy.has_value()) {
                    m_store->reset(legacy->group, legacy->key);
                }
            }
        }
        QVariantMap curMap = enabledModes();
        bool mapAdjusted = false;
        for (const ConfigKey& gk : keys) {
            const QString modeId = settings_facade_detail::modeIdForLegacySwitch(gk.first, gk.second);
            if (!modeId.isEmpty() && curMap.contains(modeId)) {
                curMap.remove(modeId);
                mapAdjusted = true;
            }
        }
        if (mapAdjusted) {
            m_store->write(ConfigDefaults::placementGroup(), ConfigDefaults::enabledModesKey(), curMap);
        }
    }
    announceKeyWrites(before, /*asSetter=*/false);
}

const PhosphorConfig::Schema& Settings::schema() const
{
    return m_store->schema();
}

QVariant Settings::value(const QString& group, const QString& key) const
{
    if (!m_store->schema().findKey(group, key)) {
        return {};
    }
    return tabIndicatorValueForStyle(group, key, m_store->readVariant(group, key), scrollingTabIndicatorStyle());
}

bool Settings::setValue(const QString& group, const QString& key, const QVariant& value)
{
    if (!m_store->schema().findKey(group, key)) {
        qCWarning(lcConfig) << "setValue: the schema does not declare" << group << key;
        return false;
    }
    if (m_hostKeys.contains(std::pair{group, key})) {
        return setHostValue(group, key, value);
    }
    const bool isMapKey = group == ConfigDefaults::placementGroup() && key == ConfigDefaults::enabledModesKey();
    const QString legacyModeId = settings_facade_detail::modeIdForLegacySwitch(group, key);
    if (isMapKey || !legacyModeId.isEmpty()) {
        endPreview();
    }
    const KeyWriteState before = captureKeyWriteState();

    if (isMapKey) {
        const QVariantMap oldMap = enabledModes();
        QList<ConfigKey> written;
        {
            const QScopedValueRollback<bool> guard(m_syncingOwnedFacades, true);
            {
                QSignalBlocker silent(m_store.get());
                m_store->write(group, key, value);
                const QVariantMap newMap = enabledModes();
                if (newMap != oldMap) {
                    written.append({group, key});
                }
                for (const QLatin1StringView mode : {PhosphorLayout::ModeId::Snapping, PhosphorLayout::ModeId::Autotile,
                                                     PhosphorLayout::ModeId::Scrolling}) {
                    const QString modeId(mode);
                    const auto legacy = settings_facade_detail::legacyModeSwitchFor(modeId);
                    if (!legacy.has_value()) {
                        continue;
                    }
                    const bool legacyBefore = m_store->read<bool>(legacy->group, legacy->key);
                    if (newMap.contains(modeId) && newMap.value(modeId).typeId() == QMetaType::Bool) {
                        const bool mapVal = newMap.value(modeId).toBool();
                        if (legacyBefore != mapVal) {
                            m_store->write(legacy->group, legacy->key, mapVal);
                            written.append({legacy->group, legacy->key});
                        }
                    } else if (oldMap.contains(modeId) && legacyBefore != legacy->defaultValue) {
                        m_store->reset(legacy->group, legacy->key);
                        written.append({legacy->group, legacy->key});
                    }
                }
            }
            for (const ConfigKey& gk : std::as_const(written)) {
                announceValue(gk.first, gk.second);
            }
        }
    } else if (!legacyModeId.isEmpty()) {
        const bool legacyBefore = m_store->read<bool>(group, key);
        QVariantMap map = enabledModes();
        bool mapWritten = false;
        bool legacyWritten = false;
        {
            const QScopedValueRollback<bool> guard(m_syncingOwnedFacades, true);
            {
                QSignalBlocker silent(m_store.get());
                m_store->write(group, key, value);
                const bool legacyAfter = m_store->read<bool>(group, key);
                legacyWritten = legacyAfter != legacyBefore;
                if (map.contains(legacyModeId) && map.value(legacyModeId).typeId() == QMetaType::Bool
                    && map.value(legacyModeId).toBool() != legacyAfter) {
                    map.insert(legacyModeId, legacyAfter);
                    m_store->write(ConfigDefaults::placementGroup(), ConfigDefaults::enabledModesKey(), map);
                    mapWritten = true;
                }
            }
            if (legacyWritten) {
                announceValue(group, key);
            }
            if (mapWritten) {
                announceValue(ConfigDefaults::placementGroup(), ConfigDefaults::enabledModesKey());
            }
        }
    } else {
        const QScopedValueRollback<bool> guard(m_syncingOwnedFacades, true);
        m_store->write(group, key, value);
    }
    return announceKeyWrites(before, /*asSetter=*/true);
}

QVector<QVariant> Settings::snapshotHostValues() const
{
    QVector<QVariant> snapshot;
    snapshot.reserve(m_hostKeys.size());
    for (const auto& [group, key] : m_hostKeys) {
        snapshot.append(m_store->readVariant(group, key));
    }
    return snapshot;
}

bool Settings::emitChangedHostValues(const QVector<QVariant>& before)
{
    bool anyChanged = false;
    for (qsizetype i = 0; i < m_hostKeys.size(); ++i) {
        const auto& [group, key] = m_hostKeys.at(i);
        if (m_store->readVariant(group, key) != before.value(i)) {
            anyChanged = true;
            Q_EMIT hostValueChanged(group, key);
        }
    }
    return anyChanged;
}

void Settings::connectRuleStoreGapReactivity()
{
    // No null guard: every constructor sets m_ruleStore to either the
    // injected store or the owned fallback, so null is unreachable (reset()
    // and the other consumers deref it unguarded for the same reason).
    // The global and per-screen gaps are config-backed now, so nothing here
    // seeds them. Only the context (per-mode / per-desktop / per-activity) gap
    // rules remain rule-backed and feed the geometry cascade — seed their
    // fingerprint so the first rulesChanged emit compares against a real snapshot.
    // The conversion of an old config makes rules.json too, and it takes an existing one as its own result.
    m_ruleStore->setSaveCondition([settings = QPointer<Settings>(this)] {
        return !settings || settings->mayWriteRules();
    });
    m_cachedGapRuleSlices = gapRuleSlices();
    connect(m_ruleStore, &PhosphorRules::RuleStore::rulesChanged, this, [this](bool /*persisted*/) {
        onRuleStoreChanged();
    });
}

void Settings::onRuleStoreChanged()
{
    // Global inner/outer gaps are config-backed; their NOTIFY is owned by the
    // gap setters, not this handler.
    //
    // A rule edit can also change a context (per-mode / per-desktop / per-
    // activity) gap rule, which feeds the geometry cascade (mergeConfigPerScreen-
    // Gaps folds config per-monitor gaps under these rule overrides). Re-sync the
    // geometry consumers — the daemon's perScreenSnappingSettingsChanged handler
    // reschedules the gap resnap, and its settingsChanged handler re-runs the
    // per-screen autotile config (updateEngineScreens) plus
    // refreshConfigFromSettings — but ONLY when a gap action somewhere in the rule
    // set actually changed. Emitting on every rulesChanged made a mode/assignment
    // toggle (also a rule write) fire settingsChanged, which drove the daemon to
    // re-resolve the default assignment and immediately revert the toggle. The
    // slices cover every rule carrying a gap action, so non-gap rule writes no
    // longer trigger a gap re-sync.
    QList<GapRuleSlice> slices = gapRuleSlices();
    if (slices != m_cachedGapRuleSlices) {
        m_cachedGapRuleSlices = std::move(slices);
        // A screen rename moves the output's gap rules before its other
        // per-screen stores. The re-sync waits for endScreenRename.
        if (m_screenRenameDepth > 0) {
            m_heldRenameSignals.autotile = true;
            m_heldRenameSignals.snapping = true;
            m_heldRenameSignals.settings = true;
            return;
        }
        Q_EMIT perScreenAutotileSettingsChanged();
        Q_EMIT perScreenSnappingSettingsChanged();
        Q_EMIT settingsChanged();
    }
}

// Every rule carrying a gap action (the context per-mode / per-desktop /
// per-activity gap rules), reduced to what decides its gap contribution, used
// to gate the gap re-sync in onRuleStoreChanged so only a real gap edit fires
// it, never a mode/assignment/border rule write. A gap value is not the only
// such edit: switching a gap rule off, changing what it matches, or moving it
// past another gap rule changes the resolved gaps too.
//
// Ordered the way RuleEvaluator walks rules (descending priority, ties by list
// order), and the raw priority itself is left out. Adding or reordering an
// unrelated rule renumbers the priorities of every rule after it, and a
// compare on the numbers would read that churn as a gap edit. The relative
// order of the gap rules is what the cascade sees, and the list position
// carries exactly that.
QList<Settings::GapRuleSlice> Settings::gapRuleSlices() const
{
    // No null guard — same constructor invariant connectRuleStoreGapReactivity
    // documents.
    static const QSet<QString> gapTypes = {QString(PhosphorEngineRules::ActionType::SetInnerGap),
                                           QString(PhosphorEngineRules::ActionType::SetOuterGap),
                                           QString(PhosphorEngineRules::ActionType::SetUsePerSideOuterGap),
                                           QString(PhosphorEngineRules::ActionType::SetOuterGapTop),
                                           QString(PhosphorEngineRules::ActionType::SetOuterGapBottom),
                                           QString(PhosphorEngineRules::ActionType::SetOuterGapLeft),
                                           QString(PhosphorEngineRules::ActionType::SetOuterGapRight)};
    struct Ranked
    {
        int priority;
        GapRuleSlice slice;
    };
    QList<Ranked> ranked;
    for (const PhosphorRules::Rule& rule : m_ruleStore->ruleSet().rules()) {
        GapRuleSlice slice{rule.id, rule.enabled, rule.match, {}};
        for (const PhosphorRules::RuleAction& action : rule.actions) {
            if (gapTypes.contains(action.type)) {
                slice.gapActions.append(action);
            }
        }
        if (!slice.gapActions.isEmpty()) {
            ranked.append({rule.priority, std::move(slice)});
        }
    }
    std::stable_sort(ranked.begin(), ranked.end(), [](const Ranked& a, const Ranked& b) {
        return a.priority > b.priority;
    });
    QList<GapRuleSlice> slices;
    slices.reserve(ranked.size());
    for (Ranked& entry : ranked) {
        slices.append(std::move(entry.slice));
    }
    return slices;
}

// ── reset ────────────────────────────────────────────────────────────────────

QString Settings::rulesFilePath() const
{
    return m_ruleStore->filePath();
}

bool Settings::reset()
{
    endPreview();
    const auto announceUnreadable = qScopeGuard([this]() {
        announceConfigUnreadableIfMoved();
    });
    // Same look-again as save(): a config.json repaired since it failed to
    // read must not keep refusing the reset that would overwrite it. If it
    // still cannot be read, refuse now, before anything below touches the
    // store: the write would be refused anyway, and backing out of the
    // deletions afterwards costs the unsaved edits more work to keep.
    if (configUnreadable()) {
        reloadPreservingLocalEdits();
        if (configUnreadable()) {
            qCWarning(lcConfig) << "reset: the configuration file cannot be read, so nothing was reset";
            m_resetProblem = ResetProblem::ConfigUnreadable;
            return false;
        }
    }
    // The same for rules.json. The file can also have disable lists that are
    // not in memory yet: a repaired file, or a list that another process just
    // wrote. The reset must take these too, so read the file again. A load
    // drops the rules that an earlier refused save left in memory only, so
    // write them before it when the file can be read.
    {
        const AnnouncedState beforeRules = captureAnnouncedState(true);
        if (m_ruleStore->loadFailed()) {
            m_ruleStore->load();
        }
        bool readable = !m_ruleStore->loadFailed() && m_ruleStore->commitAllRules(m_ruleStore->ruleSet().rules());
        if (readable) {
            m_ruleStore->load();
            readable = !m_ruleStore->loadFailed();
        }
        if (announceDisableListsIfMoved(beforeRules)) {
            Q_EMIT settingsChanged();
        }
        if (!readable) {
            qCWarning(lcConfig) << "reset: the rules file cannot be read or written, so nothing was reset";
            m_resetProblem = ResetProblem::RulesNotWritten;
            return false;
        }
    }
    // The disable lists as they are now. The rest of the state is captured
    // after the rules are written.
    const AnnouncedState listsBeforeReset = captureAnnouncedState(true);

    // Per-mode disable lists live in rules.json as DisableEngine context
    // rules, so drop every such rule (assignment, animation and exclude rules
    // are untouched: reset() only owns the settings surface). They go FIRST:
    // commitAllRules() changes nothing when it fails, and these few rules are
    // easy to put back when the write of config.json fails.
    const QList<PhosphorRules::Rule> rulesBeforeReset = m_ruleStore->ruleSet().rules();
    QList<PhosphorRules::Rule> kept;
    for (const PhosphorRules::Rule& rule : rulesBeforeReset) {
        if (!PhosphorEngineRules::ContextRuleBridge::disableRuleMode(rule)) {
            kept.append(rule);
        }
    }
    const bool hadDisableRules = kept.size() != rulesBeforeReset.size();
    if (!m_ruleStore->commitAllRules(kept)) {
        qCWarning(lcConfig) << "reset: failed to write the rules file, so nothing was reset";
        m_resetProblem = ResetProblem::RulesNotWritten;
        return false;
    }

    // Kept so a refused commit (an I/O error, or a file broken since it was
    // last read) can put them back instead of losing them with the deletions,
    // with the baseline the named-workspace edit was made against, which the
    // put-back merges with disk like a preserving reload does.
    const QList<LocalEdit> editsBeforeReset = collectLocalEdits();
    const auto replacedBeforeReset = replacedWrongValues();
    const QVariantList namedBaselineBeforeReset = namedEntriesBaseline();

    // Everything the closing reload announces, captured BEFORE the groups go.
    // A reload's own capture would be taken after the clear, by which point the
    // store already answers with defaults, so its diff would see no change and
    // fire nothing. Without this a factory reset restored every value silently
    // and QML bindings kept painting the old ones until the app was restarted:
    // the user-visible shape of that bug is "Reset to Defaults did nothing".
    // Handing this one capture to that reload also keeps every signal,
    // settingsChanged() included, to one emission. A listener of the rules can
    // reload config.json while they are written, so all of this is captured
    // after that. The lists are the ones from before.
    AnnouncedState beforeReset = captureAnnouncedState(false);
    beforeReset.hasDisableLists = true;
    beforeReset.disabledMonitors = listsBeforeReset.disabledMonitors;
    beforeReset.disabledDesktops = listsBeforeReset.disabledDesktops;
    beforeReset.disabledActivities = listsBeforeReset.disabledActivities;

    // Read config.json again, because a delete removes only the keys that this
    // process read. A key that another process just wrote would survive the
    // reset. The unsaved edits go here too, and editsBeforeReset has them for
    // a failed write.
    m_configBackend->reparseConfiguration();

    // Delete all managed groups (reset nukes everything).
    for (const QString& groupName : managedGroupNames()) {
        m_configBackend->deleteGroup(groupName);
    }
    // The root-group container ("General") is deliberately NOT in
    // managedGroupNames (it is the reserved root groupList() never
    // enumerates), but a host's migration can leave legacy ungrouped
    // keys in it (an older INI config's ungrouped keys land there) that
    // purgeStaleKeys cannot reach. A factory reset is the one sweep that
    // may clear that husk.
    m_configBackend->deleteGroup(ConfigDefaults::generalGroup());
    deletePerScreenGroups(m_configBackend);
    if (auto* const json = dynamic_cast<PhosphorConfig::JsonBackend*>(m_configBackend)) {
        // A group that the user wrote as something else is no group for the backend.
        QJsonObject root = json->jsonRootSnapshot();
        const QStringList names = root.keys();
        for (const QString& name : names) {
            if (managedGroupNames().contains(name) || name == PerScreenPathResolver::perScreenKey()
                || name.startsWith(ConfigDefaults::virtualScreenGroupPrefix())) {
                root.remove(name);
            }
        }
        json->replaceRoot(root);
    }
    // commit(), not sync(), for the same reason save() uses it: sync() is
    // allowed to return true for a write it merely scheduled (JsonBackend's
    // Deferred policy debounces it). The result decides whether the session file
    // goes too, or the disable rules come back.
    //
    // The session file goes last, because nothing can put it back. Returning
    // on a failure is safe because deleteGroup only mutated the backend's
    // in-memory root, and the reparse below discards those deletions and
    // restores the live state.
    if (!m_configBackend->commit()) {
        qCWarning(lcConfig) << "reset: failed to write the cleared configuration to disk — the deletions were "
                               "dropped and the previous values remain";
        // Back out of the deletions, which were in memory only, and put the
        // unsaved edits back over what the file holds. Nothing is announced
        // until all of it is back, because a listener reads every setting.
        // The steps are the ones of reloadFromDisk's preserving branch: the
        // width pair is repaired before the baseline, and again after a kept
        // edit to one half of it. The store is silent there too.
        m_configBackend->reparseConfiguration();
        keepValuesOfWrongEntries();
        QSignalBlocker silent(m_store.get());
        normalizeScrollingColumnWidthValue();
        reconcileEnabledModes();
        captureBaseline();
        reapplyLocalEdits(editsBeforeReset, namedBaselineBeforeReset);
        replaceWrongEntries(replacedBeforeReset);
        normalizeScrollingColumnWidthValue();
        reconcileEnabledModes();
        silent.unblock();
        if (!m_configBackend->loadFailed()) {
            reloadMembersKeepingEdits();
        }
        // The disable rules come back after that, because a listener of the
        // rule store can read or reload these settings.
        const auto restoreRules = [&] {
            // Half a reset is worse than a wait.
            const PhosphorFsLoader::FileLock::ScopedTimeout longWait{
                std::chrono::milliseconds(PhosphorFsLoader::FileLock::DefaultTimeoutMs)};
            return m_ruleStore->commitAllRules(rulesBeforeReset);
        };
        const bool rulesRestored = !hadDisableRules || restoreRules();
        if (!rulesRestored) {
            qCWarning(lcConfig) << "reset: failed to put the disable rules back, so they stay reset";
        }
        m_resetProblem = rulesRestored ? ResetProblem::ConfigNotWritten : ResetProblem::OnlyDisableLists;
        // Compares everything with the state before the reset. It is silent
        // when the restore is complete, and one round of signals for anything
        // that moved, such as a value that another process wrote, or the
        // disable lists when they stay reset.
        reloadFromDisk(true, &beforeReset);
        return false;
    }
    const QString sessionPath = ConfigDefaults::sessionFilePathBeside(configFilePath());
    if (!sessionPath.isEmpty() && !QFile::remove(sessionPath) && QFile::exists(sessionPath)) {
        qCWarning(lcConfig) << "Failed to remove session file:" << sessionPath;
    }

    // The full reload: reparses config.json, reloads the per-screen members
    // and the owned rule store, announces every change against beforeReset,
    // and closes with captureBaseline(), so the baseline already describes
    // exactly what disk holds. No value from before the reset counts.
    m_memberBase = {};
    reloadFromDisk(false, &beforeReset);

    qCInfo(lcConfig) << "Settings reset to defaults";
    m_resetProblem = ResetProblem::None;
    return true;
}

} // namespace PhosphorEngineRuntime
