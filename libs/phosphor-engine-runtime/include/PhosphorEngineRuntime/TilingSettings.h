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
#include <QVariantMap>
#include <QVector>

#include <memory>

namespace PhosphorConfig {
class IBackend;
class Store;
} // namespace PhosphorConfig

namespace PhosphorEngineRuntime {

/// Autotile/tiling mode settings facade over a shared PhosphorConfig::IBackend.
///
/// Reads and writes Tiling.* keys and Ordering.TilingAlgorithmOrder on the
/// shared backend so edits participate in one atomic Apply/Discard transaction
/// with PlacementCoreSettings and other mode facades.
class PHOSPHORENGINERUNTIME_EXPORT TilingSettings : public QObject
{
    Q_OBJECT

    Q_PROPERTY(bool autotileEnabled READ autotileEnabled WRITE setAutotileEnabled NOTIFY autotileEnabledChanged)
    Q_PROPERTY(QString defaultAutotileAlgorithm READ defaultAutotileAlgorithm WRITE setDefaultAutotileAlgorithm NOTIFY
                   defaultAutotileAlgorithmChanged)
    Q_PROPERTY(
        qreal autotileSplitRatio READ autotileSplitRatio WRITE setAutotileSplitRatio NOTIFY autotileSplitRatioChanged)
    Q_PROPERTY(qreal autotileSplitRatioStep READ autotileSplitRatioStep WRITE setAutotileSplitRatioStep NOTIFY
                   autotileSplitRatioStepChanged)
    Q_PROPERTY(
        int autotileMasterCount READ autotileMasterCount WRITE setAutotileMasterCount NOTIFY autotileMasterCountChanged)
    Q_PROPERTY(
        int autotileMaxWindows READ autotileMaxWindows WRITE setAutotileMaxWindows NOTIFY autotileMaxWindowsChanged)
    Q_PROPERTY(QVariantMap autotilePerAlgorithmSettings READ autotilePerAlgorithmSettings WRITE
                   setAutotilePerAlgorithmSettings NOTIFY autotilePerAlgorithmSettingsChanged)
    Q_PROPERTY(int autotileSingleWindowAspect READ autotileSingleWindowAspectInt WRITE setAutotileSingleWindowAspectInt
                   NOTIFY autotileSingleWindowAspectChanged)
    Q_PROPERTY(int autotileInsertPosition READ autotileInsertPositionInt WRITE setAutotileInsertPositionInt NOTIFY
                   autotileInsertPositionChanged)
    Q_PROPERTY(bool autotileFocusNewWindows READ autotileFocusNewWindows WRITE setAutotileFocusNewWindows NOTIFY
                   autotileFocusNewWindowsChanged)
    Q_PROPERTY(bool autotileFocusFollowsMouse READ autotileFocusFollowsMouse WRITE setAutotileFocusFollowsMouse NOTIFY
                   autotileFocusFollowsMouseChanged)
    Q_PROPERTY(bool autotileSmartGaps READ autotileSmartGaps WRITE setAutotileSmartGaps NOTIFY autotileSmartGapsChanged)
    Q_PROPERTY(bool autotileRespectMinimumSize READ autotileRespectMinimumSize WRITE setAutotileRespectMinimumSize
                   NOTIFY autotileRespectMinimumSizeChanged)
    Q_PROPERTY(bool autotileRestoreFloatedWindowsOnLogin READ autotileRestoreFloatedWindowsOnLogin WRITE
                   setAutotileRestoreFloatedWindowsOnLogin NOTIFY autotileRestoreFloatedWindowsOnLoginChanged)
    Q_PROPERTY(bool autotileKeepFloatingAbove READ autotileKeepFloatingAbove WRITE setAutotileKeepFloatingAbove NOTIFY
                   autotileKeepFloatingAboveChanged)
    Q_PROPERTY(int autotileStickyWindowHandling READ autotileStickyWindowHandlingInt WRITE
                   setAutotileStickyWindowHandlingInt NOTIFY autotileStickyWindowHandlingChanged)
    Q_PROPERTY(int autotileDragBehavior READ autotileDragBehaviorInt WRITE setAutotileDragBehaviorInt NOTIFY
                   autotileDragBehaviorChanged)
    Q_PROPERTY(int autotileOverflowBehavior READ autotileOverflowBehaviorInt WRITE setAutotileOverflowBehaviorInt NOTIFY
                   autotileOverflowBehaviorChanged)
    Q_PROPERTY(bool autotileOverflowFollowWindow READ autotileOverflowFollowWindow WRITE setAutotileOverflowFollowWindow
                   NOTIFY autotileOverflowFollowWindowChanged)
    Q_PROPERTY(QVariantList autotileDragInsertTriggers READ autotileDragInsertTriggers WRITE
                   setAutotileDragInsertTriggers NOTIFY autotileDragInsertTriggersChanged)
    Q_PROPERTY(bool autotileDragInsertToggle READ autotileDragInsertToggle WRITE setAutotileDragInsertToggle NOTIFY
                   autotileDragInsertToggleChanged)
    Q_PROPERTY(int autotileDragInsertGraceMs READ autotileDragInsertGraceMs WRITE setAutotileDragInsertGraceMs NOTIFY
                   autotileDragInsertGraceMsChanged)
    Q_PROPERTY(QStringList tilingAlgorithmOrder READ tilingAlgorithmOrder WRITE setTilingAlgorithmOrder NOTIFY
                   tilingAlgorithmOrderChanged)

public:
    explicit TilingSettings(PhosphorConfig::IBackend* backend, QObject* parent = nullptr);
    ~TilingSettings() override;

