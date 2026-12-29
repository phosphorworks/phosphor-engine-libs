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

/// Scrolling mode settings facade over a shared PhosphorConfig::IBackend.
///
/// Reads and writes Scrolling.* keys and Ordering.ScrollingTemplateOrder on the
/// shared backend so edits participate in one atomic Apply/Discard transaction
/// with PlacementCoreSettings and other mode facades.
class PHOSPHORENGINERUNTIME_EXPORT ScrollingSettings : public QObject
{
    Q_OBJECT

    Q_PROPERTY(bool scrollingEnabled READ scrollingEnabled WRITE setScrollingEnabled NOTIFY scrollingEnabledChanged)
    Q_PROPERTY(int scrollingCenterFocusedColumn READ scrollingCenterFocusedColumn WRITE setScrollingCenterFocusedColumn
                   NOTIFY scrollingCenterFocusedColumnChanged)
    Q_PROPERTY(
        int scrollingStripAxis READ scrollingStripAxis WRITE setScrollingStripAxis NOTIFY scrollingStripAxisChanged)
    Q_PROPERTY(bool scrollingAlwaysCenterSingleColumn READ scrollingAlwaysCenterSingleColumn WRITE
                   setScrollingAlwaysCenterSingleColumn NOTIFY scrollingAlwaysCenterSingleColumnChanged)
    Q_PROPERTY(bool scrollingCropStraddlers READ scrollingCropStraddlers WRITE setScrollingCropStraddlers NOTIFY
                   scrollingCropStraddlersChanged)
    Q_PROPERTY(int scrollingDefaultColumnWidthKind READ scrollingDefaultColumnWidthKind WRITE
                   setScrollingDefaultColumnWidthKind NOTIFY scrollingDefaultColumnWidthKindChanged)
    Q_PROPERTY(qreal scrollingDefaultColumnWidthValue READ scrollingDefaultColumnWidthValue WRITE
                   setScrollingDefaultColumnWidthValue NOTIFY scrollingDefaultColumnWidthValueChanged)
    Q_PROPERTY(int scrollingDefaultColumnDisplay READ scrollingDefaultColumnDisplay WRITE
                   setScrollingDefaultColumnDisplay NOTIFY scrollingDefaultColumnDisplayChanged)
    Q_PROPERTY(bool scrollingFocusNewWindows READ scrollingFocusNewWindows WRITE setScrollingFocusNewWindows NOTIFY
                   scrollingFocusNewWindowsChanged)
    Q_PROPERTY(bool scrollingFocusFollowsMouse READ scrollingFocusFollowsMouse WRITE setScrollingFocusFollowsMouse
                   NOTIFY scrollingFocusFollowsMouseChanged)
    Q_PROPERTY(
        bool scrollingSmartGaps READ scrollingSmartGaps WRITE setScrollingSmartGaps NOTIFY scrollingSmartGapsChanged)
    Q_PROPERTY(bool scrollingGroupSameAppAsTabs READ scrollingGroupSameAppAsTabs WRITE setScrollingGroupSameAppAsTabs
                   NOTIFY scrollingGroupSameAppAsTabsChanged)
    Q_PROPERTY(bool scrollingDropSideLinks READ scrollingDropSideLinks WRITE setScrollingDropSideLinks NOTIFY
                   scrollingDropSideLinksChanged)
    Q_PROPERTY(bool scrollingRestoreFloatedWindowsOnLogin READ scrollingRestoreFloatedWindowsOnLogin WRITE
                   setScrollingRestoreFloatedWindowsOnLogin NOTIFY scrollingRestoreFloatedWindowsOnLoginChanged)
    Q_PROPERTY(bool scrollingKeepFloatingAbove READ scrollingKeepFloatingAbove WRITE setScrollingKeepFloatingAbove
                   NOTIFY scrollingKeepFloatingAboveChanged)
    Q_PROPERTY(QVariantList scrollingDragInsertTriggers READ scrollingDragInsertTriggers WRITE
                   setScrollingDragInsertTriggers NOTIFY scrollingDragInsertTriggersChanged)
    Q_PROPERTY(bool scrollingDragInsertToggle READ scrollingDragInsertToggle WRITE setScrollingDragInsertToggle NOTIFY
                   scrollingDragInsertToggleChanged)
    Q_PROPERTY(int scrollingDragInsertGraceMs READ scrollingDragInsertGraceMs WRITE setScrollingDragInsertGraceMs NOTIFY
                   scrollingDragInsertGraceMsChanged)
    Q_PROPERTY(bool scrollingTabIndicatorEnabled READ scrollingTabIndicatorEnabled WRITE setScrollingTabIndicatorEnabled
                   NOTIFY scrollingTabIndicatorEnabledChanged)
    Q_PROPERTY(int scrollingTabIndicatorStyle READ scrollingTabIndicatorStyle WRITE setScrollingTabIndicatorStyle NOTIFY
                   scrollingTabIndicatorStyleChanged)
    Q_PROPERTY(bool scrollingDropIndicatorEnabled READ scrollingDropIndicatorEnabled WRITE
                   setScrollingDropIndicatorEnabled NOTIFY scrollingDropIndicatorEnabledChanged)
    Q_PROPERTY(bool scrollingZoneSelectorEnabled READ scrollingZoneSelectorEnabled WRITE setScrollingZoneSelectorEnabled
                   NOTIFY scrollingZoneSelectorEnabledChanged)
    Q_PROPERTY(int scrollingZoneSelectorTriggerDistance READ scrollingZoneSelectorTriggerDistance WRITE
                   setScrollingZoneSelectorTriggerDistance NOTIFY scrollingZoneSelectorTriggerDistanceChanged)
    Q_PROPERTY(int scrollingZoneSelectorPosition READ scrollingZoneSelectorPositionInt WRITE
                   setScrollingZoneSelectorPositionInt NOTIFY scrollingZoneSelectorPositionChanged)
    Q_PROPERTY(QStringList scrollingTemplateOrder READ scrollingTemplateOrder WRITE setScrollingTemplateOrder NOTIFY
                   scrollingTemplateOrderChanged)

public:
    explicit ScrollingSettings(PhosphorConfig::IBackend* backend, QObject* parent = nullptr);
    ~ScrollingSettings() override;

