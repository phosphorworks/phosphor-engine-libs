// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorengineruntime_export.h"

#include <PhosphorConfig/Schema.h>
#include <PhosphorEngineRuntime/Enums.h>

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVariantList>
#include <QVector>

#include <memory>

namespace PhosphorConfig {
class IBackend;
class Store;
} // namespace PhosphorConfig

namespace PhosphorEngineRuntime {

/// Snapping mode settings facade over a shared PhosphorConfig::IBackend.
///
/// Reads and writes Snapping.* keys (activation, zone span, snap assist,
/// window behavior, zone selector, adjacency threshold, and snapping layout
/// order) on the shared backend so edits participate in the same atomic
/// Apply/Discard transaction as PlacementCoreSettings and other mode facades.
class PHOSPHORENGINERUNTIME_EXPORT SnappingSettings : public QObject
{
    Q_OBJECT

    Q_PROPERTY(bool snappingEnabled READ snappingEnabled WRITE setSnappingEnabled NOTIFY snappingEnabledChanged)
    Q_PROPERTY(QVariantList dragActivationTriggers READ dragActivationTriggers WRITE setDragActivationTriggers NOTIFY
                   dragActivationTriggersChanged)
    Q_PROPERTY(bool toggleActivation READ toggleActivation WRITE setToggleActivation NOTIFY toggleActivationChanged)
    Q_PROPERTY(int dragActivationGraceMs READ dragActivationGraceMs WRITE setDragActivationGraceMs NOTIFY
                   dragActivationGraceMsChanged)
    Q_PROPERTY(bool zoneSpanEnabled READ zoneSpanEnabled WRITE setZoneSpanEnabled NOTIFY zoneSpanEnabledChanged)
    Q_PROPERTY(
        QVariantList zoneSpanTriggers READ zoneSpanTriggers WRITE setZoneSpanTriggers NOTIFY zoneSpanTriggersChanged)
    Q_PROPERTY(
        bool zoneSpanToggleMode READ zoneSpanToggleMode WRITE setZoneSpanToggleMode NOTIFY zoneSpanToggleModeChanged)
    Q_PROPERTY(int zoneSpanGraceMs READ zoneSpanGraceMs WRITE setZoneSpanGraceMs NOTIFY zoneSpanGraceMsChanged)
    Q_PROPERTY(bool showZonesOnAllMonitors READ showZonesOnAllMonitors WRITE setShowZonesOnAllMonitors NOTIFY
                   showZonesOnAllMonitorsChanged)
    Q_PROPERTY(bool showZoneNumbers READ showZoneNumbers WRITE setShowZoneNumbers NOTIFY showZoneNumbersChanged)
    Q_PROPERTY(
        bool flashZonesOnSwitch READ flashZonesOnSwitch WRITE setFlashZonesOnSwitch NOTIFY flashZonesOnSwitchChanged)
    Q_PROPERTY(int adjacentThreshold READ adjacentThreshold WRITE setAdjacentThreshold NOTIFY adjacentThresholdChanged)
    Q_PROPERTY(bool keepWindowsInZonesOnResolutionChange READ keepWindowsInZonesOnResolutionChange WRITE
                   setKeepWindowsInZonesOnResolutionChange NOTIFY keepWindowsInZonesOnResolutionChangeChanged)
    Q_PROPERTY(bool moveNewWindowsToLastZone READ moveNewWindowsToLastZone WRITE setMoveNewWindowsToLastZone NOTIFY
                   moveNewWindowsToLastZoneChanged)
    Q_PROPERTY(bool restoreOriginalSizeOnUnsnap READ restoreOriginalSizeOnUnsnap WRITE setRestoreOriginalSizeOnUnsnap
                   NOTIFY restoreOriginalSizeOnUnsnapChanged)
    Q_PROPERTY(int snappingStickyWindowHandling READ snappingStickyWindowHandlingInt WRITE
                   setSnappingStickyWindowHandlingInt NOTIFY snappingStickyWindowHandlingChanged)
    Q_PROPERTY(int snappingOverflowBehavior READ snappingOverflowBehaviorInt WRITE setSnappingOverflowBehaviorInt NOTIFY
                   snappingOverflowBehaviorChanged)
    Q_PROPERTY(bool snappingOverflowFollowWindow READ snappingOverflowFollowWindow WRITE setSnappingOverflowFollowWindow
                   NOTIFY snappingOverflowFollowWindowChanged)
    Q_PROPERTY(bool restoreWindowsToZonesOnLogin READ restoreWindowsToZonesOnLogin WRITE setRestoreWindowsToZonesOnLogin
                   NOTIFY restoreWindowsToZonesOnLoginChanged)
    Q_PROPERTY(bool snappingRestoreFloatedWindowsOnLogin READ snappingRestoreFloatedWindowsOnLogin WRITE
                   setSnappingRestoreFloatedWindowsOnLogin NOTIFY snappingRestoreFloatedWindowsOnLoginChanged)
    Q_PROPERTY(bool snappingKeepFloatingAbove READ snappingKeepFloatingAbove WRITE setSnappingKeepFloatingAbove NOTIFY
                   snappingKeepFloatingAboveChanged)
    Q_PROPERTY(bool snapUnfloatFallbackToZone READ snapUnfloatFallbackToZone WRITE setSnapUnfloatFallbackToZone NOTIFY
                   snapUnfloatFallbackToZoneChanged)
    Q_PROPERTY(bool autoAssignAllLayouts READ autoAssignAllLayouts WRITE setAutoAssignAllLayouts NOTIFY
                   autoAssignAllLayoutsChanged)
    Q_PROPERTY(bool filterLayoutsByAspectRatio READ filterLayoutsByAspectRatio WRITE setFilterLayoutsByAspectRatio
                   NOTIFY filterLayoutsByAspectRatioChanged)
    Q_PROPERTY(bool snappingFocusNewWindows READ snappingFocusNewWindows WRITE setSnappingFocusNewWindows NOTIFY
                   snappingFocusNewWindowsChanged)
    Q_PROPERTY(bool snappingFocusFollowsMouse READ snappingFocusFollowsMouse WRITE setSnappingFocusFollowsMouse NOTIFY
                   snappingFocusFollowsMouseChanged)
    Q_PROPERTY(bool snapAssistFeatureEnabled READ snapAssistFeatureEnabled WRITE setSnapAssistFeatureEnabled NOTIFY
                   snapAssistFeatureEnabledChanged)
    Q_PROPERTY(bool snapAssistEnabled READ snapAssistEnabled WRITE setSnapAssistEnabled NOTIFY snapAssistEnabledChanged)
    Q_PROPERTY(QVariantList snapAssistTriggers READ snapAssistTriggers WRITE setSnapAssistTriggers NOTIFY
                   snapAssistTriggersChanged)
    Q_PROPERTY(int snapAssistGraceMs READ snapAssistGraceMs WRITE setSnapAssistGraceMs NOTIFY snapAssistGraceMsChanged)
    Q_PROPERTY(bool zoneSelectorEnabled READ zoneSelectorEnabled WRITE setZoneSelectorEnabled NOTIFY
                   zoneSelectorEnabledChanged)
    Q_PROPERTY(int zoneSelectorTriggerDistance READ zoneSelectorTriggerDistance WRITE setZoneSelectorTriggerDistance
                   NOTIFY zoneSelectorTriggerDistanceChanged)
    Q_PROPERTY(int zoneSelectorPosition READ zoneSelectorPositionInt WRITE setZoneSelectorPositionInt NOTIFY
                   zoneSelectorPositionChanged)
    Q_PROPERTY(int zoneSelectorLayoutMode READ zoneSelectorLayoutModeInt WRITE setZoneSelectorLayoutModeInt NOTIFY
                   zoneSelectorLayoutModeChanged)
    Q_PROPERTY(int zoneSelectorSizeMode READ zoneSelectorSizeModeInt WRITE setZoneSelectorSizeModeInt NOTIFY
                   zoneSelectorSizeModeChanged)
    Q_PROPERTY(QStringList snappingLayoutOrder READ snappingLayoutOrder WRITE setSnappingLayoutOrder NOTIFY
                   snappingLayoutOrderChanged)

public:
    explicit SnappingSettings(PhosphorConfig::IBackend* backend, QObject* parent = nullptr);
    ~SnappingSettings() override;

