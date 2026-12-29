// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRuntime/PlacementCoreSettings.h>

#include "config/settingsfacade_p.h"

#include <PhosphorConfig/IBackend.h>
#include <PhosphorConfig/Store.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/SettingsSchema.h>
#include <PhosphorLayoutApi/ModeId.h>

namespace PhosphorEngineRuntime {

using namespace settings_facade_detail;

namespace {

bool mirrorEnabledModesToLegacySwitches(PhosphorConfig::IBackend* backend, const QVariantMap& beforeMap,
                                        const QVariantMap& afterMap)
{
    bool legacyChanged = false;
    for (const QLatin1StringView mode :
         {PhosphorLayout::ModeId::Snapping, PhosphorLayout::ModeId::Autotile, PhosphorLayout::ModeId::Scrolling}) {
        const QString modeId(mode);
        const auto it = afterMap.constFind(modeId);
        if (it != afterMap.constEnd() && it.value().typeId() == QMetaType::Bool) {
            legacyChanged |= writeLegacyModeSwitch(backend, modeId, it.value().toBool());
        } else if (beforeMap.contains(modeId)) {
            legacyChanged |= clearLegacyModeSwitch(backend, modeId);
        }
    }
    return legacyChanged;
}

} // namespace

PlacementCoreSettings::PlacementCoreSettings(PhosphorConfig::IBackend* backend, QObject* parent)
    : QObject(parent)
    , m_backend(backend)
    , m_store(std::make_unique<PhosphorConfig::Store>(backend, buildSchema(backend), this))
    , m_lastSnapshot(snapshotNotifyProperties(this))
    , m_lastEffectiveModes(captureEffectiveModes())
{
}

PlacementCoreSettings::~PlacementCoreSettings() = default;

PhosphorConfig::Schema PlacementCoreSettings::buildSchema(const PhosphorConfig::IBackend* backend)
{
    PhosphorConfig::Schema schema;
    schema.version = schemaVersionForBackend(backend);
    schema.versionKey = ConfigKeys::versionKey();

    appendPlacementSchema(schema);
    appendBehaviorSchema(schema);
    appendGapsSchema(schema);
    appendWindowsSchema(schema);
    appendShadersSchema(schema);
    appendOverlayShadersSchema(schema);
    appendAnimationsSchema(schema);
    appendPerformanceSchema(schema);
    appendExclusionsSchema(schema);
    appendDisplaySchema(schema);
    appendWorkspacesSchema(schema);
    appendDecorationsSchema(schema);
    appendGesturesSchema(schema);
    appendEditorSchema(schema);
    appendOrderingSchema(schema);

    if (const auto append = hostSettingsExtension().appendSchema) {
        append(schema);
    }
    return schema;
}

QMap<QString, bool> PlacementCoreSettings::captureEffectiveModes() const
{
    return captureEffectiveModeStates(enabledModes(), [this](const QString& modeId) {
        return isModeEnabled(modeId, true);
    });
}

QVariantMap PlacementCoreSettings::enabledModes() const
{
    return m_store->read<QVariantMap>(ConfigDefaults::placementGroup(), ConfigDefaults::enabledModesKey());
}

bool PlacementCoreSettings::isModeEnabled(const QString& modeId, bool defaultEnabled) const
{
    if (!PhosphorLayout::ModeId::isValid(modeId)) {
        return false;
    }
    const QVariantMap map = enabledModes();
    const auto it = map.constFind(modeId);
    if (it != map.constEnd() && it.value().typeId() == QMetaType::Bool) {
        return it.value().toBool();
    }
    return readLegacyModeSwitch(m_backend, modeId, defaultEnabled);
}

void PlacementCoreSettings::setModeEnabled(const QString& modeId, bool enabled)
{
    if (!PhosphorLayout::ModeId::isValid(modeId)) {
        return;
    }
    const QVariantMap effectiveMapBefore = enabledModes();
    const bool effectiveBefore = isModeEnabled(modeId, true);

    QVariantMap persistedMap = readPersistedEnabledModes(m_backend);
    const bool persistedHadEntry =
        persistedMap.contains(modeId) && persistedMap.value(modeId).typeId() == QMetaType::Bool;
    const auto legacy = legacyModeSwitchFor(modeId);
    const bool persistedLegacy =
        legacy.has_value() ? readPersistedLegacyModeSwitch(m_backend, modeId, legacy->defaultValue) : enabled;
    const bool persistedEffective = persistedHadEntry ? persistedMap.value(modeId).toBool() : persistedLegacy;
    const bool persistedLegacyMatches = !legacy.has_value() || persistedLegacy == enabled;

    // Keep sparse configs minimal: for a built-in mode with no explicit map
    // override whose persisted effective and legacy values already match, do nothing.
    if (legacy.has_value() && !persistedHadEntry && persistedEffective == enabled && persistedLegacyMatches) {
        return;
    }

    const bool mapChanged = !persistedHadEntry || persistedMap.value(modeId).toBool() != enabled;
    if (mapChanged) {
        persistedMap.insert(modeId, enabled);
        m_store->write(ConfigDefaults::placementGroup(), ConfigDefaults::enabledModesKey(), persistedMap);
    }
    const bool legacyChanged = writeLegacyModeSwitch(m_backend, modeId, enabled);
    if (!mapChanged && !legacyChanged) {
        return;
    }

    updateSnapshotProperty(this, m_lastSnapshot, "enabledModes");
    m_lastEffectiveModes = captureEffectiveModes();

    const QVariantMap effectiveMapAfter = enabledModes();
    const bool effectiveAfter = isModeEnabled(modeId, true);
    if (effectiveMapAfter != effectiveMapBefore) {
        Q_EMIT enabledModesChanged();
    }
    const bool effectiveHadEntryBefore =
        effectiveMapBefore.contains(modeId) && effectiveMapBefore.value(modeId).typeId() == QMetaType::Bool;
    const bool effectiveHasEntryAfter =
        effectiveMapAfter.contains(modeId) && effectiveMapAfter.value(modeId).typeId() == QMetaType::Bool;
    if (effectiveBefore != effectiveAfter
        || (!legacy.has_value() && !effectiveHadEntryBefore && effectiveHasEntryAfter)) {
        Q_EMIT modeEnabledChanged(modeId, effectiveAfter);
    }
    Q_EMIT settingsChanged();
}

void PlacementCoreSettings::clearModeEnabled(const QString& modeId)
{
    if (!PhosphorLayout::ModeId::isValid(modeId)) {
        return;
    }
    const QVariantMap effectiveMapBefore = enabledModes();
    const bool beforeEffective = isModeEnabled(modeId, true);

    QVariantMap persistedMap = readPersistedEnabledModes(m_backend);
    const bool hadPersistedMapEntry = persistedMap.contains(modeId);
    const bool legacyCleared = clearLegacyModeSwitch(m_backend, modeId);
    if (!hadPersistedMapEntry && !legacyCleared) {
        return;
    }

    if (hadPersistedMapEntry) {
        persistedMap.remove(modeId);
        m_store->write(ConfigDefaults::placementGroup(), ConfigDefaults::enabledModesKey(), persistedMap);
    }

    updateSnapshotProperty(this, m_lastSnapshot, "enabledModes");
    m_lastEffectiveModes = captureEffectiveModes();

    const QVariantMap effectiveMapAfter = enabledModes();
    const bool afterEffective = isModeEnabled(modeId, true);
    if (effectiveMapAfter != effectiveMapBefore) {
        Q_EMIT enabledModesChanged();
    }
    if (beforeEffective != afterEffective) {
        Q_EMIT modeEnabledChanged(modeId, afterEffective);
    }
    Q_EMIT settingsChanged();
}

int PlacementCoreSettings::innerGap() const
{
    return m_store->read<int>(ConfigDefaults::gapsGroup(), ConfigDefaults::innerGapKey());
}

void PlacementCoreSettings::setInnerGap(int gap)
{
    writeScalar<int>(*m_store, this, m_lastSnapshot, "innerGap", ConfigDefaults::gapsGroup(),
                     ConfigDefaults::innerGapKey(), gap, &PlacementCoreSettings::innerGapChanged);
}

int PlacementCoreSettings::outerGap() const
{
    return m_store->read<int>(ConfigDefaults::gapsGroup(), ConfigDefaults::outerGapKey());
}

void PlacementCoreSettings::setOuterGap(int gap)
{
    writeScalar<int>(*m_store, this, m_lastSnapshot, "outerGap", ConfigDefaults::gapsGroup(),
                     ConfigDefaults::outerGapKey(), gap, &PlacementCoreSettings::outerGapChanged);
}

bool PlacementCoreSettings::usePerSideOuterGap() const
{
    return m_store->read<bool>(ConfigDefaults::gapsGroup(), ConfigDefaults::usePerSideOuterGapKey());
}

void PlacementCoreSettings::setUsePerSideOuterGap(bool usePerSide)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "usePerSideOuterGap", ConfigDefaults::gapsGroup(),
                      ConfigDefaults::usePerSideOuterGapKey(), usePerSide,
                      &PlacementCoreSettings::usePerSideOuterGapChanged);
}

