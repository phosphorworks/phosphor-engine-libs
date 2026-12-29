// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRuntime/ScrollingSettings.h>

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

ScrollingSettings::ScrollingSettings(PhosphorConfig::IBackend* backend, QObject* parent)
    : QObject(parent)
    , m_backend(backend)
    , m_store(std::make_unique<PhosphorConfig::Store>(backend, buildSchema(backend), this))
    , m_lastSnapshot(snapshotNotifyProperties(this))
{
}

ScrollingSettings::~ScrollingSettings() = default;

PhosphorConfig::Schema ScrollingSettings::buildSchema(const PhosphorConfig::IBackend* backend)
{
    PhosphorConfig::Schema schema;
    schema.version = schemaVersionForBackend(backend);
    schema.versionKey = ConfigKeys::versionKey();

    appendScrollingSchema(schema);
    appendScrollingZoneSelectorSchema(schema);
    appendScrollingShortcutsSchema(schema);
    appendOrderingSchema(schema);
    return schema;
}

bool ScrollingSettings::scrollingEnabled() const
{
    if (const auto overrideVal = readEnabledModesEntry(m_backend, QString(PhosphorLayout::ModeId::Scrolling))) {
        return *overrideVal;
    }
    return m_store->read<bool>(ConfigDefaults::scrollingGroup(), ConfigDefaults::enabledKey());
}

void ScrollingSettings::setScrollingEnabled(bool enabled)
{
    const bool effectiveBefore = scrollingEnabled();
    const bool legacyBefore = m_store->read<bool>(ConfigDefaults::scrollingGroup(), ConfigDefaults::enabledKey());
    m_store->write(ConfigDefaults::scrollingGroup(), ConfigDefaults::enabledKey(), enabled);
    const bool legacyChanged =
        m_store->read<bool>(ConfigDefaults::scrollingGroup(), ConfigDefaults::enabledKey()) != legacyBefore;
    const bool mapChanged = syncEnabledModesIfPresent(m_backend, QString(PhosphorLayout::ModeId::Scrolling), enabled);
    const bool effectiveAfter = scrollingEnabled();
    if (!legacyChanged && !mapChanged && effectiveAfter == effectiveBefore) {
        return;
    }
    updateSnapshotProperty(this, m_lastSnapshot, "scrollingEnabled");
    if (effectiveAfter != effectiveBefore) {
        Q_EMIT scrollingEnabledChanged();
    }
    Q_EMIT settingsChanged();
}

int ScrollingSettings::scrollingCenterFocusedColumn() const
{
    return m_store->read<int>(ConfigDefaults::scrollingGroup(), ConfigDefaults::centerFocusedColumnKey());
}

void ScrollingSettings::setScrollingCenterFocusedColumn(int mode)
{
    writeScalar<int>(*m_store, this, m_lastSnapshot, "scrollingCenterFocusedColumn", ConfigDefaults::scrollingGroup(),
                     ConfigDefaults::centerFocusedColumnKey(), mode,
                     &ScrollingSettings::scrollingCenterFocusedColumnChanged);
}

int ScrollingSettings::scrollingStripAxis() const
{
    return m_store->read<int>(ConfigDefaults::scrollingGroup(), ConfigDefaults::stripAxisKey());
}

void ScrollingSettings::setScrollingStripAxis(int axis)
{
    writeScalar<int>(*m_store, this, m_lastSnapshot, "scrollingStripAxis", ConfigDefaults::scrollingGroup(),
                     ConfigDefaults::stripAxisKey(), axis, &ScrollingSettings::scrollingStripAxisChanged);
}

bool ScrollingSettings::scrollingAlwaysCenterSingleColumn() const
{
    return m_store->read<bool>(ConfigDefaults::scrollingGroup(), ConfigDefaults::alwaysCenterSingleColumnKey());
}

