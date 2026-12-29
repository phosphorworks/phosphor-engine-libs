// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRuntime/SnappingSettings.h>

#include "config/settings/settings_detail.h"
#include "config/settingsfacade_p.h"

#include <PhosphorConfig/IBackend.h>
#include <PhosphorConfig/Store.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/ConfigLogging.h>
#include <PhosphorEngineRuntime/SettingsSchema.h>
#include <PhosphorLayoutApi/ModeId.h>

namespace PhosphorEngineRuntime {

using namespace settings_facade_detail;

SnappingSettings::SnappingSettings(PhosphorConfig::IBackend* backend, QObject* parent)
    : QObject(parent)
    , m_backend(backend)
    , m_store(std::make_unique<PhosphorConfig::Store>(backend, buildSchema(backend), this))
    , m_lastSnapshot(snapshotNotifyProperties(this))
{
}

SnappingSettings::~SnappingSettings() = default;

PhosphorConfig::Schema SnappingSettings::buildSchema(const PhosphorConfig::IBackend* backend)
{
    PhosphorConfig::Schema schema;
    schema.version = schemaVersionForBackend(backend);
    schema.versionKey = ConfigKeys::versionKey();

    appendActivationSchema(schema);
    appendBehaviorSchema(schema);
    appendDisplaySchema(schema);
    appendZoneSelectorSchema(schema);
    appendZoneGeometrySchema(schema);
    appendAppearanceSchema(schema);
    appendOrderingSchema(schema);
    return schema;
}

bool SnappingSettings::snappingEnabled() const
{
    if (const auto overrideVal = readEnabledModesEntry(m_backend, QString(PhosphorLayout::ModeId::Snapping))) {
        return *overrideVal;
    }
    return m_store->read<bool>(ConfigDefaults::snappingGroup(), ConfigDefaults::enabledKey());
}

void SnappingSettings::setSnappingEnabled(bool enabled)
{
    const bool effectiveBefore = snappingEnabled();
    const bool legacyBefore = m_store->read<bool>(ConfigDefaults::snappingGroup(), ConfigDefaults::enabledKey());
    m_store->write(ConfigDefaults::snappingGroup(), ConfigDefaults::enabledKey(), enabled);
    const bool legacyChanged =
        m_store->read<bool>(ConfigDefaults::snappingGroup(), ConfigDefaults::enabledKey()) != legacyBefore;
    const bool mapChanged = syncEnabledModesIfPresent(m_backend, QString(PhosphorLayout::ModeId::Snapping), enabled);
    const bool effectiveAfter = snappingEnabled();
    if (!legacyChanged && !mapChanged && effectiveAfter == effectiveBefore) {
        return;
    }
    updateSnapshotProperty(this, m_lastSnapshot, "snappingEnabled");
    if (effectiveAfter != effectiveBefore) {
        Q_EMIT snappingEnabledChanged();
    }
    Q_EMIT settingsChanged();
}

QVariantList SnappingSettings::dragActivationTriggers() const
{
    return m_store->read<QVariantList>(ConfigDefaults::snappingBehaviorGroup(), ConfigDefaults::triggersKey());
}

void SnappingSettings::setDragActivationTriggers(const QVariantList& triggers)
{
    writeScalar<QVariantList>(*m_store, this, m_lastSnapshot, "dragActivationTriggers",
                              ConfigDefaults::snappingBehaviorGroup(), ConfigDefaults::triggersKey(), triggers,
                              &SnappingSettings::dragActivationTriggersChanged);
}

bool SnappingSettings::toggleActivation() const
{
    return m_store->read<bool>(ConfigDefaults::snappingBehaviorGroup(), ConfigDefaults::toggleActivationKey());
}

void SnappingSettings::setToggleActivation(bool enable)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "toggleActivation", ConfigDefaults::snappingBehaviorGroup(),
                      ConfigDefaults::toggleActivationKey(), enable, &SnappingSettings::toggleActivationChanged);
}