int PlacementCoreSettings::outerGapTop() const
{
    return m_store->read<int>(ConfigDefaults::gapsGroup(), ConfigDefaults::outerGapTopKey());
}

void PlacementCoreSettings::setOuterGapTop(int gap)
{
    writeScalar<int>(*m_store, this, m_lastSnapshot, "outerGapTop", ConfigDefaults::gapsGroup(),
                     ConfigDefaults::outerGapTopKey(), gap, &PlacementCoreSettings::outerGapTopChanged);
}

int PlacementCoreSettings::outerGapBottom() const
{
    return m_store->read<int>(ConfigDefaults::gapsGroup(), ConfigDefaults::outerGapBottomKey());
}

void PlacementCoreSettings::setOuterGapBottom(int gap)
{
    writeScalar<int>(*m_store, this, m_lastSnapshot, "outerGapBottom", ConfigDefaults::gapsGroup(),
                     ConfigDefaults::outerGapBottomKey(), gap, &PlacementCoreSettings::outerGapBottomChanged);
}

int PlacementCoreSettings::outerGapLeft() const
{
    return m_store->read<int>(ConfigDefaults::gapsGroup(), ConfigDefaults::outerGapLeftKey());
}

void PlacementCoreSettings::setOuterGapLeft(int gap)
{
    writeScalar<int>(*m_store, this, m_lastSnapshot, "outerGapLeft", ConfigDefaults::gapsGroup(),
                     ConfigDefaults::outerGapLeftKey(), gap, &PlacementCoreSettings::outerGapLeftChanged);
}