void ScrollingSettings::setScrollingAlwaysCenterSingleColumn(bool center)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "scrollingAlwaysCenterSingleColumn",
                      ConfigDefaults::scrollingGroup(), ConfigDefaults::alwaysCenterSingleColumnKey(), center,
                      &ScrollingSettings::scrollingAlwaysCenterSingleColumnChanged);
}

bool ScrollingSettings::scrollingCropStraddlers() const
{
    return m_store->read<bool>(ConfigDefaults::scrollingGroup(), ConfigDefaults::cropStraddlersKey());
}

void ScrollingSettings::setScrollingCropStraddlers(bool crop)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "scrollingCropStraddlers", ConfigDefaults::scrollingGroup(),
                      ConfigDefaults::cropStraddlersKey(), crop, &ScrollingSettings::scrollingCropStraddlersChanged);
}

int ScrollingSettings::scrollingDefaultColumnWidthKind() const
{
    return m_store->read<int>(ConfigDefaults::scrollingGroup(), ConfigDefaults::defaultColumnWidthKindKey());
}

void ScrollingSettings::setScrollingDefaultColumnWidthKind(int kind)
{
    const int before =
        m_store->read<int>(ConfigDefaults::scrollingGroup(), ConfigDefaults::defaultColumnWidthKindKey());
    m_store->write(ConfigDefaults::scrollingGroup(), ConfigDefaults::defaultColumnWidthKindKey(), kind);
    const int after = m_store->read<int>(ConfigDefaults::scrollingGroup(), ConfigDefaults::defaultColumnWidthKindKey());
    if (after == before) {
        return;
    }
    updateSnapshotProperty(this, m_lastSnapshot, "scrollingDefaultColumnWidthKind");
    Q_EMIT scrollingDefaultColumnWidthKindChanged();

    const qreal stored =
        m_store->read<double>(ConfigDefaults::scrollingGroup(), ConfigDefaults::defaultColumnWidthValueKey());
    const bool isFixed = after == ConfigDefaults::scrollingWidthKindFixed();
    const bool isProportion = after == ConfigDefaults::scrollingWidthKindProportion();
    if (isFixed && stored < ConfigDefaults::scrollingDefaultColumnWidthFixedMin()) {
        setScrollingDefaultColumnWidthValue(ConfigDefaults::scrollingDefaultColumnWidthFixedPx());
    } else if (isProportion && stored > ConfigDefaults::scrollingDefaultColumnWidthProportionMax()) {
        setScrollingDefaultColumnWidthValue(ConfigDefaults::scrollingDefaultColumnWidthValue());
    }
    const qreal storedNow =
        m_store->read<double>(ConfigDefaults::scrollingGroup(), ConfigDefaults::defaultColumnWidthValueKey());
    if (qFuzzyCompare(1.0 + storedNow, 1.0 + stored)) {
        Q_EMIT settingsChanged();
    }
}

qreal ScrollingSettings::scrollingDefaultColumnWidthValue() const
{
    return m_store->read<double>(ConfigDefaults::scrollingGroup(), ConfigDefaults::defaultColumnWidthValueKey());
}

void ScrollingSettings::setScrollingDefaultColumnWidthValue(qreal value)
{
    const qreal clamped = settings_detail::clampColumnWidthForKind(value, scrollingDefaultColumnWidthKind());
    writeDouble(*m_store, this, m_lastSnapshot, "scrollingDefaultColumnWidthValue", ConfigDefaults::scrollingGroup(),
                ConfigDefaults::defaultColumnWidthValueKey(), clamped,
                &ScrollingSettings::scrollingDefaultColumnWidthValueChanged);
}

int ScrollingSettings::scrollingDefaultColumnDisplay() const
{
    return m_store->read<int>(ConfigDefaults::scrollingGroup(), ConfigDefaults::defaultColumnDisplayKey());
}