int SnappingSettings::dragActivationGraceMs() const
{
    return m_store->read<int>(ConfigDefaults::snappingBehaviorGroup(), ConfigDefaults::releaseGraceMsKey());
}

void SnappingSettings::setDragActivationGraceMs(int ms)
{
    writeScalar<int>(*m_store, this, m_lastSnapshot, "dragActivationGraceMs", ConfigDefaults::snappingBehaviorGroup(),
                     ConfigDefaults::releaseGraceMsKey(), ms, &SnappingSettings::dragActivationGraceMsChanged);
}

bool SnappingSettings::zoneSpanEnabled() const
{
    return m_store->read<bool>(ConfigDefaults::snappingBehaviorZoneSpanGroup(), ConfigDefaults::enabledKey());
}

void SnappingSettings::setZoneSpanEnabled(bool enabled)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "zoneSpanEnabled",
                      ConfigDefaults::snappingBehaviorZoneSpanGroup(), ConfigDefaults::enabledKey(), enabled,
                      &SnappingSettings::zoneSpanEnabledChanged);
}

QVariantList SnappingSettings::zoneSpanTriggers() const
{
    return m_store->read<QVariantList>(ConfigDefaults::snappingBehaviorZoneSpanGroup(), ConfigDefaults::triggersKey());
}

void SnappingSettings::setZoneSpanTriggers(const QVariantList& triggers)
{
    writeScalar<QVariantList>(*m_store, this, m_lastSnapshot, "zoneSpanTriggers",
                              ConfigDefaults::snappingBehaviorZoneSpanGroup(), ConfigDefaults::triggersKey(), triggers,
                              &SnappingSettings::zoneSpanTriggersChanged);
}

bool SnappingSettings::zoneSpanToggleMode() const
{
    return m_store->read<bool>(ConfigDefaults::snappingBehaviorZoneSpanGroup(), ConfigDefaults::toggleActivationKey());
}

void SnappingSettings::setZoneSpanToggleMode(bool enable)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "zoneSpanToggleMode",
                      ConfigDefaults::snappingBehaviorZoneSpanGroup(), ConfigDefaults::toggleActivationKey(), enable,
                      &SnappingSettings::zoneSpanToggleModeChanged);
}

int SnappingSettings::zoneSpanGraceMs() const
{
    return m_store->read<int>(ConfigDefaults::snappingBehaviorZoneSpanGroup(), ConfigDefaults::releaseGraceMsKey());
}

void SnappingSettings::setZoneSpanGraceMs(int ms)
{
    writeScalar<int>(*m_store, this, m_lastSnapshot, "zoneSpanGraceMs", ConfigDefaults::snappingBehaviorZoneSpanGroup(),
                     ConfigDefaults::releaseGraceMsKey(), ms, &SnappingSettings::zoneSpanGraceMsChanged);
}

bool SnappingSettings::showZonesOnAllMonitors() const
{
    return m_store->read<bool>(ConfigDefaults::snappingBehaviorDisplayGroup(), ConfigDefaults::showOnAllMonitorsKey());
}

void SnappingSettings::setShowZonesOnAllMonitors(bool show)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "showZonesOnAllMonitors",
                      ConfigDefaults::snappingBehaviorDisplayGroup(), ConfigDefaults::showOnAllMonitorsKey(), show,
                      &SnappingSettings::showZonesOnAllMonitorsChanged);
}

bool SnappingSettings::showZoneNumbers() const
{
    return m_store->read<bool>(ConfigDefaults::snappingEffectsGroup(), ConfigDefaults::showNumbersKey());
}

void SnappingSettings::setShowZoneNumbers(bool show)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "showZoneNumbers", ConfigDefaults::snappingEffectsGroup(),
                      ConfigDefaults::showNumbersKey(), show, &SnappingSettings::showZoneNumbersChanged);
}