int PlacementCoreSettings::outerGapRight() const
{
    return m_store->read<int>(ConfigDefaults::gapsGroup(), ConfigDefaults::outerGapRightKey());
}

void PlacementCoreSettings::setOuterGapRight(int gap)
{
    writeScalar<int>(*m_store, this, m_lastSnapshot, "outerGapRight", ConfigDefaults::gapsGroup(),
                     ConfigDefaults::outerGapRightKey(), gap, &PlacementCoreSettings::outerGapRightChanged);
}

QString PlacementCoreSettings::defaultLayoutId() const
{
    return m_store->read<QString>(ConfigDefaults::snappingBehaviorWindowHandlingGroup(),
                                  ConfigDefaults::defaultLayoutIdKey());
}

void PlacementCoreSettings::setDefaultLayoutId(const QString& layoutId)
{
    const std::optional<QString> normalized = normalizeDefaultLayoutId(layoutId);
    if (!normalized.has_value()) {
        return;
    }
    writeScalar<QString>(*m_store, this, m_lastSnapshot, "defaultLayoutId",
                         ConfigDefaults::snappingBehaviorWindowHandlingGroup(), ConfigDefaults::defaultLayoutIdKey(),
                         *normalized, &PlacementCoreSettings::defaultLayoutIdChanged);
}

bool PlacementCoreSettings::suppressDefaultLayoutAssignment() const
{
    return m_store->read<bool>(ConfigDefaults::snappingBehaviorWindowHandlingGroup(),
                               ConfigDefaults::suppressDefaultLayoutAssignmentKey());
}