void ScrollingSettings::setScrollingDefaultColumnDisplay(int display)
{
    writeScalar<int>(*m_store, this, m_lastSnapshot, "scrollingDefaultColumnDisplay", ConfigDefaults::scrollingGroup(),
                     ConfigDefaults::defaultColumnDisplayKey(), display,
                     &ScrollingSettings::scrollingDefaultColumnDisplayChanged);
}

bool ScrollingSettings::scrollingFocusNewWindows() const
{
    return m_store->read<bool>(ConfigDefaults::scrollingBehaviorGroup(), ConfigDefaults::focusNewWindowsKey());
}

void ScrollingSettings::setScrollingFocusNewWindows(bool focus)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "scrollingFocusNewWindows",
                      ConfigDefaults::scrollingBehaviorGroup(), ConfigDefaults::focusNewWindowsKey(), focus,
                      &ScrollingSettings::scrollingFocusNewWindowsChanged);
}

bool ScrollingSettings::scrollingFocusFollowsMouse() const
{
    return m_store->read<bool>(ConfigDefaults::scrollingBehaviorGroup(), ConfigDefaults::focusFollowsMouseKey());
}

void ScrollingSettings::setScrollingFocusFollowsMouse(bool follow)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "scrollingFocusFollowsMouse",
                      ConfigDefaults::scrollingBehaviorGroup(), ConfigDefaults::focusFollowsMouseKey(), follow,
                      &ScrollingSettings::scrollingFocusFollowsMouseChanged);
}

bool ScrollingSettings::scrollingSmartGaps() const
{
    return m_store->read<bool>(ConfigDefaults::scrollingBehaviorGroup(), ConfigDefaults::smartGapsKey());
}

void ScrollingSettings::setScrollingSmartGaps(bool smart)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "scrollingSmartGaps", ConfigDefaults::scrollingBehaviorGroup(),
                      ConfigDefaults::smartGapsKey(), smart, &ScrollingSettings::scrollingSmartGapsChanged);
}

bool ScrollingSettings::scrollingGroupSameAppAsTabs() const
{
    return m_store->read<bool>(ConfigDefaults::scrollingBehaviorGroup(), ConfigDefaults::groupSameAppAsTabsKey());
}

void ScrollingSettings::setScrollingGroupSameAppAsTabs(bool group)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "scrollingGroupSameAppAsTabs",
                      ConfigDefaults::scrollingBehaviorGroup(), ConfigDefaults::groupSameAppAsTabsKey(), group,
                      &ScrollingSettings::scrollingGroupSameAppAsTabsChanged);
}

bool ScrollingSettings::scrollingDropSideLinks() const
{
    return m_store->read<bool>(ConfigDefaults::scrollingBehaviorGroup(), ConfigDefaults::dropSideLinksKey());
}

void ScrollingSettings::setScrollingDropSideLinks(bool link)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "scrollingDropSideLinks",
                      ConfigDefaults::scrollingBehaviorGroup(), ConfigDefaults::dropSideLinksKey(), link,
                      &ScrollingSettings::scrollingDropSideLinksChanged);
}

bool ScrollingSettings::scrollingRestoreFloatedWindowsOnLogin() const
{
    return m_store->read<bool>(ConfigDefaults::scrollingBehaviorGroup(), ConfigDefaults::restoreFloatedOnLoginKey());
}

void ScrollingSettings::setScrollingRestoreFloatedWindowsOnLogin(bool restore)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "scrollingRestoreFloatedWindowsOnLogin",
                      ConfigDefaults::scrollingBehaviorGroup(), ConfigDefaults::restoreFloatedOnLoginKey(), restore,
                      &ScrollingSettings::scrollingRestoreFloatedWindowsOnLoginChanged);
}

bool ScrollingSettings::scrollingKeepFloatingAbove() const
{
    return m_store->read<bool>(ConfigDefaults::scrollingBehaviorGroup(), ConfigDefaults::keepFloatingAboveKey());
}