    [[nodiscard]] static PhosphorConfig::Schema buildSchema(const PhosphorConfig::IBackend* backend = nullptr);

    [[nodiscard]] PhosphorConfig::IBackend* backend() const noexcept
    {
        return m_backend;
    }
    [[nodiscard]] PhosphorConfig::Store* store() const noexcept
    {
        return m_store.get();
    }

    [[nodiscard]] bool scrollingEnabled() const;
    void setScrollingEnabled(bool enabled);
    [[nodiscard]] int scrollingCenterFocusedColumn() const;
    void setScrollingCenterFocusedColumn(int mode);
    [[nodiscard]] int scrollingStripAxis() const;
    void setScrollingStripAxis(int axis);
    [[nodiscard]] bool scrollingAlwaysCenterSingleColumn() const;
    void setScrollingAlwaysCenterSingleColumn(bool center);
    [[nodiscard]] bool scrollingCropStraddlers() const;
    void setScrollingCropStraddlers(bool crop);
    [[nodiscard]] int scrollingDefaultColumnWidthKind() const;
    void setScrollingDefaultColumnWidthKind(int kind);
    [[nodiscard]] qreal scrollingDefaultColumnWidthValue() const;
    void setScrollingDefaultColumnWidthValue(qreal value);
    [[nodiscard]] int scrollingDefaultColumnDisplay() const;
    void setScrollingDefaultColumnDisplay(int display);
    [[nodiscard]] bool scrollingFocusNewWindows() const;
    void setScrollingFocusNewWindows(bool focus);
    [[nodiscard]] bool scrollingFocusFollowsMouse() const;
    void setScrollingFocusFollowsMouse(bool follow);
    [[nodiscard]] bool scrollingSmartGaps() const;
    void setScrollingSmartGaps(bool smart);
    [[nodiscard]] bool scrollingGroupSameAppAsTabs() const;
    void setScrollingGroupSameAppAsTabs(bool group);
    [[nodiscard]] bool scrollingDropSideLinks() const;
    void setScrollingDropSideLinks(bool link);
    [[nodiscard]] bool scrollingRestoreFloatedWindowsOnLogin() const;
    void setScrollingRestoreFloatedWindowsOnLogin(bool restore);
    [[nodiscard]] bool scrollingKeepFloatingAbove() const;
    void setScrollingKeepFloatingAbove(bool keep);
    [[nodiscard]] QVariantList scrollingDragInsertTriggers() const;
    void setScrollingDragInsertTriggers(const QVariantList& triggers);
    [[nodiscard]] bool scrollingDragInsertToggle() const;
    void setScrollingDragInsertToggle(bool enable);
    [[nodiscard]] int scrollingDragInsertGraceMs() const;
    void setScrollingDragInsertGraceMs(int ms);
    [[nodiscard]] bool scrollingTabIndicatorEnabled() const;
    void setScrollingTabIndicatorEnabled(bool enabled);
    [[nodiscard]] int scrollingTabIndicatorStyle() const;
    void setScrollingTabIndicatorStyle(int style);
    [[nodiscard]] bool scrollingDropIndicatorEnabled() const;
    void setScrollingDropIndicatorEnabled(bool enabled);
    [[nodiscard]] bool scrollingZoneSelectorEnabled() const;
    void setScrollingZoneSelectorEnabled(bool enabled);
    [[nodiscard]] int scrollingZoneSelectorTriggerDistance() const;
    void setScrollingZoneSelectorTriggerDistance(int distance);
    [[nodiscard]] ZoneSelectorPosition scrollingZoneSelectorPosition() const;
    [[nodiscard]] int scrollingZoneSelectorPositionInt() const;
    void setScrollingZoneSelectorPosition(ZoneSelectorPosition position);
    void setScrollingZoneSelectorPositionInt(int position);
    [[nodiscard]] QStringList scrollingTemplateOrder() const;
    void setScrollingTemplateOrder(const QStringList& order);