void PlacementCoreSettings::setSuppressDefaultLayoutAssignment(bool suppress)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "suppressDefaultLayoutAssignment",
                      ConfigDefaults::snappingBehaviorWindowHandlingGroup(),
                      ConfigDefaults::suppressDefaultLayoutAssignmentKey(), suppress,
                      &PlacementCoreSettings::suppressDefaultLayoutAssignmentChanged);
}

bool PlacementCoreSettings::sessionOnlyLayoutSwitches() const
{
    return m_store->read<bool>(ConfigDefaults::snappingBehaviorWindowHandlingGroup(),
                               ConfigDefaults::sessionOnlyLayoutSwitchesKey());
}

void PlacementCoreSettings::setSessionOnlyLayoutSwitches(bool sessionOnly)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "sessionOnlyLayoutSwitches",
                      ConfigDefaults::snappingBehaviorWindowHandlingGroup(),
                      ConfigDefaults::sessionOnlyLayoutSwitchesKey(), sessionOnly,
                      &PlacementCoreSettings::sessionOnlyLayoutSwitchesChanged);
}

bool PlacementCoreSettings::showOsd() const
{
    return m_store->read<bool>(ConfigDefaults::snappingEffectsGroup(), ConfigDefaults::showOsdKey());
}

void PlacementCoreSettings::setShowOsd(bool show)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "showOsd", ConfigDefaults::snappingEffectsGroup(),
                      ConfigDefaults::showOsdKey(), show, &PlacementCoreSettings::showOsdChanged);
}

bool PlacementCoreSettings::showOsdOnLayoutSwitch() const
{
    return m_store->read<bool>(ConfigDefaults::snappingEffectsGroup(), ConfigDefaults::osdOnLayoutSwitchKey());
}

void PlacementCoreSettings::setShowOsdOnLayoutSwitch(bool show)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "showOsdOnLayoutSwitch", ConfigDefaults::snappingEffectsGroup(),
                      ConfigDefaults::osdOnLayoutSwitchKey(), show,
                      &PlacementCoreSettings::showOsdOnLayoutSwitchChanged);
}

bool PlacementCoreSettings::showOsdOnDesktopSwitch() const
{
    return m_store->read<bool>(ConfigDefaults::snappingEffectsGroup(), ConfigDefaults::osdOnDesktopSwitchKey());
}

void PlacementCoreSettings::setShowOsdOnDesktopSwitch(bool show)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "showOsdOnDesktopSwitch", ConfigDefaults::snappingEffectsGroup(),
                      ConfigDefaults::osdOnDesktopSwitchKey(), show,
                      &PlacementCoreSettings::showOsdOnDesktopSwitchChanged);
}

bool PlacementCoreSettings::showNavigationOsd() const
{
    return m_store->read<bool>(ConfigDefaults::snappingEffectsGroup(), ConfigDefaults::navigationOsdKey());
}

void PlacementCoreSettings::setShowNavigationOsd(bool show)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "showNavigationOsd", ConfigDefaults::snappingEffectsGroup(),
                      ConfigDefaults::navigationOsdKey(), show, &PlacementCoreSettings::showNavigationOsdChanged);
}

int PlacementCoreSettings::minimumWindowWidth() const
{
    return m_store->read<int>(ConfigDefaults::exclusionsGroup(), ConfigDefaults::minimumWindowWidthKey());
}

void PlacementCoreSettings::setMinimumWindowWidth(int width)
{
    writeScalar<int>(*m_store, this, m_lastSnapshot, "minimumWindowWidth", ConfigDefaults::exclusionsGroup(),
                     ConfigDefaults::minimumWindowWidthKey(), width, &PlacementCoreSettings::minimumWindowWidthChanged);
}

int PlacementCoreSettings::minimumWindowHeight() const
{
    return m_store->read<int>(ConfigDefaults::exclusionsGroup(), ConfigDefaults::minimumWindowHeightKey());
}

void PlacementCoreSettings::setMinimumWindowHeight(int height)
{
    writeScalar<int>(*m_store, this, m_lastSnapshot, "minimumWindowHeight", ConfigDefaults::exclusionsGroup(),
                     ConfigDefaults::minimumWindowHeightKey(), height,
                     &PlacementCoreSettings::minimumWindowHeightChanged);
}