bool SnappingSettings::flashZonesOnSwitch() const
{
    return m_store->read<bool>(ConfigDefaults::snappingEffectsGroup(), ConfigDefaults::flashOnSwitchKey());
}

void SnappingSettings::setFlashZonesOnSwitch(bool flash)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "flashZonesOnSwitch", ConfigDefaults::snappingEffectsGroup(),
                      ConfigDefaults::flashOnSwitchKey(), flash, &SnappingSettings::flashZonesOnSwitchChanged);
}

int SnappingSettings::adjacentThreshold() const
{
    return m_store->read<int>(ConfigDefaults::snappingGapsGroup(), ConfigDefaults::adjacentThresholdKey());
}

void SnappingSettings::setAdjacentThreshold(int threshold)
{
    writeScalar<int>(*m_store, this, m_lastSnapshot, "adjacentThreshold", ConfigDefaults::snappingGapsGroup(),
                     ConfigDefaults::adjacentThresholdKey(), threshold, &SnappingSettings::adjacentThresholdChanged);
}

bool SnappingSettings::keepWindowsInZonesOnResolutionChange() const
{
    return m_store->read<bool>(ConfigDefaults::snappingBehaviorWindowHandlingGroup(),
                               ConfigDefaults::keepOnResolutionChangeKey());
}

void SnappingSettings::setKeepWindowsInZonesOnResolutionChange(bool keep)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "keepWindowsInZonesOnResolutionChange",
                      ConfigDefaults::snappingBehaviorWindowHandlingGroup(),
                      ConfigDefaults::keepOnResolutionChangeKey(), keep,
                      &SnappingSettings::keepWindowsInZonesOnResolutionChangeChanged);
}

bool SnappingSettings::moveNewWindowsToLastZone() const
{
    return m_store->read<bool>(ConfigDefaults::snappingBehaviorWindowHandlingGroup(),
                               ConfigDefaults::moveNewToLastZoneKey());
}

void SnappingSettings::setMoveNewWindowsToLastZone(bool move)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "moveNewWindowsToLastZone",
                      ConfigDefaults::snappingBehaviorWindowHandlingGroup(), ConfigDefaults::moveNewToLastZoneKey(),
                      move, &SnappingSettings::moveNewWindowsToLastZoneChanged);
}

bool SnappingSettings::restoreOriginalSizeOnUnsnap() const
{
    return m_store->read<bool>(ConfigDefaults::snappingBehaviorWindowHandlingGroup(),
                               ConfigDefaults::restoreOnUnsnapKey());
}

void SnappingSettings::setRestoreOriginalSizeOnUnsnap(bool restore)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "restoreOriginalSizeOnUnsnap",
                      ConfigDefaults::snappingBehaviorWindowHandlingGroup(), ConfigDefaults::restoreOnUnsnapKey(),
                      restore, &SnappingSettings::restoreOriginalSizeOnUnsnapChanged);
}

StickyWindowHandling SnappingSettings::snappingStickyWindowHandling() const
{
    return static_cast<StickyWindowHandling>(m_store->read<int>(ConfigDefaults::snappingBehaviorWindowHandlingGroup(),
                                                                ConfigDefaults::stickyWindowHandlingKey()));
}

int SnappingSettings::snappingStickyWindowHandlingInt() const
{
    return static_cast<int>(snappingStickyWindowHandling());
}

void SnappingSettings::setSnappingStickyWindowHandling(StickyWindowHandling handling)
{
    writeScalar<int>(*m_store, this, m_lastSnapshot, "snappingStickyWindowHandling",
                     ConfigDefaults::snappingBehaviorWindowHandlingGroup(), ConfigDefaults::stickyWindowHandlingKey(),
                     static_cast<int>(handling), &SnappingSettings::snappingStickyWindowHandlingChanged);
}

void SnappingSettings::setSnappingStickyWindowHandlingInt(int handling)
{
    if (handling >= static_cast<int>(StickyWindowHandling::TreatAsNormal)
        && handling <= static_cast<int>(StickyWindowHandling::IgnoreAll)) {
        setSnappingStickyWindowHandling(static_cast<StickyWindowHandling>(handling));
    }
}