    [[nodiscard]] static PhosphorConfig::Schema buildSchema(const PhosphorConfig::IBackend* backend = nullptr);

    [[nodiscard]] PhosphorConfig::IBackend* backend() const noexcept
    {
        return m_backend;
    }
    [[nodiscard]] PhosphorConfig::Store* store() const noexcept
    {
        return m_store.get();
    }

    [[nodiscard]] bool autotileEnabled() const;
    void setAutotileEnabled(bool enabled);
    [[nodiscard]] QString defaultAutotileAlgorithm() const;
    void setDefaultAutotileAlgorithm(const QString& algorithm);
    [[nodiscard]] qreal autotileSplitRatio() const;
    void setAutotileSplitRatio(qreal ratio);
    [[nodiscard]] qreal autotileSplitRatioStep() const;
    void setAutotileSplitRatioStep(qreal step);
    [[nodiscard]] int autotileMasterCount() const;
    void setAutotileMasterCount(int count);
    [[nodiscard]] int autotileMaxWindows() const;
    void setAutotileMaxWindows(int max);
    [[nodiscard]] QVariantMap autotilePerAlgorithmSettings() const;
    void setAutotilePerAlgorithmSettings(const QVariantMap& settings);
    [[nodiscard]] AutotileSingleWindowAspect autotileSingleWindowAspect() const;
    [[nodiscard]] int autotileSingleWindowAspectInt() const;
    void setAutotileSingleWindowAspect(AutotileSingleWindowAspect aspect);
    void setAutotileSingleWindowAspectInt(int aspect);
    [[nodiscard]] AutotileInsertPosition autotileInsertPosition() const;
    [[nodiscard]] int autotileInsertPositionInt() const;
    void setAutotileInsertPosition(AutotileInsertPosition position);
    void setAutotileInsertPositionInt(int position);
    [[nodiscard]] bool autotileFocusNewWindows() const;
    void setAutotileFocusNewWindows(bool enabled);
    [[nodiscard]] bool autotileFocusFollowsMouse() const;
    void setAutotileFocusFollowsMouse(bool enabled);
    [[nodiscard]] bool autotileSmartGaps() const;
    void setAutotileSmartGaps(bool enabled);
    [[nodiscard]] bool autotileRespectMinimumSize() const;
    void setAutotileRespectMinimumSize(bool respect);
    [[nodiscard]] bool autotileRestoreFloatedWindowsOnLogin() const;
    void setAutotileRestoreFloatedWindowsOnLogin(bool restore);
    [[nodiscard]] bool autotileKeepFloatingAbove() const;
    void setAutotileKeepFloatingAbove(bool keep);
    [[nodiscard]] StickyWindowHandling autotileStickyWindowHandling() const;
    [[nodiscard]] int autotileStickyWindowHandlingInt() const;
    void setAutotileStickyWindowHandling(StickyWindowHandling handling);
    void setAutotileStickyWindowHandlingInt(int handling);
    [[nodiscard]] AutotileDragBehavior autotileDragBehavior() const;
    [[nodiscard]] int autotileDragBehaviorInt() const;
    void setAutotileDragBehavior(AutotileDragBehavior behavior);
    void setAutotileDragBehaviorInt(int behavior);
    [[nodiscard]] AutotileOverflowBehavior autotileOverflowBehavior() const;
    [[nodiscard]] int autotileOverflowBehaviorInt() const;
    void setAutotileOverflowBehavior(AutotileOverflowBehavior behavior);
    void setAutotileOverflowBehaviorInt(int behavior);
    [[nodiscard]] bool autotileOverflowFollowWindow() const;
    void setAutotileOverflowFollowWindow(bool follow);
    [[nodiscard]] QVariantList autotileDragInsertTriggers() const;
    void setAutotileDragInsertTriggers(const QVariantList& triggers);
    [[nodiscard]] bool autotileDragInsertToggle() const;
    void setAutotileDragInsertToggle(bool enable);
    [[nodiscard]] int autotileDragInsertGraceMs() const;
    void setAutotileDragInsertGraceMs(int ms);
    [[nodiscard]] QStringList tilingAlgorithmOrder() const;
    void setTilingAlgorithmOrder(const QStringList& order);

    [[nodiscard]] bool save();
    void reload();
    void syncFromBackend();

Q_SIGNALS:
    void autotileEnabledChanged();
    void defaultAutotileAlgorithmChanged();
    void autotileSplitRatioChanged();
    void autotileSplitRatioStepChanged();
    void autotileMasterCountChanged();
    void autotileMaxWindowsChanged();
    void autotilePerAlgorithmSettingsChanged();
    void autotileSingleWindowAspectChanged();
    void autotileInsertPositionChanged();
    void autotileFocusNewWindowsChanged();
    void autotileFocusFollowsMouseChanged();
    void autotileSmartGapsChanged();
    void autotileRespectMinimumSizeChanged();
    void autotileRestoreFloatedWindowsOnLoginChanged();
    void autotileKeepFloatingAboveChanged();
    void autotileStickyWindowHandlingChanged();
    void autotileDragBehaviorChanged();
    void autotileOverflowBehaviorChanged();
    void autotileOverflowFollowWindowChanged();
    void autotileDragInsertTriggersChanged();
    void autotileDragInsertToggleChanged();
    void autotileDragInsertGraceMsChanged();
    void tilingAlgorithmOrderChanged();
    void settingsChanged();

private:
    PhosphorConfig::IBackend* m_backend = nullptr;
    std::unique_ptr<PhosphorConfig::Store> m_store;
    QVector<QVariant> m_lastSnapshot;
};

} // namespace PhosphorEngineRuntime