int PlacementCoreSettings::pollIntervalMs() const
{
    return m_store->read<int>(ConfigDefaults::performanceGroup(), ConfigDefaults::pollIntervalMsKey());
}

void PlacementCoreSettings::setPollIntervalMs(int interval)
{
    writeScalar<int>(*m_store, this, m_lastSnapshot, "pollIntervalMs", ConfigDefaults::performanceGroup(),
                     ConfigDefaults::pollIntervalMsKey(), interval, &PlacementCoreSettings::pollIntervalMsChanged);
}

int PlacementCoreSettings::minimumZoneSizePx() const
{
    return m_store->read<int>(ConfigDefaults::performanceGroup(), ConfigDefaults::minimumZoneSizePxKey());
}

void PlacementCoreSettings::setMinimumZoneSizePx(int size)
{
    writeScalar<int>(*m_store, this, m_lastSnapshot, "minimumZoneSizePx", ConfigDefaults::performanceGroup(),
                     ConfigDefaults::minimumZoneSizePxKey(), size, &PlacementCoreSettings::minimumZoneSizePxChanged);
}

int PlacementCoreSettings::minimumZoneDisplaySizePx() const
{
    return m_store->read<int>(ConfigDefaults::performanceGroup(), ConfigDefaults::minimumZoneDisplaySizePxKey());
}

void PlacementCoreSettings::setMinimumZoneDisplaySizePx(int size)
{
    writeScalar<int>(*m_store, this, m_lastSnapshot, "minimumZoneDisplaySizePx", ConfigDefaults::performanceGroup(),
                     ConfigDefaults::minimumZoneDisplaySizePxKey(), size,
                     &PlacementCoreSettings::minimumZoneDisplaySizePxChanged);
}

bool PlacementCoreSettings::animationsEnabled() const
{
    return m_store->read<bool>(ConfigDefaults::animationsGroup(), ConfigDefaults::enabledKey());
}

void PlacementCoreSettings::setAnimationsEnabled(bool enabled)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "animationsEnabled", ConfigDefaults::animationsGroup(),
                      ConfigDefaults::enabledKey(), enabled, &PlacementCoreSettings::animationsEnabledChanged);
}

bool PlacementCoreSettings::gesturesEnabled() const
{
    return m_store->read<bool>(ConfigDefaults::gesturesGroup(), ConfigDefaults::enabledKey());
}

void PlacementCoreSettings::setGesturesEnabled(bool enabled)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "gesturesEnabled", ConfigDefaults::gesturesGroup(),
                      ConfigDefaults::enabledKey(), enabled, &PlacementCoreSettings::gesturesEnabledChanged);
}

bool PlacementCoreSettings::showWindowBorder() const
{
    return m_store->read<bool>(ConfigDefaults::windowsAppearanceGroup(), ConfigDefaults::showBorderKey());
}

void PlacementCoreSettings::setShowWindowBorder(bool show)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "showWindowBorder", ConfigDefaults::windowsAppearanceGroup(),
                      ConfigDefaults::showBorderKey(), show, &PlacementCoreSettings::showWindowBorderChanged);
}

int PlacementCoreSettings::windowBorderWidth() const
{
    return m_store->read<int>(ConfigDefaults::windowsAppearanceGroup(), ConfigDefaults::widthKey());
}

void PlacementCoreSettings::setWindowBorderWidth(int width)
{
    writeScalar<int>(*m_store, this, m_lastSnapshot, "windowBorderWidth", ConfigDefaults::windowsAppearanceGroup(),
                     ConfigDefaults::widthKey(), width, &PlacementCoreSettings::windowBorderWidthChanged);
}

int PlacementCoreSettings::windowBorderRadius() const
{
    return m_store->read<int>(ConfigDefaults::windowsAppearanceGroup(), ConfigDefaults::radiusKey());
}

void PlacementCoreSettings::setWindowBorderRadius(int radius)
{
    writeScalar<int>(*m_store, this, m_lastSnapshot, "windowBorderRadius", ConfigDefaults::windowsAppearanceGroup(),
                     ConfigDefaults::radiusKey(), radius, &PlacementCoreSettings::windowBorderRadiusChanged);
}

