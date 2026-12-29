// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorengineruntime_export.h"

#include <PhosphorConfig/Schema.h>

#include <QMap>
#include <QObject>
#include <QString>
#include <QVariant>
#include <QVariantMap>
#include <QVector>

#include <memory>

namespace PhosphorConfig {
class IBackend;
class Store;
} // namespace PhosphorConfig

namespace PhosphorEngineRuntime {

/// Cross-mode placement settings facade over a shared PhosphorConfig::IBackend.
///
/// Owns cross-mode keys (gaps, display/OSD, default layout, exclusions,
/// performance, animations, gestures, window appearance) and the generic
/// Placement.EnabledModes.<modeId> master-switch map. Multiple mode facades
/// (SnappingSettings, TilingSettings, ScrollingSettings) and Settings can
/// borrow the same IBackend so all edits participate in one atomic Apply and
/// Discard transaction.
class PHOSPHORENGINERUNTIME_EXPORT PlacementCoreSettings : public QObject
{
    Q_OBJECT

    Q_PROPERTY(QVariantMap enabledModes READ enabledModes NOTIFY enabledModesChanged)
    Q_PROPERTY(int innerGap READ innerGap WRITE setInnerGap NOTIFY innerGapChanged)
    Q_PROPERTY(int outerGap READ outerGap WRITE setOuterGap NOTIFY outerGapChanged)
    Q_PROPERTY(
        bool usePerSideOuterGap READ usePerSideOuterGap WRITE setUsePerSideOuterGap NOTIFY usePerSideOuterGapChanged)
    Q_PROPERTY(int outerGapTop READ outerGapTop WRITE setOuterGapTop NOTIFY outerGapTopChanged)
    Q_PROPERTY(int outerGapBottom READ outerGapBottom WRITE setOuterGapBottom NOTIFY outerGapBottomChanged)
    Q_PROPERTY(int outerGapLeft READ outerGapLeft WRITE setOuterGapLeft NOTIFY outerGapLeftChanged)
    Q_PROPERTY(int outerGapRight READ outerGapRight WRITE setOuterGapRight NOTIFY outerGapRightChanged)
    Q_PROPERTY(QString defaultLayoutId READ defaultLayoutId WRITE setDefaultLayoutId NOTIFY defaultLayoutIdChanged)
    Q_PROPERTY(bool suppressDefaultLayoutAssignment READ suppressDefaultLayoutAssignment WRITE
                   setSuppressDefaultLayoutAssignment NOTIFY suppressDefaultLayoutAssignmentChanged)
    Q_PROPERTY(bool sessionOnlyLayoutSwitches READ sessionOnlyLayoutSwitches WRITE setSessionOnlyLayoutSwitches NOTIFY
                   sessionOnlyLayoutSwitchesChanged)
    Q_PROPERTY(bool showOsd READ showOsd WRITE setShowOsd NOTIFY showOsdChanged)
    Q_PROPERTY(bool showOsdOnLayoutSwitch READ showOsdOnLayoutSwitch WRITE setShowOsdOnLayoutSwitch NOTIFY
                   showOsdOnLayoutSwitchChanged)
    Q_PROPERTY(bool showOsdOnDesktopSwitch READ showOsdOnDesktopSwitch WRITE setShowOsdOnDesktopSwitch NOTIFY
                   showOsdOnDesktopSwitchChanged)
    Q_PROPERTY(bool showNavigationOsd READ showNavigationOsd WRITE setShowNavigationOsd NOTIFY showNavigationOsdChanged)
    Q_PROPERTY(
        int minimumWindowWidth READ minimumWindowWidth WRITE setMinimumWindowWidth NOTIFY minimumWindowWidthChanged)
    Q_PROPERTY(
        int minimumWindowHeight READ minimumWindowHeight WRITE setMinimumWindowHeight NOTIFY minimumWindowHeightChanged)
    Q_PROPERTY(int pollIntervalMs READ pollIntervalMs WRITE setPollIntervalMs NOTIFY pollIntervalMsChanged)
    Q_PROPERTY(int minimumZoneSizePx READ minimumZoneSizePx WRITE setMinimumZoneSizePx NOTIFY minimumZoneSizePxChanged)
    Q_PROPERTY(int minimumZoneDisplaySizePx READ minimumZoneDisplaySizePx WRITE setMinimumZoneDisplaySizePx NOTIFY
                   minimumZoneDisplaySizePxChanged)
    Q_PROPERTY(bool animationsEnabled READ animationsEnabled WRITE setAnimationsEnabled NOTIFY animationsEnabledChanged)
    Q_PROPERTY(bool gesturesEnabled READ gesturesEnabled WRITE setGesturesEnabled NOTIFY gesturesEnabledChanged)
    Q_PROPERTY(bool showWindowBorder READ showWindowBorder WRITE setShowWindowBorder NOTIFY showWindowBorderChanged)
    Q_PROPERTY(int windowBorderWidth READ windowBorderWidth WRITE setWindowBorderWidth NOTIFY windowBorderWidthChanged)
    Q_PROPERTY(
        int windowBorderRadius READ windowBorderRadius WRITE setWindowBorderRadius NOTIFY windowBorderRadiusChanged)
    Q_PROPERTY(bool hideWindowTitleBars READ hideWindowTitleBars WRITE setHideWindowTitleBars NOTIFY
                   hideWindowTitleBarsChanged)

public:
    /// Construct a core settings facade borrowing @p backend, which must
    /// outlive this instance.
    explicit PlacementCoreSettings(PhosphorConfig::IBackend* backend, QObject* parent = nullptr);
    ~PlacementCoreSettings() override;