SnappingOverflowBehavior SnappingSettings::snappingOverflowBehavior() const
{
    return static_cast<SnappingOverflowBehavior>(m_store->read<int>(
        ConfigDefaults::snappingBehaviorWindowHandlingGroup(), ConfigDefaults::overflowBehaviorKey()));
}

int SnappingSettings::snappingOverflowBehaviorInt() const
{
    return static_cast<int>(snappingOverflowBehavior());
}

void SnappingSettings::setSnappingOverflowBehavior(SnappingOverflowBehavior behavior)
{
    writeScalar<int>(*m_store, this, m_lastSnapshot, "snappingOverflowBehavior",
                     ConfigDefaults::snappingBehaviorWindowHandlingGroup(), ConfigDefaults::overflowBehaviorKey(),
                     static_cast<int>(behavior), &SnappingSettings::snappingOverflowBehaviorChanged);
}

void SnappingSettings::setSnappingOverflowBehaviorInt(int behavior)
{
    if (behavior == static_cast<int>(SnappingOverflowBehavior::Leave)
        || behavior == static_cast<int>(SnappingOverflowBehavior::NextScreen)
        || behavior == static_cast<int>(SnappingOverflowBehavior::NextDesktop)
        || behavior == static_cast<int>(SnappingOverflowBehavior::NextScreenThenDesktop)) {
        setSnappingOverflowBehavior(static_cast<SnappingOverflowBehavior>(behavior));
    }
}

bool SnappingSettings::snappingOverflowFollowWindow() const
{
    return m_store->read<bool>(ConfigDefaults::snappingBehaviorWindowHandlingGroup(),
                               ConfigDefaults::overflowFollowWindowKey());
}

void SnappingSettings::setSnappingOverflowFollowWindow(bool follow)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "snappingOverflowFollowWindow",
                      ConfigDefaults::snappingBehaviorWindowHandlingGroup(), ConfigDefaults::overflowFollowWindowKey(),
                      follow, &SnappingSettings::snappingOverflowFollowWindowChanged);
}

bool SnappingSettings::restoreWindowsToZonesOnLogin() const
{
    return m_store->read<bool>(ConfigDefaults::snappingBehaviorWindowHandlingGroup(),
                               ConfigDefaults::restoreOnLoginKey());
}

void SnappingSettings::setRestoreWindowsToZonesOnLogin(bool restore)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "restoreWindowsToZonesOnLogin",
                      ConfigDefaults::snappingBehaviorWindowHandlingGroup(), ConfigDefaults::restoreOnLoginKey(),
                      restore, &SnappingSettings::restoreWindowsToZonesOnLoginChanged);
}

bool SnappingSettings::snappingRestoreFloatedWindowsOnLogin() const
{
    return m_store->read<bool>(ConfigDefaults::snappingBehaviorWindowHandlingGroup(),
                               ConfigDefaults::restoreFloatedOnLoginKey());
}

void SnappingSettings::setSnappingRestoreFloatedWindowsOnLogin(bool restore)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "snappingRestoreFloatedWindowsOnLogin",
                      ConfigDefaults::snappingBehaviorWindowHandlingGroup(), ConfigDefaults::restoreFloatedOnLoginKey(),
                      restore, &SnappingSettings::snappingRestoreFloatedWindowsOnLoginChanged);
}

bool SnappingSettings::snappingKeepFloatingAbove() const
{
    return m_store->read<bool>(ConfigDefaults::snappingBehaviorWindowHandlingGroup(),
                               ConfigDefaults::keepFloatingAboveKey());
}

void SnappingSettings::setSnappingKeepFloatingAbove(bool keep)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "snappingKeepFloatingAbove",
                      ConfigDefaults::snappingBehaviorWindowHandlingGroup(), ConfigDefaults::keepFloatingAboveKey(),
                      keep, &SnappingSettings::snappingKeepFloatingAboveChanged);
}