void ScrollingSettings::setScrollingKeepFloatingAbove(bool keep)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "scrollingKeepFloatingAbove",
                      ConfigDefaults::scrollingBehaviorGroup(), ConfigDefaults::keepFloatingAboveKey(), keep,
                      &ScrollingSettings::scrollingKeepFloatingAboveChanged);
}

QVariantList ScrollingSettings::scrollingDragInsertTriggers() const
{
    return m_store->read<QVariantList>(ConfigDefaults::scrollingBehaviorGroup(), ConfigDefaults::triggersKey());
}

void ScrollingSettings::setScrollingDragInsertTriggers(const QVariantList& triggers)
{
    writeScalar<QVariantList>(*m_store, this, m_lastSnapshot, "scrollingDragInsertTriggers",
                              ConfigDefaults::scrollingBehaviorGroup(), ConfigDefaults::triggersKey(), triggers,
                              &ScrollingSettings::scrollingDragInsertTriggersChanged);
}

bool ScrollingSettings::scrollingDragInsertToggle() const
{
    return m_store->read<bool>(ConfigDefaults::scrollingBehaviorGroup(), ConfigDefaults::toggleActivationKey());
}

void ScrollingSettings::setScrollingDragInsertToggle(bool enable)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "scrollingDragInsertToggle",
                      ConfigDefaults::scrollingBehaviorGroup(), ConfigDefaults::toggleActivationKey(), enable,
                      &ScrollingSettings::scrollingDragInsertToggleChanged);
}

int ScrollingSettings::scrollingDragInsertGraceMs() const
{
    return m_store->read<int>(ConfigDefaults::scrollingBehaviorGroup(), ConfigDefaults::releaseGraceMsKey());
}

void ScrollingSettings::setScrollingDragInsertGraceMs(int ms)
{
    writeScalar<int>(*m_store, this, m_lastSnapshot, "scrollingDragInsertGraceMs",
                     ConfigDefaults::scrollingBehaviorGroup(), ConfigDefaults::releaseGraceMsKey(), ms,
                     &ScrollingSettings::scrollingDragInsertGraceMsChanged);
}

bool ScrollingSettings::scrollingTabIndicatorEnabled() const
{
    return m_store->read<bool>(ConfigDefaults::scrollingTabIndicatorGroup(), ConfigDefaults::enabledKey());
}

void ScrollingSettings::setScrollingTabIndicatorEnabled(bool enabled)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "scrollingTabIndicatorEnabled",
                      ConfigDefaults::scrollingTabIndicatorGroup(), ConfigDefaults::enabledKey(), enabled,
                      &ScrollingSettings::scrollingTabIndicatorEnabledChanged);
}

int ScrollingSettings::scrollingTabIndicatorStyle() const
{
    return m_store->read<int>(ConfigDefaults::scrollingTabIndicatorGroup(), ConfigDefaults::styleKey());
}

void ScrollingSettings::setScrollingTabIndicatorStyle(int style)
{
    writeScalar<int>(*m_store, this, m_lastSnapshot, "scrollingTabIndicatorStyle",
                     ConfigDefaults::scrollingTabIndicatorGroup(), ConfigDefaults::styleKey(), style,
                     &ScrollingSettings::scrollingTabIndicatorStyleChanged);
}

bool ScrollingSettings::scrollingDropIndicatorEnabled() const
{
    return m_store->read<bool>(ConfigDefaults::scrollingDropIndicatorGroup(), ConfigDefaults::enabledKey());
}

void ScrollingSettings::setScrollingDropIndicatorEnabled(bool enabled)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "scrollingDropIndicatorEnabled",
                      ConfigDefaults::scrollingDropIndicatorGroup(), ConfigDefaults::enabledKey(), enabled,
                      &ScrollingSettings::scrollingDropIndicatorEnabledChanged);
}

bool ScrollingSettings::scrollingZoneSelectorEnabled() const
{
    return m_store->read<bool>(ConfigDefaults::scrollingZoneSelectorGroup(), ConfigDefaults::enabledKey());
}