    [[nodiscard]] static PhosphorConfig::Schema buildSchema(const PhosphorConfig::IBackend* backend = nullptr);

    [[nodiscard]] PhosphorConfig::IBackend* backend() const noexcept
    {
        return m_backend;
    }
    [[nodiscard]] PhosphorConfig::Store* store() const noexcept
    {
        return m_store.get();
    }

    [[nodiscard]] bool snappingEnabled() const;
    void setSnappingEnabled(bool enabled);
    [[nodiscard]] QVariantList dragActivationTriggers() const;
    void setDragActivationTriggers(const QVariantList& triggers);
    [[nodiscard]] bool toggleActivation() const;
    void setToggleActivation(bool enable);
    [[nodiscard]] int dragActivationGraceMs() const;
    void setDragActivationGraceMs(int ms);
    [[nodiscard]] bool zoneSpanEnabled() const;
    void setZoneSpanEnabled(bool enabled);
    [[nodiscard]] QVariantList zoneSpanTriggers() const;
    void setZoneSpanTriggers(const QVariantList& triggers);
    [[nodiscard]] bool zoneSpanToggleMode() const;
    void setZoneSpanToggleMode(bool enable);
    [[nodiscard]] int zoneSpanGraceMs() const;
    void setZoneSpanGraceMs(int ms);
    [[nodiscard]] bool showZonesOnAllMonitors() const;
    void setShowZonesOnAllMonitors(bool show);
    [[nodiscard]] bool showZoneNumbers() const;
    void setShowZoneNumbers(bool show);
    [[nodiscard]] bool flashZonesOnSwitch() const;
    void setFlashZonesOnSwitch(bool flash);
    [[nodiscard]] int adjacentThreshold() const;
    void setAdjacentThreshold(int threshold);
    [[nodiscard]] bool keepWindowsInZonesOnResolutionChange() const;
    void setKeepWindowsInZonesOnResolutionChange(bool keep);
    [[nodiscard]] bool moveNewWindowsToLastZone() const;
    void setMoveNewWindowsToLastZone(bool move);
    [[nodiscard]] bool restoreOriginalSizeOnUnsnap() const;
    void setRestoreOriginalSizeOnUnsnap(bool restore);
    [[nodiscard]] StickyWindowHandling snappingStickyWindowHandling() const;
    [[nodiscard]] int snappingStickyWindowHandlingInt() const;
    void setSnappingStickyWindowHandling(StickyWindowHandling handling);
    void setSnappingStickyWindowHandlingInt(int handling);
    [[nodiscard]] SnappingOverflowBehavior snappingOverflowBehavior() const;
    [[nodiscard]] int snappingOverflowBehaviorInt() const;
    void setSnappingOverflowBehavior(SnappingOverflowBehavior behavior);
    void setSnappingOverflowBehaviorInt(int behavior);
    [[nodiscard]] bool snappingOverflowFollowWindow() const;
    void setSnappingOverflowFollowWindow(bool follow);
    [[nodiscard]] bool restoreWindowsToZonesOnLogin() const;
    void setRestoreWindowsToZonesOnLogin(bool restore);
    [[nodiscard]] bool snappingRestoreFloatedWindowsOnLogin() const;
    void setSnappingRestoreFloatedWindowsOnLogin(bool restore);
    [[nodiscard]] bool snappingKeepFloatingAbove() const;
    void setSnappingKeepFloatingAbove(bool keep);
    [[nodiscard]] bool snapUnfloatFallbackToZone() const;
    void setSnapUnfloatFallbackToZone(bool enabled);
    [[nodiscard]] bool autoAssignAllLayouts() const;
    void setAutoAssignAllLayouts(bool enabled);
    [[nodiscard]] bool filterLayoutsByAspectRatio() const;
    void setFilterLayoutsByAspectRatio(bool filter);
    [[nodiscard]] bool snappingFocusNewWindows() const;
    void setSnappingFocusNewWindows(bool enabled);
    [[nodiscard]] bool snappingFocusFollowsMouse() const;
    void setSnappingFocusFollowsMouse(bool enabled);
    [[nodiscard]] bool snapAssistFeatureEnabled() const;
    void setSnapAssistFeatureEnabled(bool enabled);
    [[nodiscard]] bool snapAssistEnabled() const;
    void setSnapAssistEnabled(bool enabled);
    [[nodiscard]] QVariantList snapAssistTriggers() const;
    void setSnapAssistTriggers(const QVariantList& triggers);
    [[nodiscard]] int snapAssistGraceMs() const;
    void setSnapAssistGraceMs(int ms);
    [[nodiscard]] bool zoneSelectorEnabled() const;
    void setZoneSelectorEnabled(bool enabled);
    [[nodiscard]] int zoneSelectorTriggerDistance() const;
    void setZoneSelectorTriggerDistance(int distance);
    [[nodiscard]] ZoneSelectorPosition zoneSelectorPosition() const;
    [[nodiscard]] int zoneSelectorPositionInt() const;
    void setZoneSelectorPosition(ZoneSelectorPosition position);
    void setZoneSelectorPositionInt(int position);
    [[nodiscard]] ZoneSelectorLayoutMode zoneSelectorLayoutMode() const;
    [[nodiscard]] int zoneSelectorLayoutModeInt() const;
    void setZoneSelectorLayoutMode(ZoneSelectorLayoutMode mode);
    void setZoneSelectorLayoutModeInt(int mode);
    [[nodiscard]] ZoneSelectorSizeMode zoneSelectorSizeMode() const;
    [[nodiscard]] int zoneSelectorSizeModeInt() const;
    void setZoneSelectorSizeMode(ZoneSelectorSizeMode mode);
    void setZoneSelectorSizeModeInt(int mode);
    [[nodiscard]] QStringList snappingLayoutOrder() const;
    void setSnappingLayoutOrder(const QStringList& order);