bool SnappingSettings::snapUnfloatFallbackToZone() const
{
    return m_store->read<bool>(ConfigDefaults::snappingBehaviorWindowHandlingGroup(),
                               ConfigDefaults::unfloatFallbackToZoneKey());
}

void SnappingSettings::setSnapUnfloatFallbackToZone(bool enabled)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "snapUnfloatFallbackToZone",
                      ConfigDefaults::snappingBehaviorWindowHandlingGroup(), ConfigDefaults::unfloatFallbackToZoneKey(),
                      enabled, &SnappingSettings::snapUnfloatFallbackToZoneChanged);
}

bool SnappingSettings::autoAssignAllLayouts() const
{
    return m_store->read<bool>(ConfigDefaults::snappingBehaviorWindowHandlingGroup(),
                               ConfigDefaults::autoAssignAllLayoutsKey());
}

void SnappingSettings::setAutoAssignAllLayouts(bool enabled)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "autoAssignAllLayouts",
                      ConfigDefaults::snappingBehaviorWindowHandlingGroup(), ConfigDefaults::autoAssignAllLayoutsKey(),
                      enabled, &SnappingSettings::autoAssignAllLayoutsChanged);
}

bool SnappingSettings::filterLayoutsByAspectRatio() const
{
    return m_store->read<bool>(ConfigDefaults::snappingBehaviorDisplayGroup(),
                               ConfigDefaults::filterByAspectRatioKey());
}

void SnappingSettings::setFilterLayoutsByAspectRatio(bool filter)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "filterLayoutsByAspectRatio",
                      ConfigDefaults::snappingBehaviorDisplayGroup(), ConfigDefaults::filterByAspectRatioKey(), filter,
                      &SnappingSettings::filterLayoutsByAspectRatioChanged);
}

bool SnappingSettings::snappingFocusNewWindows() const
{
    return m_store->read<bool>(ConfigDefaults::snappingBehaviorGroup(), ConfigDefaults::focusNewWindowsKey());
}

void SnappingSettings::setSnappingFocusNewWindows(bool enabled)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "snappingFocusNewWindows",
                      ConfigDefaults::snappingBehaviorGroup(), ConfigDefaults::focusNewWindowsKey(), enabled,
                      &SnappingSettings::snappingFocusNewWindowsChanged);
}

bool SnappingSettings::snappingFocusFollowsMouse() const
{
    return m_store->read<bool>(ConfigDefaults::snappingBehaviorGroup(), ConfigDefaults::focusFollowsMouseKey());
}

void SnappingSettings::setSnappingFocusFollowsMouse(bool enabled)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "snappingFocusFollowsMouse",
                      ConfigDefaults::snappingBehaviorGroup(), ConfigDefaults::focusFollowsMouseKey(), enabled,
                      &SnappingSettings::snappingFocusFollowsMouseChanged);
}

bool SnappingSettings::snapAssistFeatureEnabled() const
{
    return m_store->read<bool>(ConfigDefaults::snappingBehaviorSnapAssistGroup(), ConfigDefaults::featureEnabledKey());
}

void SnappingSettings::setSnapAssistFeatureEnabled(bool enabled)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "snapAssistFeatureEnabled",
                      ConfigDefaults::snappingBehaviorSnapAssistGroup(), ConfigDefaults::featureEnabledKey(), enabled,
                      &SnappingSettings::snapAssistFeatureEnabledChanged);
}

bool SnappingSettings::snapAssistEnabled() const
{
    return m_store->read<bool>(ConfigDefaults::snappingBehaviorSnapAssistGroup(), ConfigDefaults::enabledKey());
}

void SnappingSettings::setSnapAssistEnabled(bool enabled)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "snapAssistEnabled",
                      ConfigDefaults::snappingBehaviorSnapAssistGroup(), ConfigDefaults::enabledKey(), enabled,
                      &SnappingSettings::snapAssistEnabledChanged);
}