void ScrollingSettings::setScrollingZoneSelectorEnabled(bool enabled)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "scrollingZoneSelectorEnabled",
                      ConfigDefaults::scrollingZoneSelectorGroup(), ConfigDefaults::enabledKey(), enabled,
                      &ScrollingSettings::scrollingZoneSelectorEnabledChanged);
}

int ScrollingSettings::scrollingZoneSelectorTriggerDistance() const
{
    return m_store->read<int>(ConfigDefaults::scrollingZoneSelectorGroup(), ConfigDefaults::triggerDistanceKey());
}

void ScrollingSettings::setScrollingZoneSelectorTriggerDistance(int distance)
{
    writeScalar<int>(*m_store, this, m_lastSnapshot, "scrollingZoneSelectorTriggerDistance",
                     ConfigDefaults::scrollingZoneSelectorGroup(), ConfigDefaults::triggerDistanceKey(), distance,
                     &ScrollingSettings::scrollingZoneSelectorTriggerDistanceChanged);
}

ZoneSelectorPosition ScrollingSettings::scrollingZoneSelectorPosition() const
{
    return static_cast<ZoneSelectorPosition>(
        m_store->read<int>(ConfigDefaults::scrollingZoneSelectorGroup(), ConfigDefaults::positionKey()));
}

int ScrollingSettings::scrollingZoneSelectorPositionInt() const
{
    return static_cast<int>(scrollingZoneSelectorPosition());
}

void ScrollingSettings::setScrollingZoneSelectorPosition(ZoneSelectorPosition position)
{
    writeScalar<int>(*m_store, this, m_lastSnapshot, "scrollingZoneSelectorPosition",
                     ConfigDefaults::scrollingZoneSelectorGroup(), ConfigDefaults::positionKey(),
                     static_cast<int>(position), &ScrollingSettings::scrollingZoneSelectorPositionChanged);
}

void ScrollingSettings::setScrollingZoneSelectorPositionInt(int position)
{
    if (position < 0 || position > static_cast<int>(ZoneSelectorPosition::BottomRight)) {
        qCWarning(lcConfig) << "scrolling: zone selector position" << position << "is out of range, ignoring";
        return;
    }
    setScrollingZoneSelectorPosition(static_cast<ZoneSelectorPosition>(position));
}

QStringList ScrollingSettings::scrollingTemplateOrder() const
{
    return settings_detail::parseCommaList(
        m_store->read<QString>(ConfigDefaults::orderingGroup(), ConfigDefaults::scrollingTemplateOrderKey()));
}

void ScrollingSettings::setScrollingTemplateOrder(const QStringList& order)
{
    const QString before =
        m_store->read<QString>(ConfigDefaults::orderingGroup(), ConfigDefaults::scrollingTemplateOrderKey());
    m_store->write(ConfigDefaults::orderingGroup(), ConfigDefaults::scrollingTemplateOrderKey(),
                   order.join(QLatin1Char(',')));
    const QString after =
        m_store->read<QString>(ConfigDefaults::orderingGroup(), ConfigDefaults::scrollingTemplateOrderKey());
    if (before == after) {
        return;
    }
    updateSnapshotProperty(this, m_lastSnapshot, "scrollingTemplateOrder");
    Q_EMIT scrollingTemplateOrderChanged();
    Q_EMIT settingsChanged();
}

bool ScrollingSettings::save()
{
    return m_store->commit();
}

void ScrollingSettings::reload()
{
    if (m_backend != nullptr) {
        m_backend->reparseConfiguration();
    }
    syncFromBackend();
}

void ScrollingSettings::syncFromBackend()
{
    const QVector<QVariant> before = m_lastSnapshot;
    m_lastSnapshot = snapshotNotifyProperties(this);
    if (emitChangedNotifyProperties(this, before, m_lastSnapshot)) {
        Q_EMIT settingsChanged();
    }
}

} // namespace PhosphorEngineRuntime