    [[nodiscard]] bool save();
    void reload();
    void syncFromBackend();

Q_SIGNALS:
    void snappingEnabledChanged();
    void dragActivationTriggersChanged();
    void toggleActivationChanged();
    void dragActivationGraceMsChanged();
    void zoneSpanEnabledChanged();
    void zoneSpanTriggersChanged();
    void zoneSpanToggleModeChanged();
    void zoneSpanGraceMsChanged();
    void showZonesOnAllMonitorsChanged();
    void showZoneNumbersChanged();
    void flashZonesOnSwitchChanged();
    void adjacentThresholdChanged();
    void keepWindowsInZonesOnResolutionChangeChanged();
    void moveNewWindowsToLastZoneChanged();
    void restoreOriginalSizeOnUnsnapChanged();
    void snappingStickyWindowHandlingChanged();
    void snappingOverflowBehaviorChanged();
    void snappingOverflowFollowWindowChanged();
    void restoreWindowsToZonesOnLoginChanged();
    void snappingRestoreFloatedWindowsOnLoginChanged();
    void snappingKeepFloatingAboveChanged();
    void snapUnfloatFallbackToZoneChanged();
    void autoAssignAllLayoutsChanged();
    void filterLayoutsByAspectRatioChanged();
    void snappingFocusNewWindowsChanged();
    void snappingFocusFollowsMouseChanged();
    void snapAssistFeatureEnabledChanged();
    void snapAssistEnabledChanged();
    void snapAssistTriggersChanged();
    void snapAssistGraceMsChanged();
    void zoneSelectorEnabledChanged();
    void zoneSelectorTriggerDistanceChanged();
    void zoneSelectorPositionChanged();
    void zoneSelectorLayoutModeChanged();
    void zoneSelectorSizeModeChanged();
    void snappingLayoutOrderChanged();
    void settingsChanged();

private:
    PhosphorConfig::IBackend* m_backend = nullptr;
    std::unique_ptr<PhosphorConfig::Store> m_store;
    QVector<QVariant> m_lastSnapshot;
};

} // namespace PhosphorEngineRuntime