    [[nodiscard]] static PhosphorConfig::Schema buildSchema(const PhosphorConfig::IBackend* backend = nullptr);

    [[nodiscard]] PhosphorConfig::IBackend* backend() const noexcept
    {
        return m_backend;
    }
    [[nodiscard]] PhosphorConfig::Store* store() const noexcept
    {
        return m_store.get();
    }

    // ── Generic per-mode enable map (Placement.EnabledModes.<modeId>) ────────
    [[nodiscard]] QVariantMap enabledModes() const;
    Q_INVOKABLE [[nodiscard]] bool isModeEnabled(const QString& modeId, bool defaultEnabled = true) const;
    Q_INVOKABLE void setModeEnabled(const QString& modeId, bool enabled);
    Q_INVOKABLE void clearModeEnabled(const QString& modeId);

    // ── Gaps ─────────────────────────────────────────────────────────────────
    [[nodiscard]] int innerGap() const;
    void setInnerGap(int gap);
    [[nodiscard]] int outerGap() const;
    void setOuterGap(int gap);
    [[nodiscard]] bool usePerSideOuterGap() const;
    void setUsePerSideOuterGap(bool usePerSide);
    [[nodiscard]] int outerGapTop() const;
    void setOuterGapTop(int gap);
    [[nodiscard]] int outerGapBottom() const;
    void setOuterGapBottom(int gap);
    [[nodiscard]] int outerGapLeft() const;
    void setOuterGapLeft(int gap);
    [[nodiscard]] int outerGapRight() const;
    void setOuterGapRight(int gap);

    // ── Default layout & switching ───────────────────────────────────────────
    [[nodiscard]] QString defaultLayoutId() const;
    void setDefaultLayoutId(const QString& layoutId);
    [[nodiscard]] bool suppressDefaultLayoutAssignment() const;
    void setSuppressDefaultLayoutAssignment(bool suppress);
    [[nodiscard]] bool sessionOnlyLayoutSwitches() const;
    void setSessionOnlyLayoutSwitches(bool sessionOnly);

