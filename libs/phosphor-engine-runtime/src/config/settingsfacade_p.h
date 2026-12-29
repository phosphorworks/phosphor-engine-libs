// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorConfig/IBackend.h>
#include <PhosphorConfig/Schema.h>
#include <PhosphorConfig/Store.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/ConfigKeys.h>
#include <PhosphorEngineRuntime/ConfigLogging.h>
#include <PhosphorEngineRuntime/ConfigMigrationHost.h>
#include <PhosphorEngineRuntime/SettingsSchema.h>
#include <PhosphorLayoutApi/ModeId.h>
#include <PhosphorZones/AssignmentEntry.h>

#include <QJsonObject>
#include <QJsonValue>
#include <QMap>
#include <QMetaMethod>
#include <QMetaObject>
#include <QMetaProperty>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QUuid>
#include <QVariant>
#include <QVariantMap>
#include <QVector>

#include <functional>
#include <optional>
#include <utility>

namespace PhosphorEngineRuntime::settings_facade_detail {

struct LegacyModeSwitch
{
    QString group;
    QString key;
    bool defaultValue = true;
};

[[nodiscard]] inline std::optional<LegacyModeSwitch> legacyModeSwitchFor(const QString& modeId)
{
    if (modeId == PhosphorLayout::ModeId::Snapping) {
        return LegacyModeSwitch{ConfigDefaults::snappingGroup(), ConfigDefaults::enabledKey(),
                                ConfigDefaults::snappingEnabled()};
    }
    if (modeId == PhosphorLayout::ModeId::Autotile) {
        return LegacyModeSwitch{ConfigDefaults::tilingGroup(), ConfigDefaults::enabledKey(),
                                ConfigDefaults::autotileEnabled()};
    }
    if (modeId == PhosphorLayout::ModeId::Scrolling) {
        return LegacyModeSwitch{ConfigDefaults::scrollingGroup(), ConfigDefaults::enabledKey(),
                                ConfigDefaults::scrollingEnabled()};
    }
    return std::nullopt;
}

[[nodiscard]] inline QString modeIdForLegacySwitch(const QString& group, const QString& key)
{
    if (key != ConfigDefaults::enabledKey()) {
        return {};
    }
    if (group == ConfigDefaults::snappingGroup()) {
        return QString(PhosphorLayout::ModeId::Snapping);
    }
    if (group == ConfigDefaults::tilingGroup()) {
        return QString(PhosphorLayout::ModeId::Autotile);
    }
    if (group == ConfigDefaults::scrollingGroup()) {
        return QString(PhosphorLayout::ModeId::Scrolling);
    }
    return {};
}

[[nodiscard]] inline int schemaVersionForBackend(const PhosphorConfig::IBackend* backend)
{
    if (backend != nullptr) {
        const auto [stampKey, stampVersion] = backend->versionStamp();
        if (!stampKey.isEmpty() && stampKey == ConfigKeys::versionKey() && stampVersion >= 1) {
            return stampVersion;
        }
    }
    return configSchemaVersion();
}

[[nodiscard]] inline QString normalizeUuidString(const QString& uuidStr)
{
    if (uuidStr.isEmpty()) {
        return QString();
    }
    const QUuid uuid = QUuid::fromString(uuidStr);
    if (uuid.isNull()) {
        qCWarning(lcConfig) << "Invalid UUID string in config, ignoring:" << uuidStr;
        return QString();
    }
    return uuid.toString();
}

/// Canonicalize a default layout id, preserving the NoSnappingLayout sentinel
/// and returning std::nullopt for a non-empty malformed UUID.
[[nodiscard]] inline std::optional<QString> normalizeDefaultLayoutId(const QString& layoutId)
{
    const QString normalized = layoutId == PhosphorZones::NoSnappingLayout ? layoutId : normalizeUuidString(layoutId);
    if (normalized.isEmpty() && !layoutId.isEmpty()) {
        return std::nullopt;
    }
    return normalized;
}

/// Reads an explicit boolean override for @p modeId from Placement.EnabledModes
/// when present. Placement.EnabledModes takes precedence over legacy
/// `<Mode>.Enabled` switches.
[[nodiscard]] inline std::optional<bool> readEnabledModesEntry(PhosphorConfig::IBackend* backend, const QString& modeId)
{
    if (backend == nullptr || !PhosphorLayout::ModeId::isValid(modeId)) {
        return std::nullopt;
    }
    const QJsonValue raw = backend->readGroupJson(ConfigDefaults::placementGroup(), ConfigDefaults::enabledModesKey());
    if (!raw.isObject()) {
        return std::nullopt;
    }
    const QVariantMap map = canonicalEnabledModes(raw.toObject().toVariantMap()).toMap();
    const auto it = map.constFind(modeId);
    if (it != map.constEnd() && it.value().typeId() == QMetaType::Bool) {
        return it.value().toBool();
    }
    return std::nullopt;
}

/// Reads the persisted Placement.EnabledModes map (bypassing any active
/// read-only preview overlay).
[[nodiscard]] inline QVariantMap readPersistedEnabledModes(PhosphorConfig::IBackend* backend)
{
    if (backend == nullptr) {
        return {};
    }
    auto group = backend->persistedGroup(ConfigDefaults::placementGroup());
    const QJsonValue raw = group->readJson(ConfigDefaults::enabledModesKey());
    if (!raw.isObject()) {
        return {};
    }
    return canonicalEnabledModes(raw.toObject().toVariantMap()).toMap();
}

/// Reads the persisted legacy `<Mode>.Enabled` switch (bypassing any active
/// read-only preview overlay).
[[nodiscard]] inline bool readPersistedLegacyModeSwitch(PhosphorConfig::IBackend* backend, const QString& modeId,
                                                        bool defaultEnabled)
{
    const auto legacy = legacyModeSwitchFor(modeId);
    if (!legacy.has_value()) {
        return defaultEnabled;
    }
    if (backend == nullptr) {
        return legacy->defaultValue;
    }
    auto group = backend->persistedGroup(legacy->group);
    return group->readBool(legacy->key, legacy->defaultValue);
}

[[nodiscard]] inline bool readLegacyModeSwitch(PhosphorConfig::IBackend* backend, const QString& modeId,
                                               bool defaultEnabled)
{
    const auto legacy = legacyModeSwitchFor(modeId);
    if (!legacy.has_value()) {
        return defaultEnabled;
    }
    if (backend == nullptr) {
        return legacy->defaultValue;
    }
    return backend->readGroupBool(legacy->group, legacy->key, legacy->defaultValue);
}

/// Writes the persisted legacy `<Mode>.Enabled` switch (bypassing any active
/// read-only preview overlay). Returns true when persisted state changed.
inline bool writeLegacyModeSwitch(PhosphorConfig::IBackend* backend, const QString& modeId, bool enabled)
{
    if (backend == nullptr) {
        return false;
    }
    const auto legacy = legacyModeSwitchFor(modeId);
    if (!legacy.has_value()) {
        return false;
    }
    auto group = backend->persistedGroup(legacy->group);
    const bool hadKey = group->hasKey(legacy->key);
    const bool currentValue = hadKey ? group->readBool(legacy->key, legacy->defaultValue) : legacy->defaultValue;
    if (enabled == legacy->defaultValue) {
        if (!hadKey) {
            return false;
        }
        group->deleteKey(legacy->key);
        return true;
    }
    if (hadKey && currentValue == enabled) {
        return false;
    }
    group->writeBool(legacy->key, enabled);
    return true;
}

/// Deletes any persisted legacy `<Mode>.Enabled` key for @p modeId. Returns
/// true when a key was deleted.
inline bool clearLegacyModeSwitch(PhosphorConfig::IBackend* backend, const QString& modeId)
{
    if (backend == nullptr) {
        return false;
    }
    const auto legacy = legacyModeSwitchFor(modeId);
    if (!legacy.has_value()) {
        return false;
    }
    auto group = backend->persistedGroup(legacy->group);
    if (!group->hasKey(legacy->key)) {
        return false;
    }
    group->deleteKey(legacy->key);
    return true;
}

/// Keeps persisted Placement.EnabledModes.<modeId> aligned when a legacy
/// mode-enabled setter changes a built-in mode and an explicit override already
/// exists in Placement.EnabledModes. Leaves Placement.EnabledModes untouched
/// when no entry exists yet so sparse default configs stay minimal.
inline bool syncEnabledModesIfPresent(PhosphorConfig::IBackend* backend, const QString& modeId, bool enabled)
{
    if (backend == nullptr || !PhosphorLayout::ModeId::isValid(modeId)) {
        return false;
    }
    auto group = backend->persistedGroup(ConfigDefaults::placementGroup());
    const QJsonValue raw = group->readJson(ConfigDefaults::enabledModesKey());
    if (!raw.isObject()) {
        return false;
    }
    QVariantMap map = canonicalEnabledModes(raw.toObject().toVariantMap()).toMap();
    if (!map.contains(modeId)) {
        return false;
    }
    if (map.value(modeId).toBool() == enabled) {
        return false;
    }
    map.insert(modeId, enabled);
    group->writeJson(ConfigDefaults::enabledModesKey(), QJsonObject::fromVariantMap(map));
    return true;
}

[[nodiscard]] inline QMap<QString, bool> captureEffectiveModeStates(const QVariantMap& enabledModesMap,
                                                                    const std::function<bool(const QString&)>& readMode)
{
    QMap<QString, bool> states;
    for (const QLatin1StringView mode :
         {PhosphorLayout::ModeId::Snapping, PhosphorLayout::ModeId::Autotile, PhosphorLayout::ModeId::Scrolling}) {
        const QString id(mode);
        states.insert(id, readMode(id));
    }
    for (auto it = enabledModesMap.constBegin(); it != enabledModesMap.constEnd(); ++it) {
        if (PhosphorLayout::ModeId::isValid(it.key()) && it.value().typeId() == QMetaType::Bool) {
            states.insert(it.key(), it.value().toBool());
        }
    }
    return states;
}

template<typename EmitFn>
[[nodiscard]] inline bool emitChangedEffectiveModeStates(const QMap<QString, bool>& before,
                                                         const QMap<QString, bool>& after, EmitFn&& emitModeChanged)
{
    bool anyChanged = false;
    QSet<QString> keys;
    for (auto it = before.constBegin(); it != before.constEnd(); ++it) {
        keys.insert(it.key());
    }
    for (auto it = after.constBegin(); it != after.constEnd(); ++it) {
        keys.insert(it.key());
    }
    QStringList sortedKeys(keys.cbegin(), keys.cend());
    sortedKeys.sort();
    for (const QString& modeId : std::as_const(sortedKeys)) {
        const bool hadBefore = before.contains(modeId);
        const bool hasAfter = after.contains(modeId);
        const bool valBefore = before.value(modeId, true);
        const bool valAfter = after.value(modeId, true);
        if (valBefore != valAfter || (!legacyModeSwitchFor(modeId).has_value() && !hadBefore && hasAfter)) {
            anyChanged = true;
            emitModeChanged(modeId, valAfter);
        }
    }
    return anyChanged;
}

[[nodiscard]] inline QVector<QVariant> snapshotNotifyProperties(const QObject* object)
{
    const QMetaObject* mo = object->metaObject();
    const int propCount = mo->propertyCount();
    const int firstOwnProp = QObject::staticMetaObject.propertyCount();
    QVector<QVariant> snapshot;
    snapshot.resize(propCount);
    for (int i = firstOwnProp; i < propCount; ++i) {
        const QMetaProperty prop = mo->property(i);
        if (prop.hasNotifySignal() && prop.isReadable()) {
            snapshot[i] = prop.read(object);
        }
    }
    return snapshot;
}

inline void updateSnapshotProperty(const QObject* object, QVector<QVariant>& snapshot, const char* propertyName)
{
    const QMetaObject* mo = object->metaObject();
    const int idx = mo->indexOfProperty(propertyName);
    Q_ASSERT(idx >= 0);
    if (idx >= 0 && idx < snapshot.size()) {
        const QMetaProperty prop = mo->property(idx);
        if (prop.hasNotifySignal() && prop.isReadable()) {
            snapshot[idx] = prop.read(object);
        }
    }
}

[[nodiscard]] inline bool emitChangedNotifyProperties(QObject* object, const QVector<QVariant>& before,
                                                      const QVector<QVariant>& after)
{
    const QMetaObject* mo = object->metaObject();
    const int propCount = mo->propertyCount();
    const int firstOwnProp = QObject::staticMetaObject.propertyCount();
    bool anyChanged = false;
    for (int i = firstOwnProp; i < propCount; ++i) {
        const QMetaProperty prop = mo->property(i);
        if (!prop.hasNotifySignal() || !prop.isReadable()) {
            continue;
        }
        if (after.value(i) != before.value(i)) {
            anyChanged = true;
            const QMetaMethod notify = prop.notifySignal();
            notify.invoke(object, Qt::DirectConnection);
        }
    }
    return anyChanged;
}

template<typename T, typename Facade, typename SignalFn>
inline bool writeScalar(PhosphorConfig::Store& store, Facade* self, QVector<QVariant>& snapshot,
                        const char* propertyName, const QString& group, const QString& key, const T& value,
                        SignalFn signal)
{
    const T before = store.read<T>(group, key);
    store.write(group, key, value);
    const T after = store.read<T>(group, key);
    if (after == before) {
        return false;
    }
    updateSnapshotProperty(self, snapshot, propertyName);
    Q_EMIT(self->*signal)();
    Q_EMIT self->settingsChanged();
    return true;
}

template<typename Facade, typename SignalFn>
inline bool writeDouble(PhosphorConfig::Store& store, Facade* self, QVector<QVariant>& snapshot,
                        const char* propertyName, const QString& group, const QString& key, qreal value,
                        SignalFn signal)
{
    const qreal before = store.read<double>(group, key);
    store.write(group, key, value);
    const qreal after = store.read<double>(group, key);
    if (qFuzzyCompare(1.0 + before, 1.0 + after)) {
        return false;
    }
    updateSnapshotProperty(self, snapshot, propertyName);
    Q_EMIT(self->*signal)();
    Q_EMIT self->settingsChanged();
    return true;
}

} // namespace PhosphorEngineRuntime::settings_facade_detail