bool PlacementCoreSettings::hideWindowTitleBars() const
{
    return m_store->read<bool>(ConfigDefaults::windowsAppearanceGroup(), ConfigDefaults::hideTitleBarsKey());
}

void PlacementCoreSettings::setHideWindowTitleBars(bool hide)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "hideWindowTitleBars", ConfigDefaults::windowsAppearanceGroup(),
                      ConfigDefaults::hideTitleBarsKey(), hide, &PlacementCoreSettings::hideWindowTitleBarsChanged);
}

QVariant PlacementCoreSettings::readValue(const QString& group, const QString& key) const
{
    return m_store->readVariant(group, key);
}

void PlacementCoreSettings::writeValue(const QString& group, const QString& key, const QVariant& value)
{
    const bool isEnabledModesKey =
        group == ConfigDefaults::placementGroup() && key == ConfigDefaults::enabledModesKey();
    const bool known = m_store->schema().findKey(group, key) != nullptr;
    const QVariant before = known ? m_store->readVariant(group, key) : QVariant();
    const QVariantMap persistedBefore = isEnabledModesKey ? readPersistedEnabledModes(m_backend) : QVariantMap{};
    m_store->write(group, key, value);
    bool persistedChanged = false;
    if (isEnabledModesKey) {
        const QVariantMap persistedAfter = readPersistedEnabledModes(m_backend);
        const bool legacyChanged = mirrorEnabledModesToLegacySwitches(m_backend, persistedBefore, persistedAfter);
        persistedChanged = persistedBefore != persistedAfter || legacyChanged;
    }
    const QVariant after = known ? m_store->readVariant(group, key) : QVariant();
    const bool changed = (known && before != after) || persistedChanged;
    const bool signaled = syncFromBackendInternal();
    if (changed && !signaled) {
        Q_EMIT settingsChanged();
    }
}

void PlacementCoreSettings::resetKey(const QString& group, const QString& key)
{
    const bool isEnabledModesKey =
        group == ConfigDefaults::placementGroup() && key == ConfigDefaults::enabledModesKey();
    const bool known = m_store->schema().findKey(group, key) != nullptr;
    const QVariant before = known ? m_store->readVariant(group, key) : QVariant();
    const QVariantMap persistedBefore = isEnabledModesKey ? readPersistedEnabledModes(m_backend) : QVariantMap{};
    m_store->reset(group, key);
    bool persistedChanged = false;
    if (isEnabledModesKey) {
        const QVariantMap persistedAfter = readPersistedEnabledModes(m_backend);
        const bool legacyChanged = mirrorEnabledModesToLegacySwitches(m_backend, persistedBefore, persistedAfter);
        persistedChanged = persistedBefore != persistedAfter || legacyChanged;
    }
    const QVariant after = known ? m_store->readVariant(group, key) : QVariant();
    const bool changed = (known && before != after) || persistedChanged;
    const bool signaled = syncFromBackendInternal();
    if (changed && !signaled) {
        Q_EMIT settingsChanged();
    }
}

bool PlacementCoreSettings::save()
{
    return m_store->commit();
}

void PlacementCoreSettings::reload()
{
    if (m_backend != nullptr) {
        m_backend->reparseConfiguration();
    }
    syncFromBackend();
}

bool PlacementCoreSettings::syncFromBackendInternal()
{
    const QVector<QVariant> beforeProps = m_lastSnapshot;
    const QMap<QString, bool> beforeModes = m_lastEffectiveModes;
    m_lastSnapshot = snapshotNotifyProperties(this);
    m_lastEffectiveModes = captureEffectiveModes();

    const bool anyPropChanged = emitChangedNotifyProperties(this, beforeProps, m_lastSnapshot);
    const bool anyModeChanged =
        emitChangedEffectiveModeStates(beforeModes, m_lastEffectiveModes, [this](const QString& modeId, bool enabled) {
            Q_EMIT modeEnabledChanged(modeId, enabled);
        });
    if (anyPropChanged || anyModeChanged) {
        Q_EMIT settingsChanged();
        return true;
    }
    return false;
}

void PlacementCoreSettings::syncFromBackend()
{
    (void)syncFromBackendInternal();
}

} // namespace PhosphorEngineRuntime