QVariantList SnappingSettings::snapAssistTriggers() const
{
    return m_store->read<QVariantList>(ConfigDefaults::snappingBehaviorSnapAssistGroup(),
                                       ConfigDefaults::triggersKey());
}

void SnappingSettings::setSnapAssistTriggers(const QVariantList& triggers)
{
    writeScalar<QVariantList>(*m_store, this, m_lastSnapshot, "snapAssistTriggers",
                              ConfigDefaults::snappingBehaviorSnapAssistGroup(), ConfigDefaults::triggersKey(),
                              triggers, &SnappingSettings::snapAssistTriggersChanged);
}

int SnappingSettings::snapAssistGraceMs() const
{
    return m_store->read<int>(ConfigDefaults::snappingBehaviorSnapAssistGroup(), ConfigDefaults::releaseGraceMsKey());
}

void SnappingSettings::setSnapAssistGraceMs(int ms)
{
    writeScalar<int>(*m_store, this, m_lastSnapshot, "snapAssistGraceMs",
                     ConfigDefaults::snappingBehaviorSnapAssistGroup(), ConfigDefaults::releaseGraceMsKey(), ms,
                     &SnappingSettings::snapAssistGraceMsChanged);
}

bool SnappingSettings::zoneSelectorEnabled() const
{
    return m_store->read<bool>(ConfigDefaults::snappingZoneSelectorGroup(), ConfigDefaults::enabledKey());
}

void SnappingSettings::setZoneSelectorEnabled(bool enabled)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "zoneSelectorEnabled",
                      ConfigDefaults::snappingZoneSelectorGroup(), ConfigDefaults::enabledKey(), enabled,
                      &SnappingSettings::zoneSelectorEnabledChanged);
}

int SnappingSettings::zoneSelectorTriggerDistance() const
{
    return m_store->read<int>(ConfigDefaults::snappingZoneSelectorGroup(), ConfigDefaults::triggerDistanceKey());
}

void SnappingSettings::setZoneSelectorTriggerDistance(int distance)
{
    writeScalar<int>(*m_store, this, m_lastSnapshot, "zoneSelectorTriggerDistance",
                     ConfigDefaults::snappingZoneSelectorGroup(), ConfigDefaults::triggerDistanceKey(), distance,
                     &SnappingSettings::zoneSelectorTriggerDistanceChanged);
}

ZoneSelectorPosition SnappingSettings::zoneSelectorPosition() const
{
    return static_cast<ZoneSelectorPosition>(
        m_store->read<int>(ConfigDefaults::snappingZoneSelectorGroup(), ConfigDefaults::positionKey()));
}

int SnappingSettings::zoneSelectorPositionInt() const
{
    return static_cast<int>(zoneSelectorPosition());
}

void SnappingSettings::setZoneSelectorPosition(ZoneSelectorPosition position)
{
    writeScalar<int>(*m_store, this, m_lastSnapshot, "zoneSelectorPosition",
                     ConfigDefaults::snappingZoneSelectorGroup(), ConfigDefaults::positionKey(),
                     static_cast<int>(position), &SnappingSettings::zoneSelectorPositionChanged);
}

void SnappingSettings::setZoneSelectorPositionInt(int position)
{
    if (position < 0 || position > static_cast<int>(ZoneSelectorPosition::BottomRight)) {
        qCWarning(lcConfig) << "snapping: zone selector position" << position << "is out of range, ignoring";
        return;
    }
    setZoneSelectorPosition(static_cast<ZoneSelectorPosition>(position));
}

ZoneSelectorLayoutMode SnappingSettings::zoneSelectorLayoutMode() const
{
    return static_cast<ZoneSelectorLayoutMode>(
        m_store->read<int>(ConfigDefaults::snappingZoneSelectorGroup(), ConfigDefaults::layoutModeKey()));
}