    [[nodiscard]] bool save();
    void reload();
    void syncFromBackend();

Q_SIGNALS:
    void scrollingEnabledChanged();
    void scrollingCenterFocusedColumnChanged();
    void scrollingStripAxisChanged();
    void scrollingAlwaysCenterSingleColumnChanged();
    void scrollingCropStraddlersChanged();
    void scrollingDefaultColumnWidthKindChanged();
    void scrollingDefaultColumnWidthValueChanged();
    void scrollingDefaultColumnDisplayChanged();
    void scrollingFocusNewWindowsChanged();
    void scrollingFocusFollowsMouseChanged();
    void scrollingSmartGapsChanged();
    void scrollingGroupSameAppAsTabsChanged();
    void scrollingDropSideLinksChanged();
    void scrollingRestoreFloatedWindowsOnLoginChanged();
    void scrollingKeepFloatingAboveChanged();
    void scrollingDragInsertTriggersChanged();
    void scrollingDragInsertToggleChanged();
    void scrollingDragInsertGraceMsChanged();
    void scrollingTabIndicatorEnabledChanged();
    void scrollingTabIndicatorStyleChanged();
    void scrollingDropIndicatorEnabledChanged();
    void scrollingZoneSelectorEnabledChanged();
    void scrollingZoneSelectorTriggerDistanceChanged();
    void scrollingZoneSelectorPositionChanged();
    void scrollingTemplateOrderChanged();
    void settingsChanged();

private:
    PhosphorConfig::IBackend* m_backend = nullptr;
    std::unique_ptr<PhosphorConfig::Store> m_store;
    QVector<QVariant> m_lastSnapshot;
};

} // namespace PhosphorEngineRuntime