    // ── Display / OSD ────────────────────────────────────────────────────────
    [[nodiscard]] bool showOsd() const;
    void setShowOsd(bool show);
    [[nodiscard]] bool showOsdOnLayoutSwitch() const;
    void setShowOsdOnLayoutSwitch(bool show);
    [[nodiscard]] bool showOsdOnDesktopSwitch() const;
    void setShowOsdOnDesktopSwitch(bool show);
    [[nodiscard]] bool showNavigationOsd() const;
    void setShowNavigationOsd(bool show);

    // ── Exclusions & performance ─────────────────────────────────────────────
    [[nodiscard]] int minimumWindowWidth() const;
    void setMinimumWindowWidth(int width);
    [[nodiscard]] int minimumWindowHeight() const;
    void setMinimumWindowHeight(int height);
    [[nodiscard]] int pollIntervalMs() const;
    void setPollIntervalMs(int interval);
    [[nodiscard]] int minimumZoneSizePx() const;
    void setMinimumZoneSizePx(int size);
    [[nodiscard]] int minimumZoneDisplaySizePx() const;
    void setMinimumZoneDisplaySizePx(int size);

    // ── Cross-mode features & window appearance ──────────────────────────────
    [[nodiscard]] bool animationsEnabled() const;
    void setAnimationsEnabled(bool enabled);
    [[nodiscard]] bool gesturesEnabled() const;
    void setGesturesEnabled(bool enabled);
    [[nodiscard]] bool showWindowBorder() const;
    void setShowWindowBorder(bool show);
    [[nodiscard]] int windowBorderWidth() const;
    void setWindowBorderWidth(int width);
    [[nodiscard]] int windowBorderRadius() const;
    void setWindowBorderRadius(int radius);
    [[nodiscard]] bool hideWindowTitleBars() const;
    void setHideWindowTitleBars(bool hide);

    // ── Generic store access & transaction lifecycle ─────────────────────────
    [[nodiscard]] QVariant readValue(const QString& group, const QString& key) const;
    void writeValue(const QString& group, const QString& key, const QVariant& value);
    void resetKey(const QString& group, const QString& key);

    /// Commit the shared backend atomically to disk.
    [[nodiscard]] bool save();
    /// Discard uncommitted changes on the shared backend by reparsing disk and
    /// emitting NOTIFY signals for any properties that moved.
    void reload();
    /// Emit NOTIFY signals for any properties whose backing value in the shared
    /// backend changed since the last observation (without reparsing disk).
    void syncFromBackend();

Q_SIGNALS:
    void enabledModesChanged();
    void modeEnabledChanged(const QString& modeId, bool enabled);
    void innerGapChanged();
    void outerGapChanged();
    void usePerSideOuterGapChanged();
    void outerGapTopChanged();
    void outerGapBottomChanged();
    void outerGapLeftChanged();
    void outerGapRightChanged();
    void defaultLayoutIdChanged();
    void suppressDefaultLayoutAssignmentChanged();
    void sessionOnlyLayoutSwitchesChanged();
    void showOsdChanged();
    void showOsdOnLayoutSwitchChanged();
    void showOsdOnDesktopSwitchChanged();
    void showNavigationOsdChanged();
    void minimumWindowWidthChanged();
    void minimumWindowHeightChanged();
    void pollIntervalMsChanged();
    void minimumZoneSizePxChanged();
    void minimumZoneDisplaySizePxChanged();
    void animationsEnabledChanged();
    void gesturesEnabledChanged();
    void showWindowBorderChanged();
    void windowBorderWidthChanged();
    void windowBorderRadiusChanged();
    void hideWindowTitleBarsChanged();
    void settingsChanged();

private:
    [[nodiscard]] QMap<QString, bool> captureEffectiveModes() const;
    bool syncFromBackendInternal();

    PhosphorConfig::IBackend* m_backend = nullptr;
    std::unique_ptr<PhosphorConfig::Store> m_store;
    QVector<QVariant> m_lastSnapshot;
    QMap<QString, bool> m_lastEffectiveModes;
};

} // namespace PhosphorEngineRuntime