int SnappingSettings::zoneSelectorLayoutModeInt() const
{
    return static_cast<int>(zoneSelectorLayoutMode());
}

void SnappingSettings::setZoneSelectorLayoutMode(ZoneSelectorLayoutMode mode)
{
    writeScalar<int>(*m_store, this, m_lastSnapshot, "zoneSelectorLayoutMode",
                     ConfigDefaults::snappingZoneSelectorGroup(), ConfigDefaults::layoutModeKey(),
                     static_cast<int>(mode), &SnappingSettings::zoneSelectorLayoutModeChanged);
}

void SnappingSettings::setZoneSelectorLayoutModeInt(int mode)
{
    if (mode < 0 || mode > static_cast<int>(ZoneSelectorLayoutMode::Vertical)) {
        qCWarning(lcConfig) << "snapping: zone selector layout mode" << mode << "is out of range, ignoring";
        return;
    }
    setZoneSelectorLayoutMode(static_cast<ZoneSelectorLayoutMode>(mode));
}

ZoneSelectorSizeMode SnappingSettings::zoneSelectorSizeMode() const
{
    return static_cast<ZoneSelectorSizeMode>(
        m_store->read<int>(ConfigDefaults::snappingZoneSelectorGroup(), ConfigDefaults::sizeModeKey()));
}

int SnappingSettings::zoneSelectorSizeModeInt() const
{
    return static_cast<int>(zoneSelectorSizeMode());
}

void SnappingSettings::setZoneSelectorSizeMode(ZoneSelectorSizeMode mode)
{
    writeScalar<int>(*m_store, this, m_lastSnapshot, "zoneSelectorSizeMode",
                     ConfigDefaults::snappingZoneSelectorGroup(), ConfigDefaults::sizeModeKey(), static_cast<int>(mode),
                     &SnappingSettings::zoneSelectorSizeModeChanged);
}

void SnappingSettings::setZoneSelectorSizeModeInt(int mode)
{
    if (mode < 0 || mode > static_cast<int>(ZoneSelectorSizeMode::Manual)) {
        qCWarning(lcConfig) << "snapping: zone selector size mode" << mode << "is out of range, ignoring";
        return;
    }
    setZoneSelectorSizeMode(static_cast<ZoneSelectorSizeMode>(mode));
}

QStringList SnappingSettings::snappingLayoutOrder() const
{
    return settings_detail::parseCommaList(
        m_store->read<QString>(ConfigDefaults::orderingGroup(), ConfigDefaults::snappingLayoutOrderKey()));
}

void SnappingSettings::setSnappingLayoutOrder(const QStringList& order)
{
    const QString before =
        m_store->read<QString>(ConfigDefaults::orderingGroup(), ConfigDefaults::snappingLayoutOrderKey());
    m_store->write(ConfigDefaults::orderingGroup(), ConfigDefaults::snappingLayoutOrderKey(),
                   order.join(QLatin1Char(',')));
    const QString after =
        m_store->read<QString>(ConfigDefaults::orderingGroup(), ConfigDefaults::snappingLayoutOrderKey());
    if (before == after) {
        return;
    }
    updateSnapshotProperty(this, m_lastSnapshot, "snappingLayoutOrder");
    Q_EMIT snappingLayoutOrderChanged();
    Q_EMIT settingsChanged();
}

bool SnappingSettings::save()
{
    return m_store->commit();
}

void SnappingSettings::reload()
{
    if (m_backend != nullptr) {
        m_backend->reparseConfiguration();
    }
    syncFromBackend();
}

void SnappingSettings::syncFromBackend()
{
    const QVector<QVariant> before = m_lastSnapshot;
    m_lastSnapshot = snapshotNotifyProperties(this);
    if (emitChangedNotifyProperties(this, before, m_lastSnapshot)) {
        Q_EMIT settingsChanged();
    }
}

} // namespace PhosphorEngineRuntime
